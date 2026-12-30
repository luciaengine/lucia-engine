#pragma once

#include "Rendering/Core/ReverseZ.h"
#include "Types/Types.h"

namespace GameEngine::Rendering
{

enum class CavityMode : uint8
{
    Off = 0,
    Screen = 1,
    World = 2,
    Both = 3,
};

struct CavityUniformBlock;

struct CavitySettings
{
    CavityMode Mode = CavityMode::Off;
    float32 ScreenRidge = 0.35f;
    float32 ScreenValley = 0.45f;
    float32 ScreenRadiusPx = 1.5f;
    float32 WorldRidge = 0.25f;
    float32 WorldValley = 0.4f;
    float32 WorldRadiusMeters = 0.35f;
    float32 DistanceFadeStart = 40.0f;
    float32 DistanceFadeEnd = 120.0f;

    CavityUniformBlock PackUniforms(float32 viewportHeightPx = 1080.0f) const;
};

struct CavityUniformBlock
{
    uint32 Mode = 0u;
    float32 ScreenRidge = 0.0f;
    float32 ScreenValley = 0.0f;
    float32 ScreenRadiusPx = 1.5f;
    float32 WorldRidge = 0.0f;
    float32 WorldValley = 0.0f;
    float32 WorldRadiusMeters = 0.35f;
    float32 ClearFar = ReverseZ::kClearFar;
};

/// Evaluates whether Cavity should run on the current device tier and packs shader uniforms.
CavityUniformBlock PackCavityUniforms(const CavitySettings& settings, float32 viewportHeightPx = 1080.0f);

} // namespace GameEngine::Rendering
