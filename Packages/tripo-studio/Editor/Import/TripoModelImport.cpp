#include "Import/TripoModelImport.h"

#include "Connection/TripoConnection.h"

#include "FileSystem/RenameWithRetry.h"
#include "Platform/HttpClient.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <array>
#include <fstream>

#include <nlohmann/json.hpp>

namespace GameEngine::TripoStudio
{
namespace
{
constexpr const char* kFolder = "Tripo";
constexpr size_t kMaxStemLength = 80;
// A textured Tripo model is tens of megabytes; this bounds a misbehaving link.
constexpr size_t kMaxModelBytes = 512u * 1024u * 1024u;
constexpr std::chrono::minutes kDownloadTimeout{10};
constexpr int kMaxNumberedNames = 9999;

// The extension of a URL's path, lower case, without the dot; the query is not part of it.
std::string UrlExtension(std::string_view url)
{
    const std::string_view path = url.substr(0, url.find_first_of("?#"));
    const size_t slash = path.rfind('/');
    const size_t dot = path.rfind('.');
    if (dot == std::string_view::npos || (slash != std::string_view::npos && dot < slash))
        return {};
    return ToLowerAscii(path.substr(dot + 1));
}

// `<stem>.<extension>` in `folder`, or `<stem> (N).<extension>` while that is taken.
std::filesystem::path FreePath(const std::filesystem::path& folder, const std::string& stem,
                               const std::string& extension)
{
    std::error_code error;
    for (int number = 0; number <= kMaxNumberedNames; ++number)
    {
        const std::string name = number == 0 ? stem : stem + " (" + std::to_string(number) + ")";
        std::filesystem::path candidate = folder / (name + "." + extension);
        if (!std::filesystem::exists(candidate, error))
            return candidate;
    }
    return {};
}

std::string WriteFile(const std::filesystem::path& path, std::string_view bytes)
{
    std::filesystem::path partial = path;
    partial += ".part";
    {
        std::ofstream file(partial, std::ios::binary | std::ios::trunc);
        file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!file.good())
            return "The editor could not write " + partial.filename().string() + ".";
    }
    std::error_code error;
    if (!FileSystem::RenameWithRetry(partial, path, {}, error))
    {
        std::filesystem::remove(partial, error);
        return "The editor could not finish writing " + path.filename().string() + ".";
    }
    return {};
}
} // namespace

std::string TripoModelImport::FindString(const nlohmann::json& value, std::string_view key)
{
    if (value.is_object())
    {
        if (const auto it = value.find(key); it != value.end() && it->is_string() && !it->get_ref<const std::string&>().empty())
            return it->get<std::string>();
        for (const auto& [name, child] : value.items())
            if (std::string found = FindString(child, key); !found.empty())
                return found;
    }
    else if (value.is_array())
    {
        for (const nlohmann::json& child : value)
            if (std::string found = FindString(child, key); !found.empty())
                return found;
    }
    return {};
}

nlohmann::json TripoModelImport::ToolPayload(const nlohmann::json& toolResult)
{
    if (!toolResult.is_object())
        return nullptr;
    if (const auto structured = toolResult.find("structuredContent"); structured != toolResult.end())
        return *structured;
    const auto content = toolResult.find("content");
    if (content == toolResult.end() || !content->is_array())
        return nullptr;
    for (const nlohmann::json& block : *content)
        if (block.is_object() && block.value("type", std::string()) == "text")
        {
            nlohmann::json parsed = nlohmann::json::parse(block.value("text", std::string()), nullptr, false);
            return parsed.is_discarded() ? nlohmann::json() : parsed;
        }
    return nullptr;
}

std::string TripoModelImport::CheckedFormat(std::string_view extension, std::string_view bytes)
{
    if (extension == "glb")
        return bytes.substr(0, 4) == "glTF" ? "glb" : "";
    if (extension == "fbx")
        return bytes.substr(0, 18) == "Kaydara FBX Binary" || bytes.find("FBXHeaderExtension") != std::string_view::npos
                   ? "fbx"
                   : "";
    if (extension == "obj")
        return bytes.find("v ") != std::string_view::npos ? "obj" : "";
    return {};
}

