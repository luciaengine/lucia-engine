#include "Projects/Creator/CreatorMediaJobs.h"

#include "Assets/AssetManager.h"
#include "Assets/ModelAsset.h"
#include "Core/Engine.h"
#include "DebugServer/DebugServerReply.h"
#include "Editor/EditorPaths.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "FileSystem/FileIdentity.h"
#include "Image/ImageHeader.h"
#include "JobSystem/JobChannel.h"
#include "Panels/LucAiCanvas/CanvasWorkflow/CanvasWorkflow.h"
#include "Panels/LucAiCanvas/Generation/CanvasImageGenerator.h"
#include "Types/PathUtils.h"
#include "Video/VideoPlayer.h"

#include <algorithm>
#include <format>

namespace GameEngine
{
namespace
{
using namespace Editor::LucAi;
using nlohmann::json;
namespace fs = std::filesystem;
using MediaEvent = Editor::AssetJobEvent;

std::string Kind(AssetType type)
{
    switch (type)
    {
    case AssetType::Texture: return "image";
    case AssetType::Model: return "model";
    case AssetType::Material: return "material";
    case AssetType::Audio: return "audio";
    case AssetType::Video: return "video";
    default: return {};
    }
}

std::string ReadTask(const json& params, const fs::path& root, GenerationTask& task, MediaEvent& event)
{
    const auto kind = params.value("kind", std::string{});
    const auto backend = params.value("backend", std::string("local"));
    if (kind != "image" && kind != "video" && kind != "model")
        return "Choose image, video or model generation.";
    task.Video = kind == "video";
    task.Model = kind == "model";
    task.OhMyGame = backend == "daemon";
    if (!task.OhMyGame && ((task.Model && backend != "provider") ||
        (!task.Model && backend != "local" && backend != "cloud")))
        return "Choose a supported backend explicitly. Models use provider or daemon.";
    task.LocalImage = backend == "local" && kind == "image";
    task.LocalVideo = backend == "local" && task.Video;
    if (params.contains("silent") && !task.LocalVideo)
        return "Choose local video generation for an explicit audio setting.";
    task.Silent = task.LocalVideo && params.value("silent", true);
    task.Prompt = params.value("prompt", std::string{});
    if (task.Prompt.empty() || task.Prompt.size() > 8000 || task.Prompt.find('\0') != std::string::npos)
        return "Supply a generation prompt of up to 8000 bytes.";
    task.Reference = PathFromUtf8(params.value("reference", std::string{}));
    if (!task.Reference.empty())
    {
        const auto file = ResolveCanvasAsset(root, task.Reference);
        if (file.empty() || ImageMime(file).empty() || !fs::is_regular_file(file))
            return "Choose a reference image within this project's Assets folder.";
    }
    task.AspectRatio = params.value("aspectRatio", std::string(task.Video ? kDefaultVideoRatio : kDefaultRatio));
    task.Resolution = params.value("resolution", std::string(task.Video ? "480P" : "Standard"));
    if (std::ranges::find(kVideoRatios, task.AspectRatio) == kVideoRatios.end())
        return "Choose a supported aspect ratio.";
    if (task.Video ? std::ranges::find(kVideoResolutions, task.Resolution) == kVideoResolutions.end()
                   : std::ranges::find(kImageResolutions, task.Resolution) == kImageResolutions.end())
        return "Choose a resolution for the selected media type.";
    if (params.contains("duration") && (!params.at("duration").is_number_integer() ||
        params.at("duration") < kMinVideoDuration || params.at("duration") > kMaxVideoDuration || !task.Video))
        return "Video duration must be between 4 and 15 seconds.";
    if (params.contains("steps") && (!params.at("steps").is_number_integer() || params.at("steps") < 1 ||
        params.at("steps") > kMaxLocalSteps || (!task.LocalImage && !task.LocalVideo)))
        return "Steps are available for local images and video, between 1 and 100.";
    task.Duration = params.value("duration", kDefaultVideoDuration);
    task.Steps = params.value("steps", task.LocalImage ? kDefaultLocalImageSteps : 30);
    task.TaskName = "Take-" + GUID::Generate().ToCompactString();
    task.ModelTopology = params.value("topology", std::string("Standard"));
    task.ModelAnimation = params.value("animation", std::string("None"));
    task.ModelRigging = task.ModelAnimation == "None" ? "None" : "Auto-Rig";
    task.ModelFormat = "GLB";
    if (std::ranges::find(kModelTopologies, task.ModelTopology) == kModelTopologies.end() ||
        std::ranges::find(kModelAnimations, task.ModelAnimation) == kModelAnimations.end())
        return "Choose a supported model topology and animation.";
    event.Prompt = task.Prompt;
    event.Provider = backend + "-" + kind;
    event.SlotKind = kind;
    return {};
}

struct Outcome
{
    GenerationResult Result;
    FileSystem::FileFacts Facts;
    std::string Digest;
};

Outcome Inspect(GenerationResult result, const fs::path& root, const std::string& kind)
{
    Outcome outcome;
    outcome.Result = std::move(result);
    auto& media = outcome.Result;
    if (media.File.empty() || !media.Error.empty())
        return outcome;
    const auto file = ResolveCanvasAsset(root, media.File);
    const auto facts = file.empty() ? std::nullopt : FileSystem::ReadFileFacts(file);
    if (!facts || facts->Size <= 0 || fs::canonical(root) / media.File != file ||
        kind != Kind(GetAssetTypeFromExtension(LowerCaseExtension(file))))
    {
        media.Error = "The generated file is missing, empty, outside Assets or has the wrong type.";
        return outcome;
    }
    if (kind == "image")
    {
        const auto header = Image::ReadImageHeader(file);
        if (!header.Valid || !header.WithinDecoderLimits)
        {
            media.Error = "The supplied image is not readable.";
            return outcome;
        }
    }
    if (kind == "video")
    {
        Video::VideoPlayer player;
        player.SetMuted(true);
        if (!player.Load(PathToUtf8(file)) || player.GetDuration() <= 0 ||
            player.GetWidth() <= 0 || player.GetHeight() <= 0)
        {
            media.Error = "The video cannot be opened on this platform.";
            return outcome;
        }
        player.Play();
        if (!player.WaitForFrame(5.0f))
        {
            media.Error = "The video has no decodable first frame.";
            return outcome;
        }
    }
    auto& registry = EngineCore::GetInstance().GetAssetManager().GetRegistry();
    const auto hash = registry.TryGetWholeFileHash(file);
    if (!hash || FileSystem::ReadFileFacts(file) != facts)
    {
        media.Error = "The file changed during import. Inspect the new version before retrying.";
        return outcome;
    }
    outcome.Digest = std::format("fnv1a64:{:016x}", *hash);
    outcome.Facts = *facts;
    return outcome;
}

void Publish(MediaEvent& event, MediaEvent::Kind state, std::string error = {})
{
    event.EventKind = state;
    event.Error = std::move(error);
    Editor::EditorSceneCommands::Get().PublishAssetJobEvent(event);
}
} // namespace

struct CreatorMediaJobs::Job
{
    MediaEvent Details;
    std::shared_ptr<std::atomic<bool>> Cancel = std::make_shared<std::atomic<bool>>(false);
    JobSystem::TaskHandle Work;
    PendingVideo Video;
    Editor::PendingModelGeneration Model;
    GUID Registered;
    FileSystem::FileFacts Source;
    std::chrono::steady_clock::time_point Deadline;
};

CreatorMediaJobs::CreatorMediaJobs()
    : m_Channel(std::make_unique<JobSystem::JobChannel>(EngineCore::GetInstance().GetJobSystem(),
                                                      JobSystem::JobChannelDesc{"Creator media", 2}))
{
}

CreatorMediaJobs::~CreatorMediaJobs()
{
    for (auto& job : m_Jobs)
        job->Cancel->store(true);
    for (auto& job : m_Jobs)
    {
        if (job->Work.IsValid())
            job->Work.Wait();
        Publish(job->Details, MediaEvent::Kind::Cancelled, "Editor closed before the take completed.");
    }
}

json CreatorMediaJobs::Start(const json& request, bool import)
{
    if (!request.is_object() || !request.contains("jobId") || !request.at("jobId").is_string() ||
        request.at("jobId").get_ref<const std::string&>().empty() || request.at("jobId").get_ref<const std::string&>().size() > 128)
        return Editor::RefuseRequest("Choose a unique job ID up to 128 bytes long.");
    if (m_Jobs.size() >= 16)
        return Editor::RefuseRequest("Wait for a media job to finish before adding another.");

    auto job = std::make_unique<Job>();
    auto& details = job->Details;
    const auto root = Editor::GetCurrentEditorProjectPaths().projectRoot;
    details.ProjectRoot = root;
    details.JobId = request.at("jobId").get<std::string>();
    GenerationTask task;
    fs::path file;
    try
    {
        details.License = request.value("license", std::string{});
        if (import)
        {
            file = PathFromUtf8(request.value("assetPath", std::string{}));
            const auto absolute = ResolveCanvasAsset(root, file);
            details.SlotKind = Kind(GetAssetTypeFromExtension(LowerCaseExtension(file)));
            if (absolute.empty() || file != file.lexically_normal() || !fs::is_regular_file(absolute) || details.SlotKind.empty())
                return Editor::RefuseRequest("Choose an image, material, model, sound or video under Assets.");
            details.Provider = "project";
        }
        else if (auto error = ReadTask(request, root, task, details); !error.empty())
            return Editor::RefuseRequest(error);
    }
    catch (const std::exception&)
    {
        return Editor::RefuseRequest("Check the media path and generation parameters.");
    }

    json registration = request;
    registration["provider"] = details.Provider;
    registration["kind"] = details.SlotKind;
    json reply;
    if (!Editor::EditorPluginRegistry::Get().TryInvokeCommand("creator_register_asset_job", registration, reply))
        return Editor::RefuseRequest("Enable the creator session before starting a media job.");
    if (Editor::IsRefusal(reply))
        return reply;

    job->Work = m_Channel->Submit([root, task = std::move(task), file, kind = details.SlotKind, cancel = job->Cancel] {
        if (cancel->load())
            return Outcome{};
        return Inspect(file.empty() ? GenerateCanvasTake(task, root, *cancel) : GenerationResult{file, {}}, root, kind);
    });
    if (!job->Work.IsValid())
    {
        Publish(details, MediaEvent::Kind::Failed, "The editor did not accept the media job.");
        return Editor::RefuseRequest(details.Error);
    }
    Publish(details, MediaEvent::Kind::Running);
    reply["status"] = "running";
    reply["kind"] = details.SlotKind;
    reply["provider"] = details.Provider;
    m_Jobs.push_back(std::move(job));
    return reply;
}

json CreatorMediaJobs::Cancel(const json& request)
{
    for (auto& job : m_Jobs)
    {
        if (request.contains("jobId") && request.at("jobId") == job->Details.JobId &&
            job->Details.ProjectRoot == Editor::GetCurrentEditorProjectPaths().projectRoot)
        {
            job->Cancel->store(true);
            return {{"jobId", job->Details.JobId}, {"status", "stopping"}};
        }
    }
    return Editor::RefuseRequest("No active media job matched this ID.");
}

bool CreatorMediaJobs::Advance(Job& job)
{
    auto& details = job.Details;
    if (job.Work.IsValid() && !job.Work.IsDone())
        return false;
    if (job.Cancel->load())
    {
        Publish(details, MediaEvent::Kind::Cancelled, "Stopped locally. A submitted remote task may finish at its provider.");
        return true;
    }
    if (!job.Registered.IsNull())
        return FinishImport(job);
    if (!job.Work.IsValid())
    {
        const bool video = !job.Video.Id.empty();
        if (std::chrono::steady_clock::now() < (video ? job.Video.NextQuery : job.Model.NextQuery))
            return false;
        job.Work = m_Channel->Submit([video, clip = std::move(job.Video), model = std::move(job.Model),
                                     root = details.ProjectRoot, kind = details.SlotKind, cancel = job.Cancel]() mutable {
            return Inspect(video ? CheckCanvasVideo(std::move(clip), root, *cancel)
                                 : CheckCanvasModel(std::move(model), root, *cancel), root, kind);
        });
        if (job.Work.IsValid())
            return false;
        Publish(details, MediaEvent::Kind::Failed, "Could not check the remote media job.");
        return true;
    }
    Outcome outcome;
    if (!job.Work.TryGetResult(outcome))
    {
        Publish(details, MediaEvent::Kind::Failed, "The media worker stopped without a result.");
        return true;
    }
    auto& result = outcome.Result;
    if (result.Error.empty() && (!result.Pending.Id.empty() || !result.PendingModel.TaskId.empty()
                                 || !result.PendingModel.ExportId.empty()))
    {
        job.Work = {};
        job.Video = std::move(result.Pending);
        job.Model = std::move(result.PendingModel);
        return false;
    }
    if (!result.Error.empty() || outcome.Digest.empty())
    {
        Publish(details, MediaEvent::Kind::Failed, result.Error.empty() ? "No media file was produced." : result.Error);
        return true;
    }
    const auto path = ResolveCanvasAsset(details.ProjectRoot, result.File);
    if (details.ProjectRoot != Editor::GetCurrentEditorProjectPaths().projectRoot)
    {
        Publish(details, MediaEvent::Kind::Failed, "The project changed. Review the saved file in the original project.");
        return true;
    }
    if (path.empty() || FileSystem::ReadFileFacts(path) != outcome.Facts ||
        Editor::EditorSceneCommands::Get().RegisterImportedAssets({path}) != 0)
    {
        Publish(details, MediaEvent::Kind::Failed, "The result changed or could not be registered in the current project.");
        return true;
    }
    auto& registry = EngineCore::GetInstance().GetAssetManager().GetRegistry();
    AssetMetadata meta{};
    AssetMetadata byGuid{};
    std::error_code ec;
    if (!registry.TryGetAssetMetadata(path, meta) || meta.Guid.IsNull() || Kind(meta.Type) != details.SlotKind ||
        !registry.TryGetAssetMetadata(meta.Guid, byGuid) || byGuid.Guid != meta.Guid ||
        !fs::equivalent(path, byGuid.Path, ec))
    {
        Publish(details, MediaEvent::Kind::Failed, "The asset path and ID no longer agree. Reimport the file.");
        return true;
    }
    if (details.Provider == "provider-model")
        RegisterImportedCanvasModel(path);
    job.Registered = meta.Guid;
    job.Source = outcome.Facts;
    job.Deadline = std::chrono::steady_clock::now() + std::chrono::minutes(5);
    details.ContentDigest = outcome.Digest;
    details.AssetGuid = meta.Guid.ToString();
    details.AssetPath = PathToUtf8(result.File);
    return FinishImport(job);
}

bool CreatorMediaJobs::FinishImport(Job& job)
{
    auto& details = job.Details;
    if (details.ProjectRoot != Editor::GetCurrentEditorProjectPaths().projectRoot)
    {
        Publish(details, MediaEvent::Kind::Failed, "The project changed. Review the saved file in the original project.");
        return true;
    }

    auto& manager = EngineCore::GetInstance().GetAssetManager();
    if (details.SlotKind != "video")
    {
        const auto request = manager.GetAssetOrRequestLoad(job.Registered);
        if (request.State == AssetRequestState::Loading && std::chrono::steady_clock::now() < job.Deadline)
            return false;
        const auto* model = dynamic_cast<const ModelAsset*>(request.Instance.get());
        if (!request.Instance || request.Instance->GetGUID() != job.Registered ||
            Kind(request.Instance->GetType()) != details.SlotKind ||
            (details.SlotKind == "model" && (!model || model->GetMeshCount() == 0)))
        {
            Publish(details, MediaEvent::Kind::Failed, "The editor could not load a usable asset from this file.");
            return true;
        }
    }

    const auto path = ResolveCanvasAsset(details.ProjectRoot, PathFromUtf8(details.AssetPath));
    AssetMetadata meta{};
    if (path.empty() || FileSystem::ReadFileFacts(path) != job.Source ||
        !manager.GetRegistry().TryGetAssetMetadata(path, meta) || meta.Guid != job.Registered)
    {
        Publish(details, MediaEvent::Kind::Failed, "The source changed while it was loading. Import the new version.");
        return true;
    }
    details.CandidateId = GUID::Generate().ToCompactString();
    Publish(details, MediaEvent::Kind::Completed);
    return true;
}

void CreatorMediaJobs::Update()
{
    std::erase_if(m_Jobs, [this](const auto& job) { return Advance(*job); });
}
} // namespace GameEngine
