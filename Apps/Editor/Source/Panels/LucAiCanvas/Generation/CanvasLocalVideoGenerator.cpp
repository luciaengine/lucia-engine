#include "CanvasImageGenerator.h"
#include "Panels/LucAiCanvas/CanvasWorkflow/CanvasWorkflow.h"

#include "AssetCore/GUID.h"
#include "Engine/Build/CancellableShellProcess.h"
#include "FileSystem/SharedFileRead.h"
#include "Image/ImageHeader.h"
#include "Platform/HttpClient.h"
#include "Platform/Process.h"
#include "Types/ByteBuffer.h"
#include "Types/ParseNumber.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <limits>
#include <random>
#include <nlohmann/json.hpp>

namespace GameEngine::Editor::LucAi
{
namespace
{
using namespace std::chrono_literals;
using Json = nlohmann::json;

struct LocalRuntime
{
    std::filesystem::path Node;
    std::filesystem::path Helper;
    std::filesystem::path FFmpeg;
    std::string Address;
    std::string Error;
};

constexpr const char* PlatformH264Encoder()
{
#if defined(__APPLE__)
    return "h264_videotoolbox";
#elif defined(_WIN32)
    return "h264_mf";
#else
    return "libopenh264";
#endif
}

std::filesystem::path FindLocalProgram(std::string_view name)
{
    auto path = Platform::FindNativeProgramOnPath(name);
#if !defined(_WIN32)
    if (path.empty())
    {
        const std::array edits{Platform::EnvironmentEdit{"PATH", PathWithPackageManagerFolders()}};
        const auto programs = Platform::FindPrograms(name, Platform::PathFolders(edits));
        if (!programs.empty())
            path = programs.front().Path;
    }
#endif
    return path;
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

LocalRuntime ReadRuntime()
{
    LocalRuntime runtime;
#if defined(__APPLE__) && defined(__aarch64__)
    const char* configuredAddress = std::getenv("MLX_SERVE_URL");
    runtime.Address = configuredAddress && *configuredAddress ? configuredAddress : "http://127.0.0.1:11234";
    if (!runtime.Address.empty() && runtime.Address.back() == '/')
        runtime.Address.pop_back();
    if (!IsLoopbackAddress(runtime.Address))
    {
        runtime.Error = "Set MLX_SERVE_URL to the local MLX Serve address (http://127.0.0.1:port).";
        return runtime;
    }
    const char* helper = std::getenv("LUCIA_MLX_SERVE_HELPER");
    runtime.Helper = helper && *helper ? PathFromUtf8(helper) :
        std::filesystem::path("/Applications/MLX-Serve.app/Contents/Resources/agent-skills/mlx-serve/gen.mjs");
    std::error_code error;
    if (!runtime.Helper.is_absolute() || !std::filesystem::is_regular_file(runtime.Helper, error))
        runtime.Error = "Install MLX Serve or set LUCIA_MLX_SERVE_HELPER to its gen.mjs helper.";
    else
    {
        runtime.Node = FindLocalProgram("node");
        runtime.FFmpeg = FindLocalProgram("ffmpeg");
        if (runtime.Node.empty() || runtime.FFmpeg.empty())
            runtime.Error = "Local MiniMax H3 needs Node.js and FFmpeg.";
    }
#else
    runtime.Error = "The local MiniMax H3 backend requires Apple Silicon.";
#endif
    return runtime;
}

std::string FindH3Model(const Json& models)
{
    if (!models.is_object())
        return {};
    const auto list = models.find("data");
    if (list == models.end() || !list->is_array())
        return {};
    const char* configuredModel = std::getenv("LUCIA_H3_MLX_MODEL");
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
            std::ranges::find(*capabilities, Json("video")) == capabilities->end() ||
            name.find("minimax-h3") == std::string::npos || name.find("fl2va") == std::string::npos)
            continue;
        if (configuredModel && *configuredModel && id != configuredModel)
            continue;
        if (state == "ready")
            return id;
        if (candidate.empty())
            candidate = id;
    }
    return candidate;
}

bool RunFilter(const LocalRuntime& runtime, std::vector<std::string> arguments, const std::atomic<bool>& cancel)
{
    ProcessLaunch launch;
    launch.Executable = PathToUtf8(runtime.FFmpeg);
    launch.Arguments = std::move(arguments);
    CancellableShellProcess process;
    const auto result = process.Run(launch, [&cancel] { return cancel.load(); }, {});
    return result.exitCode == 0 && !result.cancelled && !cancel.load();
}

std::string BlackPadding(const LocalVideoFraming& framing)
{
    return "pad=" + std::to_string(framing.CanvasWidth) + ":" + std::to_string(framing.CanvasHeight) + ":" +
        std::to_string(framing.Left) + ":" + std::to_string(framing.Top) + ":color=black";
}

struct TemporaryClip
{
    std::filesystem::path Folder;
    ~TemporaryClip()
    {
        std::error_code error;
        if (!Folder.empty())
            std::filesystem::remove_all(Folder, error);
    }
};
} // namespace

