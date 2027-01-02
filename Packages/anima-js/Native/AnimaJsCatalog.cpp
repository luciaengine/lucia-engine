#include "AnimaJsCatalog.h"

#include "Types/FlatMap.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace GameEngine::AnimaJs
{
namespace
{

#include "AnimaJsCatalogData.inl"

const FlatMap<std::string_view, uint16_t>& GetKeyLookup()
{
    static const FlatMap<std::string_view, uint16_t> kMap = []() {
        FlatMap<std::string_view, uint16_t> map;
        map.Reserve(kSpecies.size());
        for (const SpeciesInfo& s : kSpecies)
            map.InsertOrAssign(std::string_view(s.Key), s.Index);
        return map;
    }();
    return kMap;
}

bool StrContains(std::string_view haystack, std::string_view needle) noexcept
{
    return haystack.find(needle) != std::string_view::npos;
}

void ApplySpeciesPalette(const SpeciesInfo& s, ArchetypeProportions& p) noexcept
{
    const std::string_view key(s.Key);

    if (s.Kind == AnimalKind::Bird)
    {
        if (StrContains(key, "robin")) { p.BaseColorR = 0.62f; p.BaseColorG = 0.36f; p.BaseColorB = 0.24f; }
        else if (StrContains(key, "swan") || StrContains(key, "egret") || StrContains(key, "stork")) { p.BaseColorR = 0.88f; p.BaseColorG = 0.87f; p.BaseColorB = 0.83f; }
        else if (StrContains(key, "crow") || StrContains(key, "blackbird") || StrContains(key, "coot") || StrContains(key, "starling") || StrContains(key, "cormorant")) { p.BaseColorR = 0.16f; p.BaseColorG = 0.17f; p.BaseColorB = 0.19f; }
        else if (StrContains(key, "kingfisher") || StrContains(key, "blue-tit")) { p.BaseColorR = 0.22f; p.BaseColorG = 0.46f; p.BaseColorB = 0.58f; }
        else if (StrContains(key, "goldfinch") || StrContains(key, "yellowhammer") || StrContains(key, "duckling") || StrContains(key, "gosling") || StrContains(key, "chick")) { p.BaseColorR = 0.72f; p.BaseColorG = 0.60f; p.BaseColorB = 0.28f; }
        else if (StrContains(key, "mallard")) { p.BaseColorR = 0.28f; p.BaseColorG = 0.38f; p.BaseColorB = 0.30f; }
        else if (StrContains(key, "owl")) { p.BaseColorR = 0.58f; p.BaseColorG = 0.50f; p.BaseColorB = 0.40f; }
        else if (StrContains(key, "peacock")) { p.BaseColorR = 0.18f; p.BaseColorG = 0.42f; p.BaseColorB = 0.46f; }
        else { p.BaseColorR = 0.46f; p.BaseColorG = 0.40f; p.BaseColorB = 0.34f; }
        p.Roughness = 0.76f;
        p.Metallic = 0.0f;
        return;
    }

    if (s.Kind == AnimalKind::Insect)
    {
        if (StrContains(key, "dragonfly") || StrContains(key, "damselfly") || StrContains(key, "rose-chafer") || StrContains(key, "jewel-beetle"))
        {
            p.BaseColorR = 0.22f; p.BaseColorG = 0.48f; p.BaseColorB = 0.40f;
            p.Roughness = 0.30f; p.Metallic = 0.45f;
        }
        else if (StrContains(key, "ladybird") || StrContains(key, "firebug"))
        {
            p.BaseColorR = 0.72f; p.BaseColorG = 0.22f; p.BaseColorB = 0.18f;
            p.Roughness = 0.32f; p.Metallic = 0.05f;
        }
        else if (StrContains(key, "bee") || StrContains(key, "hornet") || StrContains(key, "wasp") || StrContains(key, "brimstone"))
        {
            p.BaseColorR = 0.76f; p.BaseColorG = 0.62f; p.BaseColorB = 0.24f;
            p.Roughness = 0.58f; p.Metallic = 0.0f;
        }
        else if (StrContains(key, "common-blue"))
        {
            p.BaseColorR = 0.30f; p.BaseColorG = 0.46f; p.BaseColorB = 0.68f;
            p.Roughness = 0.45f; p.Metallic = 0.12f;
        }
        else if (StrContains(key, "monarch") || StrContains(key, "peacock") || StrContains(key, "red-admiral"))
        {
            p.BaseColorR = 0.70f; p.BaseColorG = 0.42f; p.BaseColorB = 0.22f;
            p.Roughness = 0.60f; p.Metallic = 0.0f;
        }
        else if (StrContains(key, "glow-worm"))
        {
            p.BaseColorR = 0.28f; p.BaseColorG = 0.32f; p.BaseColorB = 0.24f;
            p.Roughness = 0.46f; p.Metallic = 0.0f;
        }
        else
        {
            p.BaseColorR = 0.24f; p.BaseColorG = 0.22f; p.BaseColorB = 0.18f;
            p.Roughness = 0.38f; p.Metallic = 0.18f;
        }
        return;
    }

    if (s.Kind == AnimalKind::Amphibian)
    {
        if (StrContains(key, "tree-frog")) { p.BaseColorR = 0.34f; p.BaseColorG = 0.56f; p.BaseColorB = 0.26f; }
        else if (StrContains(key, "fire-salamander")) { p.BaseColorR = 0.24f; p.BaseColorG = 0.22f; p.BaseColorB = 0.18f; }
        else if (StrContains(key, "alpine-salamander")) { p.BaseColorR = 0.14f; p.BaseColorG = 0.14f; p.BaseColorB = 0.15f; }
        else { p.BaseColorR = 0.38f; p.BaseColorG = 0.42f; p.BaseColorB = 0.26f; }
        p.Roughness = 0.28f;
        p.Metallic = 0.0f;
        return;
    }

    if (s.Kind == AnimalKind::Reptile)
    {
        if (StrContains(key, "sand-lizard")) { p.BaseColorR = 0.36f; p.BaseColorG = 0.48f; p.BaseColorB = 0.28f; }
        else if (StrContains(key, "grass-snake")) { p.BaseColorR = 0.28f; p.BaseColorG = 0.36f; p.BaseColorB = 0.26f; }
        else { p.BaseColorR = 0.44f; p.BaseColorG = 0.38f; p.BaseColorB = 0.30f; }
        p.Roughness = 0.42f;
        p.Metallic = 0.0f;
        return;
    }

    if (s.Kind == AnimalKind::Fish)
    {
        p.BaseColorR = 0.56f; p.BaseColorG = 0.60f; p.BaseColorB = 0.62f;
        p.Roughness = 0.26f; p.Metallic = 0.30f;
        return;
    }

    if (s.Kind == AnimalKind::Mollusc)
    {
        if (StrContains(key, "red-slug")) { p.BaseColorR = 0.58f; p.BaseColorG = 0.28f; p.BaseColorB = 0.18f; }
        else { p.BaseColorR = 0.62f; p.BaseColorG = 0.55f; p.BaseColorB = 0.44f; }
        p.Roughness = 0.30f;
        p.Metallic = 0.0f;
        return;
    }

    if (s.Kind == AnimalKind::Annelid)
    {
        p.BaseColorR = 0.58f; p.BaseColorG = 0.36f; p.BaseColorB = 0.32f;
        p.Roughness = 0.34f;
        p.Metallic = 0.0f;
        return;
    }

    if (s.Kind == AnimalKind::Cnidarian)
    {
        p.BaseColorR = 0.68f; p.BaseColorG = 0.74f; p.BaseColorB = 0.82f;
        p.Roughness = 0.18f;
        p.Metallic = 0.0f;
        return;
    }

    if (s.Kind == AnimalKind::Crustacean)
    {
        p.BaseColorR = 0.30f; p.BaseColorG = 0.36f; p.BaseColorB = 0.24f;
        p.Roughness = 0.40f;
        p.Metallic = 0.08f;
        return;
    }

    if (s.Kind == AnimalKind::Echinoderm)
    {
        p.BaseColorR = 0.68f; p.BaseColorG = 0.36f; p.BaseColorB = 0.22f;
        p.Roughness = 0.65f;
        p.Metallic = 0.0f;
        return;
    }

    // Mammals
    if (key == "harbour-seal")
    {
        p.BaseColorR = 0.46f; p.BaseColorG = 0.48f; p.BaseColorB = 0.49f;
        p.Roughness = 0.34f;
        p.Metallic = 0.0f;
        return;
    }
    if (StrContains(key, "fox") || StrContains(key, "red-squirrel")) { p.BaseColorR = 0.64f; p.BaseColorG = 0.32f; p.BaseColorB = 0.18f; }
    else if (StrContains(key, "sheep") || StrContains(key, "lamb") || StrContains(key, "white-cat") || StrContains(key, "mountain-hare")) { p.BaseColorR = 0.80f; p.BaseColorG = 0.78f; p.BaseColorB = 0.73f; }
    else if (StrContains(key, "wolf") || StrContains(key, "grey-horse") || StrContains(key, "badger") || StrContains(key, "donkey")) { p.BaseColorR = 0.46f; p.BaseColorG = 0.45f; p.BaseColorB = 0.43f; }
    else if (StrContains(key, "pig") || StrContains(key, "piglet")) { p.BaseColorR = 0.74f; p.BaseColorG = 0.58f; p.BaseColorB = 0.52f; }
    else if (StrContains(key, "deer") || StrContains(key, "roe") || StrContains(key, "horse") || StrContains(key, "brown-bear") || StrContains(key, "otter") || StrContains(key, "beaver")) { p.BaseColorR = 0.46f; p.BaseColorG = 0.32f; p.BaseColorB = 0.22f; }
    else if (StrContains(key, "black-cat") || StrContains(key, "friesian") || StrContains(key, "angus")) { p.BaseColorR = 0.16f; p.BaseColorG = 0.16f; p.BaseColorB = 0.17f; }
    else { p.BaseColorR = 0.52f; p.BaseColorG = 0.44f; p.BaseColorB = 0.36f; }
    p.Roughness = 0.78f;
    p.Metallic = 0.0f;
}

} // namespace

const char* KindToString(AnimalKind kind) noexcept
{
    switch (kind)
    {
        case AnimalKind::Insect: return "Insect";
        case AnimalKind::Annelid: return "Annelid";
        case AnimalKind::Mammal: return "Mammal";
        case AnimalKind::Amphibian: return "Amphibian";
        case AnimalKind::Bird: return "Bird";
        case AnimalKind::Reptile: return "Reptile";
        case AnimalKind::Mollusc: return "Mollusc";
        case AnimalKind::Fish: return "Fish";
        case AnimalKind::Cnidarian: return "Cnidarian";
        case AnimalKind::Crustacean: return "Crustacean";
        case AnimalKind::Echinoderm: return "Echinoderm";
        default: return "Unknown";
    }
}

const char* MotionToString(AnimalMotion motion) noexcept
{
    switch (motion)
    {
        case AnimalMotion::Patrol: return "Patrol";
        case AnimalMotion::Flower: return "Flower";
        case AnimalMotion::Walk: return "Walk";
        case AnimalMotion::Reed: return "Reed";
        case AnimalMotion::Hover: return "Hover";
        case AnimalMotion::Feeding: return "Feeding";
        case AnimalMotion::Skim: return "Skim";
        case AnimalMotion::Roof: return "Roof";
        case AnimalMotion::Forage: return "Forage";
        case AnimalMotion::Leaf: return "Leaf";
        case AnimalMotion::Flutter: return "Flutter";
        case AnimalMotion::Lace: return "Lace";
        case AnimalMotion::Dart: return "Dart";
        case AnimalMotion::Leap: return "Leap";
        case AnimalMotion::Sway: return "Sway";
        case AnimalMotion::Stalk: return "Stalk";
        case AnimalMotion::Jump: return "Jump";
        case AnimalMotion::Skate: return "Skate";
        case AnimalMotion::Dive: return "Dive";
        case AnimalMotion::Drift: return "Drift";
        case AnimalMotion::Scurry: return "Scurry";
        case AnimalMotion::Roost: return "Roost";
        case AnimalMotion::Search: return "Search";
        case AnimalMotion::Silk: return "Silk";
        case AnimalMotion::Trail: return "Trail";
        case AnimalMotion::Tucked: return "Tucked";
        case AnimalMotion::Glow: return "Glow";
        case AnimalMotion::Spring: return "Spring";
        case AnimalMotion::Sally: return "Sally";
        case AnimalMotion::Glimmer: return "Glimmer";
        case AnimalMotion::Burrow: return "Burrow";
        case AnimalMotion::Dig: return "Dig";
        case AnimalMotion::Creep: return "Creep";
        case AnimalMotion::Hop: return "Hop";
        case AnimalMotion::Crawl: return "Crawl";
        case AnimalMotion::Bird: return "Bird";
        case AnimalMotion::Stride: return "Stride";
        case AnimalMotion::Bound: return "Bound";
        case AnimalMotion::Amble: return "Amble";
        case AnimalMotion::Scuttle: return "Scuttle";
        case AnimalMotion::Slither: return "Slither";
        case AnimalMotion::Glide: return "Glide";
        case AnimalMotion::Swarm: return "Swarm";
        case AnimalMotion::Signal: return "Signal";
        case AnimalMotion::Hawking: return "Hawking";
        case AnimalMotion::School: return "School";
        case AnimalMotion::Hoof: return "Hoof";
        case AnimalMotion::Prowl: return "Prowl";
        case AnimalMotion::Paddle: return "Paddle";
        case AnimalMotion::Swim: return "Swim";
        case AnimalMotion::Undulate: return "Undulate";
        case AnimalMotion::Pulse: return "Pulse";
        case AnimalMotion::Sidestep: return "Sidestep";
        default: return "Unknown";
    }
}

const char* ActivityToString(AnimalActivity activity) noexcept
{
    switch (activity)
    {
        case AnimalActivity::Auto: return "Auto";
        case AnimalActivity::Idle: return "Idle";
        case AnimalActivity::Walk: return "Walk";
        case AnimalActivity::Flight: return "Flight";
        case AnimalActivity::Perch: return "Perch";
        case AnimalActivity::Swim: return "Swim";
        case AnimalActivity::Wade: return "Wade";
        case AnimalActivity::Ground: return "Ground";
        default: return "Auto";
    }
}

const char* DetailLevelToString(AnimalDetailLevel level) noexcept
{
    switch (level)
    {
        case AnimalDetailLevel::Low: return "Low";
        case AnimalDetailLevel::Medium: return "Medium";
        case AnimalDetailLevel::High: return "High";
        default: return "Medium";
    }
}

const char* BiomeToString(AnimalBiome biome) noexcept
{
    switch (biome)
    {
        case AnimalBiome::Meadow: return "Meadow";
        case AnimalBiome::Garden: return "Garden";
        case AnimalBiome::Hedgerow: return "Hedgerow";
        case AnimalBiome::Farmland: return "Farmland";
        case AnimalBiome::Woodland: return "Woodland";
        case AnimalBiome::Pond: return "Pond Margin";
        case AnimalBiome::River: return "Riverbank";
        case AnimalBiome::Town: return "Town";
        case AnimalBiome::Alpine: return "Alpine Slopes";
        case AnimalBiome::Sea: return "Coastal waters";
        default: return "Meadow";
    }
}

void AnimalSettings::Sanitize()
{
    const uint16_t maxIdx = static_cast<uint16_t>(GetSpeciesCount() > 0u ? GetSpeciesCount() - 1u : 0u);
    if (SpeciesIndex > maxIdx) SpeciesIndex = 0u;
    if (static_cast<uint8_t>(Activity) >= static_cast<uint8_t>(AnimalActivity::Count)) Activity = AnimalActivity::Auto;
    if (static_cast<uint8_t>(DetailLevel) >= static_cast<uint8_t>(AnimalDetailLevel::Count)) DetailLevel = AnimalDetailLevel::Medium;
    if (!std::isfinite(Scale) || Scale < 0.05f) Scale = 0.05f;
    if (Scale > 20.0f) Scale = 20.0f;
    if (!std::isfinite(Phase)) Phase = 0.0f;
    if (!std::isfinite(AnimationSpeed)) AnimationSpeed = 1.0f;
    AnimationSpeed = std::clamp(AnimationSpeed, 0.0f, 8.0f);
    if (!std::isfinite(WingbeatScale)) WingbeatScale = 1.0f;
    WingbeatScale = std::clamp(WingbeatScale, 0.1f, 4.0f);
    if (!std::isfinite(StrideAmplitude)) StrideAmplitude = 1.0f;
    StrideAmplitude = std::clamp(StrideAmplitude, 0.0f, 2.5f);
    if (!std::isfinite(BodyTilt)) BodyTilt = 0.0f;
    BodyTilt = std::clamp(BodyTilt, -1.0f, 1.0f);
    if (!std::isfinite(WingSpread)) WingSpread = 1.0f;
    WingSpread = std::clamp(WingSpread, 0.0f, 1.8f);
    if (!std::isfinite(TailSway)) TailSway = 1.0f;
    TailSway = std::clamp(TailSway, 0.0f, 2.5f);
    if (!std::isfinite(GaitDuty)) GaitDuty = 0.62f;
    GaitDuty = std::clamp(GaitDuty, 0.35f, 0.88f);
    ColorTintR = std::isfinite(ColorTintR) ? std::clamp(ColorTintR, 0.0f, 2.0f) : 1.0f;
    ColorTintG = std::isfinite(ColorTintG) ? std::clamp(ColorTintG, 0.0f, 2.0f) : 1.0f;
    ColorTintB = std::isfinite(ColorTintB) ? std::clamp(ColorTintB, 0.0f, 2.0f) : 1.0f;
    Roughness = std::isfinite(Roughness) ? std::clamp(Roughness, 0.04f, 1.0f) : 0.68f;
    Metallic = std::isfinite(Metallic) ? std::clamp(Metallic, 0.0f, 1.0f) : 0.0f;
}

std::span<const PackInfo> GetPacks() noexcept
{
    return kPacks;
}

std::span<const SpeciesInfo> GetSpeciesCatalog() noexcept
{
    return kSpecies;
}

std::size_t GetSpeciesCount() noexcept
{
    return kSpecies.size();
}

const PackInfo& GetPackInfo(AnimalPack pack) noexcept
{
    const std::size_t idx = static_cast<std::size_t>(pack);
    return kPacks[idx < kPacks.size() ? idx : 0u];
}

const SpeciesInfo& GetSpeciesByIndex(uint16_t index) noexcept
{
    return kSpecies[index < kSpecies.size() ? index : 0u];
}

const SpeciesInfo* FindSpeciesByKey(std::string_view key) noexcept
{
    const auto* found = GetKeyLookup().Find(key);
    if (!found)
        return nullptr;
    return &kSpecies[*found];
}

int32_t FindSpeciesIndexByKey(std::string_view key) noexcept
{
    const auto* found = GetKeyLookup().Find(key);
    return found ? static_cast<int32_t>(*found) : -1;
}

const HabitatRule& GetHabitatRule(uint16_t speciesIndex) noexcept
{
    return kHabitatRules[speciesIndex < kHabitatRules.size() ? speciesIndex : 0u];
}

ActivityCheckResult EvaluateSpeciesActivity(uint16_t speciesIndex, const BiomeQuery& query) noexcept
{
    ActivityCheckResult result{};
    if (speciesIndex >= kSpecies.size())
    {
        result.Reason = "Unknown species";
        return result;
    }

    const SpeciesInfo& sp = kSpecies[speciesIndex];
    const HabitatRule& rule = kHabitatRules[speciesIndex];
    result.Layer = rule.Layer;

    if (rule.BiomeMask == 0u)
    {
        result.Reason = "Outside the regional collection";
        return result;
    }

    const uint8_t biomeIdx = static_cast<uint8_t>(query.Biome);
    if (biomeIdx >= static_cast<uint8_t>(AnimalBiome::Count))
    {
        result.Reason = "Invalid biome";
        return result;
    }

    if ((rule.BiomeMask & static_cast<uint16_t>(1u << biomeIdx)) == 0u)
    {
        result.Reason = "Different biome";
        return result;
    }

    const uint8_t month = std::clamp<uint8_t>(query.Month, 1u, 12u);
    if (month < rule.StartMonth || month > rule.EndMonth)
    {
        result.Reason = "Out of season";
        return result;
    }

    const bool isWaterBiome = (query.Biome == AnimalBiome::Pond || query.Biome == AnimalBiome::River || query.Biome == AnimalBiome::Sea);
    const bool nearWater = query.AutoNearWater ? (query.NearWater || isWaterBiome) : query.NearWater;
    const bool rain = (query.Weather == AnimalWeather::Rain);
    const bool bright = (query.Weather == AnimalWeather::Sun);
    const float moisture = (query.Moisture >= 0.0f)
        ? std::clamp(query.Moisture, 0.0f, 1.0f)
        : (rain ? 0.94f : nearWater ? 0.79f : (query.Weather == AnimalWeather::Cloud ? 0.51f : 0.28f));
    const float cover = (query.Cover >= 0.0f)
        ? std::clamp(query.Cover, 0.0f, 1.0f)
        : ((query.Biome == AnimalBiome::Woodland || query.Biome == AnimalBiome::Hedgerow) ? 0.85f : 0.33f);
    const bool night = (query.Hour >= query.Sunset || query.Hour < query.Sunrise);
    const bool twilight = (query.Hour >= query.Sunset - 1.6f || query.Hour < query.Sunrise + 1.6f);
    const bool dusk = (query.Hour >= query.Sunset - 1.0f && query.Hour < query.Sunset + 3.0f);

    const std::string_view key(sp.Key);
    const bool needsWater = (rule.Layer == HabitatLayer::Water) ||
        (query.Biome == AnimalBiome::Sea) ||
        (rule.Layer == HabitatLayer::Shore && isWaterBiome) ||
        key == "dragonfly" || key == "damselfly" || key == "tree-frog" ||
        key == "marsh-frog" || key == "water-vole";
    if (needsWater && !nearWater)
    {
        result.Reason = "Needs nearby water";
        return result;
    }

    if (rule.Layer == HabitatLayer::Flowers && !query.Flowers)
    {
        result.Reason = "No flowers available";
        return result;
    }

    switch (rule.Cycle)
    {
        case HabitatCycle::Day:
        case HabitatCycle::Sun:
            if (night) { result.Reason = "Active by day"; return result; }
            if (rain && (rule.Cycle == HabitatCycle::Sun || key == "kestrel"))
            {
                result.Reason = "Sheltering from rain";
                return result;
            }
            break;
        case HabitatCycle::Night:
            if (!night) { result.Reason = "Active after sunset"; return result; }
            break;
        case HabitatCycle::Crepuscular:
            if (!twilight) { result.Reason = "Waiting for dusk or dawn"; return result; }
            if (rain) { result.Reason = "Sheltering from rain"; return result; }
            break;
        case HabitatCycle::Swarm:
            if (!nearWater) { result.Reason = "Needs nearby water"; return result; }
            if (rain) { result.Reason = "Sheltering from rain"; return result; }
            break;
        case HabitatCycle::Dusk:
            if (!dusk) { result.Reason = "Active around dusk"; return result; }
            if (rain) { result.Reason = "Sheltering from rain"; return result; }
            break;
        case HabitatCycle::Glow:
            if (!night) { result.Reason = "Waiting for sunset"; return result; }
            if (query.ArtificialLight) { result.Reason = "Too much artificial light"; return result; }
            if (rain) { result.Reason = "Sheltering from rain"; return result; }
            break;
        case HabitatCycle::Frog:
            if (!nearWater && moisture < 0.63f && !rain) { result.Reason = "Needs damp ground"; return result; }
            if (!nearWater && bright && !night && cover < 0.56f) { result.Reason = "Needs shade or water"; return result; }
            break;
        case HabitatCycle::Damp:
            if (query.AfterRain && moisture >= 0.62f) break;
            if (!rain && moisture < 0.62f) { result.Reason = "Waiting for damp soil"; return result; }
            if (!rain && !night && bright && cover < 0.72f) { result.Reason = "Waiting for shade"; return result; }
            break;
        case HabitatCycle::Any:
        default:
            break;
    }

    result.Active = true;
    result.Reason = "";
    return result;
}

std::vector<uint16_t> SelectSpeciesForBiome(const BiomeQuery& query)
{
    std::vector<uint16_t> out;
    out.reserve(64u);
    for (const SpeciesInfo& s : kSpecies)
    {
        if (s.IsRegional && EvaluateSpeciesActivity(s.Index, query).Active)
            out.push_back(s.Index);
    }
    return out;
}

ArchetypeProportions GetArchetypeProportions(uint16_t speciesIndex) noexcept
{
    return GetArchetypeProportions(GetSpeciesByIndex(speciesIndex));
}

ArchetypeProportions GetArchetypeProportions(const SpeciesInfo& s) noexcept
{
    ArchetypeProportions p{};
    const std::string_view key(s.Key);

    if (s.Kind == AnimalKind::Bird)
    {
        const float len = (s.LengthMeters > 0.01f) ? s.LengthMeters : 0.30f;
        const float span = (s.SpanMeters > 0.01f) ? s.SpanMeters : len * 1.65f;
        const bool isWater = (s.Pack == AnimalPack::Waterbirds || s.Pack == AnimalPack::FarmWater);
        const bool isWader = (s.DefaultActivity == AnimalActivity::Wade);
        p.BodyLength = len * 0.62f;
        p.BodyWidth = len * (isWater ? 0.30f : 0.24f);
        p.BodyHeight = len * (isWater ? 0.24f : 0.26f);
        p.NeckLength = len * (isWader ? 0.42f : (StrContains(key, "swan") ? 0.46f : 0.20f));
        p.HeadRadius = len * 0.11f;
        p.TailLength = len * (StrContains(key, "peacock") ? 0.85f : 0.34f);
        p.WingSpan = span;
        p.WingChord = span * 0.22f;
        p.LegLength = len * (isWader ? 0.68f : 0.30f);
        p.LegCount = 2u;
        p.WingPairs = 1u;
        p.DefaultBeatHz = (s.WingbeatHz > 0.1f) ? s.WingbeatHz : 7.5f;
        p.DefaultStrideHz = isWader ? 1.35f : 2.2f;
        p.HasBeak = true;
        p.ForkedTail = (StrContains(key, "swallow") || StrContains(key, "red-kite") || StrContains(key, "tern"));
        p.FanTail = (StrContains(key, "peacock") || StrContains(key, "turkey") || StrContains(key, "capercaillie") || StrContains(key, "black-grouse"));
    }
    else if (s.Kind == AnimalKind::Insect)
    {
        const bool isLarge = (key == "dragonfly" || key == "damselfly" || key == "hawk-moth" ||
                              key == "hercules-beetle" || key == "goliath-beetle" || key == "stag-beetle");
        const float len = isLarge ? 0.068f : 0.026f;
        const bool noWings = (s.Motion == AnimalMotion::Walk || s.Motion == AnimalMotion::Scurry ||
                              s.Motion == AnimalMotion::Trail || s.Motion == AnimalMotion::Tucked ||
                              s.Motion == AnimalMotion::Glow || s.Motion == AnimalMotion::Glimmer ||
                              s.Motion == AnimalMotion::Skate);
        const bool twoPairs = (s.Motion == AnimalMotion::Patrol || s.Motion == AnimalMotion::Reed ||
                               s.Motion == AnimalMotion::Lace || s.Motion == AnimalMotion::Flutter ||
                               s.Motion == AnimalMotion::Silk);
        p.BodyLength = len;
        p.BodyWidth = len * ((s.Motion == AnimalMotion::Patrol || s.Motion == AnimalMotion::Reed) ? 0.16f : 0.30f);
        p.BodyHeight = len * 0.24f;
        p.NeckLength = len * 0.10f;
        p.HeadRadius = len * 0.16f;
        p.TailLength = len * ((s.Motion == AnimalMotion::Patrol || s.Motion == AnimalMotion::Reed) ? 0.85f : 0.38f);
        p.WingSpan = noWings ? 0.0f : (s.Motion == AnimalMotion::Flutter ? len * 2.8f : (twoPairs ? len * 1.9f : len * 1.35f));
        p.WingChord = p.WingSpan * 0.28f;
        p.LegLength = len * (s.Motion == AnimalMotion::Skate ? 0.92f : 0.48f);
        p.LegCount = 6u;
        p.WingPairs = noWings ? 0u : (twoPairs ? 2u : 1u);
        p.DefaultBeatHz = (s.Motion == AnimalMotion::Flutter) ? 4.2f : 12.0f;
        p.DefaultStrideHz = (s.Motion == AnimalMotion::Scurry || s.Motion == AnimalMotion::Trail) ? 5.6f : 3.2f;
        p.HasAntennae = true;
    }
    else if (s.Kind == AnimalKind::Amphibian)
    {
        const bool frog = (s.Motion == AnimalMotion::Hop);
        const float len = frog ? 0.075f : 0.14f;
        p.BodyLength = len;
        p.BodyWidth = frog ? len * 0.56f : len * 0.22f;
        p.BodyHeight = frog ? len * 0.34f : len * 0.16f;
        p.NeckLength = len * 0.10f;
        p.HeadRadius = len * 0.24f;
        p.TailLength = frog ? 0.0f : len * 0.72f;
        p.LegLength = frog ? len * 0.92f : len * 0.32f;
        p.LegCount = 4u;
        p.DefaultStrideHz = frog ? 0.9f : 1.4f;
    }
    else if (s.Kind == AnimalKind::Reptile)
    {
        const bool slither = (s.Motion == AnimalMotion::Slither);
        const float len = slither ? 0.78f : 0.19f;
        p.BodyLength = len;
        p.BodyWidth = slither ? len * 0.045f : len * 0.18f;
        p.BodyHeight = slither ? len * 0.038f : len * 0.14f;
        p.NeckLength = slither ? len * 0.08f : len * 0.18f;
        p.HeadRadius = slither ? len * 0.042f : len * 0.14f;
        p.TailLength = slither ? len * 0.45f : len * 0.95f;
        p.LegLength = slither ? 0.0f : len * 0.28f;
        p.LegCount = slither ? 0u : 4u;
        p.DefaultStrideHz = slither ? 1.35f : 3.4f;
    }
    else if (s.Kind == AnimalKind::Fish)
    {
        constexpr float len = 0.18f;
        p.BodyLength = len;
        p.BodyWidth = len * 0.18f;
        p.BodyHeight = len * 0.30f;
        p.HeadRadius = len * 0.15f;
        p.TailLength = len * 0.36f;
        p.WingSpan = len * 0.42f;
        p.WingChord = len * 0.14f;
        p.WingPairs = 1u;
        p.DefaultBeatHz = 3.1f;
        p.DefaultStrideHz = 2.8f;
        p.HasFins = true;
        p.ForkedTail = true;
    }
    else if (s.Kind == AnimalKind::Mollusc)
    {
        constexpr float len = 0.09f;
        p.BodyLength = len;
        p.BodyWidth = len * 0.24f;
        p.BodyHeight = len * 0.22f;
        p.NeckLength = len * 0.16f;
        p.HeadRadius = len * 0.13f;
        p.TailLength = len * 0.28f;
        p.DefaultStrideHz = 0.75f;
        p.HasShell = StrContains(key, "snail");
        p.HasAntennae = true;
    }
    else if (s.Kind == AnimalKind::Annelid)
    {
        constexpr float len = 0.14f;
        p.BodyLength = len;
        p.BodyWidth = len * 0.055f;
        p.BodyHeight = len * 0.055f;
        p.HeadRadius = len * 0.045f;
        p.TailLength = len * 0.40f;
        p.DefaultStrideHz = 1.15f;
    }
    else if (s.Kind == AnimalKind::Cnidarian)
    {
        constexpr float len = 0.16f;
        p.BodyLength = len;
        p.BodyWidth = len;
        p.BodyHeight = len * 0.50f;
        p.HeadRadius = len * 0.31f;
        p.TailLength = len * 0.88f;
        p.DefaultBeatHz = 0.65f;
        p.DefaultStrideHz = 0.65f;
    }
    else if (s.Kind == AnimalKind::Crustacean)
    {
        constexpr float len = 0.065f;
        p.BodyLength = len;
        p.BodyWidth = len * 1.30f;
        p.BodyHeight = len * 0.46f;
        p.HeadRadius = len * 0.28f;
        p.LegLength = len * 0.85f;
        p.LegCount = 6u;
        p.DefaultStrideHz = 2.8f;
        p.HasShell = true;
    }
    else if (s.Kind == AnimalKind::Echinoderm)
    {
        constexpr float len = 0.12f;
        p.BodyLength = len;
        p.BodyWidth = len;
        p.BodyHeight = len * 0.21f;
        p.HeadRadius = len * 0.21f;
        p.DefaultStrideHz = 0.35f;
    }
    else if (s.Motion == AnimalMotion::Swim)
    {
        constexpr float len = 1.45f;
        p.BodyLength = len;
        p.BodyWidth = len * 0.28f;
        p.BodyHeight = len * 0.25f;
        p.NeckLength = len * 0.16f;
        p.HeadRadius = len * 0.12f;
        p.TailLength = len * 0.28f;
        p.WingSpan = len * 0.33f;
        p.WingChord = len * 0.11f;
        p.WingPairs = 1u;
        p.DefaultBeatHz = 1.6f;
        p.DefaultStrideHz = 1.2f;
        p.HasFins = true;
    }
    else
    {
        // Mammal
        const bool isBat = (s.Motion == AnimalMotion::Hawking);
        const bool isHoof = (s.Motion == AnimalMotion::Hoof);
        const bool isLarge = (key == "horse" || key == "grey-horse" || key == "draft-horse" ||
                              key == "haflinger" || key == "friesian" || key == "cow" ||
                              key == "bull" || key == "water-buffalo" || key == "european-bison" ||
                              key == "eurasian-elk");
        const float len = isBat ? 0.055f : (isLarge ? 1.85f : (isHoof ? 1.15f : (s.Motion == AnimalMotion::Stride ? 0.65f : (s.Motion == AnimalMotion::Prowl ? 0.56f : 0.22f))));
        p.BodyLength = len;
        p.BodyWidth = len * (isHoof ? 0.30f : 0.26f);
        p.BodyHeight = len * (isHoof ? 0.34f : 0.28f);
        p.NeckLength = len * (isHoof ? 0.32f : 0.18f);
        p.HeadRadius = len * (isHoof ? 0.16f : 0.19f);
        p.TailLength = len * (s.Motion == AnimalMotion::Bound ? 0.26f : 0.45f);
        p.WingSpan = isBat ? 0.22f : 0.0f;
        p.WingChord = isBat ? 0.08f : 0.0f;
        p.LegLength = isBat ? len * 0.28f : len * (isHoof ? 0.58f : 0.40f);
        p.LegCount = 4u;
        p.WingPairs = isBat ? 1u : 0u;
        p.DefaultBeatHz = isBat ? 11.2f : 0.0f;
        p.DefaultStrideHz = isHoof ? 1.15f : (s.Motion == AnimalMotion::Bound ? 2.4f : 1.75f);
        p.HasEars = true;
        p.BushyTail = (StrContains(key, "fox") || StrContains(key, "squirrel") || StrContains(key, "dormouse"));
    }

    ApplySpeciesPalette(s, p);
    return p;
}

} // namespace GameEngine::AnimaJs
