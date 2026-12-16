#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

#include "Engine/Rendering/Pipeline/PipelineFrameResources.h"
#include "Engine/Rendering/ResolvedPathTracingSettings.h"
#include "Engine/Rendering/SceneAccelerationStructureService.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector3.h"
#include "Rendering/Core/AccelerationStructure.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Materials/Shader/ShaderMeta.h"

namespace GameEngine::Rendering
{
class GPUScene;
class IDevice;
struct CameraData;
} // namespace GameEngine::Rendering

namespace GameEngine::Engine::Renderer
{
class RenderServices;

// Native Lucia hardware ray-traced path tracer + edge-avoiding A-Trous denoiser.
// Shares SceneAccelerationStructureService's BLAS pool, GPUScene instances,
// MaterialSystem params, world ExtractedLights, ExposureHistory pre-exposure,
// and ImageBasedLightingFeature irradiance cube with the Forward+ pipeline.
class PathTracingService
{
  public:
    static constexpr uint32_t kMaxDenoisePasses = 5u;

    PathTracingService(SceneAccelerationStructureService* sceneAS, Rendering::GPUScene* gpuScene);
    ~PathTracingService();
    PathTracingService(const PathTracingService&) = delete;
    PathTracingService& operator=(const PathTracingService&) = delete;

    // Frame-scope AS build schedule (once per app frame when any world enables PathTracingEffect).
    void Schedule(Rendering::RenderGraph::RGFrame& frame, uint64_t sceneEpoch);
    void TickInactive();
    void OnDeviceRebuilt();
    void ResetAccumulation();

    bool CanDeclarePass() const;

    Rendering::RenderGraph::RGTexture DeclareViewPass(
        RenderServices& services,
        Rendering::RenderGraph::RGFrame& frame,
        uint32_t viewId,
        uint64_t worldId,
        Rendering::RenderGraph::RGTexture sourceHdr,
        Rendering::RenderGraph::RGTexture outputHdr,
        const Pipeline::PipelineBufferBindingRG& exposure,
        const Rendering::CameraData& cam,
        const ResolvedPathTracingSettings& settings);

  private:
    struct RetiredInstanceBuffer
    {
        Rendering::BufferHandle Buffer{};
        uint64_t FrameStamp = 0;
    };

    struct ViewBuffers
    {
        uint32_t Width = 0;
        uint32_t Height = 0;
        Rendering::BufferHandle AccumBuf[2]{};
        size_t AccumBytes[2]{};
        Rendering::BufferHandle GuideBuf[2]{};
        size_t GuideBytes[2]{};
        Rendering::BufferHandle MomentsBuf[2]{};
        size_t MomentsBytes[2]{};
        Rendering::BufferHandle DenoisePingBuf{};
        size_t DenoisePingBytes = 0;
        Rendering::BufferHandle DenoisePongBuf{};
        size_t DenoisePongBytes = 0;
        uint32_t HistoryIndex = 0;
        Mathematics::Matrix4x4 PrevViewProj{};
        Mathematics::Vector3 PrevCameraPos{};
        bool HasPrevCamera = false;
        uint64_t LastSceneHash = 0;
        uint64_t LastCameraHash = 0;
        uint32_t AccumulatedSamples = 0;
        uint32_t FrameIndex = 0;
    };

    static Mathematics::Matrix4x4 WorldFromView(const Rendering::CameraData& camera);
    void LoadShaders();
    void TickDeferredReclaim();
    void ReleaseViewBuffers();
    ViewBuffers* EnsureViewBuffers(uint32_t viewId, uint32_t width, uint32_t height, bool& outResized);

    SceneAccelerationStructureService* m_SceneAS = nullptr;
    Rendering::GPUScene* m_GpuScene = nullptr;
    Rendering::IAccelerationStructureBackend* m_Backend = nullptr;
    Rendering::IDevice* m_Device = nullptr;
    Rendering::TlasSlotHandle m_TlasSlot{};

    std::vector<RetiredInstanceBuffer> m_RetiredInstanceBuffers;
    std::vector<Rendering::TlasInstanceData> m_InstanceScratch;
    std::unordered_map<uint32_t, ViewBuffers> m_ViewBuffers;
    uint64_t m_FrameClock = 0;
    uint32_t m_LastInstanceCount = 0;
    uint64_t m_LastSceneEpoch = 0;
    bool m_HaveSceneEpoch = false;
    uint64_t m_BuiltInstanceHash = 0;
    uint64_t m_PendingTlasHash = 0;
    bool m_TlasContentValid = false;
    std::shared_ptr<std::atomic<bool>> m_TlasBuildExecuted;
    std::atomic<uint64_t> m_ResetGeneration{0};

    bool m_LoadAttempted = false;
    bool m_WarnedBindingMismatch = false;
    Rendering::ComputePipelineId m_TracePipeline{};
    std::unique_ptr<Rendering::ShaderMeta> m_TraceMeta;
    Rendering::DescriptorSetLayoutDesc m_TraceSet0Layout{};
    Rendering::ComputePipelineId m_DenoisePipeline{};
    std::unique_ptr<Rendering::ShaderMeta> m_DenoiseMeta;
    Rendering::DescriptorSetLayoutDesc m_DenoiseSet0Layout{};
    Rendering::SamplerHandle m_PointSampler{};
};

} // namespace GameEngine::Engine::Renderer
