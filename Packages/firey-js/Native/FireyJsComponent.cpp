#include "FireyJsComponent.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::FireyJs
{
namespace
{

float SanitizeFinite(float v, float fallback, float lo, float hi) noexcept
{
    if (!std::isfinite(v))
        return fallback;
    return std::clamp(v, lo, hi);
}

} // namespace

void SanitizeFireyComponent(Components::FireyEffect& comp) noexcept
{
    comp.Scene = static_cast<uint8_t>(std::min<uint8_t>(comp.Scene, static_cast<uint8_t>(FireySceneId::Count) - 1u));
    comp.Palette = static_cast<uint8_t>(std::min<uint8_t>(comp.Palette, static_cast<uint8_t>(FireyPaletteId::Count) - 1u));
    comp.Quality = static_cast<uint8_t>(std::min<uint8_t>(comp.Quality, static_cast<uint8_t>(FireyQuality::Count) - 1u));
    comp.ThermalMaterial = static_cast<uint8_t>(std::min<uint8_t>(comp.ThermalMaterial, static_cast<uint8_t>(FireyThermalMaterial::Count) - 1u));

    const FireyScenePreset& preset = GetFireyScenePreset(static_cast<FireySceneId>(comp.Scene));
    comp.Width = SanitizeFinite(comp.Width, preset.Width, 0.01f, 32.0f);
    comp.Height = SanitizeFinite(comp.Height, preset.Height, 0.02f, 40.0f);
    comp.Intensity = SanitizeFinite(comp.Intensity, 1.0f, 0.0f, 2.0f);
    comp.Smoke = SanitizeFinite(comp.Smoke, preset.Smoke, 0.0f, 2.0f);
    comp.Sparks = SanitizeFinite(comp.Sparks, 1.0f, 0.0f, 2.0f);
    comp.WindX = SanitizeFinite(comp.WindX, 0.0f, -12.0f, 12.0f);
    comp.WindZ = SanitizeFinite(comp.WindZ, 0.0f, -12.0f, 12.0f);
    comp.AmbientPressure = SanitizeFinite(comp.AmbientPressure, 1.0f, 0.0f, 1.0f);
    comp.HeatInput = SanitizeFinite(comp.HeatInput, 0.85f, 0.0f, 1.0f);
    comp.Cooling = SanitizeFinite(comp.Cooling, 0.0f, 0.0f, 1.0f);
    comp.Oxygen = SanitizeFinite(comp.Oxygen, 1.0f, 0.0f, 1.0f);
    comp.TimeSeconds = SanitizeFinite(comp.TimeSeconds, preset.DefaultTime, 0.0f, 3600.0f);
    comp.AudioGain = SanitizeFinite(comp.AudioGain, 0.75f, 0.0f, 1.0f);
    comp.DistanceMeters = SanitizeFinite(comp.DistanceMeters, 2.5f, 0.0f, 500.0f);
    comp.Pan = SanitizeFinite(comp.Pan, 0.0f, -1.0f, 1.0f);
    if (comp.Revision == 0u)
        comp.Revision = 1u;
}

void ApplyFireyScenePreset(Components::FireyEffect& comp, FireySceneId sceneId)
{
    const FireyScenePreset& preset = GetFireyScenePreset(sceneId);
    comp.Scene = static_cast<uint8_t>(preset.Id);
    comp.Palette = static_cast<uint8_t>(preset.DefaultPalette);
    comp.ThermalMaterial = static_cast<uint8_t>(preset.DefaultMaterial);
    comp.Width = preset.Width;
    comp.Height = preset.Height;
    comp.Smoke = preset.Smoke;
    comp.TimeSeconds = preset.DefaultTime;
    comp.AmbientPressure = (preset.Kind == FireyEmitterKind::Vacuum || preset.Kind == FireyEmitterKind::Hall) ? 0.0f : 1.0f;
    comp.HeatInput = 0.85f;
    comp.Cooling = 0.0f;
    comp.Oxygen = 1.0f;
    comp.Lit = true;
    SanitizeFireyComponent(comp);
}

Components::FireyEffect MakeFireyComponent(FireySceneId sceneId, uint32_t seed)
{
    Components::FireyEffect comp{};
    comp.Seed = seed;
    ApplyFireyScenePreset(comp, sceneId);
    return comp;
}

} // namespace GameEngine::FireyJs

namespace GameEngine::Components
{

void FireyEffect::Sanitize() noexcept
{
    FireyJs::SanitizeFireyComponent(*this);
}

bool FireyEffect::operator==(const FireyEffect& other) const noexcept
{
    return Seed == other.Seed
        && Scene == other.Scene
        && Palette == other.Palette
        && Quality == other.Quality
        && ThermalMaterial == other.ThermalMaterial
        && Width == other.Width
        && Height == other.Height
        && Intensity == other.Intensity
        && Smoke == other.Smoke
        && Sparks == other.Sparks
        && WindX == other.WindX
        && WindZ == other.WindZ
        && AmbientPressure == other.AmbientPressure
        && HeatInput == other.HeatInput
        && Cooling == other.Cooling
        && Oxygen == other.Oxygen
        && TimeSeconds == other.TimeSeconds
        && AudioGain == other.AudioGain
        && DistanceMeters == other.DistanceMeters
        && Pan == other.Pan
        && Lit == other.Lit
        && IncludeHardware == other.IncludeHardware
        && CastsShadows == other.CastsShadows
        && Revision == other.Revision;
}

} // namespace GameEngine::Components
