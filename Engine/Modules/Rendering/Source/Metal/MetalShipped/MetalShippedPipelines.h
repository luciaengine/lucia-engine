#pragma once

#include <Foundation/NSSharedPtr.hpp>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <mutex>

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

// The pipelines an export compiled offline for every Apple GPU (kMetalPipelineArchiveFileName). A pipeline
// whose descriptor the archive holds loads its GPU code from it; any other pipeline compiles as without the
// archive. The archive loads at first use and stays until its path changes. Thread-safe: pipeline builds
// run on job workers.
class MetalShippedPipelines
{
public:
    // The pipelines that came from the archive and the pipelines that compiled.
    struct Counts
    {
        uint32_t Archived = 0;
        uint32_t Compiled = 0;
    };

    // The pipeline of @p descriptor, from @p archive when it holds it. Null, with @p error set, when the
    // pipeline does not compile. An empty @p archive or a file Metal cannot load compiles every pipeline.
    MTL::RenderPipelineState* NewRenderPipelineState(MTL::Device* device, const std::filesystem::path& archive,
                                                     MTL::RenderPipelineDescriptor* descriptor, NS::Error** error);
    MTL::RenderPipelineState* NewRenderPipelineState(MTL::Device* device, const std::filesystem::path& archive,
                                                     MTL::MeshRenderPipelineDescriptor* descriptor, NS::Error** error);
    MTL::ComputePipelineState* NewComputePipelineState(MTL::Device* device, const std::filesystem::path& archive,
                                                       MTL::ComputePipelineDescriptor* descriptor, NS::Error** error);

    Counts GetCounts() const;

private:
    NS::SharedPtr<MTL::BinaryArchive> Acquire(MTL::Device* device, const std::filesystem::path& archive);

    template <typename State, typename Descriptor>
    State* NewState(MTL::Device* device, const std::filesystem::path& archive, Descriptor* descriptor,
                    NS::Error** error);

    std::mutex m_Mutex;
    std::filesystem::path m_ArchivePath;
    NS::SharedPtr<MTL::BinaryArchive> m_Archive;
    std::atomic<uint32_t> m_Archived{0};
    std::atomic<uint32_t> m_Compiled{0};
};

} // namespace GameEngine::Rendering
