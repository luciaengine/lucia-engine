#pragma once

#include "Engine/Rendering/VirtualShadows/VirtualShadowPageCache.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Core/Handle.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Types/Types.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace GameEngine::Rendering
{
class CommandList;
class IDevice;
} // namespace GameEngine::Rendering

namespace GameEngine::Engine::Renderer
{

inline constexpr float kVsmSwDefaultMaxMeshletDiameterTexels = 24.0f;
inline constexpr float kVsmSwDefaultMaxTriangleSpanTexels = 64.0f;
inline constexpr uint32 kVsmSwWorkItemFlagTwoSided = 1u;
inline constexpr uint32 kVsmSwWorkItemFlagAlphaMasked = 2u;

inline constexpr uint32 PackVsmSwWorkItemFlags(bool twoSided, bool alphaMasked, uint32 materialIndex)
{
    return (twoSided ? kVsmSwWorkItemFlagTwoSided : 0u) |
           (alphaMasked ? kVsmSwWorkItemFlagAlphaMasked : 0u) |
           ((materialIndex & 0xFFFFu) << 16u);
}

struct alignas(16) VsmSwPageViewGPU
{
    Mathematics::Matrix4x4 viewProjRel = Mathematics::Matrix4x4::Identity();
    uint32 tileAndFlags[4] = {0u, 0u, 0u, 0u}; // x = physicalTile, y = pageSlot, z = depthClamp (!= 0), w = reserved
    Mathematics::Vector4 depthBias{0.0f, 0.0f, kVsmSwDefaultMaxTriangleSpanTexels, 0.0f}; // x = const, y = slope, z = maxSpan
};
static_assert(sizeof(VsmSwPageViewGPU) == 96, "VsmSwPageViewGPU must match std430");
static_assert(offsetof(VsmSwPageViewGPU, tileAndFlags) == 64, "VsmSwPageViewGPU::tileAndFlags offset drift");
static_assert(offsetof(VsmSwPageViewGPU, depthBias) == 80, "VsmSwPageViewGPU::depthBias offset drift");

struct alignas(16) VsmSwWorkItemGPU
{
    uint32 instanceIndex = 0u;
    uint32 clusterIndex = 0u;
    uint32 pageSlot = 0u;
    uint32 flags = 0u;
};
static_assert(sizeof(VsmSwWorkItemGPU) == 16, "VsmSwWorkItemGPU must match std430");

struct alignas(16) VsmSwDispatchStateGPU
{
    uint32 itemCount = 0u;
    uint32 capacity = 0u;
    uint32 pageSlotCount = 0u;
    uint32 reserved = 0u;
};
static_assert(sizeof(VsmSwDispatchStateGPU) == 16, "VsmSwDispatchStateGPU must match std430");

inline constexpr uint32 kVsmSwPcFlagBindless = 0x80000000u;
inline constexpr uint32 kVsmSwPcMaterialCountMask = 0x7FFFFFFFu;

struct alignas(16) VsmSwRasterPushConstants
{
    uint32 pageTexels = kVirtualShadowPageTexels;
    uint32 maxWorkItems = 0u;
    uint32 materialCountAndFlags = 1u; // bits 0..30 = materialCount, bit 31 = useBindless
    uint32 voxelBrickCount = 0u;
};
static_assert(sizeof(VsmSwRasterPushConstants) == 16, "VsmSwRasterPushConstants must be 16 bytes");

struct alignas(16) VsmSwMergePushConstants
{
    uint32 pageSlot = 0u;
    uint32 pageTexels = kVirtualShadowPageTexels;
    uint32 pad0 = 0u;
    uint32 pad1 = 0u;
};
static_assert(sizeof(VsmSwMergePushConstants) == 16, "VsmSwMergePushConstants must be 16 bytes");

struct VsmSwBufferSlice
{
    Rendering::BufferHandle buffer{};
    uint64 offset = 0u;
    uint64 size = 0u;
};

struct VsmSwRasterBindings
{
    VsmSwBufferSlice pageViews{};
    VsmSwBufferSlice instances{};
    VsmSwBufferSlice clusters{};
    VsmSwBufferSlice vertices{};
    VsmSwBufferSlice indices{};
    VsmSwBufferSlice workItems{};
    VsmSwBufferSlice dispatchState{};
    VsmSwBufferSlice depthScratch{};
    VsmSwBufferSlice materials{};
    uint32 materialCount = 1u;
    VsmSwBufferSlice voxelBricks{};
    uint32 voxelBrickCount = 0u;
    Rendering::DescriptorSetHandle bindlessSet{};
};

struct VsmSwMergeBindings
{
    VsmSwBufferSlice depthScratch{};
};

struct VsmSwPageSlotTarget
{
    uint32 physicalTile = 0u;
    uint32 pageSlot = 0u;
};

struct VsmSwRenderGraphInputs
{
    Rendering::RenderGraph::RGBuffer pageViews{};
    Rendering::RenderGraph::RGBuffer instances{};
    Rendering::RenderGraph::RGBuffer clusters{};
    Rendering::RenderGraph::RGBuffer vertices{};
    Rendering::RenderGraph::RGBuffer indices{};
    Rendering::RenderGraph::RGBuffer workItems{};
    Rendering::RenderGraph::RGBuffer dispatchState{};
    Rendering::RenderGraph::RGBuffer depthScratch{};
    Rendering::RenderGraph::RGBuffer materials{};
    uint32 materialCount = 1u;
    Rendering::RenderGraph::RGBuffer voxelBricks{};
    uint32 voxelBrickCount = 0u;
    Rendering::DescriptorSetHandle bindlessSet{};
    uint32 workItemCount = 0u;
    uint32 pageTexels = kVirtualShadowPageTexels;
    std::span<const VsmSwPageSlotTarget> pageSlots{};
};

/// Returns true iff an opaque, non-alpha-tested, non-deformed meshlet fits within the compute SW raster threshold.
bool ClassifyMeshletForVsmSoftwareRaster(
    float projectedDiameterTexels, bool opaque, bool alphaTested, bool deformed,
    float maxDiameterTexels = kVsmSwDefaultMaxMeshletDiameterTexels);

/// Returns true iff an opaque or alpha-masked ClusterLOD meshlet (static or deformed) fits within the VSM SW raster threshold.
bool ClassifyClusterLODForVsmSoftwareRaster(
    float projectedDiameterTexels, bool opaqueOrAlphaMasked,
    float maxDiameterTexels = kVsmSwDefaultMaxTriangleSpanTexels);

/// Builds a std430 VsmSwPageViewGPU record from a render-origin relative light projection.
VsmSwPageViewGPU MakeVsmSwPageView(const Mathematics::Matrix4x4& viewProjRel, uint32 physicalTile, uint32 pageSlot,
                                   bool depthClamp, float constantBias = 0.0f, float slopeBias = 0.0f,
                                   float maxSpanTexels = kVsmSwDefaultMaxTriangleSpanTexels);

class VirtualShadowSoftwareRasterizer
{
  public:
    VirtualShadowSoftwareRasterizer() = default;
    ~VirtualShadowSoftwareRasterizer();

