#include "Import/TripoImageUpload.h"

#include "Connection/TripoConnection.h"
#include "Import/TripoModelImport.h"

#include "FileSystem/SharedFileRead.h"
#include "Image/ImageHeader.h"
#include "Platform/HttpClient.h"
#include "Types/ByteBuffer.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <chrono>
#include <unordered_map>

#include <nlohmann/json.hpp>

namespace GameEngine::TripoStudio
{
namespace
{
constexpr size_t kMaxImageBytes = 20u * 1024u * 1024u;
constexpr size_t kMaxUploadReplyBytes = 1u * 1024u * 1024u;
constexpr std::chrono::minutes kUploadTimeout{2};

bool IsLoopbackHttp(std::string_view url)
{
    const std::string lower = ToLowerAscii(url);
    return lower.starts_with("http://127.0.0.1:") || lower.starts_with("http://127.0.0.1/") ||
           lower.starts_with("http://localhost:") || lower.starts_with("http://localhost/");
}

std::string MimeForImage(const std::filesystem::path& path, const ByteBuffer& bytes)
{
    const auto format = Image::ReadImageFileFormat({bytes.Data(), bytes.Size()});
    const std::string ext = LowerCaseExtension(path);
    if (ext == ".png" && format == Image::ImageFileFormat::Png)
        return "image/png";
    if ((ext == ".jpg" || ext == ".jpeg") && format == Image::ImageFileFormat::Jpeg)
        return "image/jpeg";
    if (ext == ".webp" && format == Image::ImageFileFormat::Webp)
        return "image/webp";
    return {};
}

const nlohmann::json* FindToolByPredicate(const nlohmann::json& tools, auto predicate)
{
    if (!tools.is_array())
        return nullptr;
    for (const nlohmann::json& tool : tools)
    {
        if (!tool.is_object())
            continue;
        const std::string name = ToLowerAscii(tool.value("name", std::string()));
        if (predicate(name))
            return &tool;
    }
    return nullptr;
}

const nlohmann::json* FindUploadGrantTool(const nlohmann::json& tools)
{
    if (const auto* exact = FindToolByPredicate(tools, [](const std::string& name) {
            return name == "tripo_create_image_upload_grant";
        }))
        return exact;
    if (const auto* exact = FindToolByPredicate(tools, [](const std::string& name) {
            return name == "tripo_create_upload_grant" || name == "tripo_request_upload_grant" ||
                   name == "tripo_create_image_upload" || name == "tripo_upload_image";
        }))
        return exact;
    return FindToolByPredicate(tools, [](const std::string& name) {
        return name.find("upload") != std::string::npos &&
               (name.find("grant") != std::string::npos || name.find("presign") != std::string::npos ||
                name.find("ticket") != std::string::npos || name.find("image") != std::string::npos);
    });
}

const nlohmann::json* FindFinalizeUploadTool(const nlohmann::json& tools)
{
    return FindToolByPredicate(tools, [](const std::string& name) {
        return name.find("upload") != std::string::npos &&
               (name.find("complete") != std::string::npos || name.find("finalize") != std::string::npos ||
                name.find("confirm") != std::string::npos);
    });
}

nlohmann::json BuildUploadArguments(const nlohmann::json& tool,
                                    const std::string& filename,
                                    const std::string& mime,
                                    size_t byteSize)
{
    nlohmann::json args = nlohmann::json::object();
    const auto schema = tool.find("inputSchema");
    if (schema == tool.end() || !schema->is_object())
    {
        args["filename"] = filename;
        args["content_type"] = mime;
        return args;
    }
    const auto props = schema->find("properties");
    if (props == schema->end() || !props->is_object())
        return args;

    const std::string ext = LowerCaseExtension(PathFromUtf8(filename));
    const std::string shortType = ext.starts_with('.') ? ext.substr(1) : ext;

    for (const auto& [key, def] : props->items())
    {
        const std::string lower = ToLowerAscii(key);
        if (lower == "filename" || lower == "file_name" || lower == "name")
            args[key] = filename;
        else if (lower == "content_type" || lower == "contenttype" || lower == "mime_type" || lower == "mimetype")
            args[key] = mime;
        else if (lower == "file_size" || lower == "filesize" || lower == "size" || lower == "size_bytes")
            args[key] = byteSize;
        else if (lower == "type" || lower == "format" || lower == "extension" || lower == "file_type")
            args[key] = shortType;
    }
    return args;
}

bool FindHeadersRecursive(const nlohmann::json& value,
                          const char* targetKey,
                          std::unordered_map<std::string, std::string>& outHeaders)
{
    if (value.is_object())
    {
        if (const auto it = value.find(targetKey); it != value.end() && it->is_object())
        {
            for (const auto& [name, headerValue] : it->items())
                if (headerValue.is_string())
                    outHeaders[name] = headerValue.get<std::string>();
            return true;
        }
        for (const auto& [name, child] : value.items())
            if (FindHeadersRecursive(child, targetKey, outHeaders))
                return true;
    }
    else if (value.is_array())
    {
        for (const nlohmann::json& child : value)
            if (FindHeadersRecursive(child, targetKey, outHeaders))
                return true;
    }
    return false;
}

std::unordered_map<std::string, std::string> ExtractUploadHeaders(const nlohmann::json& payload)
{
    std::unordered_map<std::string, std::string> headers;
    for (const char* key : {"required_headers", "headers", "upload_headers", "put_headers"})
    {
        if (FindHeadersRecursive(payload, key, headers))
            return headers;
    }
    return headers;
}

bool ExtractReference(const nlohmann::json& payload, std::string& outKey, std::string& outValue)
{
    for (const char* key : {"object_key", "file_token", "image_token", "asset_id", "image_id", "upload_id", "file_id"})
    {
        const std::string value = TripoModelImport::FindString(payload, key);
        if (!value.empty())
        {
            outKey = key;
            outValue = value;
            return true;
        }
    }
    return false;
}
} // namespace

bool TripoImageUpload::IsAllowedUploadUrl(std::string_view uploadUrl, std::string_view serverUrl)
{
    if (ToLowerAscii(uploadUrl).starts_with("https://"))
        return true;
    return IsLoopbackHttp(serverUrl) && IsLoopbackHttp(uploadUrl);
}

ImageUploadResult TripoImageUpload::Run(TripoConnection& connection,
                                        const std::filesystem::path& imagePath,
                                        const nlohmann::json& tools,
                                        const std::atomic<bool>& cancel)
{
    if (cancel.load())
        return {.Error = "Stopped."};

    ByteBuffer bytes;
    if (imagePath.empty() || !ReadFileBytesShared(imagePath, bytes, kMaxImageBytes) || bytes.Size() == 0)
        return {.Error = "Choose a PNG, JPEG, or WebP image under Assets, up to 20 MB."};

    const std::string mime = MimeForImage(imagePath, bytes);
    if (mime.empty())
        return {.Error = "The reference image is not a valid PNG, JPEG, or WebP file."};

    const nlohmann::json* grantTool = FindUploadGrantTool(tools);
    if (!grantTool)
        return {.Error = "Tripo Studio did not advertise an image upload tool. Update the Tripo Studio server or try prompt-only generation."};

    const std::string toolName = grantTool->value("name", std::string());
    const nlohmann::json arguments =
        BuildUploadArguments(*grantTool, PathToUtf8(imagePath.filename()), mime, bytes.Size());

    const McpAnswer grantAnswer = connection.Call("tools/call", {{"name", toolName}, {"arguments", arguments}});
    if (cancel.load())
        return {.Error = "Stopped."};
    if (!grantAnswer.Ok())
        return {.Error = grantAnswer.Error};
    if (grantAnswer.Result.value("isError", false))
        return {.Error = "Tripo Studio refused image upload: " + TripoModelImport::ToolPayload(grantAnswer.Result).dump()};

    const nlohmann::json payload = TripoModelImport::ToolPayload(grantAnswer.Result);
    std::string uploadUrl;
    for (const char* urlKey : {"upload_url", "presigned_url", "put_url", "signed_url", "url"})
    {
        uploadUrl = TripoModelImport::FindString(payload, urlKey);
        if (!uploadUrl.empty())
            break;
    }

    std::string refKey;
    std::string refValue;
    ExtractReference(payload, refKey, refValue);

    if (uploadUrl.empty())
    {
        if (!refValue.empty())
            return {.ReferenceKey = std::move(refKey), .ReferenceValue = std::move(refValue)};
        return {.Error = "Tripo Studio returned no upload link for the reference image."};
    }

    if (!IsAllowedUploadUrl(uploadUrl, connection.ServerUrl()))
        return {.Error = "Tripo Studio returned a non-HTTPS upload link, so the editor refused to upload the image."};

    const auto headers = ExtractUploadHeaders(payload);
    const HttpClient::HttpResponse put = HttpClient::PutBytes(
        uploadUrl, headers, mime,
        std::string_view(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()),
        {.Timeout = std::chrono::duration_cast<std::chrono::milliseconds>(kUploadTimeout),
         .MaxResponseBytes = kMaxUploadReplyBytes,
         .Cancellation = &cancel});
    if (cancel.load() || put.cancelled)
        return {.Error = "Stopped."};
    if (!put.success)
        return {.Error = put.statusCode == 0
                             ? "The reference image upload failed: " + put.error + "."
                             : "The reference image upload failed with HTTP " + std::to_string(put.statusCode) + "."};

    if (const nlohmann::json* finalizeTool = FindFinalizeUploadTool(tools); finalizeTool && !refValue.empty())
    {
        const nlohmann::json finArgs = {{refKey, refValue}};
        const McpAnswer finAnswer = connection.Call(
            "tools/call", {{"name", finalizeTool->value("name", std::string())}, {"arguments", finArgs}});
        if (!finAnswer.Ok())
            return {.Error = finAnswer.Error};
        if (finAnswer.Result.value("isError", false))
            return {.Error = "Tripo Studio could not finalize the uploaded image."};
        const nlohmann::json finPayload = TripoModelImport::ToolPayload(finAnswer.Result);
        std::string finalKey;
        std::string finalValue;
        if (ExtractReference(finPayload, finalKey, finalValue))
        {
            refKey = std::move(finalKey);
            refValue = std::move(finalValue);
        }
    }

    if (refValue.empty())
        return {.Error = "Tripo Studio did not return an identifier for the uploaded reference image."};

    return {.ReferenceKey = std::move(refKey), .ReferenceValue = std::move(refValue)};
}
} // namespace GameEngine::TripoStudio
