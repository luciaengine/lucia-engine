#include "MetalShippedPipelines.h"

#include "Logger/Logger.h"
#include "Types/Fnv1a.h"

#include <Metal/Metal.hpp>

#include <cctype>
#include <format>
#include <string>
#include <unistd.h>
#include <utility>

namespace GameEngine::Rendering
{

namespace
{

// Device::newRenderPipelineState and Device::newComputePipelineState for each descriptor type.
MTL::RenderPipelineState* NewDeviceState(MTL::Device* device, MTL::RenderPipelineDescriptor* descriptor,
                                         MTL::PipelineOption options, NS::Error** error)
{
    return device->newRenderPipelineState(descriptor, options, nullptr, error);
}

MTL::RenderPipelineState* NewDeviceState(MTL::Device* device, MTL::MeshRenderPipelineDescriptor* descriptor,
                                         MTL::PipelineOption options, NS::Error** error)
{
    return device->newRenderPipelineState(descriptor, options, nullptr, error);
}

MTL::ComputePipelineState* NewDeviceState(MTL::Device* device, MTL::ComputePipelineDescriptor* descriptor,
                                          MTL::PipelineOption options, NS::Error** error)
{
    return device->newComputePipelineState(descriptor, options, nullptr, error);
}

bool AddToBinaryArchive(MTL::BinaryArchive* archive, MTL::RenderPipelineDescriptor* descriptor, NS::Error** error)
{
    return archive->addRenderPipelineFunctions(descriptor, error);
}

bool AddToBinaryArchive(MTL::BinaryArchive* archive, MTL::MeshRenderPipelineDescriptor* descriptor, NS::Error** error)
{
    return archive->addMeshRenderPipelineFunctions(descriptor, error);
}

bool AddToBinaryArchive(MTL::BinaryArchive* archive, MTL::ComputePipelineDescriptor* descriptor, NS::Error** error)
{
    return archive->addComputePipelineFunctions(descriptor, error);
}

// Apple's gpuarchiver inside serializeToURL rejects render pipelines missing either stage
// ("expecting 'fragment' stage") and mesh render pipelines ("missing 'vertex' stage"),
// failing the entire archive save.
bool CanUseDevArchive(const MTL::RenderPipelineDescriptor* descriptor)
{
    return descriptor != nullptr && descriptor->vertexFunction() != nullptr &&
           descriptor->fragmentFunction() != nullptr;
}

bool CanUseDevArchive(const MTL::MeshRenderPipelineDescriptor* /*descriptor*/)
{
    return false;
}

bool CanUseDevArchive(const MTL::ComputePipelineDescriptor* descriptor)
{
    return descriptor != nullptr;
}

NS::SharedPtr<MTL::BinaryArchive> OpenBinaryArchive(MTL::Device* device, const std::filesystem::path& path,
                                                    NS::Error** error)
{
    const auto descriptor = NS::TransferPtr(MTL::BinaryArchiveDescriptor::alloc()->init());
    if (!path.empty())
        descriptor->setUrl(NS::URL::fileURLWithPath(NS::String::string(path.c_str(), NS::UTF8StringEncoding)));
    return NS::TransferPtr(device->newBinaryArchive(descriptor.get(), error));
}

std::filesystem::path DevArchivePath(const std::filesystem::path& base, size_t index)
{
    if (index == 0)
        return base;
    auto path = base;
    return path.replace_extension(std::to_string(index) + ".metallib");
}

std::string SanitizeFilenameToken(std::string_view input)
{
    std::string out;
    out.reserve(input.size());
    for (unsigned char ch : input)
    {
        if (std::isalnum(ch) || ch == '-' || ch == '_')
            out.push_back(static_cast<char>(ch));
        else if (ch == ' ' || ch == '.' || ch == '/')
            out.push_back('_');
    }
    return out.empty() ? std::string("unknown") : out;
}

std::filesystem::path BuildDevCacheFilePath(MTL::Device* device, const std::filesystem::path& cacheDirectory,
                                            uint64_t optionsHash)
{
    std::string archName;
    if (device->architecture() != nullptr && device->architecture()->name() != nullptr)
        archName = device->architecture()->name()->utf8String();
    else if (device->name() != nullptr)
        archName = device->name()->utf8String();
    const std::string archToken = SanitizeFilenameToken(archName);

    NS::ProcessInfo* processInfo = NS::ProcessInfo::processInfo();
    const NS::OperatingSystemVersion osVer = processInfo->operatingSystemVersion();
    const char* osVerStr =
        processInfo->operatingSystemVersionString() != nullptr
            ? processInfo->operatingSystemVersionString()->utf8String()
            : "";
    const uint64_t osBuildHash = Hashing::Fnv1a64(std::string_view(osVerStr));

    // Bump cache filename prefix to v2 so pre-fix archives holding fragmentless/mesh pipelines
    // are bypassed cleanly.
    const std::string fileName = std::format("metal_pso_cache_v2_{}_os{}_{}_{}_{:08x}_{:016x}.metallib", archToken,
                                             static_cast<long long>(osVer.majorVersion),
                                             static_cast<long long>(osVer.minorVersion),
                                             static_cast<long long>(osVer.patchVersion),
                                             static_cast<uint32_t>(osBuildHash), optionsHash);
    return cacheDirectory / fileName;
}

} // namespace

bool MetalShippedPipelines::InitializeDevCache(MTL::Device* device, const std::filesystem::path& cacheDirectory,
                                               uint64_t optionsHash)
{
    if (device == nullptr || cacheDirectory.empty())
        return false;

    const NS::SharedPtr<NS::AutoreleasePool> autoreleasePool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
    std::error_code ec;
    std::filesystem::create_directories(cacheDirectory, ec);
    if (ec)
    {
        Logger::Log::Warning("MetalDevPipelineCache: cannot create cache directory '{}': {}; staying in memory",
                             cacheDirectory.string(), ec.message());
        return false;
    }

    const std::filesystem::path cachePath = BuildDevCacheFilePath(device, cacheDirectory, optionsHash);
    NS::Error* loadError = nullptr;
    auto archive = OpenBinaryArchive(device, {}, &loadError);
    if (!archive)
    {
        Logger::Log::Warning(
            "MetalDevPipelineCache: failed to create binary archive: {}",
            loadError != nullptr ? loadError->localizedDescription()->utf8String() : "unknown error");
        return false;
    }

    // Mixing a saved vertex stage and a new fragment in the same writer can cause
    // serialization to fail. Search immutable batches and append to an empty writer.
    decltype(m_SavedDevArchives) saved;
    auto oldest = std::filesystem::file_time_type::max();
    size_t next = 1;
    size_t available = kDevArchiveCount;
    for (size_t i = 0; i < saved.size(); ++i)
    {
        const auto path = DevArchivePath(cachePath, i);
        if (std::filesystem::is_regular_file(path, ec))
        {
            loadError = nullptr;
            saved[i] = OpenBinaryArchive(device, path, &loadError);
            if (!saved[i])
                Logger::Log::Warning("MetalDevPipelineCache: cannot load '{}': {}", path.string(),
                                     loadError ? loadError->localizedDescription()->utf8String() : "unknown error");
        }
        if (!saved[i])
        {
            if (available == kDevArchiveCount)
                available = i;
        }
        else if (i != 0)
        {
            const auto time = std::filesystem::last_write_time(path, ec);
            if (!ec && time < oldest)
            {
                oldest = time;
                next = i;
            }
        }
    }
    const bool existingFile = saved[0].get() != nullptr;
    {
        std::unique_lock<std::shared_mutex> lock(m_DevArchiveMutex);
        m_DevFlushGroup = dispatch_group_create();
        m_DevArchivePath = cachePath;
        m_SavedDevArchives = std::move(saved);
        m_NextDevArchive = available < kDevArchiveCount ? available : next;
        m_DevArchive = std::move(archive);
        const auto now = std::chrono::steady_clock::now();
        m_LastDevFlushTime = now;
        m_LastDevMissTime = now;
        m_DirtyDevPipelines.store(0, std::memory_order_release);
        m_DevCacheEnabled.store(true, std::memory_order_release);
    }

    Logger::Log::Info("MetalDevPipelineCache: {} '{}'", existingFile ? "loaded" : "initialized", cachePath.string());
    return true;
}

bool MetalShippedPipelines::FlushDevCache()
{
    if (!m_DevCacheEnabled.load(std::memory_order_acquire))
        return false;

    const NS::SharedPtr<NS::AutoreleasePool> autoreleasePool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
    std::unique_lock saveLock(m_DevSaveMutex);
    std::unique_lock<std::shared_mutex> lock(m_DevArchiveMutex);
    if (!m_DevArchive || m_DevArchivePath.empty())
        return false;

    if (m_DirtyDevPipelines.load(std::memory_order_acquire) == 0)
        return true;

    std::error_code dirEc;
    std::filesystem::create_directories(m_DevArchivePath.parent_path(), dirEc);

    NS::Error* createError = nullptr;
    auto writer = OpenBinaryArchive(m_DevArchive->device(), {}, &createError);
    if (!writer)
    {
        m_LastDevFlushTime = m_LastDevMissTime = std::chrono::steady_clock::now();
        Logger::Log::Warning("MetalDevPipelineCache: failed to create the next writer: {}",
                             createError ? createError->localizedDescription()->utf8String() : "unknown error");
        return false;
    }
    const auto destination = DevArchivePath(m_DevArchivePath, m_NextDevArchive);
    std::filesystem::path tempPath = destination;
    static std::atomic<uint64_t> s_NextTempFile{0};
    tempPath += std::format(".{}.{}.tmp", getpid(), s_NextTempFile.fetch_add(1, std::memory_order_relaxed));

    // Never mutate a batch after serialization, even if publishing the file fails.
    auto batch = std::exchange(m_DevArchive, std::move(writer));
    const uint32_t dirtySnapshot = m_DirtyDevPipelines.exchange(0, std::memory_order_acq_rel);
    NS::Error* saveError = nullptr;
    const bool serialized = batch->serializeToURL(
        NS::URL::fileURLWithPath(NS::String::string(tempPath.c_str(), NS::UTF8StringEncoding)), &saveError);
    if (!serialized)
    {
        std::error_code removeEc;
        std::filesystem::remove(tempPath, removeEc);
        const char* reason = saveError != nullptr ? saveError->localizedDescription()->utf8String() : "unknown error";
        const auto now = std::chrono::steady_clock::now();
        m_LastDevFlushTime = now;
        m_LastDevMissTime = now;
        Logger::Log::Warning(
            "MetalDevPipelineCache: serializeToURL failed for '{}': {}", tempPath.string(), reason);
        return false;
    }

    std::error_code renameEc;
    std::filesystem::rename(tempPath, destination, renameEc);
    if (renameEc)
    {
        std::error_code removeEc;
        std::filesystem::remove(tempPath, removeEc);
        m_LastDevFlushTime = m_LastDevMissTime = std::chrono::steady_clock::now();
        Logger::Log::Warning("MetalDevPipelineCache: atomic publish failed ({} -> {}): {}", tempPath.string(),
                             destination.string(), renameEc.message());
        return false;
    }

    m_SavedDevArchives[m_NextDevArchive] = std::move(batch);
    if (++m_NextDevArchive == kDevArchiveCount)
        m_NextDevArchive = 1;
    for (size_t i = 1; i < kDevArchiveCount; ++i)
    {
        if (!m_SavedDevArchives[i])
        {
            m_NextDevArchive = i;
            break;
        }
    }
    m_LastDevFlushTime = std::chrono::steady_clock::now();
    m_DevFlushCount.fetch_add(1, std::memory_order_relaxed);
    Logger::Log::Info("MetalDevPipelineCache: flushed {} new pipeline(s) to '{}'", dirtySnapshot,
                      destination.string());
    return true;
}

bool MetalShippedPipelines::MaybeFlushDevCache(dispatch_queue_t queue,
                                               std::chrono::steady_clock::time_point now,
                                               std::chrono::milliseconds settleDelay,
                                               std::chrono::milliseconds periodicInterval)
{
    if (!m_DevCacheEnabled.load(std::memory_order_acquire) ||
        m_DirtyDevPipelines.load(std::memory_order_acquire) == 0)
    {
        return false;
    }

    // A frame must never queue behind archive lookup, recording, or the previous write.
    std::unique_lock lock(m_DevArchiveMutex, std::defer_lock);
    if (!queue)
        lock.lock();
    else if (!lock.try_lock())
        return false;
    if (!m_DevFlushGroup || dispatch_group_wait(m_DevFlushGroup, DISPATCH_TIME_NOW) != 0 ||
        m_DirtyDevPipelines.load(std::memory_order_acquire) == 0)
        return false;

    const bool settled = now >= m_LastDevMissTime && (now - m_LastDevMissTime) >= settleDelay;
    const bool periodicDue = now >= m_LastDevFlushTime && (now - m_LastDevFlushTime) >= periodicInterval;
    if (!settled && !periodicDue)
        return false;

    if (!queue)
    {
        lock.unlock();
        return FlushDevCache();
    }

    // Enter the group under the same lock that closes it at shutdown. FlushDevCache owns
    // an autorelease pool and holds the archive exclusively through serialization and rename.
    dispatch_group_async_f(m_DevFlushGroup, queue, this, [](void* context) {
        (void)static_cast<MetalShippedPipelines*>(context)->FlushDevCache();
    });
    return true;
}

void MetalShippedPipelines::ShutdownDevCache()
{
    dispatch_group_t group;
    {
        std::unique_lock lock(m_DevArchiveMutex);
        group = std::exchange(m_DevFlushGroup, nullptr);
    }
    // A queued write still needs the archive lock. Drain outside it, then persist any later misses.
    if (group)
    {
        (void)dispatch_group_wait(group, DISPATCH_TIME_FOREVER);
        dispatch_release(group);
    }
    if (m_DevCacheEnabled.load(std::memory_order_acquire) &&
        m_DirtyDevPipelines.load(std::memory_order_acquire) > 0)
    {
        (void)FlushDevCache();
    }
    m_DevCacheEnabled.store(false, std::memory_order_release);
    {
        std::unique_lock<std::shared_mutex> lock(m_DevArchiveMutex);
        m_DevArchive.reset();
        m_SavedDevArchives = {};
        m_DevArchivePath.clear();
    }
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_Archive.reset();
        m_ArchivePath.clear();
    }
}

