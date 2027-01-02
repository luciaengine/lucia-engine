#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace GameEngine::AnimaJs
{

enum class AnimalKind : uint8_t
{
    Insect = 0,
    Annelid,
    Mammal,
    Amphibian,
    Bird,
    Reptile,
    Mollusc,
    Fish,
    Cnidarian,
    Crustacean,
    Echinoderm,
    Count
};

enum class AnimalPack : uint8_t
{
    Core = 0,
    Meadow,
    Grass,
    Pond,
    Woodland,
    Floor,
    Garden,
    Tropics,
    Shelter,
    Butterflies,
    Lowlands,
    Litter,
    Mammals,
    Amphibians,
    Hedges,
    Farmland,
    Treetops,
    Streets,
    Raptors,
    Riverside,
    Waterbirds,
    Twilight,
    Freshwater,
    Gastropods,
    Carnivores,
    WoodlandEdge,
    Reptiles,
    Deer,
    Boars,
    Highlands,
    Mustelids,
    Predators,
    Burrows,
    Riverbank,
    Gamebirds,
    Equines,
    Cattle,
    Flock,
    Farmyard,
    Companions,
    Cats,
    Poultry,
    FarmWater,
    FarmBirds,
    Paddock,
    Dairy,
    Pasture,
    Smallholding,
    WorkingDogs,
    BarnCats,
    Rabbitry,
    FarmSmall,
    HeritageDogs,
    Marine,
    Coast,
    Count
};

enum class AnimalMotion : uint8_t
{
    Patrol = 0,
    Flower,
    Walk,
    Reed,
    Hover,
    Feeding,
    Skim,
    Roof,
    Forage,
    Leaf,
    Flutter,
    Lace,
    Dart,
    Leap,
    Sway,
    Stalk,
    Jump,
    Skate,
    Dive,
    Drift,
    Scurry,
    Roost,
    Search,
    Silk,
    Trail,
    Tucked,
    Glow,
    Spring,
    Sally,
    Glimmer,
    Burrow,
    Dig,
    Creep,
    Hop,
    Crawl,
    Bird,
    Stride,
    Bound,
    Amble,
    Scuttle,
    Slither,
    Glide,
    Swarm,
    Signal,
    Hawking,
    School,
    Hoof,
    Prowl,
    Paddle,
    Swim,
    Undulate,
    Pulse,
    Sidestep,
    Count
};

enum class AnimalActivity : uint8_t
{
    Auto = 0,
    Idle,
    Walk,
    Flight,
    Perch,
    Swim,
    Wade,
    Ground,
    Count
};

enum class AnimalDetailLevel : uint8_t
{
    Low = 0,
    Medium = 1,
    High = 2,
    Count
};

enum class AnimalBiome : uint8_t
{
    Meadow = 0,
    Garden,
    Hedgerow,
    Farmland,
    Woodland,
    Pond,
    River,
    Town,
    Alpine,
    Sea,
    Count
};

enum class AnimalWeather : uint8_t
{
    Sun = 0,
    Cloud,
    Rain,
    Count
};

enum class HabitatCycle : uint8_t
{
    Any = 0,
    Day,
    Sun,
    Night,
    Crepuscular,
    Swarm,
    Dusk,
    Glow,
    Frog,
    Damp,
    Count
};

enum class HabitatLayer : uint8_t
{
    None = 0,
    Shore,
    Water,
    Flowers,
    Grass,
    Litter,
    Ground,
    Buildings,
    Wood,
    Canopy,
    Soil,
    Shrubs,
    Air,
    Count
};

struct PackInfo
{
    AnimalPack Pack = AnimalPack::Core;
    const char* Key = "";
    const char* DisplayName = "";
};

struct SpeciesInfo
{
    uint16_t Index = 0u;
    const char* Key = "";
    const char* Name = "";
    const char* Latin = "";
    AnimalPack Pack = AnimalPack::Core;
    AnimalKind Kind = AnimalKind::Insect;
    AnimalMotion Motion = AnimalMotion::Walk;
    AnimalActivity DefaultActivity = AnimalActivity::Auto;
    /// Length in meters (for birds, verbatim upstream value; for other kinds, 0 uses archetype default).
    float LengthMeters = 0.0f;
    /// Open wingspan in meters (for birds, verbatim upstream value).
    float SpanMeters = 0.0f;
    /// Wingbeat rate in Hz (for birds, verbatim upstream value).
    float WingbeatHz = 0.0f;
    /// Optional bird flight profile identifier (e.g. "round", "soar", "duck", "owl").
    const char* Profile = "";
    /// True if included in upstream farmAnimalKeys.
    bool IsFarmAnimal = false;
    /// True if included in upstream regionalAnimalKeys.
    bool IsRegional = false;
};

struct HabitatRule
{
    uint16_t BiomeMask = 0u; // Bit (1 << static_cast<uint8_t>(AnimalBiome))
    HabitatLayer Layer = HabitatLayer::None;
    HabitatCycle Cycle = HabitatCycle::Any;
    uint8_t StartMonth = 1u;
    uint8_t EndMonth = 12u;
};

struct BiomeQuery
{
    AnimalBiome Biome = AnimalBiome::Meadow;
    AnimalWeather Weather = AnimalWeather::Sun;
    uint8_t Month = 7u;
    float Hour = 14.0f;
    float Sunrise = 6.0f;
    float Sunset = 19.0f;
    float Moisture = -1.0f; // < 0 derives from weather/biome
    float Cover = -1.0f;    // < 0 derives from biome
    bool NearWater = false;
    bool AutoNearWater = true; // If true, Pond and River biomes automatically imply nearWater
    bool AfterRain = false;
    bool Flowers = true;
    bool ArtificialLight = false;
};

struct ArchetypeProportions
{
    float BodyLength = 0.30f;
    float BodyWidth = 0.09f;
    float BodyHeight = 0.09f;
    float NeckLength = 0.06f;
    float HeadRadius = 0.04f;
    float TailLength = 0.12f;
    float WingSpan = 0.0f;
    float WingChord = 0.0f;
    float LegLength = 0.10f;
    uint8_t LegCount = 0u;
    uint8_t WingPairs = 0u;
    float DefaultBeatHz = 0.0f;
    float DefaultStrideHz = 1.5f;
    bool HasShell = false;
    bool HasBeak = false;
    bool HasEars = false;
    bool HasAntennae = false;
    bool HasFins = false;
    bool ForkedTail = false;
    bool FanTail = false;
    bool BushyTail = false;
    float BaseColorR = 0.45f;
    float BaseColorG = 0.42f;
    float BaseColorB = 0.38f;
    float Roughness = 0.68f;
    float Metallic = 0.0f;
};

inline constexpr std::size_t kMaxAnimalLegs = 6u;

struct AnimalPoseState
{
    float Seconds = 0.0f;
    float BodyPitch = 0.0f;
    float BodyBank = 0.0f;
    float BodyHeave = 0.0f;
    float SpineBend = 0.0f;
    float WingElevation = 0.0f;
    float WingSweep = 0.0f;
    float WingPitch = 0.0f;
    float WingFold = 0.0f;
    float HindWingElevation = 0.0f;
    float TailPitch = 0.0f;
    float TailYaw = 0.0f;
    float HeadPitch = 0.0f;
    float HeadYaw = 0.0f;
    float SwimWave = 0.0f;
    float Glow = 0.0f;
    uint8_t ActiveLegs = 0u;
    std::array<float, kMaxAnimalLegs> LegPhases{};
    std::array<float, kMaxAnimalLegs> LegLifts{};
    std::array<float, kMaxAnimalLegs> LegSwings{};
    std::array<uint8_t, kMaxAnimalLegs> LegPlanted{};
};

struct AnimalSettings
{
    uint16_t SpeciesIndex = 0u;
    AnimalActivity Activity = AnimalActivity::Auto;
    AnimalDetailLevel DetailLevel = AnimalDetailLevel::Medium;
    uint32_t Seed = 1u;
    float Scale = 1.0f;
    float Phase = 0.0f;
    float AnimationSpeed = 1.0f;
    bool Playing = true;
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
    bool CastsShadows = true;
    bool PreferSculpted = true;

    void Sanitize();
};

const char* KindToString(AnimalKind kind) noexcept;
const char* MotionToString(AnimalMotion motion) noexcept;
const char* ActivityToString(AnimalActivity activity) noexcept;
const char* DetailLevelToString(AnimalDetailLevel level) noexcept;
const char* BiomeToString(AnimalBiome biome) noexcept;

} // namespace GameEngine::AnimaJs
