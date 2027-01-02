#pragma once

#include "AnimaJsTypes.h"

#include <cstdint>
#include <type_traits>

namespace GameEngine::Components
{

/// Authored procedural animaJS wildlife creature component.
/// Trivially copyable POD for ECS storage, scene serialization, and snapshot undo/redo.
struct AnimaCreature
{
    uint16_t SpeciesIndex = 121u; // Default: European robin ("robin"); sanitized safely
    uint8_t Activity = static_cast<uint8_t>(AnimaJs::AnimalActivity::Auto);
    uint8_t DetailLevel = static_cast<uint8_t>(AnimaJs::AnimalDetailLevel::Medium);
    uint32_t Seed = 1u;

    float Scale = 1.0f;
    float Phase = 0.0f;
    float AnimationSpeed = 1.0f;
    float WingbeatScale = 1.0f;
    float StrideAmplitude = 1.0f;
    float BodyTilt = 0.0f;
    float WingSpread = 1.0f;
    float TailSway = 1.0f;
    float GaitDuty = 0.62f;

    float ColorTintR = 1.0f;
    float ColorTintG = 1.0f;
    float ColorTintB = 1.0f;
    float Roughness = 0.68f;
    float Metallic = 0.0f;

    bool Playing = true;
    bool CastsShadows = true;
    bool PreferSculpted = true;
    uint8_t Padding0 = 0u;
    uint32_t Revision = 1u;

    bool operator==(const AnimaCreature&) const = default;
};

static_assert(std::is_trivially_copyable_v<AnimaCreature>,
              "AnimaCreature must remain trivially copyable.");
static_assert(sizeof(AnimaCreature) <= 256u,
              "AnimaCreature must stay compact (<= 256 bytes).");

} // namespace GameEngine::Components

namespace GameEngine::AnimaJs
{

inline AnimalSettings ToAnimalSettings(const Components::AnimaCreature& comp)
{
    AnimalSettings s{};
    s.SpeciesIndex = comp.SpeciesIndex;
    s.Activity = (comp.Activity < static_cast<uint8_t>(AnimalActivity::Count))
        ? static_cast<AnimalActivity>(comp.Activity)
        : AnimalActivity::Auto;
    s.DetailLevel = (comp.DetailLevel < static_cast<uint8_t>(AnimalDetailLevel::Count))
        ? static_cast<AnimalDetailLevel>(comp.DetailLevel)
        : AnimalDetailLevel::Medium;
    s.Seed = comp.Seed;
    s.Scale = comp.Scale;
    s.Phase = comp.Phase;
    s.AnimationSpeed = comp.AnimationSpeed;
    s.Playing = comp.Playing;
    s.WingbeatScale = comp.WingbeatScale;
    s.StrideAmplitude = comp.StrideAmplitude;
    s.BodyTilt = comp.BodyTilt;
    s.WingSpread = comp.WingSpread;
    s.TailSway = comp.TailSway;
    s.GaitDuty = comp.GaitDuty;
    s.ColorTintR = comp.ColorTintR;
    s.ColorTintG = comp.ColorTintG;
    s.ColorTintB = comp.ColorTintB;
    s.Roughness = comp.Roughness;
    s.Metallic = comp.Metallic;
    s.CastsShadows = comp.CastsShadows;
    s.PreferSculpted = comp.PreferSculpted;
    s.Sanitize();
    return s;
}

inline Components::AnimaCreature MakeAnimaCreature(const AnimalSettings& settings)
{
    AnimalSettings clean = settings;
    clean.Sanitize();
    Components::AnimaCreature comp{};
    comp.SpeciesIndex = clean.SpeciesIndex;
    comp.Activity = static_cast<uint8_t>(clean.Activity);
    comp.DetailLevel = static_cast<uint8_t>(clean.DetailLevel);
    comp.Seed = clean.Seed;
    comp.Scale = clean.Scale;
    comp.Phase = clean.Phase;
    comp.AnimationSpeed = clean.AnimationSpeed;
    comp.WingbeatScale = clean.WingbeatScale;
    comp.StrideAmplitude = clean.StrideAmplitude;
    comp.BodyTilt = clean.BodyTilt;
    comp.WingSpread = clean.WingSpread;
    comp.TailSway = clean.TailSway;
    comp.GaitDuty = clean.GaitDuty;
    comp.ColorTintR = clean.ColorTintR;
    comp.ColorTintG = clean.ColorTintG;
    comp.ColorTintB = clean.ColorTintB;
    comp.Roughness = clean.Roughness;
    comp.Metallic = clean.Metallic;
    comp.Playing = clean.Playing;
    comp.CastsShadows = clean.CastsShadows;
    comp.PreferSculpted = clean.PreferSculpted;
    comp.Revision = 1u;
    return comp;
}

inline void SanitizeAnimaCreature(Components::AnimaCreature& comp)
{
    const AnimalSettings clean = ToAnimalSettings(comp);
    comp.SpeciesIndex = clean.SpeciesIndex;
    comp.Activity = static_cast<uint8_t>(clean.Activity);
    comp.DetailLevel = static_cast<uint8_t>(clean.DetailLevel);
    comp.Scale = clean.Scale;
    comp.Phase = clean.Phase;
    comp.AnimationSpeed = clean.AnimationSpeed;
    comp.WingbeatScale = clean.WingbeatScale;
    comp.StrideAmplitude = clean.StrideAmplitude;
    comp.BodyTilt = clean.BodyTilt;
    comp.WingSpread = clean.WingSpread;
    comp.TailSway = clean.TailSway;
    comp.GaitDuty = clean.GaitDuty;
    comp.ColorTintR = clean.ColorTintR;
    comp.ColorTintG = clean.ColorTintG;
    comp.ColorTintB = clean.ColorTintB;
    comp.Roughness = clean.Roughness;
    comp.Metallic = clean.Metallic;
}

} // namespace GameEngine::AnimaJs
