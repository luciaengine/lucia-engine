#pragma once

// Adapted from WeedsJS (https://github.com/maxliebscher/WeedsJS, MIT License,
// commit 67726edff2b001a8e9339b94774af5aaf0f39a2b).

#include "WeedsCatalog.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <type_traits>

namespace GameEngine::Components
{

/// Authored procedural vegetation field component.
/// Trivially copyable POD for ECS storage, scene serialization, and snapshot undo/redo.
struct WeedsField
{
    uint32_t Seed = 713u;
    uint8_t Mode = static_cast<uint8_t>(WeedsJs::FieldMode::Grass);
    uint8_t GrassStyle = static_cast<uint8_t>(WeedsJs::GrassStyle::Meadow);
    uint8_t Training = static_cast<uint8_t>(WeedsJs::VineyardTraining::SingleArch);
    uint8_t Season = static_cast<uint8_t>(WeedsJs::Season::Peak);

    uint8_t Cultivation = static_cast<uint8_t>(WeedsJs::CultivationStyle::Rows);
    uint8_t SurfaceKind = static_cast<uint8_t>(WeedsJs::SurfaceKind::CushionMoss);
    uint8_t CastsShadows = 1u;
    uint8_t Padding0 = 0u;

    int32_t SpeciesIndex = 0;
    int32_t MaxInstances = 240;

    float Extent = 5.0f;
    float RowSpacing = 0.0f; // 0 = use species/style default
    float Spacing = 0.0f;    // 0 = use species/style default
    float HeightScale = 1.0f;
    float Jitter = 0.35f;

    float Growth = 1.0f;
    float Maturity = 0.59f;
    float Wetness = 0.0f;
    float Drought = 0.0f;
    float CutHeight = 0.022f;

    float Clumping = 0.66f;
    float FlowerDensity = 1.0f;

    float WindX = 0.93f;
    float WindZ = 0.36f;
    float GustStrength = 1.0f;
    float WindTime = 0.0f;

    uint32_t Revision = 1u;

    bool operator==(const WeedsField&) const = default;
};

static_assert(std::is_trivially_copyable_v<WeedsField>,
              "WeedsField must remain trivially copyable.");
static_assert(sizeof(WeedsField) <= 128u,
              "WeedsField must stay compact (<= 128 bytes).");

} // namespace GameEngine::Components

namespace GameEngine::WeedsJs
{

inline void SanitizeWeedsField(Components::WeedsField& c) noexcept
{
    auto clampFinite = [](float v, float lo, float hi, float fallback) noexcept {
        if (!std::isfinite(v))
            return fallback;
        return std::clamp(v, lo, hi);
    };

    if (c.Mode >= static_cast<uint8_t>(FieldMode::Count))
        c.Mode = static_cast<uint8_t>(FieldMode::Grass);
    if (c.GrassStyle >= static_cast<uint8_t>(GrassStyle::Count))
        c.GrassStyle = static_cast<uint8_t>(GrassStyle::Meadow);
    if (c.Training >= static_cast<uint8_t>(VineyardTraining::Count))
        c.Training = static_cast<uint8_t>(VineyardTraining::SingleArch);
    if (c.Season >= static_cast<uint8_t>(Season::Count))
        c.Season = static_cast<uint8_t>(Season::Peak);
    if (c.Cultivation >= static_cast<uint8_t>(CultivationStyle::Count))
        c.Cultivation = static_cast<uint8_t>(CultivationStyle::Rows);
    if (c.SurfaceKind >= static_cast<uint8_t>(SurfaceKind::Count))
        c.SurfaceKind = static_cast<uint8_t>(SurfaceKind::CushionMoss);
    c.CastsShadows = c.CastsShadows ? 1u : 0u;
    c.Padding0 = 0u;

    c.SpeciesIndex = std::clamp(c.SpeciesIndex, 0, GetCropCatalogCount() - 1);
    c.MaxInstances = std::clamp(c.MaxInstances, 8, 1024);

    c.Extent = clampFinite(c.Extent, 1.0f, 30.0f, 5.0f);
    c.RowSpacing = clampFinite(c.RowSpacing, 0.0f, 6.0f, 0.0f);
    c.Spacing = clampFinite(c.Spacing, 0.0f, 4.0f, 0.0f);
    c.HeightScale = clampFinite(c.HeightScale, 0.15f, 3.0f, 1.0f);
    c.Jitter = clampFinite(c.Jitter, 0.0f, 1.0f, 0.35f);

    c.Growth = clampFinite(c.Growth, 0.0f, 1.0f, 1.0f);
    c.Maturity = clampFinite(c.Maturity, 0.0f, 1.0f, 0.59f);
    c.Wetness = clampFinite(c.Wetness, 0.0f, 1.0f, 0.0f);
    c.Drought = clampFinite(c.Drought, 0.0f, 1.0f, 0.0f);
    c.CutHeight = clampFinite(c.CutHeight, 0.0f, 0.5f, 0.022f);

    c.Clumping = clampFinite(c.Clumping, 0.0f, 1.0f, 0.66f);
    c.FlowerDensity = clampFinite(c.FlowerDensity, 0.0f, 2.0f, 1.0f);

    c.WindX = clampFinite(c.WindX, -5.0f, 5.0f, 0.93f);
    c.WindZ = clampFinite(c.WindZ, -5.0f, 5.0f, 0.36f);
    c.GustStrength = clampFinite(c.GustStrength, 0.0f, 2.0f, 1.0f);
    c.WindTime = clampFinite(c.WindTime, 0.0f, 100000.0f, 0.0f);
}

} // namespace GameEngine::WeedsJs
