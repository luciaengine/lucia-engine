#include "CanvasImageGenerator.h"

#include "Panels/LucAiCanvas/CanvasWorkflow/CanvasWorkflow.h"
#include "AssetCore/GUID.h"
#include "FileSystem/FileSystem.h"
#include "FileSystem/SharedFileRead.h"
#include "Platform/HttpClient.h"
#include "Types/Base64.h"
#include "Types/ByteBuffer.h"
#include "Types/FormatNumber.h"
#include "Types/PathUtils.h"
#include "Types/Sha256.h"

#include <chrono>
#include <cstdlib>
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

            const auto name = "image-" + GUID::Generate().ToCompactString() + extension;
            const auto relative = std::filesystem::path(kOutputFolder) / name;
            const auto output = ResolveCanvasAsset(projectRoot, relative);
            std::error_code error;
            if (!output.empty())
                std::filesystem::create_directories(output.parent_path(), error);
            if (output.empty() || error || !FileSystem::ReplaceFileContents(output,
                    {reinterpret_cast<const char*>(bytes->data()), bytes->size()}))
                return {{}, "Could not write to Assets/LucAI/Generated. Check project permissions."};
            return {relative, {}};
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
    if (relative.parent_path() != "Assets/LucAI/Videos" || LowerCaseExtension(relative) != ".mp4")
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
