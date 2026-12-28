#pragma once

#include <Foundation/NSSharedPtr.hpp>
#include <dispatch/dispatch.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <shared_mutex>

namespace NS
{
class Error;
} // namespace NS

namespace MTL
{
class BinaryArchive;
class ComputePipelineDescriptor;
class ComputePipelineState;
class Device;
class MeshRenderPipelineDescriptor;
class RenderPipelineDescriptor;
class RenderPipelineState;
} // namespace MTL

namespace GameEngine::Rendering
{

// The pipelines an export compiled offline for every Apple GPU (kMetalPipelineArchiveFileName),
// plus an optional persistent development binary archive cache keyed by GPU architecture, OS
// version, and Metal compile options so Editor/Player restarts skip PSO recompilation.
// Thread-safe: pipeline builds run concurrently on job workers.
class MetalShippedPipelines
{
public:
    // The pipelines that came from the shipped archive, from the persistent dev cache, and those compiled.
    struct Counts
    {
        uint32_t Archived = 0;
        uint32_t DevArchived = 0;
        uint32_t Compiled = 0;
    };

    // Initializes a persistent read-write MTLBinaryArchive under @p cacheDirectory, keyed by the
    // GPU architecture, macOS version/build, and @p optionsHash. Safe when @p cacheDirectory is
    // empty (leaves the dev cache disabled) or holds a corrupt/incompatible file (starts fresh).
    bool InitializeDevCache(MTL::Device* device, const std::filesystem::path& cacheDirectory, uint64_t optionsHash);

    // Atomically serializes the dev binary archive to disk when dirty.
    bool FlushDevCache();

    // Flushes the dev binary archive once compilation settles (settleDelay since last miss) or
    // periodicInterval has elapsed since the last flush. Fast no-op when clean or disabled.
    // With a queue, true means one write was submitted. A null queue writes synchronously.
    bool MaybeFlushDevCache(
        dispatch_queue_t queue,
        std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now(),
        std::chrono::milliseconds settleDelay = std::chrono::milliseconds(5000),
        std::chrono::milliseconds periodicInterval = std::chrono::milliseconds(60000));

    // Flushes any dirty dev pipelines and releases all held binary archives before device teardown.
    void ShutdownDevCache();

    std::filesystem::path GetDevCachePath() const;
    uint32_t GetDevFlushCount() const { return m_DevFlushCount.load(std::memory_order_relaxed); }
    uint32_t GetDevDirtyCount() const { return m_DirtyDevPipelines.load(std::memory_order_acquire); }

    // The pipeline of @p descriptor, from @p archive (or the dev cache) when held. Null, with
    // @p error set, when the pipeline does not compile.
    MTL::RenderPipelineState* NewRenderPipelineState(MTL::Device* device, const std::filesystem::path& archive,
                                                     MTL::RenderPipelineDescriptor* descriptor, NS::Error** error);
    MTL::RenderPipelineState* NewRenderPipelineState(MTL::Device* device, const std::filesystem::path& archive,
                                                     MTL::MeshRenderPipelineDescriptor* descriptor, NS::Error** error);
    MTL::ComputePipelineState* NewComputePipelineState(MTL::Device* device, const std::filesystem::path& archive,
                                                       MTL::ComputePipelineDescriptor* descriptor, NS::Error** error,
                                                       bool& archived);

    Counts GetCounts() const;

private:
    NS::SharedPtr<MTL::BinaryArchive> Acquire(MTL::Device* device, const std::filesystem::path& archive);

    template <typename State, typename Descriptor>
    State* NewState(MTL::Device* device, const std::filesystem::path& archive, Descriptor* descriptor,
                    NS::Error** error, bool* archived = nullptr);

    template <typename Descriptor>
    void RecordIntoDevArchive(Descriptor* descriptor);

    std::mutex m_Mutex;
    std::filesystem::path m_ArchivePath;
    NS::SharedPtr<MTL::BinaryArchive> m_Archive;

    // Archive clients may skip a save in progress, but must still serialize with each other.
    std::shared_mutex m_DevSaveMutex;
    mutable std::shared_mutex m_DevArchiveMutex;
    dispatch_group_t m_DevFlushGroup = nullptr; // guarded by m_DevArchiveMutex, drained before teardown
    std::filesystem::path m_DevArchivePath;
    // Keep the first startup batch and rotate later saves. Each writer is serialized once.
    static constexpr size_t kDevArchiveCount = 8;
    std::array<NS::SharedPtr<MTL::BinaryArchive>, kDevArchiveCount> m_SavedDevArchives;
    size_t m_NextDevArchive = 0;
    NS::SharedPtr<MTL::BinaryArchive> m_DevArchive;
    std::chrono::steady_clock::time_point m_LastDevMissTime{};
    std::chrono::steady_clock::time_point m_LastDevFlushTime{};
    std::atomic<bool> m_DevCacheEnabled{false};
    std::atomic<uint32_t> m_DirtyDevPipelines{0};
    std::atomic<uint32_t> m_DevFlushCount{0};

    std::atomic<uint32_t> m_Archived{0};
    std::atomic<uint32_t> m_DevArchived{0};
    std::atomic<uint32_t> m_Compiled{0};
};

} // namespace GameEngine::Rendering
