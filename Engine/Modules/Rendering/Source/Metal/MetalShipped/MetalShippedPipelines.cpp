#include "MetalShippedPipelines.h"

#include "Logger/Logger.h"
#include "Types/Fnv1a.h"

#include <Metal/Metal.hpp>

#include <cctype>
#include <cstring>
#include <format>
#include <string>
#include <unistd.h>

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
    MTL::BinaryArchiveDescriptor* descriptor = MTL::BinaryArchiveDescriptor::alloc()->init();
    const bool existingFile = std::filesystem::is_regular_file(cachePath, ec) && !ec;
    if (existingFile)
    {
        descriptor->setUrl(NS::URL::fileURLWithPath(NS::String::string(cachePath.c_str(), NS::UTF8StringEncoding)));
    }

    NS::Error* loadError = nullptr;
    NS::SharedPtr<MTL::BinaryArchive> archive = NS::TransferPtr(device->newBinaryArchive(descriptor, &loadError));
    if (!archive && existingFile)
    {
        Logger::Log::Warning(
            "MetalDevPipelineCache: cannot load '{}', starting a fresh archive: {}", cachePath.string(),
            loadError != nullptr ? loadError->localizedDescription()->utf8String() : "unknown error");
        descriptor->setUrl(nullptr);
        loadError = nullptr;
        archive = NS::TransferPtr(device->newBinaryArchive(descriptor, &loadError));
    }
    descriptor->release();

    if (!archive)
    {
        Logger::Log::Warning(
            "MetalDevPipelineCache: failed to create binary archive: {}",
            loadError != nullptr ? loadError->localizedDescription()->utf8String() : "unknown error");
        return false;
    }

    {
        std::unique_lock<std::shared_mutex> lock(m_DevArchiveMutex);
        m_DevArchivePath = cachePath;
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
    std::unique_lock<std::shared_mutex> lock(m_DevArchiveMutex);
    if (!m_DevArchive || m_DevArchivePath.empty())
        return false;

    const uint32_t dirtySnapshot = m_DirtyDevPipelines.load(std::memory_order_acquire);
    if (dirtySnapshot == 0)
        return true;

    std::error_code dirEc;
    std::filesystem::create_directories(m_DevArchivePath.parent_path(), dirEc);

    std::filesystem::path tempPath = m_DevArchivePath;
    tempPath += "." + std::to_string(static_cast<unsigned long>(getpid())) + ".tmp";

    NS::Error* saveError = nullptr;
    const bool serialized = m_DevArchive->serializeToURL(
        NS::URL::fileURLWithPath(NS::String::string(tempPath.c_str(), NS::UTF8StringEncoding)), &saveError);
    if (!serialized)
    {
        std::error_code removeEc;
        std::filesystem::remove(tempPath, removeEc);
        const char* reason = saveError != nullptr ? saveError->localizedDescription()->utf8String() : "unknown error";
        const auto now = std::chrono::steady_clock::now();
        m_LastDevFlushTime = now;
        m_LastDevMissTime = now;
        if (reason != nullptr && std::strstr(reason, "Nothing to serialize") != nullptr)
        {
            m_DirtyDevPipelines.store(0, std::memory_order_release);
        }
        else
        {
            // Back off to avoid hammering Metal's archiver every frame after a pipeline error.
            m_DirtyDevPipelines.fetch_sub(dirtySnapshot, std::memory_order_acq_rel);
        }
        Logger::Log::Warning(
            "MetalDevPipelineCache: serializeToURL failed for '{}': {}", tempPath.string(), reason);
        return false;
    }

    std::error_code renameEc;
    std::filesystem::rename(tempPath, m_DevArchivePath, renameEc);
    if (renameEc)
    {
        std::error_code removeEc;
        std::filesystem::remove(tempPath, removeEc);
        Logger::Log::Warning("MetalDevPipelineCache: atomic publish failed ({} -> {}): {}", tempPath.string(),
                             m_DevArchivePath.string(), renameEc.message());
        return false;
    }

    m_DirtyDevPipelines.fetch_sub(dirtySnapshot, std::memory_order_acq_rel);
    m_LastDevFlushTime = std::chrono::steady_clock::now();
    m_DevFlushCount.fetch_add(1, std::memory_order_relaxed);
    Logger::Log::Info("MetalDevPipelineCache: flushed {} new pipeline(s) to '{}'", dirtySnapshot,
                      m_DevArchivePath.string());
    return true;
}

