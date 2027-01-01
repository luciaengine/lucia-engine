#include "CanvasImageGenerator.h"

#include "Panels/LucAiCanvas/CanvasWorkflow/CanvasWorkflow.h"
#include "AssetCore/GUID.h"
#include "FileSystem/FileSystem.h"
#include "FileSystem/SharedFileRead.h"
#include "Platform/HttpClient.h"
#include "Platform/Shell.h"
#include "Types/Base64.h"
#include "Types/ByteBuffer.h"
#include "Types/FormatNumber.h"
#include "Types/ParseNumber.h"
#include "Types/PathUtils.h"
#include "Types/Sha256.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <mutex>
#include <random>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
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

bool IsBaseModelSafetensors(std::string_view lowerFileName)
{
    return lowerFileName.starts_with("model-") ||
           lowerFileName.starts_with("transformer") ||
           lowerFileName.starts_with("text_encoder") ||
           lowerFileName.starts_with("vae") ||
           lowerFileName.starts_with("video_vae") ||
           lowerFileName.starts_with("audio_vae") ||
           lowerFileName.starts_with("clip") ||
           lowerFileName.starts_with("t5") ||
           lowerFileName == "turbo_lora.safetensors" ||
           lowerFileName == "diffusion_pytorch_model.safetensors";
}

std::string ToLowerAscii(std::string_view text)
{
    std::string out(text);
    for (char& ch : out)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

bool MatchesModelsImageLoraPath(const std::filesystem::path& relative)
{
    std::vector<std::string> parts;
    for (const auto& part : relative.parent_path())
        parts.push_back(ToLowerAscii(PathToUtf8(part)));
    if (parts.empty())
        return true;

    bool hasQwenImage = false;
    for (const auto& part : parts)
    {
        if (part == "h3" || part == "video" || part == "ltx")
            return false;
        if (part.find("qwen-image") != std::string::npos || part.find("qwen_image") != std::string::npos)
            hasQwenImage = true;
    }
    if (hasQwenImage)
        return true;
    return parts.front() == "loras" || parts.front() == "image-loras";
}

void CollectSafetensors(const std::filesystem::path& root,
                        bool filterForModelsRoot,
                        std::unordered_set<std::string>& seenPaths,
                        std::vector<std::filesystem::path>& outFiles)
{
    std::error_code error;
    if (root.empty() || !std::filesystem::is_directory(root, error) || error)
        return;

    constexpr int kMaxDepth = 4;
    auto it = std::filesystem::recursive_directory_iterator(
        root, std::filesystem::directory_options::skip_permission_denied, error);
    if (error)
        return;
    const std::filesystem::recursive_directory_iterator end;
    for (; it != end; it.increment(error))
    {
        if (error)
        {
            error.clear();
            continue;
        }
        if (it.depth() > kMaxDepth)
        {
            it.disable_recursion_pending();
            continue;
        }
        const auto& entry = *it;
        std::error_code entryError;
        if (!entry.is_regular_file(entryError) || entryError)
            continue;
        const auto& path = entry.path();
        if (LowerCaseExtension(path) != ".safetensors")
            continue;
        const auto lowerName = ToLowerAscii(PathToUtf8(path.filename()));
        if (IsBaseModelSafetensors(lowerName))
            continue;
        if (filterForModelsRoot)
        {
            const auto relative = path.lexically_relative(root);
            if (relative.empty() || !MatchesModelsImageLoraPath(relative))
                continue;
        }
        std::error_code canonError;
        auto canonical = std::filesystem::weakly_canonical(path, canonError);
        if (canonError || canonical.empty())
            canonical = path.lexically_normal();
        const auto key = PathToUtf8(canonical);
        if (seenPaths.insert(key).second)
            outFiles.push_back(std::move(canonical));
    }
}

} // namespace