std::string TripoModelImport::ValidStem(std::string_view name)
{
    const bool valid = !name.empty() && name.size() <= kMaxStemLength && name.front() != ' ' && name.back() != ' ' &&
                       std::ranges::all_of(name, [](char c) {
                           return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                                  c == ' ' || c == '-' || c == '_';
                       });
    return valid ? std::string(name) : std::string();
}

ModelImportResult TripoModelImport::Run(TripoConnection& connection, const nlohmann::json& request,
                                        const std::filesystem::path& assetRoot)
{
    if (assetRoot.empty())
        return {.Error = "Open a project before importing a Tripo model."};
    const std::string modelId = request.value("modelId", std::string());
    const std::string exportId = request.value("exportId", std::string());
    if (modelId.empty() == exportId.empty())
        return {.Error = "Give either modelId (a finished model) or exportId (a finished export)."};
    const std::string requestedName = request.value("name", std::string());
    std::string stem = ValidStem(requestedName.empty() ? "Tripo " + (modelId.empty() ? exportId : modelId).substr(0, 8)
                                                       : requestedName);
    if (stem.empty())
        return {.Error = "name must be 1 to 80 letters, digits, spaces, '_' or '-', without a space at either end."};

    const char* tool = modelId.empty() ? "tripo_get_model_export" : "tripo_get_model_asset";
    const nlohmann::json arguments = modelId.empty() ? nlohmann::json{{"export_id", exportId}}
                                                     : nlohmann::json{{"model_id", modelId}};
    const McpAnswer answer = connection.Call("tools/call", {{"name", tool}, {"arguments", arguments}});
    if (!answer.Ok())
        return {.Error = answer.Error};
    if (answer.Result.value("isError", false))
        return {.Error = "Tripo refused " + std::string(tool) + ": " + ToolPayload(answer.Result).dump()};
    const nlohmann::json payload = ToolPayload(answer.Result);
    const std::string url = FindString(payload, modelId.empty() ? "download_url" : "model_url");
    if (url.empty())
        return {.Error = std::string("Tripo gave no download link for this ") + (modelId.empty() ? "export" : "model") +
                         ". A model that is still generating has none yet: read its task first."};
    if (url.rfind("https://", 0) != 0)
        return {.Error = "Tripo's download link is not an https link, so the editor did not follow it."};

    const std::string extension = UrlExtension(url);
    // A .gltf file names its buffers and images as separate files, so one download is not the whole model.
    if (extension != "glb" && extension != "fbx" && extension != "obj")
        return {.Error = "Tripo delivers this model as ." + extension +
                         ", which the editor does not import as one file. Export it as glb with Tripo's "
                         "tripo_export_model tool (tripo_run_tool), then import it with its exportId."};

    // The link is signed: it carries its own authorization, so no Tripo credential goes with it.
    const HttpClient::HttpResponse download =
        HttpClient::Get(url, {}, {.MaxResponseBytes = kMaxModelBytes,
                                  .Timeout = std::chrono::duration_cast<std::chrono::milliseconds>(kDownloadTimeout)});
    if (!download.success || download.statusCode != 200)
        return {.Error = download.statusCode == 0
                             ? "The model download failed: " + download.error + "."
                             : "The model download failed with HTTP " + std::to_string(download.statusCode) +
                                   ". An expired link is renewed by importing again."};
    const std::string format = CheckedFormat(extension, download.body);
    if (format.empty())
        return {.Error = "The downloaded file is not a ." + extension + " model, so the editor did not save it."};

    const std::filesystem::path folder = assetRoot / kFolder;
    std::error_code error;
    if (std::filesystem::is_symlink(std::filesystem::symlink_status(folder, error)))
        return {.Error = std::string(kFolder) + " must be a folder in the project."};
    std::filesystem::create_directories(folder, error);
    const std::filesystem::path path = FreePath(folder, stem, format);
    if (path.empty())
        return {.Error = "Every name like " + stem + " is taken in " + kFolder + ": give another name."};
    if (std::string written = WriteFile(path, download.body); !written.empty())
        return {.Error = std::move(written)};
    return {.Path = path.lexically_relative(assetRoot).generic_string(), .Format = format};
}
} // namespace GameEngine::TripoStudio
