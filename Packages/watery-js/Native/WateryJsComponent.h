#pragma once

#include "WateryJsTypes.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <type_traits>

namespace GameEngine::Components
{

/// Authored procedural water body driven by WateryJS algorithms.
/// Trivially copyable POD for ECS storage, scene serialization, and snapshot undo/redo.
struct WateryWaterBody
{
    std::uint32_t Seed = 6138u;
    std::uint8_t Kind = static_cast<std::uint8_t>(WateryJs::WaterBodyKind::Lake);
    std::uint8_t Preset = static_cast<std::uint8_t>(WateryJs::WaterPreset::Lagoon);
    bool UsePondOutline = false;
    bool CastsShadows = false;

    float Width = 36.0f;
    float Depth = 36.0f;
    std::int32_t Segments = 48;
    float WaterDepth = 3.2f;

    float WindSpeed = 2.4f;
    float WindAngleDegrees = 18.0f;
    float FlowSpeed = 0.0f;
    float TimePhase = 0.0f;

    float TemperatureC = 15.0f;
    float Clarity = 0.92f;
    float FoamStrength = 0.55f;
    float CausticsStrength = 0.88f;
    float ShoreFade = 0.42f;
    float Ior = WateryJs::kWaterIndexOfRefraction;
    float ShaftStrength = 0.72f;

    // River course controls
    float RiverLength = 42.0f;
    float RiverWidth = 5.5f;
    float RiverSlope = 0.04f;
    float RiverMeander = 5.0f;
    float RapidsCalm = 0.25f;

    // Breaking wave controls
    float WaveHeight = 1.4f;
    float WaveLength = 12.0f;
    float WavePhase = 0.55f;
    float BeachSlope = 0.16f;

    // Ice sheet controls
    float IceThickness = 0.024f;
    float IceForce = 1.0f;
    float IceAge = 1.4f;
    float IceScale = 4.0f;

    std::uint32_t Revision = 1u;

    bool operator==(const WateryWaterBody&) const = default;
};

static_assert(std::is_trivially_copyable_v<WateryWaterBody>,
              "WateryWaterBody must remain trivially copyable.");
static_assert(sizeof(WateryWaterBody) <= 256u,
              "WateryWaterBody must stay compact (<= 256 bytes).");

} // namespace GameEngine::Components

namespace GameEngine::WateryJs
{

inline void ApplyPresetToComponent(Components::WateryWaterBody& comp, WaterPreset preset)
{
    const WaterPresetParams& p = GetWaterPreset(preset);
    comp.Preset = static_cast<std::uint8_t>(preset);
    comp.Clarity = p.Clarity;
    comp.FoamStrength = p.FoamStrength;
    comp.CausticsStrength = p.CausticsStrength;
    comp.WaterDepth = p.WaterDepth;
    comp.ShoreFade = p.ShoreFade;
    comp.Ior = p.Ior;
    comp.ShaftStrength = p.ShaftStrength;
}

inline void SanitizeWaterBodyComponent(Components::WateryWaterBody& comp)
{
    auto clampFinite = [](float& v, float lo, float hi, float fallback) {
        if (!std::isfinite(v))
            v = fallback;
        v = std::clamp(v, lo, hi);
    };

    if (comp.Kind >= static_cast<std::uint8_t>(WaterBodyKind::Count))
        comp.Kind = static_cast<std::uint8_t>(WaterBodyKind::Lake);
    if (comp.Preset >= static_cast<std::uint8_t>(WaterPreset::Count))
        comp.Preset = static_cast<std::uint8_t>(WaterPreset::Lagoon);

    clampFinite(comp.Width, 2.0f, 256.0f, 36.0f);
    clampFinite(comp.Depth, 2.0f, 256.0f, 36.0f);
    comp.Segments = std::clamp(comp.Segments, 8, 128);
    clampFinite(comp.WaterDepth, 0.2f, 40.0f, 3.2f);

    clampFinite(comp.WindSpeed, 0.0f, 24.0f, 2.4f);
    clampFinite(comp.WindAngleDegrees, -180.0f, 180.0f, 18.0f);
    clampFinite(comp.FlowSpeed, 0.0f, 10.0f, 0.0f);
    clampFinite(comp.TimePhase, 0.0f, 1000.0f, 0.0f);

    clampFinite(comp.TemperatureC, -40.0f, 50.0f, 15.0f);
    clampFinite(comp.Clarity, 0.05f, 1.0f, 0.92f);
    clampFinite(comp.FoamStrength, 0.0f, 2.0f, 0.55f);
    clampFinite(comp.CausticsStrength, 0.0f, 2.0f, 0.88f);
    clampFinite(comp.ShoreFade, 0.05f, 4.0f, 0.42f);
    clampFinite(comp.Ior, 1.2f, 1.5f, kWaterIndexOfRefraction);
    clampFinite(comp.ShaftStrength, 0.0f, 2.0f, 0.72f);

    clampFinite(comp.RiverLength, 6.0f, 256.0f, 42.0f);
    clampFinite(comp.RiverWidth, 1.0f, 48.0f, 5.5f);
    clampFinite(comp.RiverSlope, 0.0f, 0.35f, 0.04f);
    clampFinite(comp.RiverMeander, 0.0f, 24.0f, 5.0f);
    clampFinite(comp.RapidsCalm, 0.0f, 1.0f, 0.25f);

    clampFinite(comp.WaveHeight, 0.2f, 8.0f, 1.4f);
    clampFinite(comp.WaveLength, 4.0f, 48.0f, 12.0f);
    clampFinite(comp.WavePhase, 0.0f, 1.0f, 0.55f);
    clampFinite(comp.BeachSlope, 0.02f, 0.6f, 0.16f);

    clampFinite(comp.IceThickness, 0.005f, 0.25f, 0.024f);
    clampFinite(comp.IceForce, 0.0f, 4.0f, 1.0f);
    clampFinite(comp.IceAge, 0.0f, 12.0f, 1.4f);
    clampFinite(comp.IceScale, 0.5f, 20.0f, 4.0f);

    if (comp.Revision == 0u)
        comp.Revision = 1u;
}

} // namespace GameEngine::WateryJs
