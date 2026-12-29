#pragma once

#include "GroundsJsCatalog.h"
#include "GroundsJsTypes.h"

#include <algorithm>
#include <cstdint>
#include <type_traits>

namespace GameEngine::Components
{

/// Authored procedural ground surface with optional reactive heightfield deformation.
/// Trivially copyable POD for ECS storage, scene serialization, and snapshot undo/redo.
struct GroundsSurface
{
    uint32_t Seed = 815u;
    uint8_t Surface = static_cast<uint8_t>(GroundsJs::GroundSurfaceId::Snow);
    uint8_t Reactive = static_cast<uint8_t>(GroundsJs::ReactiveMaterial::Snow);
    uint8_t Quality = static_cast<uint8_t>(GroundsJs::QualityTier::Medium);
    bool ReactiveEnabled = true;

    bool PreviewFootprints = true;
    bool PreviewRuts = false;
    bool CastsShadows = true;
    bool DoubleSided = false;

    float SizeX = 8.0f;
    float SizeZ = 8.0f;
    int32_t Resolution = 96;
    float Depth = 0.46f;
    float Relief = 0.55f;
    float Wetness = 0.15f;
    float Wear = 0.25f;
    float Snowfall = 0.0f;
    float Wind = 0.0f;

    uint32_t Revision = 1u;

    bool operator==(const GroundsSurface&) const = default;
};

static_assert(std::is_trivially_copyable_v<GroundsSurface>,
              "GroundsSurface must remain trivially copyable.");
static_assert(sizeof(GroundsSurface) <= 128u,
              "GroundsSurface must stay compact (<= 128 bytes).");

} // namespace GameEngine::Components

namespace GameEngine::GroundsJs
{

inline void SanitizeGroundsSurfaceComponent(Components::GroundsSurface& comp)
{
    if (comp.Surface >= static_cast<uint8_t>(GroundSurfaceId::Count))
        comp.Surface = static_cast<uint8_t>(GroundSurfaceId::Snow);
    if (comp.Reactive >= static_cast<uint8_t>(ReactiveMaterial::Count))
        comp.Reactive = static_cast<uint8_t>(ReactiveMaterial::Snow);
    if (comp.Quality >= static_cast<uint8_t>(QualityTier::Count))
        comp.Quality = static_cast<uint8_t>(QualityTier::Medium);

    comp.SizeX = std::clamp(comp.SizeX, 1.0f, 64.0f);
    comp.SizeZ = std::clamp(comp.SizeZ, 1.0f, 64.0f);
    comp.Resolution = std::clamp((comp.Resolution / 16) * 16, 32, 256);
    comp.Depth = std::clamp(comp.Depth, 0.02f, 1.5f);
    comp.Relief = std::clamp(comp.Relief, 0.0f, 3.0f);
    comp.Wetness = std::clamp(comp.Wetness, 0.0f, 1.0f);
    comp.Wear = std::clamp(comp.Wear, 0.0f, 1.0f);
    comp.Snowfall = std::clamp(comp.Snowfall, 0.0f, 0.2f);
    comp.Wind = std::clamp(comp.Wind, 0.0f, 1.0f);
}

inline Components::GroundsSurface MakeGroundsSurfaceComponent(GroundSurfaceId surfaceId)
{
    const GroundSurfaceDescriptor& desc = GetGroundSurfaceById(surfaceId);
    const SoilParameters soil = GetSoilParameters(desc.RecommendedReactive);
    Components::GroundsSurface comp{};
    comp.Surface = static_cast<uint8_t>(desc.Id);
    comp.Reactive = static_cast<uint8_t>(desc.RecommendedReactive);
    comp.ReactiveEnabled = !desc.Hard;
    comp.Depth = soil.Depth;
    comp.Wetness = soil.Wet * 0.35f;
    comp.PreviewFootprints = !desc.Hard;
    comp.PreviewRuts = (desc.Id == GroundSurfaceId::CartTrack ||
                        desc.Id == GroundSurfaceId::ForestTrack ||
                        desc.Id == GroundSurfaceId::RuttedIce);
    comp.Revision = 1u;
    SanitizeGroundsSurfaceComponent(comp);
    return comp;
}

} // namespace GameEngine::GroundsJs