    VirtualShadowSoftwareRasterizer(const VirtualShadowSoftwareRasterizer&) = delete;
    VirtualShadowSoftwareRasterizer& operator=(const VirtualShadowSoftwareRasterizer&) = delete;

    bool Initialize(Rendering::IDevice& device);
    void Shutdown();
    void RequestPipelinesAhead() const;

    bool IsInitialized() const { return m_Initialized; }

    void RecordRasterize(Rendering::CommandList& cmd, const VsmSwRasterBindings& bindings, uint32 workItemCount,
                         uint32 pageTexels = kVirtualShadowPageTexels);

    void RecordMerge(Rendering::CommandList& cmd, const VsmSwMergeBindings& bindings, uint32 pageSlot,
                     uint32 pageTexels = kVirtualShadowPageTexels);

    Rendering::ComputePipelineId RasterPipelineId() const { return m_RasterPipeId; }
    Rendering::ComputePipelineId RasterBindlessPipelineId() const { return m_RasterBindlessPipeId; }
    Rendering::GraphicsPipelineId MergePipelineId() const { return m_MergePipeId; }
    bool SupportsBindless() const { return m_RasterBindlessPipeId.IsValid(); }

  private:
    Rendering::IDevice* m_Device = nullptr;
    Rendering::DescriptorSetLayoutDesc m_RasterLayout{};
    Rendering::DescriptorSetLayoutDesc m_MergeLayout{};
    Rendering::ComputePipelineId m_RasterPipeId{};
    Rendering::ComputePipelineId m_RasterBindlessPipeId{};
    Rendering::GraphicsPipelineId m_MergePipeId{};
    Rendering::BufferHandle m_FallbackMaterials{};
    bool m_Initialized = false;
};

} // namespace GameEngine::Engine::Renderer