std::vector<LocalImageLoraOption> DiscoverLocalImageLoras(const std::filesystem::path& projectRoot,
                                                          const std::filesystem::path& configuredDir,
                                                          const std::filesystem::path& homeDir)
{
    std::filesystem::path envDir = configuredDir;
    if (envDir.empty())
    {
        if (const char* dir = std::getenv("LUCIA_IMAGE_LORA_DIR"); dir && *dir)
            envDir = PathFromUtf8(dir);
    }

    std::filesystem::path home = homeDir;
    if (home.empty())
    {
        if (const char* value = std::getenv("HOME"); value && *value)
            home = PathFromUtf8(value);
        else if (const char* profile = std::getenv("USERPROFILE"); profile && *profile)
            home = PathFromUtf8(profile);
    }

    std::unordered_set<std::string> seenPaths;
    std::vector<std::filesystem::path> files;
    CollectSafetensors(envDir, false, seenPaths, files);
    if (!projectRoot.empty())
    {
        CollectSafetensors(projectRoot / "Assets" / "LoRAs", false, seenPaths, files);
        CollectSafetensors(projectRoot / "Assets" / "AIBoard" / "LoRAs", false, seenPaths, files);
    }
    if (!home.empty())
    {
        CollectSafetensors(home / ".mlx-serve" / "loras", false, seenPaths, files);
        CollectSafetensors(home / "Models", true, seenPaths, files);
    }

    std::unordered_map<std::string, size_t> stemCounts;
    for (const auto& file : files)
        ++stemCounts[ToLowerAscii(PathToUtf8(file.stem()))];

    std::vector<LocalImageLoraOption> options;
    options.reserve(files.size());
    for (const auto& file : files)
    {
        auto label = PathToUtf8(file.stem());
        if (stemCounts[ToLowerAscii(label)] > 1)
        {
            const auto parent = PathToUtf8(file.parent_path().filename());
            if (!parent.empty())
                label += " (" + parent + ")";
        }
        options.push_back({.Label = std::move(label), .Path = PathToUtf8(file)});
    }
    std::ranges::sort(options, [](const LocalImageLoraOption& a, const LocalImageLoraOption& b) {
        const auto la = ToLowerAscii(a.Label);
        const auto lb = ToLowerAscii(b.Label);
        if (la != lb)
            return la < lb;
        return a.Path < b.Path;
    });
    return options;
}

