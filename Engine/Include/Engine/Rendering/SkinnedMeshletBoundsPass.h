#pragma once

#include "Assets/ClusterLOD/MeshletGeometry.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Types/Types.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>
#include <vector>

namespace GameEngine::Engine::Renderer
{

/// Maximum unique joint influences tracked per skinned meshlet cluster.
inline constexpr uint32 kSkinnedMeshletMaxBones = 32u;
/// Number of uvec4 words storing `kSkinnedMeshletMaxBones` packed joint indices in std430.
inline constexpr uint32 kSkinnedMeshletBoneIndexWords = kSkinnedMeshletMaxBones / 4u;

/// Per-meshlet rest bounds, LOD error, and dominant joint influences matching skinned_meshlet_bounds.comp.
struct alignas(16) SkinnedMeshletDescGPU
{
    Mathematics::Vector3 restMin{};
    uint32 boneCount = 0u;
    Mathematics::Vector3 restMax{};
    float paddingRadius = 0.0f;
    float baseLodError = 0.0f;
    uint32 _pad0 = 0u;
    uint32 _pad1 = 0u;
    uint32 _pad2 = 0u;
    // GPU std430 layout boundary: matches GLSL uvec4 boneIndices[8] (32 joint indices).
    std::array<uint32, kSkinnedMeshletMaxBones> boneIndices{};
};
static_assert(sizeof(SkinnedMeshletDescGPU) == 176, "SkinnedMeshletDescGPU must be 176 bytes");
static_assert(offsetof(SkinnedMeshletDescGPU, restMin) == 0);
static_assert(offsetof(SkinnedMeshletDescGPU, boneCount) == 12);
static_assert(offsetof(SkinnedMeshletDescGPU, restMax) == 16);
static_assert(offsetof(SkinnedMeshletDescGPU, paddingRadius) == 28);
static_assert(offsetof(SkinnedMeshletDescGPU, baseLodError) == 32);
static_assert(offsetof(SkinnedMeshletDescGPU, boneIndices) == 48);
static_assert(std::is_standard_layout_v<SkinnedMeshletDescGPU>);

/// Per-instance dispatch item targeting a contiguous slice of skinned meshlets.
/// Note: atlasBoneOffset == 0 is reserved by bone_palette.glsl as the bind-pose fallback slot;
/// animated instances must pass their allocated non-zero bone slot offset.
/// `DisplacementPadding` is a non-negative world-space margin for material wind or vertex
/// displacement, folded conservatively into the output AABB and sphere alongside `paddingRadius`.
struct alignas(16) SkinnedMeshletWorkItemGPU
{
    Mathematics::Matrix4x4 worldMatrix = Mathematics::Matrix4x4::Identity();
    uint32 atlasBoneOffset = 0u;
    uint32 firstMeshlet = 0u;
    uint32 meshletCount = 0u;
    uint32 outputOffset = 0u;
    uint32 prefixStart = 0u;
    float DisplacementPadding = 0.0f;
    uint32 _pad1 = 0u;
    uint32 _pad2 = 0u;
};
static_assert(sizeof(SkinnedMeshletWorkItemGPU) == 96, "SkinnedMeshletWorkItemGPU must be 96 bytes");
static_assert(offsetof(SkinnedMeshletWorkItemGPU, atlasBoneOffset) == 64);
static_assert(offsetof(SkinnedMeshletWorkItemGPU, firstMeshlet) == 68);
static_assert(offsetof(SkinnedMeshletWorkItemGPU, meshletCount) == 72);
static_assert(offsetof(SkinnedMeshletWorkItemGPU, outputOffset) == 76);
static_assert(offsetof(SkinnedMeshletWorkItemGPU, prefixStart) == 80);
static_assert(offsetof(SkinnedMeshletWorkItemGPU, DisplacementPadding) == 84);

/// Output conservative world-space bounds and stretch-scaled LOD error written per skinned meshlet.
struct alignas(16) SkinnedMeshletBoundsGPU
{
    Mathematics::Vector4 worldSphere{};
    Mathematics::Vector3 worldMin{};
    uint32 flags = 0u;
    Mathematics::Vector3 worldMax{};
    float worldLodError = 0.0f;
};
static_assert(sizeof(SkinnedMeshletBoundsGPU) == 48, "SkinnedMeshletBoundsGPU must be 48 bytes");
static_assert(offsetof(SkinnedMeshletBoundsGPU, worldSphere) == 0);
static_assert(offsetof(SkinnedMeshletBoundsGPU, worldMin) == 16);
static_assert(offsetof(SkinnedMeshletBoundsGPU, flags) == 28);
static_assert(offsetof(SkinnedMeshletBoundsGPU, worldMax) == 32);
static_assert(offsetof(SkinnedMeshletBoundsGPU, worldLodError) == 44);
static_assert(std::is_standard_layout_v<SkinnedMeshletBoundsGPU>);

/// Extract rest AABBs, non-negative padding/error metadata, and up to `kSkinnedMeshletMaxBones`
/// unique influencing joints (ranked by per-vertex normalized weight) for each range in `geometry`.
std::vector<SkinnedMeshletDescGPU> BuildSkinnedMeshletDescs(
    const MeshletGeometry& geometry,
    std::span<const std::array<uint32, 4>> vertexJointIndices,
    std::span<const Mathematics::Vector4> vertexJointWeights,
    float paddingRadius = 0.0f,
    float baseLodError = 0.0f);

/// GPU compute pass transforming skinned meshlet rest AABBs by live BonePaletteAtlas matrices
/// into conservative world-space bounding spheres and AABBs with zero CPU readback.
class SkinnedMeshletBoundsPass final
{
public:
    ~SkinnedMeshletBoundsPass();

    bool Initialize(Rendering::IDevice& device);
    void Shutdown();
    bool IsInitialized() const { return m_Initialized; }

    bool Declare(Rendering::RenderGraph::RGFrame& frame,
                 Rendering::RenderGraph::RGBuffer meshletDescs,
                 std::span<const SkinnedMeshletWorkItemGPU> workItems,
                 Rendering::RenderGraph::RGBuffer bonePaletteAtlas,
                 Rendering::RenderGraph::RGBuffer outBounds);

private:
    struct SkinnedBoundsPushConstants
    {
        uint32 TotalMeshlets = 0u;
        uint32 WorkItemCount = 0u;
        uint32 _Pad0 = 0u;
        uint32 _Pad1 = 0u;
    };
    static_assert(sizeof(SkinnedBoundsPushConstants) == 16, "Push constants must be 16-byte aligned");

    Rendering::IDevice* m_Device = nullptr;
    Rendering::DescriptorSetLayoutDesc m_Layout{};
    Rendering::ComputePipelineId m_PipelineId{};
    bool m_Initialized = false;
};

} // namespace GameEngine::Engine::Renderer
