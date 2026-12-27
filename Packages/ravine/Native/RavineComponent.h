#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace GameEngine::Components
{

struct RavineGorge
{
    bool Enabled = true;
    bool RenderInSceneView = true;
    bool Paused = false;
    bool IncludeSky = true;
    bool UpstreamFilmicLook = false;

    float ResolutionScale = 0.75f;
    float PlaybackSpeed = 1.0f;
    float ExposureScale = 1.0f;

    // Non-serialized one-shot Inspector action nonce.
    std::uint32_t ResetRequestNonce = 0u;
};

static_assert(std::is_trivially_copyable_v<RavineGorge>,
              "RavineGorge must remain trivially copyable for ECS default bytes");
static_assert(sizeof(RavineGorge) == 24u,
              "Keep Packages/ravine/Runtime/RavineGorge.cs Size in sync");
static_assert(offsetof(RavineGorge, ResolutionScale) == 8u,
              "Keep C# ResolutionScale offset in sync");
static_assert(offsetof(RavineGorge, PlaybackSpeed) == 12u,
              "Keep C# PlaybackSpeed offset in sync");
static_assert(offsetof(RavineGorge, ExposureScale) == 16u,
              "Keep C# ExposureScale offset in sync");
static_assert(offsetof(RavineGorge, ResetRequestNonce) == 20u,
              "Keep C# ResetRequestNonce offset in sync");

// Runtime-only status mirror populated by RavineSystem for the Editor Inspector.
// Not serialized to .scene files and not user-addable.
struct RavineGorgeStatus
{
    std::uint8_t State = 0u; // 0=Uninitialized, 1=Initializing, 2=Ready, 3=Failed
    std::uint8_t ProgressPercent = 0u;
    std::uint8_t ZeroCopyActive = 0u;
    std::uint8_t Reserved = 0u;
    float LatencyMs = 0.0f;
    std::uint32_t RenderWidth = 0u;
    std::uint32_t RenderHeight = 0u;
    char Stage[48]{};
};

static_assert(std::is_trivially_copyable_v<RavineGorgeStatus>,
              "RavineGorgeStatus must remain trivially copyable for ECS default bytes");

} // namespace GameEngine::Components