bool MetalShippedPipelines::MaybeFlushDevCache(std::chrono::steady_clock::time_point now,
                                               std::chrono::milliseconds settleDelay,
                                               std::chrono::milliseconds periodicInterval)
{
    if (!m_DevCacheEnabled.load(std::memory_order_acquire) ||
        m_DirtyDevPipelines.load(std::memory_order_acquire) == 0)
    {
        return false;
    }

    std::chrono::steady_clock::time_point lastMissTime{};
    std::chrono::steady_clock::time_point lastFlushTime{};
    {
        std::shared_lock<std::shared_mutex> lock(m_DevArchiveMutex);
        lastMissTime = m_LastDevMissTime;
        lastFlushTime = m_LastDevFlushTime;
    }

    const bool settled = now >= lastMissTime && (now - lastMissTime) >= settleDelay;
    const bool periodicDue = now >= lastFlushTime && (now - lastFlushTime) >= periodicInterval;
    if (!settled && !periodicDue)
        return false;

    return FlushDevCache();
}

void MetalShippedPipelines::ShutdownDevCache()
{
    if (m_DevCacheEnabled.load(std::memory_order_acquire) &&
        m_DirtyDevPipelines.load(std::memory_order_acquire) > 0)
    {
        (void)FlushDevCache();
    }
    m_DevCacheEnabled.store(false, std::memory_order_release);
    {
        std::unique_lock<std::shared_mutex> lock(m_DevArchiveMutex);
        m_DevArchive.reset();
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
                                                                          NS::Error** error)
{
    return NewState<MTL::ComputePipelineState>(device, archive, descriptor, error);
}

MetalShippedPipelines::Counts MetalShippedPipelines::GetCounts() const
{
    return {m_Archived.load(std::memory_order_relaxed), m_DevArchived.load(std::memory_order_relaxed),
            m_Compiled.load(std::memory_order_relaxed)};
}

template <typename Descriptor>
void MetalShippedPipelines::RecordIntoDevArchive(Descriptor* descriptor)
{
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
                                       Descriptor* descriptor, NS::Error** error)
{
    if (const NS::SharedPtr<MTL::BinaryArchive> loaded = Acquire(device, archive))
    {
        descriptor->setBinaryArchives(NS::Array::array(loaded.get()));
        // A miss returns at once; the pipeline then checks the dev cache or compiles.
        NS::Error* missError = nullptr;
        if (State* state = NewDeviceState(device, descriptor, MTL::PipelineOptionFailOnBinaryArchiveMiss, &missError))
        {
            m_Archived.fetch_add(1, std::memory_order_relaxed);
            return state;
        }
        descriptor->setBinaryArchives(nullptr);
    }

    const bool devEnabled = m_DevCacheEnabled.load(std::memory_order_acquire) && CanUseDevArchive(descriptor);
    if (devEnabled)
    {
        std::shared_lock<std::shared_mutex> readLock(m_DevArchiveMutex);
        if (m_DevArchive)
        {
            descriptor->setBinaryArchives(NS::Array::array(m_DevArchive.get()));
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
    std::lock_guard lock(m_Mutex);
    if (archive == m_ArchivePath)
        return m_Archive;
    m_ArchivePath = archive;
    m_Archive.reset();
    std::error_code ec;
    if (archive.empty() || !std::filesystem::is_regular_file(archive, ec))
        return m_Archive;
    MTL::BinaryArchiveDescriptor* descriptor = MTL::BinaryArchiveDescriptor::alloc()->init();
    descriptor->setUrl(NS::URL::fileURLWithPath(NS::String::string(archive.c_str(), NS::UTF8StringEncoding)));
    NS::Error* loadError = nullptr;
    m_Archive = NS::TransferPtr(device->newBinaryArchive(descriptor, &loadError));
    descriptor->release();
    if (!m_Archive)
        Logger::Log::Warning("MetalShippedPipelines: cannot load '{}', every pipeline compiles at run time: {}",
                             archive.string(),
                             loadError != nullptr ? loadError->localizedDescription()->utf8String() : "unknown error");
    return m_Archive;
}

} // namespace GameEngine::Rendering
