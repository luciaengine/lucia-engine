#pragma once

#include "Engine/Rendering/IRenderFeature.h"
#include "Engine/Rendering/SurfaceBlend.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector3.h"
#include "Rendering/Core/Handle.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Types/FlatMap.h"

#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <vector>

namespace GameEngine::Rendering
{
class IDevice;
struct ShaderMeta;
} // namespace GameEngine::Rendering

namespace GameEngine::Engine::Renderer
{

class RenderServices;
struct PostProcessSettings;

/// Per-world SurfaceBlend extraction state synced each frame by SurfaceBlendSystem.
struct SurfaceBlendWorldState
{
    bool HasTerrain = false;
    bool HasExplicitSurfaceBlend = false;
    bool HasActiveBlendEntities = false;
    uint32_t ActiveEntityCount = 0u;
    uint32_t TerrainEntityCount = 0u;
    /// Packed R32_UINT SurfaceBlendId table indexed by GPUScene instance slot.
    std::vector<uint32_t> InstancePackedIds;
    /// Packed R32_UINT SurfaceBlendId per terrain entity handle (keyed by entity bits).
    FlatMap<uint64_t, uint32_t> TerrainPackedIds;
    /// Default fallback packed ID for CBT/unified terrain when not looked up by handle.
    uint32_t PrimaryTerrainPackedId = 0u;
    /// Default fallback packed ID for Forest / foliage instances when auto-blend is active.
    uint32_t ForestDefaultPreset = 0u;
    uint32_t ForestDefaultGroupMask = 0u;
};

/// View-level GPU bindings for the forward world pass's GE_SURFACE_BLEND_ID MRT attachment.
struct SurfaceBlendWorldPassBinding
{
    Rendering::BufferHandle IdBuffer{};
    uint64_t IdBufferSize = 0u;
    Rendering::BufferHandle PassUbo{};
    uint64_t PassUboOffset = 0u;
    uint64_t PassUboSize = 0u;
    uint32_t InstanceCount = 0u;
    uint32_t DefaultPreset = 0u;
    uint32_t DefaultGroupMask = 0u;
};

/// RenderServices feature owning the GPU pipelines, per-instance SurfaceBlendId upload buffer,
/// global/project settings, and RenderGraph compute passes for screen-space surface blending.
class SurfaceBlendFeature final : public IRenderFeature
{
public:
    SurfaceBlendFeature();
    ~SurfaceBlendFeature() override;

    void OnDeviceRebuilt(Rendering::IDevice* device) override;
    Rendering::PipelineBuildState RequestPipelinesAhead(Rendering::IDevice& device, uint32_t samples,
                                                        bool stampClusterLod = false);

    bool IsReady() const { return m_ShadersReady; }

    /// Project/global settings (used when no PostProcessVolume overrides SurfaceBlendEffect).
    void SetProjectSettings(const SurfaceBlendSettings& settings);
    SurfaceBlendSettings GetProjectSettings() const;

    /// Editor/debug live override (takes precedence while active in the Editor Scene View tool).
    void SetEditorOverrideSettings(const SurfaceBlendSettings& settings);
    void ClearEditorOverrideSettings();
    bool HasEditorOverrideSettings() const;

    /// Resolves effective settings for a view from Editor override > PostProcessVolume > Project defaults.
    SurfaceBlendSettings ResolveEffectiveSettings(const PostProcessSettings& postProcess) const;

    /// Syncs one world's per-instance packed SurfaceBlendId table from SurfaceBlendSystem.
    void SyncWorldState(uint64_t worldId, SurfaceBlendWorldState state);
    void ClearWorldState(uint64_t worldId);

    /// True when the world pass should attach View.SurfaceBlendId and compile GE_SURFACE_BLEND_ID.
    bool ShouldRunForView(uint64_t worldId, const PostProcessSettings& postProcess) const;

    /// Looks up the packed R32_UINT SurfaceBlendId for a terrain entity (or primary terrain fallback).
    uint32_t ResolveTerrainPackedId(uint64_t worldId, uint64_t entityBits = 0u) const;