std::filesystem::path MetalShippedPipelines::GetDevCachePath() const
{
    std::shared_lock<std::shared_mutex> lock(m_DevArchiveMutex);
    return m_DevArchivePath;
}

MTL::RenderPipelineState* MetalShippedPipelines::NewRenderPipelineState(MTL::Device* device,
                                                                        const std::filesystem::path& archive,
                                                                        MTL::RenderPipelineDescriptor* descriptor,
                                                                        NS::Error** error)
{
    return NewState<MTL::RenderPipelineState>(device, archive, descriptor, error);
}

MTL::RenderPipelineState* MetalShippedPipelines::NewRenderPipelineState(MTL::Device* device,
                                                                        const std::filesystem::path& archive,
                                                                        MTL::MeshRenderPipelineDescriptor* descriptor,
                                                                        NS::Error** error)
{
    return NewState<MTL::RenderPipelineState>(device, archive, descriptor, error);
}

MTL::ComputePipelineState* MetalShippedPipelines::NewComputePipelineState(MTL::Device* device,
                                                                          const std::filesystem::path& archive,
                                                                          MTL::ComputePipelineDescriptor* descriptor,
                                                                          NS::Error** error, bool& archived)
{
    archived = false;
    return NewState<MTL::ComputePipelineState>(device, archive, descriptor, error, &archived);
}

