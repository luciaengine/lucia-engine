#pragma once

#include "Components/Rendering/Lake.h"
#include "Engine/Rendering/IRenderFeature.h"
#include "Engine/Rendering/SceneColorGrab.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Mathematics/WorldPosition.h"
#include "Ocean/LakeSimulationMath.h"
#include "Ocean/OceanPlanarReflection.h"
#include "Ocean/WaterRippleFeature.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Handle.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Types/FlatMap.h"

#include <cstdint>
#include <mutex>
#include <span>
#include <vector>

namespace GameEngine::Engine::Renderer
{
class RenderServices;
struct RainWaterGrid;
namespace Pipeline
{
struct ViewDeclare;
}
} // namespace GameEngine::Engine::Renderer

namespace GameEngine::Ocean
{

struct RainFrame;
struct LakeSnapshot
{
    uint64_t EntityBits = 0u;
    Mathematics::Vector3 Center{0.0f, 0.0f, 0.0f};
    float YawRadians = 0.0f;
    Mathematics::Vector2 ScaledHalfExtents{40.0f, 30.0f};
    Mathematics::Vector2 LocalBoundsCenterXZ{0.0f, 0.0f};
    std::vector<Mathematics::Vector2> SplinePolygonLocalXZ;
    Components::LakeSurface Surface{};
};

struct LakeLightingState
{
    Mathematics::Vector3 SunDirToLight{0.45f, 0.65f, 0.60f};
    Mathematics::Vector3 SunColor{1.0f, 0.96f, 0.90f};
    Mathematics::Vector3 SkyHorizon{0.48f, 0.58f, 0.66f};
    Mathematics::Vector3 SkyZenith{0.16f, 0.29f, 0.48f};
    float TimeSeconds = 0.0f;
};

struct alignas(16) LakeParamsGPU
{
    Mathematics::Vector4 CenterYaw{0.0f, 0.0f, 0.0f, 1.0f};
    Mathematics::Vector4 ExtentsSin{40.0f, 30.0f, 0.0f, 0.04f};
    Mathematics::Vector4 GridShapeWind{96.0f, 0.0f, 1.0f, 0.4363323f};
    Mathematics::Vector4 TimeClarity{0.0f, 1.0f, 1.0f, 1.0f};
    Mathematics::Vector4 AbsorptionRefr{0.298f, 0.058f, 0.044f, 1.0f};
    Mathematics::Vector4 BasinTintPolar{0.0023f, 0.0167f, 0.0144f, 0.0f};
    Mathematics::Vector4 SkyReturnTintCaustics{0.008f, 0.026f, 0.058f, 1.0f};
    Mathematics::Vector4 ShoreReflect{0.25f, 0.85f, 0.92f, 0.0f};
    Mathematics::Vector4 GlitterMisc{1.0f, 9.0f, 0.0f, 0.0f};
    Mathematics::Vector4 SunDir{0.45f, 0.65f, 0.60f, 1.0f};
    Mathematics::Vector4 SunColor{1.0f, 0.96f, 0.90f, 1.0f};
    Mathematics::Vector4 SkyHorizon{0.48f, 0.58f, 0.66f, 1.0f};
    Mathematics::Vector4 SkyZenith{0.16f, 0.29f, 0.48f, 1.0f};
    Mathematics::Vector4 WhirlpoolPose{0.0f, 0.0f, 2.5f, 1.8f};
    Mathematics::Vector4 WhirlpoolCtrl{0.0f, 1.0f, 0.0f, 0.0f};
    Mathematics::Vector4 RippleBoundsXZ{0.0f, 0.0f, 0.0f, 0.0f};
    Mathematics::Vector4 RippleParams{0.0f, 1.0f, 2.0f, 0.0f};
    Mathematics::Vector4 RainBounds{};
    Mathematics::Vector4 PolygonInfo{0.0f, 0.0f, 0.0f, 0.0f};
    Mathematics::Vector4 PolygonPts[kMaxLakeSplinePolygonPoints / 2u]{};
};
static_assert(sizeof(LakeParamsGPU) == 35u * 16u, "LakeParamsGPU must match std140 LakeParams block");

struct alignas(16) LakeUnderwaterParamsGPU
{
    Mathematics::Matrix4x4 InvViewProj{};
    Mathematics::Vector4 CameraPos{0.0f, 0.0f, 0.0f, 0.0f};          // xyz = camPosRel, w = timeSeconds
    Mathematics::Vector4 SurfaceMeta{0.0f, 1.0f, 0.0f, 0.035f};      // x = waterRelY, y = clarity, z = depth, w = meniscusWidth
    Mathematics::Vector4 AbsorptionRefr{0.298f, 0.058f, 0.044f, 1.0f};
    Mathematics::Vector4 DeepTint{0.004f, 0.035f, 0.042f, 1.0f};     // rgb = deep scatter, w = windSpeed
    Mathematics::Vector4 ShallowTint{0.020f, 0.110f, 0.120f, 1.0f};  // rgb = shallow inscatter, w = causticsStrength
    Mathematics::Vector4 SunDir{0.45f, 0.65f, 0.60f, 0.436f};        // xyz = sun dir, w = windRad
    Mathematics::Vector4 SunColor{1.0f, 0.96f, 0.90f, 1.0f};
};
static_assert(sizeof(LakeUnderwaterParamsGPU) == 11u * 16u,
              "LakeUnderwaterParamsGPU must match std140 LakeUnderwaterParams block");

/// Independent Sierra Water alpine lake render feature.
/// Renders bounded alpine lakes alongside (or completely without) OceanSurface, with
/// 3-band spectral absorption, refracted bed caustics, planar/sky reflections,
/// shoreline swash foam, and optional whirlpool intake vortex deformation.
class LakeRenderFeature final : public Engine::Renderer::IRenderFeature
{
public:
    ~LakeRenderFeature() override = default;