    /// Acquires GPU-resident per-instance ID SSBO + PassUBO for a world pass on `frame`.
    bool AcquireWorldPassBinding(Rendering::RenderGraph::RGFrame& frame, Rendering::IDevice& device,
                                 uint64_t worldId, const PostProcessSettings& postProcess,
                                 SurfaceBlendWorldPassBinding& outBinding);

    /// Declares the post-opaque screen-space SurfaceBlend compute pass(es) on `frame`.
    /// Returns the blended RGBA16F output texture (or `sceneColor` unchanged when inactive/unavailable).
    Rendering::RenderGraph::RGTexture DeclareResolvePass(
        Rendering::RenderGraph::RGFrame& frame,
        Rendering::IDevice& device,
        Rendering::RenderGraph::RGTexture sceneColor,
        Rendering::RenderGraph::RGTexture depthResolved,
        Rendering::RenderGraph::RGTexture surfaceBlendId,
        uint32_t width,
        uint32_t height,
        const Mathematics::Matrix4x4& invViewProj,
        const Mathematics::Vector3& renderOriginWorld,
        float preExposure,
        float jitterPhase,
        const SurfaceBlendSettings& settings,
        Rendering::RenderGraph::RGTexture explicitOutput = {});

    /// Composites ClusterLOD meshlet instance IDs into View.SurfaceBlendId wherever ClusterLOD wins depth.
    Rendering::RenderGraph::RGTexture DeclareClusterLodIdStampPass(
        Rendering::RenderGraph::RGFrame& frame,
        Rendering::IDevice& device,
        uint64_t worldId,
        const PostProcessSettings& postProcess,
        Rendering::RenderGraph::RGTexture sceneBlendId,
        Rendering::RenderGraph::RGTexture sceneDepth,
        Rendering::RenderGraph::RGTexture clodDepth,
        Rendering::RenderGraph::RGBuffer clodVisBuffer,
        uint32_t width,
        uint32_t height);

    /// Read-only diagnostics for UI/tests.
    struct WorldDiagnostics
    {
        bool HasTerrain = false;
        uint32_t ActiveEntityCount = 0u;
        uint32_t TerrainEntityCount = 0u;
    };
    WorldDiagnostics GetWorldDiagnostics(uint64_t worldId) const;

private:
    bool EnsureResources(Rendering::IDevice& device);
    void ResetCachedResources();
    Rendering::BufferHandle EnsureIdUploadBuffer(Rendering::IDevice& device, uint64_t frameIndex,
                                                 std::span<const uint32_t> ids);

    static constexpr uint32_t kInstanceIdRingSize = 3u;

    Rendering::IDevice* m_Device = nullptr;
    bool m_LoadAttempted = false;
    bool m_ShadersReady = false;

    std::unique_ptr<Rendering::ShaderMeta> m_ResolveMeta;
    Rendering::DescriptorSetLayoutDesc m_ResolveSet0Layout{};
    Rendering::ComputePipelineId m_ResolvePipeline{};

    std::unique_ptr<Rendering::ShaderMeta> m_MsaaIdMeta;
    Rendering::DescriptorSetLayoutDesc m_MsaaIdSet0Layout{};
    Rendering::ComputePipelineId m_MsaaIdPipeline{};

    std::unique_ptr<Rendering::ShaderMeta> m_ClodStampMeta;
    Rendering::DescriptorSetLayoutDesc m_ClodStampSet0Layout{};
    Rendering::ComputePipelineId m_ClodStampPipeline{};

    Rendering::SamplerHandle m_PointSampler{};

    // Ring-buffered host-visible SSBOs holding per-GPUScene-instance packed SurfaceBlendIds
    // so CPU updates never overwrite a buffer still being read by in-flight GPU frames.
    Rendering::BufferHandle m_InstanceIdBuffers[kInstanceIdRingSize]{};
    uint64_t m_InstanceIdBufferCapacities[kInstanceIdRingSize]{};
    uint32_t m_UploadedInstanceCount = 0u;

    mutable std::mutex m_Mutex;
    SurfaceBlendSettings m_ProjectSettings{};
    bool m_HasEditorOverride = false;
    SurfaceBlendSettings m_EditorOverride{};
    FlatMap<uint64_t, SurfaceBlendWorldState> m_WorldStates;
};

} // namespace GameEngine::Engine::Renderer
