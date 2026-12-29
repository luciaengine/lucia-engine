#pragma once

#include "GeoloFormationBuilder.h"
#include "GeoloJsTypes.h"

#include <algorithm>
#include <cstdint>
#include <type_traits>

namespace GameEngine::Components
{

/// Authored procedural geological formation / stone component.
/// Trivially copyable POD for ECS storage, scene serialization, and snapshot undo/redo.
struct GeoloFormation
{
    uint32_t Seed = 42u;
    uint8_t Mode = static_cast<uint8_t>(GeoloJs::GeoloMode::Outcrop);
    uint8_t Variant = 0u;
    uint8_t Rock = static_cast<uint8_t>(GeoloJs::Lithology::Sandstone);
    uint8_t Lod = static_cast<uint8_t>(GeoloJs::LodTier::Mid);

    float Process = 0.55f;         // cooling / erosion / shrinkage / rain / porosity
    float Weathering = 0.35f;
    float Transport = 0.0f;        // fluvial rounding (0 = angular, 1 = river cobble)
    float StrataStrength = 0.65f;
    float FractureDensity = 0.50f;

    float ScaleX = 1.0f;
    float ScaleY = 1.0f;
    float ScaleZ = 1.0f;

    int32_t GravelCount = 28;
    float GravelSpread = 2.4f;

    bool CastsShadows = true;
    uint8_t Padding0[3] = {0u, 0u, 0u};
    uint32_t Revision = 1u;

    bool operator==(const GeoloFormation&) const = default;

    void Sanitize() noexcept
    {
        if (Mode >= static_cast<uint8_t>(GeoloJs::GeoloMode::Count))
            Mode = static_cast<uint8_t>(GeoloJs::GeoloMode::Outcrop);
        const auto modeEnum = static_cast<GeoloJs::GeoloMode>(Mode);
        const uint8_t varCount = GeoloJs::VariantCountForMode(modeEnum);
        if (Variant >= varCount)
            Variant = 0u;
        if (Rock >= static_cast<uint8_t>(GeoloJs::Lithology::Count))
            Rock = static_cast<uint8_t>(GeoloJs::Lithology::Sandstone);
        if (Lod >= static_cast<uint8_t>(GeoloJs::LodTier::Count))
            Lod = static_cast<uint8_t>(GeoloJs::LodTier::Mid);

        Process = GeoloJs::ClampFinite(Process, 0.0f, 1.0f, 0.55f);
        Weathering = GeoloJs::ClampFinite(Weathering, 0.0f, 1.0f, 0.35f);
        Transport = GeoloJs::ClampFinite(Transport, 0.0f, 1.0f, 0.0f);
        StrataStrength = GeoloJs::ClampFinite(StrataStrength, 0.0f, 1.0f, 0.65f);
        FractureDensity = GeoloJs::ClampFinite(FractureDensity, 0.0f, 1.0f, 0.50f);

        ScaleX = GeoloJs::ClampFinite(ScaleX, 0.1f, 8.0f, 1.0f);
        ScaleY = GeoloJs::ClampFinite(ScaleY, 0.1f, 8.0f, 1.0f);
        ScaleZ = GeoloJs::ClampFinite(ScaleZ, 0.1f, 8.0f, 1.0f);

        GravelCount = std::clamp(GravelCount, 1, 160);
        GravelSpread = GeoloJs::ClampFinite(GravelSpread, 0.4f, 16.0f, 2.4f);
        if (Revision == 0u)
            Revision = 1u;
    }
};

static_assert(std::is_trivially_copyable_v<GeoloFormation>,
              "GeoloFormation must remain trivially copyable.");
static_assert(sizeof(GeoloFormation) <= 128u,
              "GeoloFormation must stay compact (<= 128 bytes).");

} // namespace GameEngine::Components

namespace GameEngine::GeoloJs
{

inline FormationBuildParams ToFormationParams(const Components::GeoloFormation& comp) noexcept
{
    Components::GeoloFormation clean = comp;
    clean.Sanitize();
    FormationBuildParams p{};
    p.Mode = static_cast<GeoloMode>(clean.Mode);
    p.Variant = clean.Variant;
    p.Rock = static_cast<Lithology>(clean.Rock);
    p.Lod = static_cast<LodTier>(clean.Lod);
    p.Seed = clean.Seed;
    p.Process = clean.Process;
    p.Weathering = clean.Weathering;
    p.Transport = clean.Transport;
    p.StrataStrength = clean.StrataStrength;
    p.FractureDensity = clean.FractureDensity;
    p.Scale = {clean.ScaleX, clean.ScaleY, clean.ScaleZ};
    p.GravelCount = clean.GravelCount;
    p.GravelSpread = clean.GravelSpread;
    return p;
}

} // namespace GameEngine::GeoloJs
