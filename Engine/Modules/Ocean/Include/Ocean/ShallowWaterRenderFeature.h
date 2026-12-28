#pragma once

#include "Components/Rendering/ShallowWater.h"
#include "Engine/Rendering/IRenderFeature.h"
#include "Engine/Rendering/SceneColorGrab.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Mathematics/WorldPosition.h"
#include "Ocean/LakeSimulationMath.h"
#include "Ocean/OceanPlanarReflection.h"
#include "Ocean/ShallowWaterSimulation.h"
#include "Ocean/ShallowWaterSpray.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Handle.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Types/FlatMap.h"

#include <cstdint>
#include <mutex>
#include <span>
#include <string>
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
struct ShallowWaterSnapshot
{
    uint64_t EntityBits = 0u;
    Mathematics::Vector3 Center{0.0f, 0.0f, 0.0f};
    float YawRadians = 0.0f;
    Mathematics::Vector2 ScaledHalfExtents{4.5f, 4.5f};
    Components::ShallowWater Settings{};
};

struct ShallowWaterInteractor
{
    uint64_t EntityBits = 0u;
    Mathematics::Vector3 WorldPos{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 Velocity{0.0f, 0.0f, 0.0f};
    float Radius = 0.245f;
    bool EnteredThisFrame = false;
};

struct ShallowWaterLightingState
{
    Mathematics::Vector3 SunDirToLight{-0.42f, 0.74f, -0.53f};
    Mathematics::Vector3 SunColor{1.0f, 0.96f, 0.90f};
    Mathematics::Vector3 SkyHorizon{0.48f, 0.58f, 0.66f};
    Mathematics::Vector3 SkyZenith{0.16f, 0.29f, 0.48f};
    float TimeSeconds = 0.0f;
};

struct alignas(16) ShallowWaterParamsGPU
{
    Mathematics::Matrix4x4 MirrorViewProjRel{};
    Mathematics::Vector4 CenterYaw{0.0f, 0.0f, 0.0f, 1.0f};
    Mathematics::Vector4 ExtentsSin{4.5f, 4.5f, 0.0f, 0.04f};
    Mathematics::Vector4 GridShapeTime{256.0f, 0.0f, 0.0f, 1.0f};
    Mathematics::Vector4 Layers0{1.0f, 1.0f, 1.0f, 1.0f};
    Mathematics::Vector4 Layers1{1.0f, 1.0f, 1.0f, 1.0f};
    Mathematics::Vector4 Layers2{1.0f, 1.0f, 1.0f, 0.0f};
    Mathematics::Vector4 AbsorptionPad{2.96f, 1.10f, 0.84f, 0.0f};
    Mathematics::Vector4 HazeDarkPad{0.002f, 0.048f, 0.056f, 0.0f};
    Mathematics::Vector4 HazeLightPad{0.006f, 0.137f, 0.146f, 0.0f};
    Mathematics::Vector4 OpeningBluePad{0.00273f, 0.21223f, 0.42327f, 0.0f};
    Mathematics::Vector4 BodyPosRadius{0.0f, 0.0f, 0.0f, 0.245f};
    Mathematics::Vector4 SunDir{-0.42f, 0.74f, -0.53f, 1.0f};
    Mathematics::Vector4 SunColor{1.0f, 0.96f, 0.90f, 1.0f};
    Mathematics::Vector4 SkyHorizon{0.48f, 0.58f, 0.66f, 1.0f};
    Mathematics::Vector4 SkyZenith{0.16f, 0.29f, 0.48f, 1.0f};
    Mathematics::Vector4 Swells[kShallowWaterSwellCount]{};
    Mathematics::Vector4 Winter{};
    Mathematics::Vector4 WaveLightParams{0.0f, 0.0f, 0.58f, 0.0f};
    Mathematics::Vector4 PlanarParams{0.0f, 0.0f, 0.0f, 0.0f};
};
static_assert(sizeof(ShallowWaterParamsGPU) == 25u * 16u,
              "ShallowWaterParamsGPU must match std140 ShallowWaterParams block");

// Standalone interactive Shallow Water render feature (adapted from dxu/wobble-fx/realistic-water):
// renders displaced heightfield waves (CPU or GPU compute solver), planar mirror reflection
// (including airborne spray and close-range depth fallback), Snell bed refraction, Voronoi plus
// two-pass refracted wave-light caustics, Fresnel, capillary meniscus, sun glints, foam, breaking
// sheets, and ballistic spray droplets with automatic moving-body interaction.
class ShallowWaterRenderFeature final : public Engine::Renderer::IRenderFeature
{
public:
    ~ShallowWaterRenderFeature() override = default;