std::string LocalVideoConfigurationError()
{
    return ReadRuntime().Error;
}

GenerationResult UpscaleCanvasMedia(const GenerationTask& task, const std::filesystem::path& projectRoot,
                                    const std::atomic<bool>& cancel)
{
    if (cancel.load())
        return {{}, "Stopped."};
    LocalRuntime runtime;
    runtime.FFmpeg = FindLocalProgram("ffmpeg");
    if (runtime.FFmpeg.empty())
        return {{}, "Upscaling needs FFmpeg."};
    const auto relative = std::filesystem::path(task.Video ? kCanvasVideoFolder : "Assets/LucAI/Generated") /
        ((task.Video ? "video-" : "image-") + GUID::Generate().ToCompactString() + (task.Video ? ".mp4" : ".png"));
    const auto file = ResolveCanvasAsset(projectRoot, relative);
    std::error_code error;
    if (!file.empty())
        std::filesystem::create_directories(file.parent_path(), error);
    if (file.empty() || error)
        return {{}, "Could not create the upscale destination."};

    std::vector<std::string> args{"-nostdin", "-v", "error"};
    TemporaryClip scratch;
    const auto source = PathToUtf8(task.Reference);
    const bool anime = task.Upscaler.Model[0] != 0;
    if (anime)
    {
        const auto* program = std::getenv("REALESRGAN");
        const auto* models = std::getenv("MODEL_DIR");
        const auto executable = program ? PathFromUtf8(program) : FindLocalProgram("realesrgan-ncnn-vulkan");
        const auto weights = models ? PathFromUtf8(models) : executable.parent_path() / "models";
        if (executable.empty() || !std::filesystem::is_directory(weights, error))
            return {{}, "Set REALESRGAN to the ncnn executable and MODEL_DIR to its models folder."};
        const auto temp = std::filesystem::temp_directory_path(error);
        if (error)
            return {{}, "Could not locate temporary storage."};
        scratch.Folder = temp / ("lucia-upscale-" + GUID::Generate().ToCompactString());
        const auto input = scratch.Folder / "input";
        const auto output = scratch.Folder / "output";
        if (!std::filesystem::create_directories(input, error) || !std::filesystem::create_directory(output, error))
            return {{}, "Could not create temporary frame storage."};
        std::string fps;
        CancellableShellProcess process;
        const auto stopped = [&cancel] { return cancel.load(); };
        if (task.Video)
        {
            ProcessLaunch probe;
            probe.Executable = PathToUtf8(FindLocalProgram("ffprobe"));
            probe.Arguments = {"-v", "error", "-select_streams", "v:0", "-show_entries", "stream=avg_frame_rate",
                               "-of", "default=nw=1:nk=1", source};
            if (probe.Executable.empty() || process.Run(probe, stopped, [&fps](const std::string& line) {
                    fps = line;
                }).exitCode != 0 || fps.empty() || fps == "0/0")
                return {{}, "FFprobe could not read the source frame rate."};
        }
        auto decode = args;
        decode.insert(decode.end(), {"-i", source, "-map", "0:v:0", "-fps_mode", "passthrough"});
        if (!task.Video)
            decode.insert(decode.end(), {"-frames:v", "1"});
        decode.push_back(PathToUtf8(input / "%08d.png"));
        if (!RunFilter(runtime, std::move(decode), cancel))
            return {{}, stopped() ? "Stopped." : "FFmpeg could not extract frames."};
        ProcessLaunch enhance;
        enhance.Executable = PathToUtf8(executable);
        enhance.Arguments = {"-i", PathToUtf8(input), "-o", PathToUtf8(output), "-m", PathToUtf8(weights),
                             "-n", task.Upscaler.Model, "-s", std::to_string(task.Upscaler.Scale), "-f", "png"};
        if (process.Run(enhance, stopped, {}).exitCode != 0 || stopped())
            return {{}, stopped() ? "Stopped." : "Real-ESRGAN failed. Check the selected model and GPU."};
        for (const auto& frame : std::filesystem::directory_iterator(input, error))
        {
            if (!std::filesystem::is_regular_file(output / frame.path().filename(), error))
                return {{}, "Real-ESRGAN did not produce all frames."};
        }
        if (task.Video)
            args.insert(args.end(), {"-framerate", fps});
        args.insert(args.end(), {"-i", PathToUtf8(output / "%08d.png"), "-map", "0:v:0"});
        if (task.Video)
        {
            args.resize(args.size() - 2);
            args.insert(args.end(), {"-i", source, "-map", "0:v:0"});
        }
    }
    else
        args.insert(args.end(), {"-i", source, "-map", "0:v:0", "-vf", "scale=iw*2:ih*2:flags=lanczos"});
    if (task.Video)
        args.insert(args.end(), {"-map", anime ? "1:a?" : "0:a?", "-c:a", "copy", "-c:v", PlatformH264Encoder(),
                                 "-b:v", "8000k", "-pix_fmt", "yuv420p", "-movflags", "+faststart"});
    else
        args.insert(args.end(), {"-frames:v", "1"});
    args.push_back(PathToUtf8(file));
    if (!RunFilter(runtime, std::move(args), cancel))
    {
        std::filesystem::remove(file, error);
        return {{}, cancel.load() ? "Stopped." : "FFmpeg could not upscale this file."};
    }
    return {relative, {}};
}

