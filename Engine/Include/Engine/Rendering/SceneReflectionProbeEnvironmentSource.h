#pragma once

#include "Engine/Rendering/CubeFaceCapture.h"
#include "Engine/Rendering/IEnvironmentSource.h"
#include "Engine/Rendering/SceneProbeWorldEpochs.h"
#include "Events/Event.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Camera/CameraTypes.h"

#include <cstdint>
#include <memory>
#include <vector>
#include <string>
#include "AssetCore/GUID.h"

namespace GameEngine
{
namespace Rendering::RenderGraph
{
class RGContext;
}

namespace Engine::Renderer
{

class ImageBasedLightingFeature;
class RenderServices;

enum class SceneReflectionProbeUpdateMode : uint32_t
{
    Once = 0,
    Realtime = 1,
};

struct SceneReflectionProbeEnvironmentDesc
{
    Mathematics::WorldPosition Position{};
    float InfluenceRadius = 12.0f;
    bool BoxProjection = true;
    Mathematics::WorldPosition BoxCenter{};
    Mathematics::Vector3 BoxHalfExtents{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 BoxAxisX{1.0f, 0.0f, 0.0f};
    Mathematics::Vector3 BoxAxisY{0.0f, 1.0f, 0.0f};
    Mathematics::Vector3 BoxAxisZ{0.0f, 0.0f, 1.0f};
    uint32_t InfluenceShape = 1; // 1 box, 2 ellipsoid
    Mathematics::WorldPosition ProjectionCenter{};
    Mathematics::Vector3 ProjectionHalfExtents{0.0f, 0.0f, 0.0f}; // zero inherits influence bounds
    uint64_t SceneEditDigest = 0;
    std::vector<GUID> MaterialKeys;
    float BlendDistance = 2.0f;
    uint32_t Priority = 0;
    float MaxDistance = 0.0f;
    Rendering::RenderLayerMask CapturedLayers = Rendering::RenderLayerMask::All();
    uint64_t WorldId = 0;
    // The probe's entity in the world that WorldId names.
    ECS::EntityHandle ProbeEntity;
    uint64_t SourceKey = 0;
    float Intensity = 1.0f;
    float ExposureEV = 0.0f;
    float RotationRadians = 0.0f;
    float LowerHemisphereDarkness = 1.0f;
    uint32_t CaptureResolution = 256;
    // See Components::ReflectionProbe::CaptureEnvironment. False excludes the
    // environment cube from the capture's shading (recursion guard).
    bool CaptureEnvironment = false;
    SceneReflectionProbeUpdateMode UpdateMode = SceneReflectionProbeUpdateMode::Realtime;
    float RealtimeUpdateInterval = 0.5f;
};

// Captures the current scene from the probe position into its own IBL
// capture cube through a CubeFaceCapture (the active sky/HDRI as the background,
// then the world over the six cubemap faces), one face per frame, then filters it.
class SceneReflectionProbeEnvironmentSource final : public IEnvironmentSource
{
  public:
    explicit SceneReflectionProbeEnvironmentSource(RenderServices& services);
    ~SceneReflectionProbeEnvironmentSource() override;

    const char* Name() const override { return "SceneReflectionProbeEnvironmentSource"; }
    EnvironmentSourceIdentity Identity() const override
    {
        return {EnvironmentSourceKind::ReflectionProbe, m_Desc.ProbeEntity, m_Desc.WorldId};
    }
    uint64_t InputDigest() const override;
    bool HasActiveContent() const override { return m_Desc.SourceKey != 0; }
    float IblIntensity() const override { return m_Desc.Intensity; }
    float LowerHemisphereDarkness() const override { return m_Desc.LowerHemisphereDarkness; }
    EnvironmentLocalReflectionData LocalReflectionData() const override;
    void ScheduleBake(const EnvironmentBakeContext& ctx) override;

    void TickPending(float deltaTimeSeconds);
    bool NeedsBake() const { return m_CaptureState != CaptureState::Idle || BakeDue(); }
    bool IsBaking() const { return m_CaptureState != CaptureState::Idle; }
    void RequestRebake() { ++m_ManualRevision; }
    void ResetDevice(GameEngine::Rendering::IDevice* device);
    struct Diagnostics
    {
        const char* Stage = "Idle";
        uint32_t Step = 0;
        uint64_t CompletedBakes = 0;
        float AgeSeconds = 0;
        float WaitSeconds = 0;
        double CaptureRecordMs = 0;
        double FilterRecordMs = 0;
        double LastCaptureGpuSpanMs = -1;
        double LastFilterGpuSpanMs = -1;
        bool GpuSpansShared = false;
    };
    Diagnostics GetDiagnostics() const;
    void ObserveGpuTiming(const char* passName, double gpuSpanMs, bool shared);
    // Aging dominates finite visibility/importance bonuses, preventing starvation.
    double SchedulingScore() const;

