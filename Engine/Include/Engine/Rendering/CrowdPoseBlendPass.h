#pragma once

#include "Rendering/Core/Device.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Types/Types.h"

#include <cstdint>
#include <span>

namespace GameEngine::Engine::Renderer
{

class GPUAnimationDataStore;

inline constexpr uint32 kCrowdBlendFlagNone = 0u;
inline constexpr uint32 kCrowdBlendFlagLockRootXZ = 1u << 0u;
inline constexpr uint32 kCrowdBlendFlagLockRootY = 1u << 1u;

/// Pack active clip count (0..4) and root-motion lock bits into GPUCrowdBlendInstance::flags.
inline constexpr uint32 PackCrowdBlendFlags(uint32 clipCount, uint32 lockFlags = kCrowdBlendFlagNone)
{
    const uint32 clampedCount = clipCount > 4u ? 4u : clipCount;
    return (lockFlags & 0xFFu) | (clampedCount << 8u);
}

/// One weighted clip sample evaluated into a crowd instance's local TRS pose.
struct alignas(16) GPUCrowdBlendClipSample
{
    uint32 clipGPUIndex = 0u;
    float time = 0.0f;
    float weight = 0.0f;
    uint32 _pad = 0u;
};
static_assert(sizeof(GPUCrowdBlendClipSample) == 16, "GPUCrowdBlendClipSample must be 16 bytes");

/// Per-instance multi-clip crowd blend command matching anim_crowd_pose_blend.comp std430 layout.
struct alignas(16) GPUCrowdBlendInstance
{
    uint32 skeletonGPUIndex = 0u;
    uint32 atlasOutputOffset = 0u;
    uint32 runtimeId = 0u;
    uint32 flags = 0u;
    GPUCrowdBlendClipSample clips[4]{};
    uint32 rootBoneIndex = 0u;
    uint32 _pad0 = 0u;
    uint32 _pad1 = 0u;
    uint32 _pad2 = 0u;
};
static_assert(sizeof(GPUCrowdBlendInstance) == 96, "GPUCrowdBlendInstance must be 96 bytes");

/// Compute pass evaluating up to 4 weighted clips per instance directly on GPUAnimationDataStore
/// buffers and writing blended affine skin matrices into BonePaletteAtlas.
class CrowdPoseBlendPass final
{
public:
    ~CrowdPoseBlendPass();

    bool Initialize(Rendering::IDevice& device);
    void Shutdown();
    bool IsInitialized() const { return m_Initialized; }

    void SetDataStore(GPUAnimationDataStore* store) { m_DataStore = store; }
    void SetRuntimeVisibility(bool gateEnabled, uint32 runtimeVisibleCap)
    {
        m_GateEnabled = gateEnabled;
        m_RuntimeVisibleCap = runtimeVisibleCap;
    }

    bool Declare(Rendering::RenderGraph::RGFrame& frame,
                 std::span<const GPUCrowdBlendInstance> instances,
                 Rendering::RenderGraph::RGBuffer atlas,
                 Rendering::RenderGraph::RGBuffer runtimeVisible = {});

private:
    struct CrowdBlendPushConstants
    {
        uint32 InstanceCount = 0u;
        uint32 GateEnabled = 0u;
        uint32 RuntimeVisibleCap = 0u;
        uint32 _Pad = 0u;
    };
    static_assert(sizeof(CrowdBlendPushConstants) == 16, "Push constants must be 16-byte aligned");

    Rendering::IDevice* m_Device = nullptr;
    GPUAnimationDataStore* m_DataStore = nullptr;
    Rendering::DescriptorSetLayoutDesc m_Layout{};
    Rendering::ComputePipelineId m_PipelineId{};
    bool m_GateEnabled = false;
    uint32 m_RuntimeVisibleCap = 0u;
    bool m_Initialized = false;
};

} // namespace GameEngine::Engine::Renderer