namespace
{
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
    std::filesystem::path root;
    std::filesystem::path assets;
    {
        static std::mutex s_RootCacheMutex;
        static std::filesystem::path s_CachedInputRoot;
        static std::filesystem::path s_CachedCanonicalRoot;
        static std::filesystem::path s_CachedCanonicalAssets;
        std::lock_guard<std::mutex> lock(s_RootCacheMutex);
        if (projectRoot == s_CachedInputRoot && !s_CachedCanonicalRoot.empty() && !s_CachedCanonicalAssets.empty())
        {
            root = s_CachedCanonicalRoot;
            assets = s_CachedCanonicalAssets;
        }
        else
        {
            root = std::filesystem::weakly_canonical(projectRoot, error);
            if (error)
                return {};
            assets = std::filesystem::weakly_canonical(root / kAssetFolder, error);
            if (error || RelativePathUnderRoot(assets, root).empty())
                return {};
            s_CachedInputRoot = projectRoot;
            s_CachedCanonicalRoot = root;
            s_CachedCanonicalAssets = assets;
        }
    }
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

LocalImageServerResult StartLocalImageServer()
{
#if defined(__APPLE__) && defined(__aarch64__)
    std::string configError;
    const auto address = ReadLocalImageServerAddress(configError);
    if (!configError.empty())
        return {false, configError};

    std::unordered_map<std::string, std::string> headers;
    if (const char* key = std::getenv("MLX_SERVE_API_KEY"); key && *key)
        headers.emplace("Authorization", "Bearer " + std::string(key));

    const auto available = HttpClient::Get(address + "/v1/models", headers,
        {.MaxResponseBytes = 512 * 1024, .Timeout = std::chrono::seconds(2)});
    if (available.success)
    {
        const char* configuredModel = std::getenv("LUCIA_QWEN_IMAGE_MLX_MODEL");
        const auto model = FindLocalImageModel(
            available.body, configuredModel ? std::string_view(configuredModel) : std::string_view{});
        if (!model.empty())
            return {false, "MLX Serve is already serving " + model + " on " + address + "."};
        return {false, "MLX Serve on " + address + " is busy with another model. Wait for it to finish or set MLX_SERVE_URL to another port."};
    }

    std::filesystem::path executable;
    for (const char* candidate : {"/opt/homebrew/bin/mlx-serve", "/usr/local/bin/mlx-serve"})
    {
        std::error_code ec;
        if (std::filesystem::is_regular_file(candidate, ec))
        {
            executable = candidate;
            break;
        }
    }
    if (executable.empty())
        return {false, "mlx-serve was not found at /opt/homebrew/bin/mlx-serve or /usr/local/bin/mlx-serve."};

    const char* homeEnv = std::getenv("HOME");
    std::filesystem::path modelDir;
    if (homeEnv && *homeEnv)
    {
        const auto root = std::filesystem::path(homeEnv) / ".mlx-serve" / "models";
        std::error_code ec;
        if (std::filesystem::is_directory(root, ec))
        {
            for (auto it = std::filesystem::recursive_directory_iterator(
                     root, std::filesystem::directory_options::skip_permission_denied, ec);
                 !ec && it != std::filesystem::recursive_directory_iterator();
                 it.increment(ec))
            {
                if (it.depth() > 2)
                {
                    it.disable_recursion_pending();
                    continue;
                }
                if (!it->is_directory(ec))
                    continue;
                const auto name = ToLowerAscii(PathToUtf8(it->path().filename()));
                if (name.find("qwen-image") != std::string::npos)
                {
                    modelDir = it->path();
                    break;
                }
            }
        }
    }
    if (modelDir.empty())
        return {false, "No downloaded Qwen Image model was found under ~/.mlx-serve/models."};

    constexpr std::string_view prefix = "http://127.0.0.1:";
    const std::string port = address.starts_with(prefix) ? address.substr(prefix.size()) : std::string("11234");
    const std::vector<std::string> args{"--model", modelDir.string(), "--host", "127.0.0.1", "--port", port};
    if (!Platform::LaunchDetached(executable, args))
        return {false, "Failed to launch MLX Serve for " + modelDir.filename().string() + "."};
    return {true, "Starting MLX Serve with " + modelDir.filename().string() + " on " + address + "…"};
#else
    return {false, "The local Qwen Image backend requires Apple Silicon."};
#endif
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

    const auto size = PlanLocalImageSize(task.AspectRatio, task.Resolution);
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

GenerationResult GenerateCanvasTake(const GenerationTask& task, const std::filesystem::path& root,
                                    const std::atomic<bool>& cancel)
{
    if (task.Upscale)
        return UpscaleCanvasMedia(task, root, cancel);
    if (task.OhMyGame)
        return GenerateOhMyGameCanvasMedia(task, root, cancel);
    if (task.Model)
        return GenerateCanvasModel(task, root, cancel);
    if (task.LocalVideo)
        return GenerateLocalCanvasVideo(task, root, cancel);
    if (task.LocalImage)
        return GenerateLocalCanvasImage(task, root, cancel);
    return task.Video ? GenerateCanvasVideo(task, root, cancel) : GenerateCanvasImage(task, root, cancel);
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

    nlohmann::json imageConfig = {{"aspectRatio", task.AspectRatio}};
    if (task.Resolution == "2K")
        imageConfig["imageSize"] = "2K";
    const nlohmann::json body = {
        {"contents", nlohmann::json::array({{{"parts", std::move(parts)}}})},
        {"generationConfig", {{"responseModalities", {"TEXT", "IMAGE"}},
                              {"imageConfig", std::move(imageConfig)}}}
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