    bool IsCaptureView(uint32_t viewId) const { return m_Capture.View() != 0 && m_Capture.View() == viewId; }

    void SetProbe(const SceneReflectionProbeEnvironmentDesc& desc);
    const SceneReflectionProbeEnvironmentDesc& GetProbe() const { return m_Desc; }
    // Parallax correction must use the origin that produced the visible cube,
    // even if the artist moved the probe while its replacement is still baking.
    const Mathematics::WorldPosition& GetCapturedPosition() const
    { return m_CompletedBakes > 0 ? m_PublishedPosition : m_Desc.Position; }


  private:
    friend struct SceneReflectionProbeTestAccess;

    // One globally granted work unit per frame. Six individually armed faces,
    // then one downsample/convolution/prefilter dispatch per unit. The visible
    // set is swapped only after all filtering has recorded successfully.
    enum class CaptureState : uint8_t { Idle, Slicing, Filtering };

    void EnsureViews();
    // Arms the capture's faces of `faceMask` at the capture position for the next frame. No state change.
    void ArmFaces(uint32_t faceMask);
    bool BakeDue() const;
    void TickBakeClock(float deltaTimeSeconds);
    bool EnsurePipelines(GameEngine::Rendering::IDevice& device,
                         const ImageBasedLightingFeature& feature);
    GameEngine::Rendering::CameraRanges MakeFaceRanges() const;
    uint64_t BaseDigest() const;
    SceneProbeWorldEpochs WorldEpochs() const;
    // The schedule's interval argument: < 0 for a Once probe.
    float RealtimeInterval() const;
    uint64_t NextBakeDigest();
    bool RecordMipDownsample(GameEngine::Rendering::RenderGraph::RGContext& ctx,
                             ImageBasedLightingFeature& feature, uint32_t dstMip) const;
    bool RecordDiffuseConvolve(GameEngine::Rendering::RenderGraph::RGContext& ctx,
                               ImageBasedLightingFeature& feature) const;
    bool RecordSpecularPrefilter(GameEngine::Rendering::RenderGraph::RGContext& ctx,
                                 ImageBasedLightingFeature& feature, uint32_t mip) const;

    std::unique_ptr<ImageBasedLightingFeature> m_Staging;
    uint64_t m_ManualRevision = 0;
    uint32_t m_FilterStep = 0;
    uint64_t m_CompletedBakes = 0;
    float m_AgeSeconds = 0;
    float m_WaitSeconds = 0;
    double m_CaptureRecordMs = 0;
    double m_FilterRecordMs = 0;
    double m_LastCaptureGpuSpanMs = -1;
    double m_LastFilterGpuSpanMs = -1;
    bool m_GpuSpansShared = false;
    EventSubscription m_VariantPublishedSub;
    bool m_VariantSubscribed = false;
    uint64_t m_MaterialReadyGeneration = 0;
    RenderServices* m_Services = nullptr;
    CubeFaceCapture m_Capture;
    SceneReflectionProbeEnvironmentDesc m_Desc{};
    SceneReflectionProbeEnvironmentDesc m_CaptureDesc{};
    Mathematics::WorldPosition m_PublishedPosition{};
    const SceneReflectionProbeEnvironmentDesc& CaptureDesc() const
    { return IsBaking() ? m_CaptureDesc : m_Desc; }
    CaptureState m_CaptureState = CaptureState::Idle;
    uint32_t m_SliceFace = 0;     // next face to capture while Slicing
    uint64_t m_SliceDigest = 0;   // digest the current slice cycle bakes FOR
    uint32_t m_CaptureGeneration = 0;
    float m_SecondsSinceSceneBake = 0.0f;
    uint64_t m_LastBaseDigest = 0;

    GameEngine::Rendering::ComputePipelineId m_MipDownsamplePipelineId{};
    GameEngine::Rendering::ComputePipelineId m_DiffusePipelineId{};
    GameEngine::Rendering::ComputePipelineId m_SpecularPipelineId{};
    uint32_t m_PipelineCaptureResolution = 0;
    uint32_t m_PipelinePrefilterMipCount = 0;
    bool m_PipelinesReady = false;
};

} // namespace Engine::Renderer
} // namespace GameEngine
