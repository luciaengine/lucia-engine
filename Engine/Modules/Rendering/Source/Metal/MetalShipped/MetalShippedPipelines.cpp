#include "MetalShippedPipelines.h"

#include "Logger/Logger.h"

#include <Metal/Metal.hpp>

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

} // namespace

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
    return {m_Archived.load(std::memory_order_relaxed), m_Compiled.load(std::memory_order_relaxed)};
}

template <typename State, typename Descriptor>
State* MetalShippedPipelines::NewState(MTL::Device* device, const std::filesystem::path& archive,
                                       Descriptor* descriptor, NS::Error** error)
{
    if (const NS::SharedPtr<MTL::BinaryArchive> loaded = Acquire(device, archive))
    {
        descriptor->setBinaryArchives(NS::Array::array(loaded.get()));
        // A miss returns at once; the pipeline then compiles as it does without an archive.
        NS::Error* missError = nullptr;
        if (State* state = NewDeviceState(device, descriptor, MTL::PipelineOptionFailOnBinaryArchiveMiss, &missError))
        {
            m_Archived.fetch_add(1, std::memory_order_relaxed);
            return state;
        }
        descriptor->setBinaryArchives(nullptr);
    }
    m_Compiled.fetch_add(1, std::memory_order_relaxed);
    return NewDeviceState(device, descriptor, MTL::PipelineOptionNone, error);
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
