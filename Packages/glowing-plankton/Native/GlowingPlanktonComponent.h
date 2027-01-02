#pragma once

#include <cstdint>
#include <type_traits>

namespace GameEngine::GlowingPlankton
{

enum class AmbientActivity : std::int32_t
{
    Calm = 0,
    GentleSplashes = 1,
    ActiveSwirls = 2
};

enum class QualityTier : std::int32_t
{
    Balanced = 0, // Mobile/Balanced: vn=176, jac=12, rn=512, pn=384, part=128, tex=512
    High = 1      // Desktop/High:    vn=224, jac=18, rn=768, pn=640, part=256, tex=1024
};

} // namespace GameEngine::GlowingPlankton

namespace GameEngine::Components
{

struct GlowingPlankton
{
    // Simulation
    bool Enabled = true;
    bool RenderInSceneView = true;
    bool Paused = false;
    bool WelcomeSwirl = true;
    ::GameEngine::GlowingPlankton::QualityTier Quality = ::GameEngine::GlowingPlankton::QualityTier::High;
    ::GameEngine::GlowingPlankton::AmbientActivity Activity = ::GameEngine::GlowingPlankton::AmbientActivity::Calm;
    float PlaybackSpeed = 1.0f;
    float ResolutionScale = 1.0f;
    std::uint32_t StepRequestNonce = 0u;
    std::uint32_t RestartRequestNonce = 0u;
    std::uint32_t SplashRequestNonce = 0u;
    std::uint32_t SwirlRequestNonce = 0u;

    // Bioluminescence
    float GlowColorR = 0.004f;
    float GlowColorG = 0.235f;
    float GlowColorB = 0.98f;
    float GlowIntensity = 1.0f;
    float FlashDuration = 0.17f;
    float AfterglowDuration = 1.0f;
    float ReserveRefillSeconds = 7.0f;
    float ParticleGain = 4.2f;
    float FilamentDensity = 1.0f;

    // Water & Waves
    float SwellScale = 1.0f;
    float InteractiveWaveScale = 1.0f;
    float HollowDepth = 1.0f;
    float WaveDamping = 0.75f;
    float VorticityStrength = 5.0f;
    float RollerStrength = 1.0f;
    std::int32_t FishCount = 3;
    float FishFleeRadius = 0.75f;

    // Night Sky & Lighting
    bool IncludeSky = true;
    bool UpstreamFilmicLook = true;
    float Exposure = 1.75f;
    float BloomStrength = 0.08f;
    float MilkyWayIntensity = 1.0f;
    float StarBrightness = 0.95f;
    float CoastalLampsIntensity = 1.0f;
    float WaterAbsorption = 1.0f;

    // Audio
    bool EnableAudio = false;
    float MasterVolume = 0.8f;
    float AmbienceVolume = 1.0f;
    float InteractionVolume = 1.0f;
};

static_assert(std::is_trivially_copyable_v<GlowingPlankton>,
              "Components::GlowingPlankton must be trivially copyable");
static_assert(std::is_standard_layout_v<GlowingPlankton>,
              "Components::GlowingPlankton must be standard layout");
static_assert(sizeof(GlowingPlankton) <= 256u,
              "Components::GlowingPlankton should stay compact for archetype storage");

} // namespace GameEngine::Components
