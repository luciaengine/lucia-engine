#pragma once

// GPU compute finish for a far form's bake: resolves each supersampled strip capture on compute, dilates each
// frame tile via Jump-Flood, builds the coverage-weighted mipmap pyramid, and block-compresses BC7/BC5/BC4
// atlases on Vulkan and Metal with CPU FarFormFinish retained as fallback.

#include "Assets/FarRepresentationCache.h"
#include "FarCapturePass.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Types/Types.h"

#include <array>
#include <memory>
#include <string>

namespace GameEngine::Rendering
{
class RGBufferReadbackTicket;
struct BufferReadbackResult;
} // namespace GameEngine::Rendering

namespace GameEngine::Engine::Renderer
{

/// Encoded atlas byte layout and async buffer readback tickets for one GPU finish submission.
struct FarGpuFinishTickets
{
    std::shared_ptr<Rendering::RGBufferReadbackTicket> Blocks;
    std::shared_ptr<Rendering::RGBufferReadbackTicket> Flags;
    Vector<uint32> Map0WordOffsets;
    Vector<uint32> Map1WordOffsets;
    Vector<uint32> Map2WordOffsets;
    Vector<uint32> Map3WordOffsets;
    Vector<uint32> Map0Bytes;
    Vector<uint32> Map1Bytes;
    Vector<uint32> Map2Bytes;
    Vector<uint32> Map3Bytes;
};

/// Owns the five compute pipelines and descriptor layouts used to resolve, dilate, mipmap, and block-encode
/// far-form atlases on the GPU.
class FarFormGpuFinish
{
  public:
    FarFormGpuFinish() = default;
    ~FarFormGpuFinish();

    FarFormGpuFinish(const FarFormGpuFinish&) = delete;
    FarFormGpuFinish& operator=(const FarFormGpuFinish&) = delete;

    /// Loads shader packages once for `device`; returns false if compute finish is unsupported or unavailable.
    bool IsAvailable(Rendering::IDevice* device);

    /// Requests compute pipelines ahead of time; returns true once all five kernels are warm on `device`.
    bool ArePipelinesReady(Rendering::IDevice* device);

    /// Declares the 2x2 strip resolve compute pass reading `targets` into persistent atlas/seed/flag resources.
    bool DeclareStripResolve(Rendering::RenderGraph::RGFrame& frame, const FarFormLayout& layout, uint32 row,
                             const FarCaptureTargets& targets);

    /// Declares JFA dilation, coverage-weighted mip generation, BC7/BC5/BC4 encode, and readbacks into `outTickets`.
    bool DeclareFinishEncode(Rendering::IDevice* device, Rendering::RenderGraph::RGFrame& frame,
                             const FarFormLayout& layout, FarGpuFinishTickets& outTickets);

    /// Unpacks completed GPU readback buffers into `outMaps` and `outEmptyFrames`, failing cleanly if all empty.
    static bool UnpackEncodedBlocks(const FarFormLayout& layout, const FarGpuFinishTickets& tickets,
                                    const Rendering::BufferReadbackResult& blocks,
                                    const Rendering::BufferReadbackResult& flags, FarFormMaps& outMaps,
                                    Vector<uint32>& outEmptyFrames, std::string& outError);

  private:
    struct Kernel
    {
        Rendering::ComputePipelineId Pipeline;
        Rendering::DescriptorSetLayoutDesc SetLayout;
        Vector<uint32> Bindings;
    };

    bool EnsureInitialized(Rendering::IDevice* device);
    void ResetDeviceResources();

    Rendering::IDevice* m_Device = nullptr;
    uint64_t m_DeviceRebuildGen = 0;
    bool m_InitAttempted = false;
    bool m_Available = false;
    Rendering::SamplerHandle m_PointSampler{};
    std::array<Kernel, 5> m_Kernels{};
};

} // namespace GameEngine::Engine::Renderer
