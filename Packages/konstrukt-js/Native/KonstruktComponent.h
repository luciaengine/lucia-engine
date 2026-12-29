#pragma once

#include "KonstruktCatalog.h"
#include "KonstruktTypes.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <type_traits>

namespace GameEngine::Components
{

/// Authored procedural KonstruktJS structure component.
/// Trivially copyable POD for ECS storage, scene serialization, and snapshot undo/redo.
struct KonstruktStructure
{
    uint32_t Seed = 7u;
    uint8_t Kind = static_cast<uint8_t>(KonstruktJs::StructureKind::Pergola);
    uint8_t Detail = 0u; // 0 = Full, 1 = Low
    bool HasGate = false;
    bool CastsShadows = true;

    float Length = 7.8f;
    float Width = 2.2f;
    float Height = 2.5f;
    float BaySpacing = 2.6f;

    float CurveAmplitude = 0.0f;
    float SlopeX = 0.0f;
    float SlopeZ = 0.0f;
    float DeckRise = 0.28f;

    float WaterLevel = -10.0f; // <= -9.5 disables water clearance probe
    float Freeboard = 0.45f;
    float ArchRise = 0.88f;
    int32_t RailRows = 2;

    uint32_t Revision = 1u;
    uint32_t Reserved = 0u;

    bool operator==(const KonstruktStructure&) const = default;
};

static_assert(std::is_trivially_copyable_v<KonstruktStructure>,
              "KonstruktStructure must remain trivially copyable.");
static_assert(sizeof(KonstruktStructure) <= 256u,
              "KonstruktStructure must stay compact (<= 256 bytes).");

} // namespace GameEngine::Components

namespace GameEngine::KonstruktJs
{

inline float ClampFinite(float value, float low, float high, float fallback)
{
    if (!std::isfinite(value))
        return fallback;
    return std::clamp(value, low, high);
}

inline void SanitizeKonstruktComponent(Components::KonstruktStructure& comp)
{
    if (comp.Kind >= static_cast<uint8_t>(StructureKind::Count))
        comp.Kind = static_cast<uint8_t>(StructureKind::Pergola);
    if (comp.Detail > 1u)
        comp.Detail = 0u;

    const StructurePreset& preset = GetPreset(static_cast<StructureKind>(comp.Kind));
    comp.Length = ClampFinite(comp.Length, 0.5f, 100.0f, preset.DefaultLength);
    comp.Width = ClampFinite(comp.Width, 0.12f, 20.0f, preset.DefaultWidth);
    comp.Height = ClampFinite(comp.Height, 0.08f, 12.0f, preset.DefaultHeight);
    comp.BaySpacing = ClampFinite(comp.BaySpacing, 0.25f, 8.0f, preset.DefaultBay);
    comp.CurveAmplitude = ClampFinite(comp.CurveAmplitude, -8.0f, 8.0f, 0.0f);
    comp.SlopeX = ClampFinite(comp.SlopeX, -0.35f, 0.35f, 0.0f);
    comp.SlopeZ = ClampFinite(comp.SlopeZ, -0.35f, 0.35f, 0.0f);
    comp.DeckRise = ClampFinite(comp.DeckRise, 0.0f, 3.0f, 0.28f);
    comp.WaterLevel = ClampFinite(comp.WaterLevel, -10.0f, 10.0f, -10.0f);
    comp.Freeboard = ClampFinite(comp.Freeboard, 0.0f, 4.0f, 0.45f);
    comp.ArchRise = ClampFinite(comp.ArchRise, 0.05f, 3.0f, 0.88f);
    comp.RailRows = std::clamp(comp.RailRows, 1, 5);
}

inline void ApplyPresetDefaults(Components::KonstruktStructure& comp, StructureKind kind)
{
    const StructurePreset& preset = GetPreset(kind);
    comp.Kind = static_cast<uint8_t>(preset.Kind);
    comp.Length = preset.DefaultLength;
    comp.Width = preset.DefaultWidth;
    comp.Height = preset.DefaultHeight;
    comp.BaySpacing = preset.DefaultBay;
    if (preset.Family == StructureFamily::Bridge)
    {
        comp.DeckRise = 0.28f;
        comp.ArchRise = 0.88f;
        comp.WaterLevel = preset.SupportsWater ? -0.35f : -10.0f;
    }
    else if (preset.Family == StructureFamily::Pool)
    {
        comp.WaterLevel = -0.125f;
    }
    else
    {
        comp.WaterLevel = -10.0f;
    }
    SanitizeKonstruktComponent(comp);
}

inline Components::KonstruktStructure MakeKonstruktComponent(StructureKind kind, uint32_t seed = 7u)
{
    Components::KonstruktStructure comp{};
    comp.Seed = seed;
    ApplyPresetDefaults(comp, kind);
    return comp;
}

} // namespace GameEngine::KonstruktJs
