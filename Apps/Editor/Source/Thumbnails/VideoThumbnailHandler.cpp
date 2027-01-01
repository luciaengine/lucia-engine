#include "Thumbnails/VideoThumbnailHandler.h"

#include "FileSystem/FileSystem.h"
#include "Image/Encode.h"
#include "Image/Resample.h"
#include "JobSystem/JobChannel.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "Logger/Logger.h"
#include "Types/PathUtils.h"
#include "Video/VideoPlayer.h"

#include <algorithm>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <utility>
#include <vector>

namespace GameEngine
{

namespace
{

constexpr int kThumbLongEdge = 512;

} // namespace

VideoThumbnailHandler::VideoThumbnailHandler(JobSystem::WorkStealingThreadPool& jobs)
    : m_Channel(std::make_unique<JobSystem::JobChannel>(
          jobs, JobSystem::JobChannelDesc{.Name = "Video thumbnails",
                                          .MaxRunning = static_cast<uint32>(kMaxExtractionsInFlight)}))
{
}

VideoThumbnailHandler::~VideoThumbnailHandler()
{
    {
        std::lock_guard<std::mutex> lock(m_State->Mutex);
        m_State->Stopping = true;
        m_State->InFlight.Clear();
    }
    // Cancels queued Submit jobs; any running job finishes safely via m_State.
    m_Channel.reset();
}

void VideoThumbnailHandler::SetCacheRoot(const std::filesystem::path& root)
{
    std::lock_guard<std::mutex> lock(m_State->Mutex);
    m_CacheRoot = root;
}

void VideoThumbnailHandler::ResetForProjectSwitch()
{
    std::lock_guard<std::mutex> lock(m_State->Mutex);
    ++m_State->Generation;
    m_State->InFlight.Clear();
}

std::filesystem::path VideoThumbnailHandler::MakeCachePathLocked(const std::filesystem::path& assetPath) const
{
    // Hash the absolute path to create a unique cache filename.
    const std::size_t h = std::hash<std::string>{}(assetPath.string());
    const std::string filename = "vidthumb2_" + std::to_string(h) + ".png";

    if (!m_CacheRoot.empty())
        return m_CacheRoot / filename;

    // Fallback: next to the video file
    return assetPath.parent_path() / (".thumbcache_" + filename);
}

std::string VideoThumbnailHandler::FormatResultPath(const std::filesystem::path& cachePath,
                                                    const std::filesystem::path& assetsRoot)
{
    std::error_code ec;
    if (!assetsRoot.empty())
    {
        auto r = std::filesystem::relative(cachePath, assetsRoot, ec);
        if (!ec && !r.empty())
            return r.generic_string();
    }
    return cachePath.generic_string();
}

bool VideoThumbnailHandler::ExtractAndWriteThumbnail(const std::filesystem::path& sourcePath,
                                                     const std::filesystem::path& cachePath)
{
    std::vector<uint8_t> frameRgba;
    int width = 0;
    int height = 0;
    if (!Video::VideoPlayer::ExtractThumbnailFrameRGBA(sourcePath.string(), kThumbLongEdge,
                                                       frameRgba, width, height))
    {
        return false;
    }
    if (width <= 0 || height <= 0 || frameRgba.empty())
        return false;

    Image::Image8 output;
    if (std::max(width, height) > kThumbLongEdge)
    {
        output = Image::ResampleToLongEdge(frameRgba, static_cast<uint32_t>(width),
                                           static_cast<uint32_t>(height),
                                           static_cast<uint32_t>(kThumbLongEdge),
                                           Image::ResampleColorSpace::Srgb);
    }
    else
    {
        output.Pixels = std::move(frameRgba);
        output.Width = static_cast<uint32_t>(width);
        output.Height = static_cast<uint32_t>(height);
        output.Channels = 4;
        output.Valid = true;
    }
    if (!output.Valid)
        return false;

    std::error_code dirEc;
    std::filesystem::create_directories(cachePath.parent_path(), dirEc);

    const std::filesystem::path tempPath = FileSystem::MakeTemporarySiblingPath(cachePath);
    if (!Image::WritePngFile(tempPath, output.Pixels, output.Width, output.Height))
    {
        Logger::Log::Warning("VideoThumbnailHandler: failed to write '{}'", PathToUtf8(tempPath));
        std::filesystem::remove(tempPath, dirEc);
        return false;
    }
    if (!FileSystem::PublishFile(tempPath, cachePath))
    {
        std::filesystem::remove(tempPath, dirEc);
        return std::filesystem::exists(cachePath, dirEc);
    }
    return true;
}

void VideoThumbnailHandler::RunExtraction(const std::shared_ptr<State>& state,
                                          const std::filesystem::path& sourcePath,
                                          const std::filesystem::path& cachePath,
                                          const std::filesystem::path& assetsRoot,
                                          const std::string& key,
                                          uint64_t generation)
{
    {
        std::lock_guard<std::mutex> lock(state->Mutex);
        if (state->Stopping || state->Generation != generation)
            return;
    }

    bool extracted = false;
    try
    {
        extracted = ExtractAndWriteThumbnail(sourcePath, cachePath);
    }
    catch (const std::exception& error)
    {
        Logger::Log::Warning("VideoThumbnailHandler: extracting '{}' failed: {}",
                             PathToUtf8(sourcePath), error.what());
    }
    catch (...)
    {
        Logger::Log::Warning("VideoThumbnailHandler: extracting '{}' failed", PathToUtf8(sourcePath));
    }

    std::vector<ReadyCallback> callbacks;
    {
        std::lock_guard<std::mutex> lock(state->Mutex);
        if (state->Generation == generation)
        {
            if (std::vector<ReadyCallback>* waiting = state->InFlight.Find(key))
            {
                callbacks = std::move(*waiting);
                state->InFlight.Erase(key);
            }
        }
        if (state->Stopping)
            callbacks.clear();
    }

    const std::string result = extracted ? FormatResultPath(cachePath, assetsRoot) : std::string();
    for (const ReadyCallback& callback : callbacks)
    {
        try
        {
            callback(result);
        }
        catch (const std::exception& error)
        {
            Logger::Log::Warning("VideoThumbnailHandler: callback failed: {}", error.what());
        }
        catch (...)
        {
            Logger::Log::Warning("VideoThumbnailHandler: callback failed");
        }
    }
}

std::string VideoThumbnailHandler::GetOrRequest(const std::filesystem::path& assetPath,
                                                 int /*desiredSize*/,
                                                 std::function<void(const std::string& relPath)> onReady,
                                                 bool /*StaticModelListThumbnail*/)
{
    std::filesystem::path cachePath;
    std::filesystem::path assetsRoot;
    uint64_t generation = 0;
    {
        std::lock_guard<std::mutex> lock(m_State->Mutex);
        cachePath = MakeCachePathLocked(assetPath);
        assetsRoot = m_AssetsRoot;
        generation = m_State->Generation;
    }

    // If cached thumbnail exists, return it immediately.
    std::error_code ec;
    if (std::filesystem::exists(cachePath, ec))
    {
        const std::string rel = FormatResultPath(cachePath, assetsRoot);
        if (onReady)
            onReady(rel);
        return rel;
    }

    const std::string key = assetPath.string();
    {
        std::lock_guard<std::mutex> lock(m_State->Mutex);
        if (m_State->Stopping)
            return {};
        if (std::vector<ReadyCallback>* existing = m_State->InFlight.Find(key))
        {
            if (onReady)
                existing->push_back(std::move(onReady));
            return {};
        }
        std::vector<ReadyCallback>& waiting = m_State->InFlight.GetOrInsert(key);
        if (onReady)
            waiting.push_back(std::move(onReady));
    }

    (void)m_Channel->Submit(
        [state = m_State, assetPath, cachePath, assetsRoot, key, generation]() {
            RunExtraction(state, assetPath, cachePath, assetsRoot, key, generation);
        });
    return {};
}

} // namespace GameEngine
