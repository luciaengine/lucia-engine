#pragma once

#include "Mathematics/Vector3.h"

#include <array>
#include <cstdint>
#include <string_view>

namespace GameEngine::FireyJs
{

enum class FireySceneGroup : uint8_t
{
    Hearth = 0,
    SmallFlames,
    Burners,
    LargeFires,
    Fantasy,
    Metalwork,
    Volcanic,
    Propulsion,
    Count
};

enum class FireyEmitterKind : uint8_t
{
    Wood = 0,
    Wick,
    Ember,
    Gas,
    Jet,
    Magic,
    Spark,
    Arc,
    Afterburner,
    Methalox,
    Vacuum,
    Hall,
    Lava,
    Pyroclastic,
    Metalwork,
    Count
};

enum class FireyPaletteId : uint8_t
{
    Flame = 0,
    Gas,
    Copper,
    Sodium,
    Lithium,
    Potassium,
    Strontium,
    Boron,
    Jet,
    Methane,
    Vacuum,
    Xenon,
    Arc,
    Wisp,
    Count
};

enum class FireyQuality : uint8_t
{
    Preview = 0,
    Balanced,
    High,
    Count
};

enum class FireyThermalMaterial : uint8_t
{
    Wood = 0,
    Wax,
    Steel,
    Copper,
    Basalt,
    Count
};

enum class FireyThermalPhase : uint8_t
{
    Solid = 0,
    Softening,
    Liquid,
    Crusting,
    Cooled
};

enum class FireyTimbreId : uint8_t
{
    Wood = 0,
    Embers,
    Stove,
    Barrel,
    Torch,
    Sconce,
    Brazier,
    Wick,
    Oil,
    Match,
    Lighter,
    Gas,
    Blast,
    Wild,
    City,
    Wall,
    Dragon,
    Arc,
    Forge,
    Smelt,
    Pour,
    Lava,
    Magma,
    Magic,
    Afterburner,
    Methalox,
    Vacuum,
    Hall,
    Pyroclastic,
    Count
};

enum class FireySceneId : uint8_t
{
    Campfire = 0,
    Embers,
    Brazier,
    Barrel,
    Torch,
    Sconce,
    Stove,
    Spark,
    Match,
    Lighter,
    Candle,
    Lamp,
    Gas,
    Balloon,
    Wall,
    Forest,
    City,
    Dragon,
    Magic,
    Forge,
    Forging,
    Temper,
    Weld,
    Melt,
    Cast,
    Lava,
    Magma,
    Ash,
    Afterburner,
    Methalox,
    Vacuum,
    Hall,
    Count
};

struct FireyPalette
{
    std::string_view Key;
    std::string_view Label;
    Mathematics::Vector3 Edge;
    Mathematics::Vector3 Body;
    Mathematics::Vector3 Core;
    uint32_t LightRgbHex = 0xff8935u;
};

struct FireyQualitySpec
{
    std::string_view Key;
    std::string_view Label;
    int32_t Slices = 32;
    float ParticleScale = 1.0f;
    float Dpr = 1.25f;
};

struct FireyTimbre
{
    std::string_view Key;
    float Gain = 1.0f;
    float Low = 0.05f;
    float Mid = 0.05f;
    float Air = 0.01f;
    float Rate = 10.0f;
    float Snap = 0.4f;
    float Space = 0.2f;
    float Breath = 0.25f;
    float Spool = 0.0f;
    std::array<float, 4> ModeHz{116.0f, 161.0f, 533.0f, 634.0f};
};

struct FireyScenePreset
{
    FireySceneId Id = FireySceneId::Campfire;
    std::string_view Key;
    std::string_view Label;
    std::string_view Stage;
    FireySceneGroup Group = FireySceneGroup::Hearth;
    FireyEmitterKind Kind = FireyEmitterKind::Wood;
    FireyPaletteId DefaultPalette = FireyPaletteId::Flame;
    FireyTimbreId DefaultTimbre = FireyTimbreId::Wood;
    FireyThermalMaterial DefaultMaterial = FireyThermalMaterial::Wood;
    float Width = 1.08f;
    float Height = 1.31f;
    float Speed = 1.01f;
    float Smoke = 0.284f;
    float Sparks = 67.0f;
    float Light = 2.45f;
    float DefaultTime = 2.92f;
};

struct FireyAudioParams
{
    float EffectiveGain = 0.0f;
    float LowBandGain = 0.0f;
    float MidBandGain = 0.0f;
    float AirBandGain = 0.0f;
    float PitchRateScale = 1.0f;
    float AirCutoffHz = 15200.0f;
    float LeftGain = 0.0f;
    float RightGain = 0.0f;
    float FractureRateHz = 0.0f;
    float SnapAmount = 0.0f;
    float RoomSpace = 0.0f;
    float BreathAmount = 0.0f;
    std::array<float, 4> ModeHz{116.0f, 161.0f, 533.0f, 634.0f};
};

const std::array<FireyPalette, static_cast<size_t>(FireyPaletteId::Count)>& GetFireyPalettes();
const FireyPalette& GetFireyPalette(FireyPaletteId id);

const std::array<FireyQualitySpec, static_cast<size_t>(FireyQuality::Count)>& GetFireyQualities();
const FireyQualitySpec& GetFireyQuality(FireyQuality quality);

const std::array<FireyTimbre, static_cast<size_t>(FireyTimbreId::Count)>& GetFireyTimbres();
const FireyTimbre& GetFireyTimbre(FireyTimbreId id);

const std::array<FireyScenePreset, static_cast<size_t>(FireySceneId::Count)>& GetFireySceneCatalog();
const FireyScenePreset& GetFireyScenePreset(FireySceneId id);
const FireyScenePreset& FindFireySceneByKey(std::string_view key);

std::string_view SceneGroupLabel(FireySceneGroup group);
std::string_view EmitterKindLabel(FireyEmitterKind kind);
std::string_view ThermalMaterialLabel(FireyThermalMaterial material);
std::string_view ThermalPhaseLabel(FireyThermalPhase phase);

FireyAudioParams ComputeFireyAudioParams(FireyTimbreId timbreId,
                                         float intensity,
                                         float wind,
                                         float distanceMeters,
                                         float pan,
                                         float gain);

} // namespace GameEngine::FireyJs
