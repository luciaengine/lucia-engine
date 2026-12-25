#include "TerrainECS/TerrainSurface/TerrainSurfaceRulePresets.h"

#include "TerrainECS/TerrainDefaultSurfaceRules.h"
#include "Types/FormatNumber.h"

#include <iterator>
#include <string>

namespace GameEngine::TerrainECS
{
namespace
{

using Components::TerrainDomain;
using Components::TerrainSurfaceRulesEffect;
using Kind = Components::TerrainRuleConditionKind;

// Polar caps begin at 70 degrees of latitude and fade in over 8 degrees below it.
constexpr float32 kPolarCapLatitudeMin = 70.0f;
constexpr float32 kPolarCapLatitudeFeather = 8.0f;
constexpr float32 kLatitudeDegreesMax = 90.0f;
// Temperate rock in degrees: the default rows' raw band 0.30 to 0.65 is about 46 to 70 degrees.
constexpr float32 kTemperateRockSlopeMinDegrees = 70.0f;
constexpr float32 kTemperateRockSlopeFeatherDegrees = 24.0f;
constexpr float32 kSlopeDegreesMax = 90.0f;

// Steep ground in degrees: full rock from 57 degrees, fading in over the 25 degrees below.
constexpr float32 kSteepSlopeMinDegrees = 57.0f;
constexpr float32 kSteepSlopeFeatherDegrees = 25.0f;
// Desert summits: the top of the relief range reads as bare rock. Fractions of the range.
constexpr float32 kDesertRockRangeFractionMin = 0.85f;
constexpr float32 kDesertRockRangeFractionFeather = 0.15f;
// Barren lowlands: dust collects in the bottom of the relief range on gentle ground.
constexpr float32 kBarrenDustRangeFractionMax = 0.4f;
constexpr float32 kBarrenDustRangeFractionFeather = 0.2f;
// Dust on ground up to 46 degrees, gone by 60 degrees.
constexpr float32 kBarrenDustSlopeMaxDegrees = 46.0f;
constexpr float32 kBarrenDustSlopeFeatherDegrees = 14.0f;

TerrainSurfaceRulesEffect BaseRows(uint32 baseSlot)
{
    TerrainSurfaceRulesEffect fx{};
    fx.RuleCount = 1;
    fx.Rules[0].MaterialSlot = baseSlot;
    fx.Rules[0].Replace = true;
    return fx;
}

void AppendRule(TerrainSurfaceRulesEffect& fx, const Components::TerrainSurfaceRule& rule)
{
    fx.Rules[fx.RuleCount++] = rule;
}

Components::TerrainSurfaceRule SteepRock()
{
    return PlanetBandRule(kDefaultRockSlot, Kind::SlopeDegrees, kSteepSlopeMinDegrees, kSlopeDegreesMax,
                          kSteepSlopeFeatherDegrees);
}

Components::TerrainSurfaceRule PolarSnow()
{
    return PlanetBandRule(kDefaultSnowSlot, Kind::LatitudeDegrees, kPolarCapLatitudeMin, kLatitudeDegreesMax,
                          kPolarCapLatitudeFeather);
}

// The default planet rows with polar snow before rock, so cliffs at the poles stay rock. The
// rock row reads slope in degrees; the default rows keep raw slope to equal the planet shading.
TerrainSurfaceRulesEffect MakeTemperatePlanetRules(float32 minHeightMeters, float32 maxHeightMeters)
{
    TerrainSurfaceRulesEffect fx = MakeDefaultPlanetSurfaceRules(minHeightMeters, maxHeightMeters);
    fx.Rules[fx.RuleCount - 1] = PolarSnow();
    AppendRule(fx, PlanetBandRule(kDefaultRockSlot, Kind::SlopeDegrees, kTemperateRockSlopeMinDegrees,
                                  kSlopeDegreesMax, kTemperateRockSlopeFeatherDegrees));
    return fx;
}

TerrainSurfaceRulesEffect MakeDesertPlanetRules(float32 minHeightMeters, float32 maxHeightMeters)
{
    const float32 heightRange = maxHeightMeters - minHeightMeters;
    TerrainSurfaceRulesEffect fx = BaseRows(kDefaultDirtSlot);
    AppendRule(fx, PlanetBandRule(kDefaultRockSlot, Kind::HeightMeters,
                                  minHeightMeters + kDesertRockRangeFractionMin * heightRange,
                                  kDefaultHeightDomainMaxMeters, kDesertRockRangeFractionFeather * heightRange));
    AppendRule(fx, SteepRock());
    return fx;
}

TerrainSurfaceRulesEffect MakeIceMoonPlanetRules(float32, float32)
{
    TerrainSurfaceRulesEffect fx = BaseRows(kDefaultSnowSlot);
    AppendRule(fx, SteepRock());
    return fx;
}

TerrainSurfaceRulesEffect MakeBarrenPlanetRules(float32 minHeightMeters, float32 maxHeightMeters)
{
    const float32 heightRange = maxHeightMeters - minHeightMeters;
    TerrainSurfaceRulesEffect fx = BaseRows(kDefaultRockSlot);
    Components::TerrainSurfaceRule dust =
        PlanetBandRule(kDefaultDirtSlot, Kind::HeightMeters, minHeightMeters,
                       minHeightMeters + kBarrenDustRangeFractionMax * heightRange,
                       kBarrenDustRangeFractionFeather * heightRange);
    dust.ConditionCount = 2;
    dust.Conditions[1] = PlanetBandCondition(Kind::SlopeDegrees, 0.0f, kBarrenDustSlopeMaxDegrees,
                                             kBarrenDustSlopeFeatherDegrees);
    AppendRule(fx, dust);
    return fx;
}

inline Components::TerrainRuleCondition NoiseBand(float32 minVal, float32 maxVal, float32 feather,
                                                  float32 frequency, uint32 seed)
{
    Components::TerrainRuleCondition c{};
    c.Kind = Components::TerrainRuleConditionKind::Noise;
    c.FalloffCurve = Components::TerrainRuleFalloffCurve::Smoothstep;
    c.Min = minVal;
    c.Max = maxVal;
    c.Feather = feather;
    c.NoiseFrequency = frequency;
    c.NoiseSeed = seed;
    return c;
}

Components::TerrainSurfaceRule LowlandGrassRule()
{
    Components::TerrainSurfaceRule rule{};
    rule.MaterialSlot = kDefaultGrassSlot;
    rule.ConditionCount = 1;
    rule.Conditions[0] = SlopeBand(0.0f, kDefaultGrassSlopeMax, kDefaultGrassSlopeFeather);
    return rule;
}

Components::TerrainSurfaceRule ForestSoilPatchRule()
{
    Components::TerrainSurfaceRule rule{};
    rule.MaterialSlot = kDefaultDirtSlot;
    rule.Strength = 0.85f;
    rule.ConditionCount = 2;
    rule.Conditions[0] = SlopeBand(0.0f, 24.0f, 8.0f);
    rule.Conditions[1] = NoiseBand(0.52f, 1.0f, 0.14f, 0.035f, 409u);
    return rule;
}

Components::TerrainSurfaceRule AlpineSnowCapRule()
{
    Components::TerrainSurfaceRule rule{};
    rule.MaterialSlot = kDefaultSnowSlot;
    rule.ConditionCount = 1;
    rule.Conditions[0] = SlopeBand(0.0f, 26.0f, 8.0f);
    return rule;
}

TerrainSurfaceRulesEffect MakeAlpinePlanarRules(float32 minHeightMeters, float32 maxHeightMeters)
{
    const float32 heightRange = maxHeightMeters - minHeightMeters;
    TerrainSurfaceRulesEffect fx{};
    fx.RuleCount = 4;
    fx.Rules[0] = LowlandGrassRule();
    fx.Rules[1].MaterialSlot = kDefaultDirtSlot;
    fx.Rules[1].Strength = 0.9f;
    fx.Rules[1].ConditionCount = 2;
    fx.Rules[1].Conditions[0] = SlopeBand(14.0f, 29.0f, 7.0f);
    fx.Rules[1].Conditions[1] = NoiseBand(0.35f, 1.0f, 0.18f, 0.025f, 101u);
    fx.Rules[2].MaterialSlot = kDefaultRockSlot;
    fx.Rules[2].ConditionCount = 1;
    fx.Rules[2].Conditions[0] = SlopeBand(26.0f, kSlopeDegreesMax, 9.0f);
    fx.Rules[3].MaterialSlot = kDefaultSnowSlot;
    fx.Rules[3].ConditionCount = 2;
    fx.Rules[3].Conditions[0] = HeightBandMeters(minHeightMeters + 0.72f * heightRange,
                                                 kDefaultHeightDomainMaxMeters, 0.14f * heightRange);
    fx.Rules[3].Conditions[1] = SlopeBand(0.0f, 28.0f, 8.0f);
    return fx;
}

TerrainSurfaceRulesEffect MakeForestFloorPlanarRules(float32, float32)
{
    TerrainSurfaceRulesEffect fx{};
    fx.RuleCount = 3;
    fx.Rules[0].MaterialSlot = kDefaultGrassSlot;
    fx.Rules[0].Replace = true;
    fx.Rules[1] = ForestSoilPatchRule();
    fx.Rules[2].MaterialSlot = kDefaultRockSlot;
    fx.Rules[2].ConditionCount = 1;
    fx.Rules[2].Conditions[0] = SlopeBand(28.0f, kSlopeDegreesMax, 8.0f);
    return fx;
}

TerrainSurfaceRulesEffect MakeAridCanyonPlanarRules(float32 minHeightMeters, float32 maxHeightMeters)
{
    const float32 heightRange = maxHeightMeters - minHeightMeters;
    TerrainSurfaceRulesEffect fx{};
    fx.RuleCount = 3;
    fx.Rules[0].MaterialSlot = kDefaultDirtSlot;
    fx.Rules[0].Replace = true;
    fx.Rules[1].MaterialSlot = kDefaultRockSlot;
    fx.Rules[1].ConditionCount = 2;
    fx.Rules[1].Conditions[0] = SlopeBand(20.0f, kSlopeDegreesMax, 7.0f);
    fx.Rules[1].Conditions[1] = NoiseBand(0.28f, 1.0f, 0.20f, 0.03f, 707u);
    fx.Rules[2].MaterialSlot = kDefaultRockSlot;
    fx.Rules[2].ConditionCount = 1;
    fx.Rules[2].Conditions[0] = HeightBandMeters(minHeightMeters + 0.78f * heightRange,
                                                 kDefaultHeightDomainMaxMeters, 0.15f * heightRange);
    return fx;
}

constexpr TerrainSurfaceRulePreset kPresets[] = {
    {"Temperate", "Grass on gentle ground, dirt on shoulders, rock on steep ground, snow on high ground.",
     TerrainDomain::Planar, MakeDefaultTerrainSurfaceRules},
    {"Temperate", "Grass in the lowlands, dirt and snow with height, polar snow caps, rock on steep ground.",
     TerrainDomain::Spherical, MakeTemperatePlanetRules},
    {"Desert", "Dirt everywhere, rock on summits and steep ground, no snow.",
     TerrainDomain::Spherical, MakeDesertPlanetRules},
    {"Ice Moon", "Snow everywhere, rock on steep ground.",
     TerrainDomain::Spherical, MakeIceMoonPlanetRules},
    {"Barren", "Rock everywhere, dirt in gentle lowlands.",
     TerrainDomain::Spherical, MakeBarrenPlanetRules},
    {"Alpine", "Grass lowlands, noise-broken dirt shoulders, steep rock cliffs, and slope-limited summit snow.",
     TerrainDomain::Planar, MakeAlpinePlanarRules},
    {"Forest Floor", "Lush grass base with noise-mottled dirt litter patches and rock on steep banks.",
     TerrainDomain::Planar, MakeForestFloorPlanarRules},
    {"Arid Canyon", "Dry dirt flats with noise-varied rock strata on mid-to-steep slopes and ridges.",
     TerrainDomain::Planar, MakeAridCanyonPlanarRules},
};

// A whole number of degrees: "57°".
std::string Degrees(float32 degrees)
{
    return FormatFixed(degrees, 0) + "\xC2\xB0"; // U+00B0 DEGREE SIGN
}

} // namespace

std::span<const TerrainSurfaceRulePreset> TerrainSurfaceRulePresets()
{
    return kPresets;
}

std::span<const TerrainSurfaceRuleTemplate> TerrainSurfaceRuleTemplates()
{
    static const TerrainSurfaceRuleTemplate kTemplates[] = {
        {"Snow at the poles",
         "Snow from " + Degrees(kPolarCapLatitudeMin) + " of latitude to each pole, fading in over "
             + Degrees(kPolarCapLatitudeFeather) + ".",
         true, PolarSnow},
        {"Rock on steep ground",
         "Rock from " + Degrees(kSteepSlopeMinDegrees) + " of slope, fading in over "
             + Degrees(kSteepSlopeFeatherDegrees) + ".",
         false, SteepRock},
        {"Lowland Grass",
         "Grass on gentle slopes up to " + Degrees(kDefaultGrassSlopeMax) + ", fading over "
             + Degrees(kDefaultGrassSlopeFeather) + ".",
         false, LowlandGrassRule},
        {"Forest Soil Patch (Noise)",
         "Noise-mottled dirt litter patches on slopes under 24\xC2\xB0.",
         false, ForestSoilPatchRule},
        {"Alpine Snow Cap",
         "Snow clinging to slopes gentler than 26\xC2\xB0.",
         false, AlpineSnowCapRule},
    };
    return kTemplates;
}

} // namespace GameEngine::TerrainECS
