#pragma once

#include "Engine/Rendering/IRenderFeature.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace GameEngine::Engine
{
struct RainShelterField;
} // namespace GameEngine::Engine

namespace GameEngine::Engine::Renderer
{

enum class WeatherContactStampType : uint32
{
    RippleImpulse = 0u,
    FootprintTrail = 1u,
    FoamSplash = 2u,
};

/// Single ripple impulse, persistent trail, or splash foam stamp matching weather_contact_field.comp (48 bytes).
struct alignas(16) WeatherContactStampGPU
{
    Mathematics::Vector4 posRadius{};      // xy = worldXZ, z = radius, w = falloff
    Mathematics::Vector4 strengthAndTag{}; // x = impulse/trail, y = rimStrength, z = foam, w = bits(type)
    Mathematics::Vector4 dirAndPad{};      // xy = dirXZ
};
static_assert(sizeof(WeatherContactStampGPU) == 48, "WeatherContactStampGPU must be 48 bytes");

/// Unified contact field parameters matching weather_contact_field.comp (64 bytes).
struct alignas(16) WeatherContactParamsGPU
{
    Mathematics::Vector4 gridOriginCellRes{}; // xy = minXZ, z = cellSize, w = gridRes
    Mathematics::Vector4 waveParams{};        // x = dt, y = waveSpeed, z = waveDamping, w = spongeCells
    Mathematics::Vector4 decayParams{};       // x = trailDecay, y = foamDecay, z = rainWetRate
    Mathematics::Vector4 scrollAndCounts{};   // xy = scrollCells, z = stampCount, w = maxHeight
};
static_assert(sizeof(WeatherContactParamsGPU) == 64, "WeatherContactParamsGPU must be 64 bytes");

/// Splash particle state matching rain_surface_splash.comp (48 bytes).
struct alignas(16) WeatherSplashParticleGPU
{
    Mathematics::Vector4 posAndAge{};      // xyz = worldPos, w = age
    Mathematics::Vector4 velAndMaxAge{};   // xyz = vel, w = maxAge
    Mathematics::Vector4 normalAndScale{}; // xyz = surfaceNormal, w = visualScale
};
static_assert(sizeof(WeatherSplashParticleGPU) == 48, "WeatherSplashParticleGPU must be 48 bytes");

/// Splash simulation parameters matching rain_surface_splash.comp (96 bytes).
struct alignas(16) RainSplashParamsGPU
{
    Mathematics::Matrix4x4 invViewProj = Mathematics::Matrix4x4::Identity();
    Mathematics::Vector4 simParams{};     // x = dt, y = gravity, z = rainIntensity, w = minUpNormal
    Mathematics::Vector4 countsAndSeed{}; // x = maxSplashes, y = frameIndex, z = maxLifeSec, w = baseScale
};
static_assert(sizeof(RainSplashParamsGPU) == 96, "RainSplashParamsGPU must be 96 bytes");

/// Overhang drip emitter definition matching rain_drip.comp (32 bytes).
struct alignas(16) WeatherDripEmitterGPU
{
    Mathematics::Vector4 posAndRadius{}; // xyz = worldPos, w = jitterRadius
    Mathematics::Vector4 rateAndPhase{}; // x = formationRate, y = phaseOffset
};
static_assert(sizeof(WeatherDripEmitterGPU) == 32, "WeatherDripEmitterGPU must be 32 bytes");

/// Drip particle state matching rain_drip.comp (48 bytes).
struct alignas(16) WeatherDripParticleGPU
{
    Mathematics::Vector4 posAndAge{};      // xyz = worldPos, w = formationProgress / fallAge
    Mathematics::Vector4 velAndMaxAge{};   // xyz = velocity, w = maxFallAge
    Mathematics::Vector4 anchorAndState{}; // xyz = anchorPos, w = state (0=forming,1=falling,2=impacted)
};
static_assert(sizeof(WeatherDripParticleGPU) == 48, "WeatherDripParticleGPU must be 48 bytes");

/// Drip simulation parameters matching rain_drip.comp (48 bytes).
struct alignas(16) RainDripParamsGPU
{
    Mathematics::Vector4 simParams{};     // x = dt, y = gravity, z = groundY, w = rainIntensity
    Mathematics::Vector4 windAndCounts{}; // xyz = windVel, w = maxDrips
    Mathematics::Vector4 emitterInfo{};   // x = emitterCount, y = frameIndex, z = maxFallAge
};
static_assert(sizeof(RainDripParamsGPU) == 48, "RainDripParamsGPU must be 48 bytes");

/// Atomic GPU diagnostic counters shared by rain splash and drip passes (16 bytes).
struct alignas(16) WeatherCounterGPU
{
    uint32 activeCount = 0u;
    uint32 secondaryCount = 0u;
    uint32 impactedCount = 0u;
    uint32 _pad = 0u;
};
static_assert(sizeof(WeatherCounterGPU) == 16, "WeatherCounterGPU must be 16 bytes");

struct WeatherContactWindow
{
    Mathematics::Vector2 minXZ{};
    Mathematics::Vector2 scrollCells{};
};

WeatherContactWindow ComputeWeatherContactWindow(
    const Mathematics::Vector2& focusXZ,
    float cellSize,
    uint32 gridRes,
    const Mathematics::Vector2& prevMinXZ,
    bool hasPrevWindow);

WeatherContactStampGPU MakeWeatherRippleStamp(const Mathematics::Vector2& posXZ, float radius,
                                              float velocityImpulse, float heightDip = 0.0f, float foamAmount = 0.0f);
WeatherContactStampGPU MakeWeatherTrailStamp(const Mathematics::Vector2& posXZ, float radius,
                                             float trailDepth, float rimRipple = 0.0f, float foamAmount = 0.0f);
WeatherContactStampGPU MakeWeatherFoamStamp(const Mathematics::Vector2& posXZ, float radius,
                                            float foamAmount, float rippleImpulse = 0.0f);

/// RenderGraph pass suite simulating unified weather surface contact fields, surface rain splashes, and overhang drips.
class WeatherContactFieldPass final
{
public:
    ~WeatherContactFieldPass();

