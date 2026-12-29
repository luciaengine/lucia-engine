#pragma once

#include "AlltagCatalog.h"
#include "AlltagTypes.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <type_traits>

namespace GameEngine::Components
{

/// Authored AlltagJS procedural prop / folding furniture / street fixture component.
/// Trivially copyable POD for ECS storage, scene serialization, and snapshot undo/redo.
struct AlltagObject
{
    uint32_t Seed = 1981u;
    uint16_t KindIndex = AlltagJs::kAlltagDefaultKindIndex; // wheelbarrow
    uint16_t Year = 1981u;

    uint8_t Finish = static_cast<uint8_t>(AlltagJs::AlltagFinish::Pine);
    uint8_t Construction = static_cast<uint8_t>(AlltagJs::AlltagConstruction::Riveted);
    uint8_t Lod = static_cast<uint8_t>(AlltagJs::AlltagLod::Near);
    uint8_t AttachmentMode = static_cast<uint8_t>(AlltagJs::AlltagAttachmentMode::Ground);

    bool Repaired = false;
    bool CastsShadows = true;
    bool UseCustomColor = false;
    uint8_t Padding0 = 0u;

    float Wear = 0.35f;              // [0, 1]
    float PrimaryControl = 0.0f;     // primary articulation (fold/lift/tilt/lid/door/pull/flap/hatch/stroke/etc.)
    float SecondaryControl = 0.0f;   // secondary articulation (fill/load/distance/bottles/steer)
    float TertiaryControl = 0.0f;    // tertiary articulation (load on wheelbarrow)
    float Wetness = 0.0f;            // [0, 1] surface wetting darkening & roughness drop
    float GroundSlopeDeg = 0.0f;     // [-16, 16] tilt preview in degrees

    float CustomColorRgb[3] = {0.255f, 0.408f, 0.353f};
    float UpX = 0.0f;
    float UpY = 1.0f;
    float UpZ = 0.0f;

    uint32_t Revision = 1u;

    bool operator==(const AlltagObject&) const = default;
};

static_assert(std::is_trivially_copyable_v<AlltagObject>,
              "AlltagObject must remain trivially copyable.");
static_assert(sizeof(AlltagObject) <= 256u,
              "AlltagObject must stay compact (<= 256 bytes).");

} // namespace GameEngine::Components

namespace GameEngine::AlltagJs
{

inline void SanitizeAlltagObject(Components::AlltagObject& comp) noexcept
{
    if (comp.KindIndex >= kAlltagCatalogCount)
        comp.KindIndex = kAlltagDefaultKindIndex;
    if (comp.Year < 1800u) comp.Year = 1800u;
    if (comp.Year > 2200u) comp.Year = 2200u;
    if (comp.Finish >= static_cast<uint8_t>(AlltagFinish::Count))
        comp.Finish = static_cast<uint8_t>(AlltagFinish::Pine);
    if (comp.Construction > static_cast<uint8_t>(AlltagConstruction::Welded))
        comp.Construction = static_cast<uint8_t>(AlltagConstruction::Riveted);
    if (comp.Lod > static_cast<uint8_t>(AlltagLod::Far))
        comp.Lod = static_cast<uint8_t>(AlltagLod::Near);
    if (comp.AttachmentMode > static_cast<uint8_t>(AlltagAttachmentMode::Manual))
        comp.AttachmentMode = static_cast<uint8_t>(AlltagAttachmentMode::Ground);

    auto clampFinite = [](float& v, float lo, float hi, float fallback) noexcept {
        if (!std::isfinite(v)) v = fallback;
        v = std::clamp(v, lo, hi);
    };

    clampFinite(comp.Wear, 0.0f, 1.0f, 0.35f);
    clampFinite(comp.Wetness, 0.0f, 1.0f, 0.0f);
    clampFinite(comp.GroundSlopeDeg, -16.0f, 16.0f, 0.0f);
    for (float& c : comp.CustomColorRgb)
        clampFinite(c, 0.0f, 1.0f, 0.5f);

    const AlltagCatalogEntry& entry = GetCatalogEntry(comp.KindIndex);
    auto clampControl = [&](const char* name, float& val, float fallback) noexcept {
        if (!std::isfinite(val)) val = fallback;
        std::string_view sv(name ? name : "");
        if (sv == "distance")
            val = std::clamp(val, -100.0f, 100.0f);
        else if (sv == "bottles")
            val = std::round(std::clamp(val, 0.0f, 15.0f));
        else if (sv == "steer")
            val = std::clamp(val, -0.8f, 0.8f);
        else if (sv == "load" && std::string_view(entry.Kind) == "scale")
            val = std::clamp(val, 0.0f, entry.Capacity > 0.0f ? entry.Capacity : 15.0f);
        else
            val = std::clamp(val, 0.0f, 1.0f);
    };
    clampControl(entry.Control0, comp.PrimaryControl, entry.DefaultControl0);
    clampControl(entry.Control1, comp.SecondaryControl, entry.DefaultControl1);
    clampControl(entry.Control2, comp.TertiaryControl, entry.DefaultControl2);

    const float len = std::sqrt(comp.UpX * comp.UpX + comp.UpY * comp.UpY + comp.UpZ * comp.UpZ);
    if (!std::isfinite(len) || len < 1e-5f)
    {
        comp.UpX = 0.0f;
        comp.UpY = 1.0f;
        comp.UpZ = 0.0f;
    }
    else
    {
        comp.UpX /= len;
        comp.UpY /= len;
        comp.UpZ /= len;
        if (comp.UpY < 0.5f)
        {
            comp.UpX = 0.0f;
            comp.UpY = 1.0f;
            comp.UpZ = 0.0f;
        }
    }
}

inline AlltagPlan ToAlltagPlan(const Components::AlltagObject& comp)
{
    Components::AlltagObject clean = comp;
    SanitizeAlltagObject(clean);
    AlltagStyle style{};
    style.Year = static_cast<int32_t>(clean.Year);
    style.Finish = static_cast<AlltagFinish>(clean.Finish);
    style.Construction = static_cast<AlltagConstruction>(clean.Construction);
    style.Wear = clean.Wear;
    style.Repaired = clean.Repaired;
    style.CustomRgb = {{clean.CustomColorRgb[0], clean.CustomColorRgb[1], clean.CustomColorRgb[2]}};

    AlltagPlan plan = PlanObjectByIndex(clean.KindIndex, clean.Seed, {}, &style);
    plan.Attachment = static_cast<AlltagAttachmentMode>(clean.AttachmentMode);
    plan.Control0 = clean.PrimaryControl;
    plan.Control1 = clean.SecondaryControl;
    plan.Control2 = clean.TertiaryControl;
    plan.Up = Mathematics::Vector3(clean.UpX, clean.UpY, clean.UpZ);
    return plan;
}

inline Components::AlltagObject MakeAlltagObjectComponent(std::size_t kindIndex, uint32_t seed = 1981u)
{
    Components::AlltagObject comp{};
    if (kindIndex >= kAlltagCatalogCount)
        kindIndex = kAlltagDefaultKindIndex;
    const AlltagCatalogEntry& entry = GetCatalogEntry(kindIndex);
    comp.Seed = seed;
    comp.KindIndex = static_cast<uint16_t>(kindIndex);
    comp.PrimaryControl = entry.DefaultControl0;
    comp.SecondaryControl = entry.DefaultControl1;
    comp.TertiaryControl = entry.DefaultControl2;
    comp.Revision = 1u;
    SanitizeAlltagObject(comp);
    return comp;
}

} // namespace GameEngine::AlltagJs
