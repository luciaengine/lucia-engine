#include "CanvasBoardCollaboration.h"

#include "CanvasBoardMerge.h"
#include "Panels/LucAiCanvas/Generation/CanvasImageGenerator.h"
#include "Panels/LucAiCanvas/CanvasWorkflow/CanvasWorkflow.h"
#include "AssetCore/GUID.h"
#include "Assets/ExtendedImageDecoders.h"
#include "Engine/Build/CancellableShellProcess.h"
#include "FileSystem/FileIdentity.h"
#include "FileSystem/FileSystem.h"
#include "FileSystem/SharedFileRead.h"
#include "Image/ImageHeader.h"
#include "Platform/HttpClient.h"
#include "Platform/Process.h"
#include "Types/Base64.h"
#include "Types/FlatSet.h"
#include "Types/FormatNumber.h"
#include "Types/PathUtils.h"
#include "Types/Sha256.h"
#include "Types/StringUtils.h"

#include <format>

#include <array>
#include <chrono>
#include <fstream>
#include <span>
#include <utility>
#include <nlohmann/json.hpp>

namespace GameEngine::Editor::LucAi
{
namespace
{
using namespace std::chrono_literals;
using Json = nlohmann::json;
using Connection = SceneCollaborationSession::BoardConnection;
constexpr size_t kBoardLimit = 1024 * 1024;
constexpr size_t kMediaChunk = 512 * 1024;
constexpr size_t kMediaLimit = 128 * 1024 * 1024;
constexpr size_t kReferenceLimit = 32 * 1024 * 1024;
constexpr size_t kVideoPreviewLimit = 8 * 1024 * 1024;

struct TransferResult
{
    bool Done = false;
    bool Downloaded = false;
    const char* Error = nullptr;
};

HttpClient::HttpResponse Post(const Connection& connection, const char* operation, Json payload,
                              const std::atomic<bool>& cancel)
{
    payload["session"] = connection.Session;
    return HttpClient::PostJson(std::format("{}/{}", connection.Endpoint, operation),
        {{"Authorization", "Bearer " + connection.Session}}, payload.dump(),
        {.Timeout = 12s, .MaxResponseBytes = kBoardLimit + 4096, .Cancellation = &cancel});
}

bool IsGeneratedMedia(const std::filesystem::path& file)
{
    const auto name = PathToUtf8(file.filename());
    if (name.empty())
        return false;
    const auto stem = Split(name, '.').front();
    const auto extension = LowerCaseExtension(file);
    const bool video = stem.starts_with("video-") && extension == ".mp4";
    const bool image = stem.starts_with("image-") && (extension == ".png" || extension == ".jpg");
    return (video || image) && stem.size() == 38 &&
        stem.substr(6).find_first_not_of("0123456789abcdef") == std::string_view::npos &&
        file.parent_path() == (video ? kCanvasVideoFolder : "Assets/LucAI/Generated");
}

FlatSet<std::filesystem::path> GeneratedMedia(const Graph::Model& graph)
{
    FlatSet<std::filesystem::path> files;
    for (const auto& node : graph.Nodes)
    {
        for (const auto& take : OutputTakes(node))
        {
            auto path = PathFromUtf8(take);
            if (IsGeneratedMedia(path))
                files.Insert(path);
        }
    }
    return files;
}

FlatSet<std::filesystem::path> ReferenceImages(const Graph::Model& graph)
{
    FlatSet<std::filesystem::path> files;
    for (const auto& node : graph.Nodes)
    {
        if (node.TypeId == kReference)
        {
            const auto path = PathFromUtf8(Parameter(node, kFile));
            if (!ImageMime(path).empty())
                files.Insert(path.lexically_normal());
        }
    }
    return files;
}

template<class ReadChunk>
bool UploadChunks(const Connection& connection, Json request, size_t size, ReadChunk read,
                  const std::atomic<bool>& cancel)
{
    request["size"] = size;
    for (size_t offset = 0; offset < size && !cancel.load();)
    {
        const auto count = std::min(kMediaChunk, size - offset);
        const auto data = read(offset, count);
        if (data.size() != count)
            return false;
        request["offset"] = offset;
        request["bytes"] = Base64Encode(reinterpret_cast<const uint8_t*>(data.data()), data.size());
        const auto response = Post(connection, "boardAsset", request, cancel);
        const auto result = Json::parse(response.body, nullptr, false);
        if (!response.success || !result.is_object())
            return false;
        const auto next = result.value("received", size_t{0});
        if (next <= offset || next > size)
            return false;
        offset = next;
    }
    return !cancel.load();
}

TransferResult Upload(const Connection& connection, const std::filesystem::path& file, const std::string& name,
                      size_t limit, bool original, const std::atomic<bool>& cancel)
{
    std::error_code error;
    const auto size = std::filesystem::file_size(file, error);
    if (error || size == 0 || size > limit)
        return {};
    std::ifstream input(file, std::ios::binary);
    if (!input)
        return {};
    std::string bytes(kMediaChunk, '\0');
    const auto read = [&input, &bytes](size_t offset, size_t count) -> std::string_view {
        input.seekg(static_cast<std::streamoff>(offset));
        if (!input.read(bytes.data(), static_cast<std::streamsize>(count)))
            return {};
        return {bytes.data(), count};
    };
    return {UploadChunks(connection, {{"name", name}, {"original", original}}, static_cast<size_t>(size), read, cancel)};
}

std::string MediaVersion(std::string_view bytes)
{
    std::string version;
    AppendHexBytes(version, Hashing::Sha256(bytes));
    return version;
}

std::string ReadReferenceBaseline(const std::filesystem::path& file)
{
    constexpr size_t digestLength = 64;
    ByteBuffer bytes;
    if (!ReadFileBytesShared(file, bytes, digestLength) || bytes.Size() != digestLength)
        return {};
    const std::string version(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    return version.find_first_not_of("0123456789abcdef") == std::string::npos ? version : std::string{};
}

bool ValidReferenceImage(const std::filesystem::path& file, std::span<const uint8_t> data)
{
    const auto mime = ImageMime(file);
    const auto format = Image::ReadImageFileFormat(data);
    if (mime == "image/webp" && format == Image::ImageFileFormat::Webp)
    {
        const auto webp = DecodeWebpImage(data);
        return webp.Valid && webp.Width > 0u && webp.Height > 0u && webp.Width <= 8192u && webp.Height <= 8192u;
    }
    if ((mime != "image/png" || format != Image::ImageFileFormat::Png) &&
        (mime != "image/jpeg" || format != Image::ImageFileFormat::Jpeg))
        return false;
    const auto info = Image::ReadImageHeader(data);
    return info.Valid && info.WithinDecoderLimits && info.Width <= 8192 && info.Height <= 8192;
}

bool SaveMedia(const std::filesystem::path& file, std::string_view bytes, const std::atomic<bool>& cancel)
{
    std::error_code error;
    std::filesystem::create_directories(file.parent_path(), error);
    return !error && !cancel.load() && FileSystem::ReplaceFileContents(file, bytes);
}

TransferResult Download(const Connection& connection, const std::filesystem::path& file, const std::string& name,
                        size_t limit, bool original, const std::atomic<bool>& cancel, std::string_view version = {})
{
    Json request = {{"name", name}, {"original", original}};
    if (!version.empty())
        request["version"] = version;
    std::string bytes;
    size_t size = 0;
    do
    {
        if (cancel.load())
            return {};
        request["offset"] = bytes.size();
        const auto response = Post(connection, "boardAsset", request, cancel);
        const auto result = Json::parse(response.body, nullptr, false);
        if (!response.success || !result.is_object())
            return {};
        const auto reported = result.value("size", size_t{0});
        if (reported == 0 || reported > limit || (size != 0 && size != reported))
            return {};
        size = reported;
        const auto decoded = Base64Decode(result.value("bytes", std::string{}));
        if (!decoded || decoded->empty() || decoded->size() > kMediaChunk || decoded->size() > size - bytes.size())
            return {};
        bytes.append(reinterpret_cast<const char*>(decoded->data()), decoded->size());
    } while (bytes.size() < size);
    if (cancel.load())
        return {};
    if (LowerCaseExtension(file) == ".mp4")
    {
        if (bytes.size() < 12 || bytes.compare(4, 4, "ftyp") != 0)
            return {};
    }
    else
    {
        const auto data = std::span(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
        if (!version.empty())
        {
            if (!ValidReferenceImage(file, data) || MediaVersion(bytes) != version)
                return {};
        }
        else
        {
            const auto info = Image::ReadImageHeader(data);
            if (!info.Valid || !info.WithinDecoderLimits || info.Width > 8192 || info.Height > 8192)
                return {};
        }
    }
    std::error_code error;
    if (version.empty() && std::filesystem::is_regular_file(file, error))
        return {true, false};
    const bool saved = SaveMedia(file, bytes, cancel);
    return {saved, saved};
}

struct TemporaryVideo
{
    std::filesystem::path File;
    ~TemporaryVideo()
    {
        std::error_code error;
        if (!File.empty())
            std::filesystem::remove(File, error);
    }
};

TransferResult ShareVideoPreview(const Connection& connection, const std::filesystem::path& original,
                                 const std::string& name, const std::atomic<bool>& cancel)
{
    auto ffmpeg = Platform::FindNativeProgramOnPath("ffmpeg");
#if !defined(_WIN32)
    if (ffmpeg.empty())
    {
        const std::array edits{Platform::EnvironmentEdit{"PATH", PathWithPackageManagerFolders()}};
        const auto programs = Platform::FindPrograms("ffmpeg", Platform::PathFolders(edits));
        if (!programs.empty())
            ffmpeg = programs.front().Path;
    }
#endif
    if (ffmpeg.empty())
        return {false, false, "Install FFmpeg to share compact video previews."};

    std::error_code error;
    const auto folder = std::filesystem::temp_directory_path(error);
    if (error || folder.empty())
        return {false, false, "Could not open a temporary folder to make the video preview."};
    const TemporaryVideo preview{folder / ("lucia-board-preview-" + GUID::Generate().ToCompactString() + ".mp4")};
    ProcessLaunch launch;
    launch.Executable = PathToUtf8(ffmpeg);
#if defined(__APPLE__)
    constexpr const char* kPreviewVideoEncoder = "h264_videotoolbox";
#elif defined(_WIN32)
    constexpr const char* kPreviewVideoEncoder = "h264_mf";
#else
    constexpr const char* kPreviewVideoEncoder = "libopenh264";
#endif
    launch.Arguments = {"-nostdin", "-v", "error", "-n", "-i", PathToUtf8(original),
        "-map", "0:v:0", "-map", "0:a:0?", "-map_metadata", "-1", "-map_chapters", "-1",
        "-vf", "setsar=sar=if(gt(sar\\,0)\\,sar\\,1),"
               "scale=w=min(iw\\,720):h=min(ih\\,720):force_original_aspect_ratio=decrease:force_divisible_by=2",
        "-fpsmax", "30", "-c:v", kPreviewVideoEncoder, "-b:v", "1500k", "-maxrate", "1500k",
        "-bufsize", "3000k", "-pix_fmt", "yuv420p", "-c:a", "aac", "-b:a", "80k",
        "-movflags", "+faststart", PathToUtf8(preview.File)};
    CancellableShellProcess process;
    const auto result = process.Run(launch, [&cancel] { return cancel.load(); }, {});
    if (cancel.load())
        return {};
    if (result.exitCode != 0)
        return {false, false, "Could not encode the compact video preview."};
    const auto size = std::filesystem::file_size(preview.File, error);
    if (error || size == 0 || size > kVideoPreviewLimit)
        return {false, false, "The compact video preview exceeds the 8 MiB room limit."};
    return Upload(connection, preview.File, name, kVideoPreviewLimit, false, cancel);
}

std::string SharedGraph(Graph::Model graph)
{
    graph.Viewport = {};
    graph.Extensions.erase("showGrid");
    return Graph::ToJson(graph);
}
} // namespace

CanvasBoardCollaboration::CanvasBoardCollaboration(JobSystem::WorkStealingThreadPool& jobs)
    : m_Channel(jobs, {.Name = "AI Board collaboration", .MaxRunning = 2}),
      m_Cancel(std::make_shared<std::atomic<bool>>(false))
{
}

CanvasBoardCollaboration::~CanvasBoardCollaboration()
{
    m_Cancel->store(true);
}

void CanvasBoardCollaboration::ShareGeneratedTake(const std::filesystem::path& path)
{
    if (IsGeneratedMedia(path))
        m_LocalTakes.Insert(path);
}

void CanvasBoardCollaboration::ShareReference(const std::filesystem::path& path)
{
    if (!SharedReferencePath(path).empty())
        m_LocalReferences.Insert(path.lexically_normal());
}

const CanvasBoardCollaboration::ReferenceVersions* CanvasBoardCollaboration::GetReferenceVersions(
    const std::filesystem::path& path) const
{
    const auto* state = m_References.Find(path.lexically_normal());
    return state ? &state->History : nullptr;
}

void CanvasBoardCollaboration::InspectReference(std::filesystem::path path, std::vector<std::string> prioritized)
{
    path = path.lexically_normal();
    if (path == m_InspectedReference && prioritized == m_PrioritizedReferenceVersions)
        return;
    m_InspectedReference = std::move(path);
    m_PrioritizedReferenceVersions = std::move(prioritized);
    if (!m_InspectedReference.empty())
        m_References.GetOrInsert(m_InspectedReference).CheckAfter = {};
}

CanvasBoardCollaboration::OriginalAction CanvasBoardCollaboration::GetOriginalAction(
    const std::filesystem::path& project, const std::filesystem::path& path) const
{
    if (!m_Ready || !m_OriginalsSupported || !IsGeneratedMedia(path) ||
        SharedVideoPreviewPath(path).empty() || m_OriginalRequest || m_TransferringOriginal)
        return OriginalAction::None;
    const auto file = ResolveCanvasAsset(project, path);
    std::error_code error;
    const bool present = std::filesystem::is_regular_file(file, error);
    const bool shared = m_Originals.Contains(PathToUtf8(path.filename()));
    if (present && !shared && m_LocalTakes.Contains(path))
        return OriginalAction::Share;
    return !present && shared ? OriginalAction::Download : OriginalAction::None;
}

bool CanvasBoardCollaboration::RequestOriginal(const std::filesystem::path& project, const std::filesystem::path& path)
{
    const auto action = GetOriginalAction(project, path);
    if (action == OriginalAction::None)
        return false;
    m_OriginalRequest = OriginalRequest{path, action};
    return true;
}

std::string CanvasBoardCollaboration::TakeMediaNotice()
{
    return std::exchange(m_MediaNotice, {});
}

CanvasBoardCollaboration::ReferenceResult CanvasBoardCollaboration::SyncReference(
    const Connection& connection, const std::filesystem::path& source, const std::filesystem::path& cache,
    const std::filesystem::path& baseline, const std::vector<SelectedReferenceVersion>& chosenVersions,
    ReferenceState state, const std::atomic<bool>& cancel)
{
    const auto name = PathToUtf8(cache.filename());
    const auto probe = [&connection, &name, &cancel]() -> std::optional<ReferenceVersions> {
        const auto result = Post(connection, "boardAsset", {{"name", name}, {"offset", 0}, {"probe", true}}, cancel);
        const auto body = Json::parse(result.body, nullptr, false);
        if (!result.success || !body.is_object() || !body.contains("versions"))
            return std::nullopt;
        ReferenceVersions history;
        history.Current = body.at("version").get<std::string>();
        const auto metadata = body.find("metadata");
        for (const auto& entry : body.at("versions"))
        {
            ReferenceVersion version{.Id = entry.get<std::string>()};
            if (metadata != body.end() && metadata->is_object())
            {
                if (const auto details = metadata->find(version.Id); details != metadata->end() && details->is_object())
                {
                    version.Author = details->value("author", std::string{});
                    version.SavedAt = details->value("savedAt", std::string{});
                }
            }
            history.Versions.push_back(std::move(version));
        }
        return history;
    };
    auto history = probe();
    if (!history)
        return {};
    const auto facts = source.empty() ? std::nullopt : FileSystem::ReadFileFacts(source);
    const bool sourceChanged = facts && facts != state.SourceFacts;
    const bool needSource = facts && (sourceChanged || history->Current.empty());
    ByteBuffer sourceBytes;
    std::string sourceVersion;
    std::string previousSourceVersion;
    if (needSource)
    {
        if (facts->Size > static_cast<int64_t>(kReferenceLimit))
            return {.Error = "Shared reference images must be 32 MiB or smaller."};
        if (!ReadFileBytesShared(source, sourceBytes, kReferenceLimit) ||
            FileSystem::ReadFileFacts(source) != facts)
            return {};
        const auto data = std::span(sourceBytes.Data(), sourceBytes.Size());
        if (!ValidReferenceImage(cache, data))
            return {.Error = "A reference image could not be shared. Check its format and dimensions."};
        sourceVersion = MediaVersion({reinterpret_cast<const char*>(sourceBytes.Data()), sourceBytes.Size()});
        previousSourceVersion = state.SourceFacts ? state.SourceVersion : ReadReferenceBaseline(baseline);
    }

    // Publish a changed source only when this project has a source version to compare.
    const bool edited = sourceChanged && !previousSourceVersion.empty() && sourceVersion != previousSourceVersion;
    bool acceptedSource = needSource && sourceVersion == history->Current;
    if (!sourceVersion.empty() && !acceptedSource && (edited || history->Current.empty()))
    {
        const std::string_view bytes(reinterpret_cast<const char*>(sourceBytes.Data()), sourceBytes.Size());
        const auto read = [bytes](size_t offset, size_t count) { return bytes.substr(offset, count); };
        const auto expected = history->Current.empty() ? std::string{} : previousSourceVersion;
        if (!UploadChunks(connection, {{"name", name}, {"version", sourceVersion}, {"expected", expected}},
                          bytes.size(), read, cancel))
            return {};
        acceptedSource = true;
        history = probe();
        if (!history)
            return {};
    }
    if (needSource)
    {
        state.SourceFacts = facts;
        state.SourceVersion = sourceVersion;
    }

    bool refreshed = false;
    std::error_code error;
    const auto& roomVersion = history->Current;
    if (!roomVersion.empty() &&
        (roomVersion != state.CachedVersion || !std::filesystem::is_regular_file(cache, error)))
    {
        if (roomVersion == sourceVersion)
        {
            const std::string_view bytes(reinterpret_cast<const char*>(sourceBytes.Data()), sourceBytes.Size());
            refreshed = SaveMedia(cache, bytes, cancel);
        }
        else
            refreshed = Download(connection, cache, name, kReferenceLimit, false, cancel, roomVersion).Downloaded;
        if (!refreshed)
            return {};
        state.CachedVersion = roomVersion;
    }
    for (const auto& [version, destination] : chosenVersions)
    {
        if (!std::filesystem::is_regular_file(destination, error) &&
            std::ranges::find(history->Versions, version, &ReferenceVersion::Id) != history->Versions.end())
            refreshed |= Download(connection, destination, name, kReferenceLimit, false, cancel, version).Downloaded;
    }
    refreshed |= state.History != *history;
    state.History = std::move(*history);
    if (acceptedSource && sourceVersion != previousSourceVersion &&
        !SaveMedia(baseline, sourceVersion, cancel))
        return {.Refreshed = refreshed, .Error = "Could not save this shared reference’s sync state."};
    return {std::move(state), true, refreshed};
}

void CanvasBoardCollaboration::UpdateReferences(const std::filesystem::path& project, const Connection& connection,
                                                const Graph::Model& current, const MediaReady& mediaReady,
                                                Clock::time_point now)
{
    if (m_ReferenceJob.IsValid())
    {
        if (!m_ReferenceJob.IsDone())
            return;
        ReferenceResult result;
        m_ReferenceJob.TryGetResult(result);
        m_ReferenceJob = {};
        auto& state = m_References.GetOrInsert(m_ReferenceTransfer);
        if (result.Ready)
            state = std::move(result.State);
        state.CheckAfter = now + (result.Ready ? 2s : 5s);
        if (result.Error && m_PreviousMediaError != result.Error)
            m_MediaNotice = m_PreviousMediaError = result.Error;
        if (result.Refreshed)
            mediaReady();
    }

    if (now < m_NextReferenceCheck)
        return;
    m_NextReferenceCheck = now + 200ms;

    std::filesystem::path next;
    auto earliest = now;
    for (const auto& reference : ReferenceImages(current))
    {
        const auto& state = m_References.GetOrInsert(reference);
        if (state.CheckAfter < earliest)
        {
            earliest = state.CheckAfter;
            next = reference;
        }
    }
    if (next.empty())
        return;

    const auto cache = ResolveCanvasAsset(project, SharedReferencePath(next));
    auto& state = m_References.GetOrInsert(next);
    if (cache.empty())
    {
        state.CheckAfter = now + 5s;
        return;
    }
    const auto source = connection.CanEdit && m_LocalReferences.Contains(next) ? ResolveCanvasAsset(project, next) : std::filesystem::path{};
    const auto baseline = project / ".Editor/AIReferenceSync" / MediaVersion(connection.Endpoint) / cache.filename();
    std::vector<SelectedReferenceVersion> choices;
    const auto queueVersion = [&project, &next, &choices](const std::string& version) {
        const auto choice = SharedReferenceVersionPath(next, version);
        auto file = ResolveCanvasAsset(project, choice);
        std::error_code error;
        if (file.empty() || std::filesystem::is_regular_file(file, error) ||
            std::ranges::find(choices, version, &SelectedReferenceVersion::Version) != choices.end())
            return false;
        choices.push_back({version, std::move(file)});
        return true;
    };
    for (const auto& node : current.Nodes)
    {
        if (node.TypeId == kReference && PathFromUtf8(Parameter(node, kFile)).lexically_normal() == next)
            queueVersion(Parameter(node, kReferenceVersion));
    }
    if (next == m_InspectedReference)
    {
        for (const auto& version : m_PrioritizedReferenceVersions)
            queueVersion(version);
        // Fetch one gallery image per poll so large histories do not delay the active board.
        for (auto item = state.History.Versions.rbegin(); item != state.History.Versions.rend(); ++item)
        {
            if (item->Id != state.History.Current && queueVersion(item->Id))
                break;
        }
    }
    m_ReferenceTransfer = std::move(next);
    m_ReferenceJob = m_Channel.Submit([connection, source, cache, baseline, state,
                                     chosenVersions = std::move(choices), cancel = m_Cancel] {
        try
        {
            return SyncReference(connection, source, cache, baseline, chosenVersions, state, *cancel);
        }
        catch (const Json::exception&)
        {
            return ReferenceResult{};
        }
    });
    if (!m_ReferenceJob.IsValid())
        state.CheckAfter = now + 5s;
}

void CanvasBoardCollaboration::ShareImportedBoard(const Graph::Model& graph)
{
    for (const auto& take : GeneratedMedia(graph))
        m_LocalTakes.Insert(take);
    for (const auto& ref : ReferenceImages(graph))
        m_LocalReferences.Insert(ref);
    m_NextMedia = {};
    m_NextReferenceCheck = {};
}

void CanvasBoardCollaboration::StartMediaTransfer(const Connection& connection, const std::filesystem::path& localFile,
                                                 const std::filesystem::path& relative, bool upload, bool original)
{
    const auto name = PathToUtf8(relative.filename());
    const bool video = !SharedVideoPreviewPath(relative).empty();
    m_Transfer = relative;
    m_TransferringOriginal = original;
    m_MediaJob = m_Channel.Submit([connection, localFile, name, upload, video, original, cancel = m_Cancel] {
        try
        {
            if (upload && video && !original)
                return ShareVideoPreview(connection, localFile, name, *cancel);
            const auto limit = video && !original ? kVideoPreviewLimit : kMediaLimit;
            return upload ? Upload(connection, localFile, name, limit, original, *cancel) :
                            Download(connection, localFile, name, limit, original, *cancel);
        }
        catch (const Json::exception&)
        {
            return TransferResult{};
        }
    });
    if (!m_MediaJob.IsValid())
        m_TransferringOriginal = false;
}

void CanvasBoardCollaboration::Update(const std::filesystem::path& project, const Connection& connection,
                                     const Graph::Model& current, bool stable, const Apply& apply,
                                     const MediaReady& mediaReady)
{
    if (m_Endpoint != connection.Endpoint || m_BoardId != connection.BoardId || m_Session != connection.Session)
    {
        m_Cancel->store(true);
        m_Cancel = std::make_shared<std::atomic<bool>>(false);
        m_BoardJob = {};
        m_MediaJob = {};
        m_ReferenceJob = {};
        m_Transfer.clear();
        m_TransferringOriginal = false;
        m_OriginalRequest.reset();
        m_MediaRetry.Clear();
        m_NextBoard = m_NextMedia = m_NextReferenceCheck = {};
        m_Status = "Connecting AI Board…";
        if (m_Endpoint != connection.Endpoint || m_BoardId != connection.BoardId)
        {
            m_Revision = 0;
            m_Ready = false;
            m_Shared.clear();
            m_Originals.Clear();
            m_OriginalsSupported = false;
            m_LocalTakes = GeneratedMedia(current);
            m_LocalReferences = ReferenceImages(current);
            m_References.Clear();
        }
        m_Endpoint = connection.Endpoint;
        m_BoardId = connection.BoardId;
        m_Session = connection.Session;
    }

    const auto now = Clock::now();
    if (m_MediaJob.IsValid() && m_MediaJob.IsDone())
    {
        TransferResult result;
        m_MediaJob.TryGetResult(result);
        if (m_TransferringOriginal)
        {
            m_MediaNotice = result.Done ? (result.Downloaded ? "Original video downloaded." : "Original video shared.") :
                                         "The original video could not be transferred.";
        }
        else
        {
            m_MediaRetry.InsertOrAssign(m_Transfer, result.Done ? Clock::time_point::max() : now + 5s);
            if (result.Error && m_PreviousMediaError != result.Error)
                m_MediaNotice = m_PreviousMediaError = result.Error;
        }
        m_TransferringOriginal = false;
        m_MediaJob = {};
        if (result.Downloaded)
            mediaReady();
    }

    if (stable && m_BoardJob.IsValid() && m_BoardJob.IsDone())
    {
        HttpClient::HttpResponse response;
        m_BoardJob.TryGetResult(response);
        m_BoardJob = {};
        m_Status = "AI Board reconnecting…";
        m_NextBoard = now + 1s;
        try
        {
            const auto body = Json::parse(response.body, nullptr, false);
            if ((response.success || response.statusCode == 409) && body.is_object() && body.contains("revision"))
            {
                const auto revision = body.at("revision").get<uint64_t>();
                const auto originals = body.find("originals");
                m_OriginalsSupported = originals != body.end() && originals->is_array();
                m_Originals.Clear();
                if (m_OriginalsSupported)
                {
                    for (const auto& name : *originals)
                    {
                        if (name.is_string())
                            m_Originals.Insert(name.get<std::string>());
                    }
                }
                const auto remote = body.find("graph");
                bool accepted = true;
                if (remote != body.end())
                {
                    Graph::Model board;
                    accepted = Graph::FromJson(remote->dump(), board) && IsValidSharedBoard(board);
                    if (accepted)
                    {
                        const auto shared = SharedGraph(board);
                        auto local = current;
                        local.Viewport = {};
                        local.Extensions.erase("showGrid");
                        bool conflict = SharedGraph(local) != shared;
                        Graph::Model base;
                        if (!m_Shared.empty() && Graph::FromJson(m_Shared, base))
                        {
                            conflict = false;
                            board = MergeBoardChanges(base, local, board, conflict);
                        }
                        if (SharedGraph(board) != SharedGraph(local) || conflict)
                            accepted = apply(std::move(board), conflict);
                        if (accepted)
                            m_Shared = shared;
                    }
                }
                else if (response.success && !m_Sent.empty())
                    m_Shared = std::exchange(m_Sent, {});
                if (accepted)
                {
                    m_Revision = revision;
                    m_Ready = true;
                    if (revision == 0)
                        m_Shared.clear();
                    m_Status = revision == 0 ? "Connecting AI Board…" : "AI Board live";
                    m_NextBoard = now + 350ms;
                }
                else
                    m_Status = "AI Board could not apply the shared workflow";
            }
            else if (response.statusCode == 404)
                m_Status = "AI Board requires an updated collaboration relay";
            else if (response.statusCode == 413)
                m_Status = "AI Board exceeds the room’s workflow size limit";
        }
        catch (const Json::exception&)
        {
            m_Status = "AI Board received an invalid room response";
        }
    }
    if (stable && !m_BoardJob.IsValid() && now >= m_NextBoard)
    {
        const auto local = SharedGraph(current);
        m_Sent = connection.CanEdit && m_Ready && local != m_Shared ? local : std::string{};
        auto request = Json{{"revision", m_Revision}};
        if (!m_Sent.empty())
            request["graph"] = Json::parse(m_Sent);
        m_BoardJob = m_Channel.Submit([connection, payload = std::move(request), cancel = m_Cancel]() mutable {
            return Post(connection, "board", std::move(payload), *cancel);
        });
    }

    if (m_Ready)
        UpdateReferences(project, connection, current, mediaReady, now);

    if (!m_Ready || m_MediaJob.IsValid() || now < m_NextMedia)
        return;
    m_NextMedia = now + 1s;
    if (m_OriginalRequest)
    {
        const auto request = std::move(*m_OriginalRequest);
        m_OriginalRequest.reset();
        const auto file = ResolveCanvasAsset(project, request.Path);
        if (!file.empty() && (connection.CanEdit || request.Action != OriginalAction::Share))
            StartMediaTransfer(connection, file, request.Path, request.Action == OriginalAction::Share, true);
        return;
    }

    struct MediaTransfer
    {
        std::filesystem::path File;
        std::filesystem::path RoomPath;
        Clock::time_point RetryAt;
        bool Upload;
    };
    std::optional<MediaTransfer> next;
    const auto consider = [this, now, &next](std::filesystem::path file, const std::filesystem::path& roomPath,
                                            bool upload) {
        const auto* retry = m_MediaRetry.Find(roomPath);
        const auto retryAt = retry ? *retry : Clock::time_point::min();
        if (!file.empty() && retryAt <= now && (!next || retryAt < next->RetryAt))
            next = MediaTransfer{std::move(file), roomPath, retryAt, upload};
    };
    for (const auto& relative : GeneratedMedia(current))
    {
        const auto file = ResolveCanvasAsset(project, relative);
        if (file.empty())
            continue;
        std::error_code error;
        const bool present = std::filesystem::is_regular_file(file, error);
        const auto proxy = SharedVideoPreviewPath(relative);
        if (present && (!connection.CanEdit || !m_LocalTakes.Contains(relative)))
            continue;
        const auto destination = !present && !proxy.empty() ? ResolveCanvasAsset(project, proxy) : file;
        if (!present && std::filesystem::is_regular_file(destination, error))
            continue;
        consider(destination, relative, present);
    }
    if (next)
        StartMediaTransfer(connection, next->File, next->RoomPath, next->Upload, false);
}
} // namespace GameEngine::Editor::LucAi