MetalShippedPipelines::Counts MetalShippedPipelines::GetCounts() const
{
    return {m_Archived.load(std::memory_order_relaxed), m_DevArchived.load(std::memory_order_relaxed),
            m_Compiled.load(std::memory_order_relaxed)};
}

template <typename Descriptor>
void MetalShippedPipelines::RecordIntoDevArchive(Descriptor* descriptor)
{
    std::shared_lock saveLock(m_DevSaveMutex, std::try_to_lock);
    if (!saveLock.owns_lock())
        return;
    std::unique_lock<std::shared_mutex> lock(m_DevArchiveMutex);
    if (!m_DevArchive)
        return;
    NS::Error* addError = nullptr;
    if (AddToBinaryArchive(m_DevArchive.get(), descriptor, &addError))
    {
        m_LastDevMissTime = std::chrono::steady_clock::now();
        m_DirtyDevPipelines.fetch_add(1, std::memory_order_release);
    }
    else if (addError != nullptr)
    {
        Logger::Log::Debug("MetalDevPipelineCache: skipped archiving pipeline: {}",
                           addError->localizedDescription()->utf8String());
    }
}

template <typename State, typename Descriptor>
State* MetalShippedPipelines::NewState(MTL::Device* device, const std::filesystem::path& archive,
                                       Descriptor* descriptor, NS::Error** error, bool* archived)
{
    if (const NS::SharedPtr<MTL::BinaryArchive> loaded = Acquire(device, archive))
    {
        descriptor->setBinaryArchives(NS::Array::array(loaded.get()));
        // A miss returns at once; the pipeline then checks the dev cache or compiles.
        NS::Error* missError = nullptr;
        if (State* state = NewDeviceState(device, descriptor, MTL::PipelineOptionFailOnBinaryArchiveMiss, &missError))
        {
            if (archived)
                *archived = true;
            m_Archived.fetch_add(1, std::memory_order_relaxed);
            return state;
        }
        descriptor->setBinaryArchives(nullptr);
    }

    const bool devEnabled = m_DevCacheEnabled.load(std::memory_order_acquire) && CanUseDevArchive(descriptor);
    if (devEnabled)
    {
        // A cache miss is cheaper than waiting for disk I/O on the calling thread.
        std::shared_lock saveLock(m_DevSaveMutex, std::try_to_lock);
        std::shared_lock readLock(m_DevArchiveMutex, std::defer_lock);
        if (saveLock.owns_lock())
            readLock.lock();
        if (readLock.owns_lock() && m_DevArchive)
        {
            std::array<const NS::Object*, kDevArchiveCount + 1> archives{};
            size_t count = 0;
            for (const auto& saved : m_SavedDevArchives)
                if (saved)
                    archives[count++] = saved.get();
            archives[count++] = m_DevArchive.get();
            descriptor->setBinaryArchives(NS::Array::array(archives.data(), count));
            NS::Error* missError = nullptr;
            if (State* state =
                    NewDeviceState(device, descriptor, MTL::PipelineOptionFailOnBinaryArchiveMiss, &missError))
            {
                descriptor->setBinaryArchives(nullptr);
                m_DevArchived.fetch_add(1, std::memory_order_relaxed);
                return state;
            }
            descriptor->setBinaryArchives(nullptr);
        }
    }

    m_Compiled.fetch_add(1, std::memory_order_relaxed);
    State* state = NewDeviceState(device, descriptor, MTL::PipelineOptionNone, error);
    if (state != nullptr && devEnabled)
    {
        RecordIntoDevArchive(descriptor);
    }
    return state;
}

NS::SharedPtr<MTL::BinaryArchive> MetalShippedPipelines::Acquire(MTL::Device* device,
                                                                 const std::filesystem::path& archive)
{
    // Pipelines without shipped stages skip the archive without evicting it for other workers.
    if (archive.empty())
        return {};
    std::lock_guard lock(m_Mutex);
    if (archive == m_ArchivePath)
        return m_Archive;
    m_ArchivePath = archive;
    m_Archive.reset();
    std::error_code ec;
    if (!std::filesystem::is_regular_file(archive, ec))
        return m_Archive;
    NS::Error* loadError = nullptr;
    m_Archive = OpenBinaryArchive(device, archive, &loadError);
    if (!m_Archive)
        Logger::Log::Warning("MetalShippedPipelines: cannot load '{}', every pipeline compiles at run time: {}",
                             archive.string(),
                             loadError != nullptr ? loadError->localizedDescription()->utf8String() : "unknown error");
    return m_Archive;
}

} // namespace GameEngine::Rendering