    bool Initialize(Rendering::IDevice& device);
    void Shutdown();
    bool IsInitialized() const { return m_Initialized; }

    bool DeclareFieldStep(Rendering::RenderGraph::RGFrame& frame,
                          Rendering::RenderGraph::RGBuffer prevField,
                          Rendering::RenderGraph::RGBuffer nextField,
                          std::span<const WeatherContactStampGPU> stamps,
                          const WeatherContactParamsGPU& params);

    bool DeclareSplashStep(Rendering::RenderGraph::RGFrame& frame,
                           Rendering::RenderGraph::RGBuffer splashParticles,
                           Rendering::RenderGraph::RGTexture depthTex,
                           Rendering::RenderGraph::RGTexture normalTex,
                           const RainSplashParamsGPU& params,
                           Rendering::RenderGraph::RGBuffer outCounters);

    bool DeclareDripStep(Rendering::RenderGraph::RGFrame& frame,
                         Rendering::RenderGraph::RGBuffer dripParticles,
                         std::span<const WeatherDripEmitterGPU> emitters,
                         const RainDripParamsGPU& params,
                         Rendering::RenderGraph::RGBuffer outCounters);

private:
    Rendering::IDevice* m_Device = nullptr;
    Rendering::SamplerHandle m_LinearSampler{};
    Rendering::DescriptorSetLayoutDesc m_FieldLayout{};
    Rendering::DescriptorSetLayoutDesc m_SplashLayout{};
    Rendering::DescriptorSetLayoutDesc m_DripLayout{};
    Rendering::ComputePipelineId m_FieldPipe{};
    Rendering::ComputePipelineId m_SplashPipe{};
    Rendering::ComputePipelineId m_DripPipe{};
    bool m_Initialized = false;
};

struct WeatherContactWorldConfig
{
    uint32 gridRes = 64u;
    float cellSize = 0.25f;
    float waveSpeed = 2.0f;
    float waveDamping = 0.96f;
    float spongeCells = 4.0f;
    float trailDecay = 0.05f;
    float foamDecay = 0.2f;
    float rainWetRate = 0.1f;
    float maxHeight = 1.0f;
    uint32 maxSplashes = 64u;
    uint32 maxDrips = 32u;
    float groundY = 0.0f;
    Mathematics::Vector3 windVel{0.0f, 0.0f, 0.0f};
};

struct WeatherContactFrameBuffers
{
    Rendering::RenderGraph::RGBuffer field{};
    Rendering::RenderGraph::RGBuffer splashes{};
    Rendering::RenderGraph::RGBuffer drips{};
    uint32 maxSplashes = 0u;
    uint32 maxDrips = 0u;
    bool hasSplashes = false;
    bool hasDrips = false;
};

/// Extract deterministic overhang/canopy-lip drip emitters around `focusPos` from `shelters`.
std::vector<WeatherDripEmitterGPU> ExtractOverhangDripEmitters(
    const RainShelterField& shelters,
    const Mathematics::Vector3& focusPos,
    uint32 maxEmitters = 128u,
    float minDropHeight = 0.12f);

/// Per-world weather surface contact field, rain splash, and overhang drip simulation feature.
class WeatherContactFeature final : public IRenderFeature
{
public:
    ~WeatherContactFeature() override;

    void OnDeviceRebuilt(Rendering::IDevice* device) override;

    void SetWorldConfig(uint64_t worldId, const WeatherContactWorldConfig& config);
    void SetWorldStamps(uint64_t worldId, std::vector<WeatherContactStampGPU> stamps);
    void SetWorldDripEmitters(uint64_t worldId, std::vector<WeatherDripEmitterGPU> emitters);
    void ClearWorld(uint64_t worldId);
    bool HasWorldData(uint64_t worldId) const;

    bool DeclareFrame(Rendering::RenderGraph::RGFrame& frame,
                      Rendering::IDevice& device,
                      uint64_t worldId,
                      uint32_t viewId,
                      const Mathematics::Vector3& focusPos,
                      const Mathematics::Matrix4x4& invViewProj,
                      Rendering::RenderGraph::RGTexture depthTex,
                      Rendering::RenderGraph::RGTexture normalTex,
                      float rainIntensity,
                      float deltaTime,
                      WeatherContactFrameBuffers* outBuffers = nullptr);

    uint64_t GetDispatchedFrameCount() const { return m_DispatchedFrameCount; }
    void Shutdown();

private:
    struct WorldEntry
    {
        WeatherContactWorldConfig config{};
        std::vector<WeatherContactStampGPU> stamps;
        std::vector<WeatherDripEmitterGPU> dripEmitters;
        bool configured = false;
    };

    struct WorldRuntime
    {
        Mathematics::Vector2 prevMinXZ{};
        bool hasPrevWindow = false;
        uint32 pingPong = 0u;
        uint32 frameIndex = 0u;
    };

    Rendering::IDevice* m_Device = nullptr;
    WeatherContactFieldPass m_Pass;
    FlatMap<uint64_t, WorldEntry> m_Worlds;
    FlatMap<uint64_t, WorldRuntime> m_Runtime;
    uint64_t m_DispatchedFrameCount = 0u;
};

} // namespace GameEngine::Engine::Renderer
