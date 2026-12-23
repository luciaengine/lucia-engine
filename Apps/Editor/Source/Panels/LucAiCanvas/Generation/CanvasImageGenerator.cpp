#include "CanvasImageGenerator.h"

#include "Panels/LucAiCanvas/CanvasWorkflow/CanvasWorkflow.h"
#include "AssetCore/GUID.h"
#include "FileSystem/FileSystem.h"
#include "FileSystem/SharedFileRead.h"
#include "Platform/HttpClient.h"
#include "Types/Base64.h"
#include "Types/ByteBuffer.h"
#include "Types/FormatNumber.h"
#include "Types/ParseNumber.h"
#include "Types/PathUtils.h"
#include "Types/Sha256.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <random>
#include <span>
#include <unordered_map>
#include <utility>
#include <nlohmann/json.hpp>

namespace GameEngine::Editor::LucAi
{
namespace
{
constexpr auto kAssetFolder = "Assets";
constexpr auto kOutputFolder = "Assets/LucAI/Generated";
constexpr auto kModelUrl =
    "https://generativelanguage.googleapis.com/v1beta/models/gemini-3.1-flash-image:generateContent";
constexpr size_t kMaxReferenceBytes = 10 * 1024 * 1024;
constexpr size_t kMaxResponseBytes = 24 * 1024 * 1024;

GenerationResult SaveGeneratedImageBytes(std::span<const std::byte> bytes, const char* extension,
                                         const std::filesystem::path& projectRoot)
{
    const auto name = "image-" + GUID::Generate().ToCompactString() + extension;
    const auto relative = std::filesystem::path(kOutputFolder) / name;
    const auto output = ResolveCanvasAsset(projectRoot, relative);
    std::error_code error;
    if (!output.empty())
        std::filesystem::create_directories(output.parent_path(), error);
    if (output.empty() || error || !FileSystem::ReplaceFileContents(output,
            {reinterpret_cast<const char*>(bytes.data()), bytes.size()}))
        return {{}, "Could not write to Assets/LucAI/Generated. Check project permissions."};
    return {relative, {}};
}

#if defined(__APPLE__) && defined(__aarch64__)
bool IsLoopbackAddress(std::string_view address)
{
    constexpr auto prefix = std::string_view("http://127.0.0.1:");
    if (!address.starts_with(prefix))
        return false;
    address.remove_prefix(prefix.size());
    const auto port = ParseUnsigned(address);
    return port && *port > 0 && *port <= 65535;
}
#endif

std::string ReadLocalImageServerAddress(std::string& outError)
{
#if defined(__APPLE__) && defined(__aarch64__)
    const char* configuredAddress = std::getenv("MLX_SERVE_URL");
    std::string address = configuredAddress && *configuredAddress ? configuredAddress : "http://127.0.0.1:11234";
    if (!address.empty() && address.back() == '/')
        address.pop_back();
    if (!IsLoopbackAddress(address))
    {
        outError = "Set MLX_SERVE_URL to the local MLX Serve address (http://127.0.0.1:port).";
        return {};
    }
    if (!HttpClient::IsAvailable())
    {
        outError = "Local Qwen Image generation requires HTTP support.";
        return {};
    }
    return address;
#else
    outError = "The local Qwen Image backend requires Apple Silicon.";
    return {};
#endif
}

GenerationResult SaveResponse(const nlohmann::json& reply, const std::filesystem::path& projectRoot)
{
    for (const auto& candidate : reply.at("candidates"))
    {
        if (!candidate.contains("content") || !candidate["content"].contains("parts"))
            continue;

        for (const auto& part : candidate["content"]["parts"])
        {
            if (part.value("thought", false) || !part.contains("inlineData"))
                continue;

            const auto& image = part["inlineData"];
            const auto mime = image.value("mimeType", std::string{});
            const char* extension = mime == "image/png" ? ".png" : mime == "image/jpeg" ? ".jpg" : nullptr;
            if (!extension)
                continue;

            auto bytes = Base64Decode(image.value("data", std::string{}));
            if (!bytes || bytes->empty())
                return {{}, "Gemini returned an unreadable image. Run the workflow again."};

            return SaveGeneratedImageBytes(std::as_bytes(std::span(*bytes)), extension, projectRoot);
        }
    }
    return {{}, "Gemini returned no image. Check the prompt and reference image."};
}
} // namespace

std::string_view ImageMime(const std::filesystem::path& file)
{
    const auto extension = LowerCaseExtension(file);
    if (extension == ".png")
        return "image/png";
    if (extension == ".jpg" || extension == ".jpeg")
        return "image/jpeg";
    if (extension == ".webp")
        return "image/webp";
    return {};
}

std::filesystem::path ResolveCanvasAsset(const std::filesystem::path& projectRoot,
                                        const std::filesystem::path& relative)
{
    if (projectRoot.empty() || relative.has_root_path() ||
        RelativePathUnderRoot(projectRoot / relative, projectRoot / kAssetFolder).empty())
        return {};
    std::error_code error;
    const auto root = std::filesystem::weakly_canonical(projectRoot, error);
    if (error)
        return {};
    const auto assets = std::filesystem::weakly_canonical(root / kAssetFolder, error);
    if (error || RelativePathUnderRoot(assets, root).empty())
        return {};
    const auto file = std::filesystem::weakly_canonical(root / relative, error);
    if (error || RelativePathUnderRoot(file, assets).empty())
        return {};
    return file;
}

std::filesystem::path SharedReferencePath(const std::filesystem::path& relative)
{
    const auto normalized = relative.lexically_normal();
    if (normalized.has_root_path() || normalized.begin() == normalized.end() ||
        *normalized.begin() != kAssetFolder || RelativePathUnderRoot(normalized, kAssetFolder).empty() ||
        ImageMime(normalized).empty())
        return {};
    std::string name = "reference-";
    AppendHexBytes(name, Hashing::Sha256(PathToUtf8(normalized)));
    name += LowerCaseExtension(normalized);
    return std::filesystem::path("Assets/LucAI/SharedReferences") / name;
}

std::filesystem::path SharedReferenceVersionPath(const std::filesystem::path& relative, std::string_view version)
{
    if (version.size() != 64 || version.find_first_not_of("0123456789abcdef") != std::string_view::npos)
        return {};
    auto path = SharedReferencePath(relative);
    if (!path.empty())
        path.replace_filename(PathToUtf8(path.stem()) + "-" + std::string(version) + PathToUtf8(path.extension()));
    return path;
}

std::filesystem::path ResolveCanvasReference(const std::filesystem::path& projectRoot,
                                           const std::filesystem::path& relative)
{
    const auto original = ResolveCanvasAsset(projectRoot, relative);
    std::error_code error;
    if (original.empty())
        return {};
    const auto shared = ResolveCanvasAsset(projectRoot, SharedReferencePath(relative));
    return std::filesystem::is_regular_file(shared, error) && !error ? shared : original;
}

std::filesystem::path SharedVideoPreviewPath(const std::filesystem::path& relative)
{
    if (relative.parent_path() != kCanvasVideoFolder || LowerCaseExtension(relative) != ".mp4")
        return {};
    return relative.parent_path() / "Shared" / relative.filename();
}

std::filesystem::path ResolveCanvasOutput(const std::filesystem::path& projectRoot,
                                         const std::filesystem::path& relative)
{
    const auto preview = SharedVideoPreviewPath(relative);
    if (preview.empty())
        return ResolveCanvasReference(projectRoot, relative);
    const auto original = ResolveCanvasAsset(projectRoot, relative);
    std::error_code error;
    if (std::filesystem::is_regular_file(original, error))
        return original;
    const auto shared = ResolveCanvasAsset(projectRoot, preview);
    return std::filesystem::is_regular_file(shared, error) && !error ? shared : original;
}

std::string LocalImageConfigurationError()
{
    std::string error;
    (void)ReadLocalImageServerAddress(error);
    return error;
}

std::string FindLocalImageModel(std::string_view modelsJson, std::string_view configuredModel)
{
    const auto models = nlohmann::json::parse(modelsJson, nullptr, false);
    if (!models.is_object())
        return {};
    const auto list = models.find("data");
    if (list == models.end() || !list->is_array())
        return {};
    std::string candidate;
    for (const auto& model : *list)
    {
        if (!model.is_object() || !model.contains("id") || !model["id"].is_string())
            continue;
        const auto id = model["id"].get<std::string>();
        const auto name = ToLowerAscii(id);
        const auto state = model.value("state", std::string{});
        const auto capabilities = model.find("capabilities");
        if (state == "remote" || capabilities == model.end() || !capabilities->is_array() ||
            std::ranges::find(*capabilities, nlohmann::json("image")) == capabilities->end() ||
            name.find("qwen-image") == std::string::npos)
            continue;
        if (!configuredModel.empty() && id != configuredModel)
            continue;
        if (state == "ready")
            return id;
        if (candidate.empty())
            candidate = id;
    }
    return candidate;
}

GenerationResult SaveLocalImageResponse(std::string_view responseBody, const std::filesystem::path& projectRoot)
{
    const auto reply = nlohmann::json::parse(responseBody, nullptr, false);
    if (!reply.is_object() || !reply.contains("data") || !reply["data"].is_array() || reply["data"].empty())
        return {{}, "MLX Serve returned no image. Check the prompt and server log."};
    const auto& first = reply["data"][0];
    if (!first.is_object() || !first.contains("b64_json") || !first["b64_json"].is_string())
        return {{}, "MLX Serve returned an unreadable image payload."};
    auto bytes = Base64Decode(first["b64_json"].get<std::string>());
    if (!bytes || bytes->empty())
        return {{}, "MLX Serve returned an unreadable image. Run the workflow again."};
    const bool isJpeg = bytes->size() >= 2 && (*bytes)[0] == static_cast<uint8_t>(0xFF) &&
                        (*bytes)[1] == static_cast<uint8_t>(0xD8);
    return SaveGeneratedImageBytes(std::as_bytes(std::span(*bytes)), isJpeg ? ".jpg" : ".png", projectRoot);
}

GenerationResult GenerateLocalCanvasImage(const GenerationTask& task, const std::filesystem::path& projectRoot,
                                          const std::atomic<bool>& cancel)
{
    if (cancel.load())
        return {{}, "Stopped."};
    std::string configError;
    const auto address = ReadLocalImageServerAddress(configError);
    if (!configError.empty())
        return {{}, configError};

    if (!task.LoraPath.empty())
    {
        const auto lora = PathFromUtf8(task.LoraPath);
        std::error_code error;
        if (!lora.is_absolute() || LowerCaseExtension(lora) != ".safetensors" ||
            !std::filesystem::is_regular_file(lora, error) || error)
            return {{}, "Choose an existing .safetensors LoRA file for local Qwen Image."};
    }

    std::unordered_map<std::string, std::string> headers;
    if (const char* key = std::getenv("MLX_SERVE_API_KEY"); key && *key)
        headers.emplace("Authorization", "Bearer " + std::string(key));

    const auto available = HttpClient::Get(address + "/v1/models", headers,
        {.MaxResponseBytes = 512 * 1024, .Timeout = std::chrono::seconds(5), .Cancellation = &cancel});
    if (cancel.load())
        return {{}, "Stopped."};
    if (!available.success)
        return {{}, "Could not connect to MLX Serve. Start it and check MLX_SERVE_URL."};

    const char* configuredModel = std::getenv("LUCIA_QWEN_IMAGE_MLX_MODEL");
    const auto model = FindLocalImageModel(available.body, configuredModel ? std::string_view(configuredModel) : std::string_view{});
    if (model.empty())
        return {{}, "No local Qwen Image model is available in MLX Serve. Pull one with: mlx-serve pull ddalcu/Qwen-Image-2.1-MLX-Serve-8bit"};

    const auto size = PlanLocalImageSize(task.AspectRatio);
    nlohmann::json body = {
        {"model", model},
        {"prompt", task.Prompt},
        {"size", std::to_string(size.Width) + "x" + std::to_string(size.Height)},
        {"steps", std::clamp(task.Steps, 1, kMaxLocalSteps)},
        {"seed", std::random_device{}() & 0x7fffffffu},
        {"response_format", "b64_json"},
        {"stream", false},
    };
    if (!task.Reference.empty())
    {
        const auto reference = ResolveCanvasReference(projectRoot, task.Reference);
        const auto mime = ImageMime(reference);
        ByteBuffer bytes;
        if (mime.empty() || !ReadFileBytesShared(reference, bytes, kMaxReferenceBytes) || bytes.Size() == 0)
            return {{}, "Choose a PNG, JPEG, or WebP under Assets, up to 10 MiB."};
        body["image"] = Base64Encode(bytes.Data(), bytes.Size());
        body["mode"] = "edit";
    }
    if (!task.LoraPath.empty())
    {
        body["lora_path"] = task.LoraPath;
        body["lora_scale"] = task.LoraScale;
    }

    const auto response = HttpClient::PostJson(address + "/v1/images/generations", headers, body.dump(),
        {.Timeout = std::chrono::minutes(15), .MaxResponseBytes = kMaxResponseBytes, .Cancellation = &cancel});
    if (cancel.load())
        return {{}, "Stopped."};
    if (!response.success)
    {
        const auto errJson = nlohmann::json::parse(response.body, nullptr, false);
        if (errJson.is_object() && errJson.contains("error") && errJson["error"].is_object() &&
            errJson["error"].contains("message") && errJson["error"]["message"].is_string())
            return {{}, "MLX Serve image error: " + errJson["error"]["message"].get<std::string>()};
        return {{}, "MLX Serve image generation failed. Check the server log for details."};
    }
    return SaveLocalImageResponse(response.body, projectRoot);
}

GenerationResult GenerateCanvasImage(const GenerationTask& task, const std::filesystem::path& projectRoot,
                               const std::atomic<bool>& cancel)
{
    const char* key = std::getenv("GEMINI_API_KEY");
    if (!key || !*key)
        return {{}, "Set GEMINI_API_KEY in the editor environment to use Gemini image generation."};

    nlohmann::json parts = nlohmann::json::array({{{"text", task.Prompt}}});
    if (!task.Reference.empty())
    {
        const auto reference = ResolveCanvasReference(projectRoot, task.Reference);
        const auto mime = ImageMime(reference);
        ByteBuffer bytes;
        if (mime.empty() || !ReadFileBytesShared(reference, bytes, kMaxReferenceBytes) || bytes.Size() == 0)
            return {{}, "Choose a PNG, JPEG, or WebP under Assets, up to 10 MiB."};
        parts.push_back({{"inlineData", {{"mimeType", mime},
                                        {"data", Base64Encode(bytes.Data(), bytes.Size())}}}});
    }

    const nlohmann::json body = {
        {"contents", nlohmann::json::array({{{"parts", std::move(parts)}}})},
        {"generationConfig", {{"responseModalities", {"TEXT", "IMAGE"}},
                              {"imageConfig", {{"aspectRatio", task.AspectRatio}}}}}
    };
    const auto response = HttpClient::PostJson(kModelUrl, {{"x-goog-api-key", key}}, body.dump(),
        {.Timeout = std::chrono::minutes(3), .MaxResponseBytes = kMaxResponseBytes, .Cancellation = &cancel});

    if (cancel.load())
        return {{}, "Stopped."};
    if (!response.success)
    {
        if (response.statusCode == 401 || response.statusCode == 403)
            return {{}, "Gemini denied access. Check GEMINI_API_KEY and the model permissions."};
        if (response.statusCode == 429)
            return {{}, "Gemini quota reached. Check the project quota before running again."};
        return {{}, "Gemini image request failed. Check your connection and model access."};
    }
    try
    {
        const auto reply = nlohmann::json::parse(response.body);
        if (!reply.contains("candidates"))
            return {{}, "Gemini returned no image. Check the prompt and reference image."};
        return SaveResponse(reply, projectRoot);
    }
    catch (const nlohmann::json::exception&)
    {
        return {{}, "Gemini returned an unreadable response. Run the workflow again."};
    }
}
} // namespace GameEngine::Editor::LucAi