GenerationResult GenerateLocalCanvasVideo(const GenerationTask& task, const std::filesystem::path& projectRoot,
                                          const std::atomic<bool>& cancel)
{
    if (cancel.load())
        return {{}, "Stopped."};
    const auto runtime = ReadRuntime();
    if (!runtime.Error.empty())
        return {{}, runtime.Error};

    std::unordered_map<std::string, std::string> headers;
    if (const char* key = std::getenv("MLX_SERVE_API_KEY"); key && *key)
        headers.emplace("Authorization", "Bearer " + std::string(key));
    const auto available = HttpClient::Get(runtime.Address + "/v1/models", headers,
        {.MaxResponseBytes = 512 * 1024, .Timeout = 5s, .Cancellation = &cancel});
    if (cancel.load())
        return {{}, "Stopped."};
    if (!available.success)
        return {{}, "Could not connect to MLX Serve. Start it and check MLX_SERVE_URL."};
    std::string model;
    try
    {
        model = FindH3Model(Json::parse(available.body, nullptr, false));
    }
    catch (const Json::exception&)
    {
        return {{}, "MLX Serve returned an invalid model list."};
    }
    if (model.empty())
        return {{}, "No local MiniMax H3 FL2VA video model is available in MLX Serve."};

    std::error_code error;
    const auto temp = std::filesystem::temp_directory_path(error);
    if (error || temp.empty())
        return {{}, "Could not open the system temporary folder for local video generation."};
    const auto folder = temp / ("lucia-h3-" + GUID::Generate().ToCompactString());
    if (!std::filesystem::create_directory(folder, error) || error)
        return {{}, "Could not create the temporary folder for local video generation."};
    const TemporaryClip clip{folder};
    std::filesystem::path frame;
    Image::ImageHeader frameHeader;
    if (!task.Reference.empty())
    {
        const auto reference = ResolveCanvasReference(projectRoot, task.Reference);
        if (reference.empty() || ImageMime(reference).empty())
            return {{}, "Choose a readable PNG, JPEG, or WebP for the first frame."};
        frame = clip.Folder / "first-frame.png";
        // Apply the image's orientation before reading its display dimensions.
        if (!RunFilter(runtime, {"-nostdin", "-v", "error", "-i", PathToUtf8(reference), "-frames:v", "1",
                "-update", "1", PathToUtf8(frame)}, cancel))
            return {{}, cancel.load() ? "Stopped." : "Could not read the first-frame image."};
        frameHeader = Image::ReadImageHeader(frame);
        if (!frameHeader.Valid || !frameHeader.WithinDecoderLimits ||
            frameHeader.Width > static_cast<uint32_t>(std::numeric_limits<int>::max()) ||
            frameHeader.Height > static_cast<uint32_t>(std::numeric_limits<int>::max()))
            return {{}, "Could not read the first-frame dimensions."};
    }

    auto settings = task;
    settings.Duration = std::min(task.Duration, LocalDurationLimit(task, frameHeader.Width, frameHeader.Height));
    const auto framing = PlanLocalVideoFraming(settings, frameHeader.Width, frameHeader.Height);
    const bool needsFraming = framing.ContentWidth != framing.CanvasWidth || framing.ContentHeight != framing.CanvasHeight;
    if (!frame.empty() && needsFraming)
    {
        const auto padded = clip.Folder / "padded-frame.png";
        const auto fit = "scale=" + std::to_string(framing.ContentWidth) + ":" + std::to_string(framing.ContentHeight) +
            ":force_original_aspect_ratio=decrease:force_divisible_by=2," + BlackPadding(framing) + ",setsar=1";
        if (!RunFilter(runtime, {"-nostdin", "-v", "error", "-i", PathToUtf8(frame), "-vf", fit,
                "-frames:v", "1", "-update", "1", PathToUtf8(padded)}, cancel))
            return {{}, cancel.load() ? "Stopped." : "Could not fit the first frame to the model canvas."};
        frame = padded;
    }

    const int frames = framing.Frames;
    constexpr uint64_t maxRawBytes = 768 * 1024 * 1024;
    if (static_cast<uint64_t>(framing.CanvasWidth) * framing.CanvasHeight * frames * 3 > maxRawBytes)
        return {{}, "This clip exceeds MLX Serve’s frame budget. Choose 480P or a shorter duration."};

    const auto file = clip.Folder / "take.mp4";
    ProcessLaunch launch;
    launch.Executable = PathToUtf8(runtime.Node);
    const auto prompt = task.Prompt.starts_with('-') ? " " + task.Prompt : task.Prompt;
    launch.Arguments = {PathToUtf8(runtime.Helper), "video", prompt,
        "--model", model, "--size", std::to_string(framing.CanvasWidth) + "x" + std::to_string(framing.CanvasHeight),
        "--steps", std::to_string(task.Steps), "--frames", std::to_string(frames), "--seed", std::to_string(std::random_device{}() & 0x7fffffffu),
        "-o", PathToUtf8(file)};
    if (!frame.empty())
    {
        launch.Arguments.emplace_back("--first-frame");
        launch.Arguments.push_back(PathToUtf8(frame));
    }
    launch.Environment.push_back({"MLX_SERVE_URL", runtime.Address});
    launch.Environment.push_back({"FFMPEG", PathToUtf8(runtime.FFmpeg)});
    launch.Environment.push_back({"MINIMAX_API_KEY", std::nullopt});
    launch.Environment.push_back({"GEMINI_API_KEY", std::nullopt});
    launch.Environment.push_back({"LUCIA_COLLAB_TOKEN", std::nullopt});

    CancellableShellProcess process;
    const auto result = process.Run(launch, [&cancel] { return cancel.load(); }, {});
    if (cancel.load() || result.cancelled)
        return {{}, "Stopped."};
    if (result.exitCode != 0)
        return {{}, "MLX Serve could not generate the clip. Check its video job log for details."};

    auto output = file;
    if (needsFraming)
    {
        output = clip.Folder / "framed-take.mp4";
        auto filter = "crop=" + std::to_string(framing.ContentWidth) + ":" + std::to_string(framing.ContentHeight) + ":" +
                      std::to_string(framing.Left) + ":" + std::to_string(framing.Top);
        filter += ",setsar=1";
        if (!RunFilter(runtime, {"-nostdin", "-v", "error", "-i", PathToUtf8(file), "-vf", filter,
                "-c:v", PlatformH264Encoder(), "-b:v", "8000k", "-pix_fmt", "yuv420p", "-c:a", "copy",
                "-movflags", "+faststart", PathToUtf8(output)}, cancel))
            return {{}, cancel.load() ? "Stopped." : "Could not apply the video’s native framing."};
    }

    if (task.Silent)
    {
        const auto silent = clip.Folder / "silent-take.mp4";
        if (!RunFilter(runtime, {"-nostdin", "-v", "error", "-i", PathToUtf8(output), "-map", "0:v:0",
                "-c:v", "copy", "-an", "-movflags", "+faststart", PathToUtf8(silent)}, cancel))
            return {{}, cancel.load() ? "Stopped." : "Could not save a silent video."};
        output = silent;
    }

    ByteBuffer bytes;
    constexpr size_t maxVideoBytes = 128 * 1024 * 1024;
    if (!ReadFileBytesShared(output, bytes, maxVideoBytes) || bytes.Size() == 0)
        return {{}, "Local H3 produced no readable video below 128 MiB."};
    return SaveCanvasVideo({reinterpret_cast<const char*>(bytes.Data()), bytes.Size()}, projectRoot);
}
} // namespace GameEngine::Editor::LucAi