    void SyncLakes(Engine::Renderer::RenderServices& services, uint64_t worldId,
                   std::span<const LakeSnapshot> lakes, const LakeLightingState& lighting,
                   const RainFrame* rain = nullptr, float dt = 0);
    void ClearWorld(uint64_t worldId);
    bool HasLakesInWorld(uint64_t worldId) const;
    bool IsPlanarReflectionView(::GameEngine::Rendering::ViewId viewId) const;
    bool SampleSurface(uint64_t worldId, const Mathematics::WorldPosition& point,
                       LakeSurfaceSample& outSample) const;

    void OnDeviceRebuilt(Rendering::IDevice* device) override;

    /// Pre-world step: captures planar reflection across the primary lake plane when enabled.
    void DeclarePlanarReflectionForView(Engine::Renderer::Pipeline::ViewDeclare& d);

    /// Pre-warms lake surface graphics and scene-color grab pipelines for the current view formats.
    void RequestRenderPipelines(Rendering::IDevice& device,
                                const Rendering::PipelineFormatKey& colorTargetsFormats,
                                const Rendering::PipelineFormatKey* grabSourceFormats);

    /// Post-world step: grabs scene color, uploads surface atlas, and draws active lakes.
    void DeclareLakesRenderRG(Engine::Renderer::Pipeline::ViewDeclare& d,
                              Rendering::RenderGraph::RGTexture refractionSource,
                              Rendering::RenderGraph::RGTexture sceneDepthRG,
                              Engine::Renderer::RainWaterGrid* rain = nullptr);

    OceanPlanarReflection& GetPlanarReflection() { return m_PlanarReflection; }
    const OceanPlanarReflection& GetPlanarReflection() const { return m_PlanarReflection; }

private:
    struct WorldLakes
    {
        std::vector<LakeSnapshot> Lakes;
        LakeLightingState Lighting{};
    };

    bool EnsureRenderPipeline(Rendering::IDevice& device);
    bool EnsureUnderwaterPipeline(Rendering::IDevice& device);
    void EnsureAtlasMipData();
    bool DeclareSharedTexturesRG(Rendering::RenderGraph::RGFrame& frame, Rendering::IDevice& device,
                                 Rendering::RenderGraph::RGTexture& outAtlas,
                                 Rendering::RenderGraph::RGTexture& outFallback);

    Engine::Renderer::RenderServices* m_Services = nullptr;
    mutable std::mutex m_Mutex;
    WaterRippleFeature m_RainWaves;
    FlatMap<uint64_t, WorldLakes> m_Worlds;
    FlatMap<::GameEngine::Rendering::ViewId, float> m_ViewPlanarY;

    OceanPlanarReflection m_PlanarReflection{"Lake"};
    Engine::Renderer::SceneColorGrab m_SceneGrab{"LakeSceneGrab"};
    Engine::Renderer::SceneColorGrab m_UnderwaterGrab{"LakeUnderwaterGrab"};

    std::vector<std::vector<uint8_t>> m_AtlasMips;
    Rendering::TextureHandle m_LastAtlasHandle{};
    Rendering::TextureHandle m_LastFallbackHandle{};
    bool m_AtlasUploaded = false;
    bool m_FallbackUploaded = false;

    Rendering::IDevice* m_PipelineDevice = nullptr;
    Rendering::GraphicsPipelineId m_LakePipelineId{};
    Rendering::DescriptorSetDesc m_LakeSet0Desc{};
    bool m_PipelineAttempted = false;
    bool m_PipelineReady = false;

    Rendering::GraphicsPipelineId m_UnderwaterPipelineId{};
    Rendering::DescriptorSetDesc m_UnderwaterSet0Desc{};
    bool m_UnderwaterPipelineAttempted = false;
    bool m_UnderwaterPipelineReady = false;
};

} // namespace GameEngine::Ocean
