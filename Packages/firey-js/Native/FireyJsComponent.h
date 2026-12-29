#pragma once

#include "FireyJsTypes.h"

#include <cstdint>

namespace GameEngine::Components
{

struct FireyEffect
{
    uint32_t Seed = 6138u;
    uint8_t Scene = static_cast<uint8_t>(FireyJs::FireySceneId::Campfire);
    uint8_t Palette = static_cast<uint8_t>(FireyJs::FireyPaletteId::Flame);
    uint8_t Quality = static_cast<uint8_t>(FireyJs::FireyQuality::Balanced);
    uint8_t ThermalMaterial = static_cast<uint8_t>(FireyJs::FireyThermalMaterial::Wood);

    float Width = 1.08f;
    float Height = 1.31f;
    float Intensity = 1.0f;
    float Smoke = 0.284f;
    float Sparks = 1.0f;
    float WindX = 0.0f;
    float WindZ = 0.0f;
    float AmbientPressure = 1.0f;
    float HeatInput = 0.85f;
    float Cooling = 0.0f;
    float Oxygen = 1.0f;
    float TimeSeconds = 2.92f;
    float AudioGain = 0.75f;
    float DistanceMeters = 2.5f;
    float Pan = 0.0f;

    bool Lit = true;
    bool IncludeHardware = true;
    bool CastsShadows = true;
    uint8_t Padding0 = 0u;
    uint32_t Revision = 1u;

    void Sanitize() noexcept;
    bool operator==(const FireyEffect& other) const noexcept;
};

} // namespace GameEngine::Components

namespace GameEngine::FireyJs
{

Components::FireyEffect MakeFireyComponent(FireySceneId sceneId, uint32_t seed = 6138u);
void ApplyFireyScenePreset(Components::FireyEffect& comp, FireySceneId sceneId);
void SanitizeFireyComponent(Components::FireyEffect& comp) noexcept;

} // namespace GameEngine::FireyJs