    void SyncShallowWaters(Engine::Renderer::RenderServices& services, uint64_t worldId,
                           std::span<const ShallowWaterSnapshot> bodies,
                           std::span<const ShallowWaterInteractor> interactors,
                           const ShallowWaterLightingState& lighting,
                           float deltaSeconds, JobSystem::WorkStealingThreadPool* pool = nullptr,
                           const RainFrame* rain = nullptr);
    void ClearWorld(uint64_t worldId);
    bool HasShallowWatersInWorld(uint64_t worldId) const;
    bool IsPlanarReflectionView(::GameEngine::Rendering::ViewId viewId) const;

    bool InjectSplash(uint64_t worldId, uint64_t entityBits,
                      float worldX, float worldZ, float power = 1.0f, float entryRadius = 0.0f);
    bool ClearWaves(uint64_t worldId, uint64_t entityBits);
    bool SampleSurface(uint64_t worldId, const Mathematics::WorldPosition& point,
                       LakeSurfaceSample& outSample) const;

    void OnDeviceRebuilt(Rendering::IDevice* device) override;

    void DeclarePlanarReflectionForView(Engine::Renderer::Pipeline::ViewDeclare& d);
    void RequestRenderPipelines(Rendering::IDevice& device,
                                const Rendering::PipelineFormatKey& colorTargetsFormats,
                                const Rendering::PipelineFormatKey* grabSourceFormats);
    void DeclareShallowWaterRenderRG(Engine::Renderer::Pipeline::ViewDeclare& d,
                                     Rendering::RenderGraph::RGTexture refractionSource,
                                     Rendering::RenderGraph::RGTexture sceneDepthRG,
                                     Engine::Renderer::RainWaterGrid* rain = nullptr);

    OceanPlanarReflection& GetPlanarReflection() { return m_PlanarReflection; }
    const OceanPlanarReflection& GetPlanarReflection() const { return m_PlanarReflection; }

private:
    struct BodyKey
    {
        uint64_t WorldId = 0u;
        uint64_t EntityBits = 0u;
        auto operator<=>(const BodyKey&) const = default;
    };

    struct BodyState
    {
        ShallowWaterSnapshot Snapshot{};
        ShallowWaterSimulation Sim;
        ShallowWaterSpray Spray;
        uint64_t ConfigDigest = 0u;
        uint64_t PackedRevision = 0u;
        uint64_t UploadedRevision = 0u;
        std::vector<uint16_t> PendingRgba16f;
        std::string TextureName;
        std::string StateAName;
        std::string StateBName;
        std::string CrestFoamName;
        std::string ForceName;
        std::string WaveLightName;
        Rendering::TextureHandle LastPhysicalHandle{};
        Rendering::TextureHandle LastStateAPhysical{};
        Rendering::TextureHandle LastStateBPhysical{};
        Rendering::TextureHandle LastCrestFoamPhysical{};
        Rendering::TextureHandle LastForcePhysical{};
        uint32_t GpuReadSlot = 0u;
        uint64_t GpuUploadedCrestRevision = 0u;
        bool GpuWaveActiveLastFrame = false;
        ShallowWaterDirtyRect PrevForceDirty{};
        float Accumulator = 0.0f;
        float IceFraction = 0.0f;
        float AmbientSplashTimer = 0.0f;
        uint32_t SplashNumber = 0u;
        bool HasPrimaryBody = false;
        Mathematics::Vector3 PrimaryBodyWorldPos{0.0f, 0.0f, 0.0f};
        float PrimaryBodyRadius = 0.245f;
    };

