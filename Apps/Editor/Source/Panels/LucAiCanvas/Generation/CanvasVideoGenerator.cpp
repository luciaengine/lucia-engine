#include "CanvasImageGenerator.h"
#include "Panels/LucAiCanvas/CanvasWorkflow/CanvasWorkflow.h"

#include "AssetCore/GUID.h"
#include "FileSystem/FileSystem.h"
#include "FileSystem/SharedFileRead.h"
#include "Platform/HttpClient.h"
#include "Types/Base64.h"
#include "Types/ByteBuffer.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <utility>
#include <nlohmann/json.hpp>

namespace GameEngine::Editor::LucAi
{
namespace
{
using namespace std::chrono_literals;
using Json = nlohmann::json;

constexpr auto kCreateUrl = "https://api.minimax.io/v2/video_generation";
constexpr auto kQueryUrl = "https://api.minimax.io/v2/query/video_generation/";
constexpr auto kVideoFolder = "Assets/LucAI/Videos";
constexpr size_t kMaxFrameBytes = 30'000'000;
constexpr size_t kMaxJsonBytes = 256 * 1024;
constexpr size_t kMaxVideoBytes = 128 * 1024 * 1024;

std::string_view JsonString(const Json& object, const char* key)
{
    const auto value = object.find(key);
    return value != object.end() && value->is_string() ? value->get_ref<const std::string&>() : std::string_view{};
}

const char* RequestError(int status)
{
    switch (status)
    {
    case 400:
    case 422: return "MiniMax rejected the input. Check the prompt and first-frame image.";
    case 401:
    case 403: return "MiniMax denied access. Check MINIMAX_API_KEY and the model permissions.";
    case 402: return "MiniMax requires a funded pay-as-you-go account for H3.";
    case 429: return "MiniMax is rate limiting requests. Try again shortly.";
    default: return "The MiniMax request failed. Check your connection and account.";
    }
}

GenerationResult SaveVideo(std::string_view url, const std::filesystem::path& root, const std::atomic<bool>& cancel)
{
    if (!url.starts_with("https://"))
        return {{}, "MiniMax returned no secure video URL."};

    // The CDN request intentionally carries no API authentication.
    const auto response = HttpClient::Get(std::string(url), {},
        {.MaxResponseBytes = kMaxVideoBytes, .Timeout = 2min, .Cancellation = &cancel});
    if (cancel.load())
        return {{}, "Stopped."};
    if (!response.success)
        return {{}, "Could not retrieve the finished MiniMax video."};
    return SaveCanvasVideo(response.body, root);
}
} // namespace

GenerationResult SaveCanvasVideo(std::string_view bytes, const std::filesystem::path& root)
{
    if (bytes.size() < 12 || bytes.substr(4, 4) != "ftyp")
        return {{}, "The video backend returned an unreadable MP4."};

    const auto relative = std::filesystem::path(kVideoFolder) / ("video-" + GUID::Generate().ToCompactString() + ".mp4");
    const auto file = ResolveCanvasAsset(root, relative);
    std::error_code error;
    if (!file.empty())
        std::filesystem::create_directories(file.parent_path(), error);
    if (file.empty() || error || !FileSystem::ReplaceFileContents(file, bytes))
        return {{}, "Could not write to Assets/LucAI/Videos. Check project permissions."};
    return {relative, {}};
}

GenerationResult GenerateCanvasVideo(const GenerationTask& task, const std::filesystem::path& projectRoot,
                                     const std::atomic<bool>& cancel)
{
    const char* key = std::getenv("MINIMAX_API_KEY");
    if (!key || !*key)
        return {{}, "Set MINIMAX_API_KEY in the editor environment to use MiniMax H3."};
    if (cancel.load())
        return {{}, "Stopped."};

    Json content = Json::array({{{"type", "text"}, {"text", task.Prompt}}});
    const bool hasFirstFrame = !task.Reference.empty();
    if (hasFirstFrame)
    {
        const auto frame = ResolveCanvasReference(projectRoot, task.Reference);
        const auto mime = ImageMime(frame);
        ByteBuffer bytes;
        if (mime.empty() || !ReadFileBytesShared(frame, bytes, kMaxFrameBytes) || bytes.Size() == 0)
            return {{}, "Choose a PNG, JPEG, or WebP under Assets, up to 30 MB."};
        auto url = "data:" + std::string(mime) + ";base64," + Base64Encode(bytes.Data(), bytes.Size());
        content.push_back({{"type", "image_url"}, {"role", "first_frame"}, {"image_url", {{"url", std::move(url)}}}});
    }
    const Json body{{"model", "MiniMax-H3"}, {"content", std::move(content)}, {"resolution", task.Resolution},
                    {"duration", task.Duration}, {"ratio", hasFirstFrame ? "adaptive" : task.AspectRatio}};
    const auto authorization = "Bearer " + std::string(key);
    const auto created = HttpClient::PostJson(kCreateUrl, {{"Authorization", authorization}}, body.dump(),
        {.Timeout = 45s, .MaxResponseBytes = kMaxJsonBytes, .Cancellation = &cancel});
    if (cancel.load())
        return {{}, "Stopped locally. The MiniMax task may continue online."};
    if (!created.success)
        return {{}, RequestError(created.statusCode)};

    const auto reply = Json::parse(created.body, nullptr, false);
    const auto id = JsonString(reply, "task_id");
    if (id.empty())
        return {{}, "MiniMax returned no task ID."};
    const auto now = std::chrono::steady_clock::now();
    return {{}, {}, {std::string(id), now + 25min, now}};
}

GenerationResult CheckCanvasVideo(PendingVideo video, const std::filesystem::path& projectRoot,
                                  const std::atomic<bool>& cancel)
{
    if (cancel.load())
        return {{}, "Stopped locally. The MiniMax task may continue online."};
    if (std::chrono::steady_clock::now() >= video.Deadline)
        return {{}, "Timed out waiting for MiniMax. Task ID " + video.Id + "."};
    const char* key = std::getenv("MINIMAX_API_KEY");
    if (!key || !*key)
        return {{}, "Set MINIMAX_API_KEY in the editor environment to use MiniMax H3."};
    const auto authorization = "Bearer " + std::string(key);
    const auto query = kQueryUrl + HttpClient::UrlEncode(video.Id);
    const auto response = HttpClient::Get(query, {{"Authorization", authorization}},
        {.MaxResponseBytes = kMaxJsonBytes, .Timeout = 30s, .Cancellation = &cancel});
    if (cancel.load())
        return {{}, "Stopped locally. The MiniMax task may continue online."};
    if (response.success)
    {
        const auto update = Json::parse(response.body, nullptr, false);
        const auto taskInfo = update.find("task");
        if (taskInfo == update.end())
            return {{}, "MiniMax returned no task status."};
        const auto status = JsonString(*taskInfo, "status");
        if (status == "succeeded")
        {
            const auto result = taskInfo->find("content");
            return SaveVideo(result == taskInfo->end() ? std::string_view{} : JsonString(*result, "url"),
                             projectRoot, cancel);
        }
        if (status == "failed" || status == "cancelled")
            return {{}, status == "failed" ? "MiniMax could not generate the video. Check the prompt and first frame." :
                                             "MiniMax cancelled the video task."};
        if (status != "queued" && status != "running")
            return {{}, "MiniMax reported an unknown video task status."};
    }
    else if (response.statusCode >= 400 && response.statusCode < 500 && response.statusCode != 429)
        return {{}, RequestError(response.statusCode)};

    video.NextQuery = std::min(video.Deadline, std::chrono::steady_clock::now() + 5s);
    return {{}, {}, std::move(video)};
}
} // namespace GameEngine::Editor::LucAi