    struct WorldMeta
    {
        ShallowWaterLightingState Lighting{};
    };

    bool EnsurePipelines(Rendering::IDevice& device);
    bool DeclareFallbackTextureRG(Rendering::RenderGraph::RGFrame& frame, Rendering::IDevice& device,
                                  Rendering::RenderGraph::RGTexture& outFallback);
    bool DeclareWaveFieldUploadLocked(Rendering::RenderGraph::RGFrame& frame, Rendering::IDevice& device,
                                      BodyState& state, Rendering::RenderGraph::RGTexture& outWaveField);
    bool DeclareGpuWaveSolveLocked(Rendering::RenderGraph::RGFrame& frame, Rendering::IDevice& device,
                                   BodyState& state, Rendering::RenderGraph::RGTexture& outWaveField);
    bool DeclareWaveLightPassesLocked(Rendering::RenderGraph::RGFrame& frame, Rendering::IDevice& device,
                                      BodyState& state, const ShallowWaterWaveLightSetup& setup,
                                      Rendering::RenderGraph::RGTexture waveFieldRG,
                                      Rendering::RenderGraph::RGTexture& outWaveLight);
    void DeclareMirroredSprayForView(Engine::Renderer::Pipeline::ViewDeclare& d);

    Engine::Renderer::RenderServices* m_Services = nullptr;
    mutable std::mutex m_Mutex;
    FlatMap<BodyKey, BodyState> m_Bodies;
    FlatMap<uint64_t, WorldMeta> m_Worlds;
    FlatMap<::GameEngine::Rendering::ViewId, float> m_ViewPlanarY;

    OceanPlanarReflection m_PlanarReflection{"ShallowWater"};
    Engine::Renderer::SceneColorGrab m_SceneGrab{"ShallowWaterSceneGrab"};
    Engine::Renderer::SceneColorGrab m_SprayGrab{"ShallowWaterSprayGrab"};
    Engine::Renderer::SceneColorGrab m_MirrorSprayGrab{"ShallowWaterMirrorSprayGrab"};

    Rendering::TextureHandle m_LastFallbackHandle{};
    bool m_FallbackUploaded = false;

    Rendering::IDevice* m_PipelineDevice = nullptr;
    Rendering::GraphicsPipelineId m_SurfacePipelineId{};
    Rendering::DescriptorSetDesc m_SurfaceSet0Desc{};
    Rendering::GraphicsPipelineId m_SheetPipelineId{};
    Rendering::DescriptorSetDesc m_SheetSet0Desc{};
    Rendering::GraphicsPipelineId m_DropletPipelineId{};
    Rendering::DescriptorSetDesc m_DropletSet0Desc{};
    Rendering::ComputePipelineId m_WavePropagatePipeId{};
    Rendering::DescriptorSetLayoutDesc m_WavePropagateLayout{};
    Rendering::ComputePipelineId m_WavePackPipeId{};
    Rendering::DescriptorSetLayoutDesc m_WavePackLayout{};
    Rendering::ComputePipelineId m_WaveLightXPipeId{};
    Rendering::DescriptorSetLayoutDesc m_WaveLightXLayout{};
    Rendering::ComputePipelineId m_WaveLightZPipeId{};
    Rendering::DescriptorSetLayoutDesc m_WaveLightZLayout{};
    bool m_PipelinesAttempted = false;
    bool m_PipelinesReady = false;
    bool m_ComputePipelinesReady = false;
};

} // namespace GameEngine::Ocean
