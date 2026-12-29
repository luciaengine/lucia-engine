#include "FireyJsTypes.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::FireyJs
{
namespace
{

const std::array<FireyPalette, static_cast<size_t>(FireyPaletteId::Count)> kPalettes{{
    {"flame",     "Flame",     {1.86f,  0.043f, 0.001f}, {5.20f, 0.887f, 0.031f}, {9.50f, 4.80f, 1.06f}, 0xff8935u},
    {"gas",       "Gas",       {0.014f, 0.055f, 1.30f},  {0.048f, 0.45f, 3.80f},  {0.68f, 2.40f, 6.00f}, 0x4c86ffu},
    {"copper",    "Copper",    {0.009f, 0.80f,  0.42f},  {0.019f, 2.40f, 1.10f},  {1.32f, 5.00f, 3.20f}, 0x27efabu},
    {"sodium",    "Sodium",    {1.40f,  0.35f,  0.002f}, {3.70f, 1.83f, 0.012f},  {6.80f, 5.10f, 0.48f}, 0xffc124u},
    {"lithium",   "Lithium",   {1.36f,  0.006f, 0.013f}, {3.60f, 0.049f, 0.19f},  {6.40f, 1.10f, 1.32f}, 0xff3754u},
    {"potassium", "Potassium", {0.43f,  0.017f, 0.83f},  {1.88f, 0.26f, 2.66f},   {4.96f, 2.29f, 5.20f}, 0xd887ffu},
    {"strontium", "Strontium", {1.68f,  0.016f, 0.005f}, {4.20f, 0.19f, 0.012f},  {7.00f, 1.80f, 0.59f}, 0xff5124u},
    {"boron",     "Boron",     {0.16f,  1.20f,  0.007f}, {0.66f, 3.30f, 0.018f},  {2.26f, 5.80f, 1.30f}, 0x9bef38u},
    {"jet",       "Jet",       {0.191f, 0.185f, 1.76f},  {0.82f, 0.864f, 3.87f},  {6.82f, 4.19f, 3.68f}, 0xfd935bu},
    {"methane",   "Methane",   {0.088f, 0.298f, 1.35f},  {0.046f, 1.01f, 3.92f},  {2.83f, 6.84f, 10.2f}, 0x6bbaffu},
    {"vacuum",    "Vacuum",    {0.13f,  0.061f, 0.41f},  {0.26f, 0.47f, 1.91f},   {4.10f, 2.65f, 4.97f}, 0x8e9defu},
    {"xenon",     "Xenon",     {0.015f, 0.203f, 0.954f}, {0.012f, 0.924f, 1.98f}, {1.69f, 3.66f, 6.90f}, 0x437cfau},
    {"arc",       "Arc",       {0.16f,  0.19f,  1.40f},  {1.36f, 2.60f, 6.10f},   {16.0f, 20.0f, 24.0f}, 0xb9dbffu},
    {"wisp",      "Wisp",      {0.21f,  0.02f,  1.40f},  {0.04f, 1.25f, 4.65f},   {0.70f, 6.40f, 5.70f}, 0x38d6ffu},
}};

const std::array<FireyQualitySpec, static_cast<size_t>(FireyQuality::Count)> kQualities{{
    {"preview",  "Preview",  16, 0.55f, 1.0f},
    {"balanced", "Balanced", 32, 1.00f, 1.25f},
    {"high",     "High",     56, 1.55f, 1.6f},
}};

const std::array<FireyTimbre, static_cast<size_t>(FireyTimbreId::Count)> kTimbres{{
    {"wood",        1.68f,  0.052f, 0.054f, 0.013f, 12.41f, 0.671f, 0.079f, 0.236f, 0.00f, {116.0f, 161.0f, 533.0f, 634.0f}},
    {"embers",      1.74f,  0.019f, 0.016f, 0.004f,  5.11f, 0.336f, 0.086f, 0.240f, 0.00f, {181.0f, 293.0f, 913.0f, 871.0f}},
    {"stove",       1.13f,  0.084f, 0.093f, 0.016f, 13.30f, 0.479f, 0.341f, 0.230f, 0.00f, {103.0f, 126.0f, 356.0f, 385.0f}},
    {"barrel",      1.09f,  0.106f, 0.123f, 0.023f, 15.20f, 0.530f, 0.385f, 0.314f, 0.00f, {144.0f,  66.0f, 536.0f, 784.0f}},
    {"torch",       1.13f,  0.072f, 0.077f, 0.022f,  6.48f, 0.219f, 0.095f, 0.290f, 0.00f, {206.0f, 187.0f, 788.0f, 895.0f}},
    {"sconce",      1.05f,  0.061f, 0.083f, 0.013f,  6.94f, 0.274f, 0.583f, 0.196f, 0.00f, {148.0f, 157.0f, 552.0f, 604.0f}},
    {"brazier",     1.29f,  0.063f, 0.078f, 0.016f,  9.73f, 0.393f, 0.140f, 0.278f, 0.00f, {164.0f, 137.0f, 693.0f, 771.0f}},
    {"wick",        0.131f, 0.013f, 0.024f, 0.011f,  0.31f, 0.033f, 0.080f, 0.190f, 0.00f, {247.0f, 289.0f, 1086.0f, 1263.0f}},
    {"oil",         0.21f,  0.024f, 0.028f, 0.009f,  1.30f, 0.040f, 0.210f, 0.180f, 0.00f, {202.0f, 111.0f, 703.0f, 426.0f}},
    {"match",       0.417f, 0.021f, 0.029f, 0.019f, 11.00f, 0.094f, 0.071f, 0.323f, 0.00f, {355.0f, 367.0f, 1849.0f, 2325.0f}},
    {"lighter",     0.27f,  0.018f, 0.036f, 0.014f,  2.10f, 0.047f, 0.107f, 0.180f, 0.00f, {341.0f, 216.0f, 1036.0f, 966.0f}},
    {"gas",         0.67f,  0.048f, 0.088f, 0.034f,  0.19f, 0.040f, 0.184f, 0.146f, 0.00f, {276.0f, 127.0f, 937.0f, 1461.0f}},
    {"blast",       0.87f,  0.309f, 0.251f, 0.118f,  5.00f, 0.130f, 0.060f, 0.370f, 0.00f, { 96.0f, 127.0f, 617.0f, 1036.0f}},
    {"wild",        0.994f, 0.269f, 0.192f, 0.076f, 63.00f, 0.667f, 0.201f, 0.490f, 0.00f, { 97.0f, 124.0f, 373.0f, 621.0f}},
    {"city",        0.89f,  0.365f, 0.196f, 0.059f, 22.00f, 0.786f, 0.645f, 0.380f, 0.00f, { 62.0f,  81.0f, 311.0f, 496.0f}},
    {"wall",        0.91f,  0.219f, 0.213f, 0.063f, 25.00f, 0.320f, 0.110f, 0.286f, 0.00f, {131.0f, 138.0f, 507.0f, 731.0f}},
    {"dragon",      0.916f, 0.348f, 0.253f, 0.088f,  7.00f, 0.350f, 0.472f, 0.618f, 0.00f, { 78.0f,  66.0f, 462.0f, 579.0f}},
    {"arc",         0.68f,  0.054f, 0.110f, 0.091f, 154.0f, 1.027f, 0.371f, 0.210f, 0.00f, {159.0f, 196.0f, 1856.0f, 2225.0f}},
    {"forge",       0.83f,  0.145f, 0.153f, 0.042f, 27.00f, 0.437f, 0.480f, 0.410f, 0.00f, {115.0f, 151.0f, 691.0f, 816.0f}},
    {"smelt",       0.73f,  0.133f, 0.119f, 0.024f, 12.00f, 0.356f, 0.410f, 0.388f, 0.00f, { 96.0f, 117.0f, 493.0f, 487.0f}},
    {"pour",        0.81f,  0.133f, 0.182f, 0.056f, 78.00f, 0.491f, 0.494f, 0.320f, 0.00f, {143.0f, 174.0f, 963.0f, 1509.0f}},
    {"lava",        0.784f, 0.215f, 0.105f, 0.032f,  5.00f, 0.510f, 0.183f, 0.470f, 0.00f, { 54.0f,  57.0f, 247.0f, 271.0f}},
    {"magma",       0.737f, 0.319f, 0.126f, 0.024f,  9.00f, 0.510f, 0.631f, 0.530f, 0.00f, { 39.0f,  56.0f, 184.0f, 121.0f}},
    {"magic",       0.62f,  0.091f, 0.053f, 0.014f,  2.20f, 0.120f, 0.760f, 0.660f, 0.00f, {158.0f,  96.0f, 616.0f, 178.0f}},
    {"afterburner", 0.85f,  0.441f, 0.358f, 0.142f,  4.00f, 0.098f, 0.142f, 0.270f, 1.00f, {102.0f, 148.0f, 619.0f, 790.0f}},
    {"methalox",    0.83f,  0.581f, 0.390f, 0.151f, 21.00f, 0.290f, 0.221f, 0.370f, 0.44f, { 61.0f,  67.0f, 244.0f, 311.0f}},
    {"vacuum",      0.052f, 0.031f, 0.011f, 0.000f,  0.00f, 0.000f, 0.026f, 0.290f, 0.00f, { 46.0f,  28.0f, 139.0f,  73.0f}},
    {"hall",        0.28f,  0.057f, 0.032f, 0.003f,  0.00f, 0.000f, 0.180f, 0.270f, 0.00f, {109.0f,  54.0f, 369.0f, 121.0f}},
    {"pyroclastic", 0.934f, 0.573f, 0.270f, 0.059f, 23.00f, 0.521f, 0.391f, 0.610f, 0.00f, { 48.0f,  63.0f, 182.0f, 245.0f}},
}};

const std::array<FireyScenePreset, static_cast<size_t>(FireySceneId::Count)> kSceneCatalog{{
    {FireySceneId::Campfire,    "campfire",    "Campfire",         "lake",    FireySceneGroup::Hearth,      FireyEmitterKind::Wood,        FireyPaletteId::Flame,   FireyTimbreId::Wood,        FireyThermalMaterial::Wood,   1.08f,  1.31f,  1.01f, 0.284f,  67.0f, 2.45f,  2.92f},
    {FireySceneId::Embers,      "embers",      "Ember bed",        "lake",    FireySceneGroup::Hearth,      FireyEmitterKind::Ember,       FireyPaletteId::Flame,   FireyTimbreId::Embers,      FireyThermalMaterial::Wood,   0.82f,  0.74f,  0.88f, 0.128f,   9.0f, 0.188f, 3.70f},
    {FireySceneId::Brazier,     "brazier",     "Fire bowl",        "lake",    FireySceneGroup::Hearth,      FireyEmitterKind::Wood,        FireyPaletteId::Flame,   FireyTimbreId::Brazier,     FireyThermalMaterial::Wood,   0.96f,  1.08f,  1.06f, 0.230f,  46.0f, 1.95f,  4.83f},
    {FireySceneId::Barrel,      "barrel",      "Burn barrel",      "yard",    FireySceneGroup::Hearth,      FireyEmitterKind::Wood,        FireyPaletteId::Flame,   FireyTimbreId::Barrel,      FireyThermalMaterial::Wood,   0.76f,  1.05f,  0.96f, 0.640f,  62.0f, 1.70f,  3.73f},
    {FireySceneId::Torch,       "torch",       "Hand torch",       "yard",    FireySceneGroup::Hearth,      FireyEmitterKind::Wood,        FireyPaletteId::Flame,   FireyTimbreId::Torch,       FireyThermalMaterial::Wood,   0.35f,  0.63f,  1.20f, 0.260f,  22.0f, 1.55f,  2.12f},
    {FireySceneId::Sconce,      "sconce",      "Wall torch",       "wall",    FireySceneGroup::Hearth,      FireyEmitterKind::Wood,        FireyPaletteId::Flame,   FireyTimbreId::Sconce,      FireyThermalMaterial::Wood,   0.31f,  0.56f,  1.22f, 0.210f,  17.0f, 1.60f,  6.82f},
    {FireySceneId::Stove,       "stove",       "Wood stove",       "wall",    FireySceneGroup::Hearth,      FireyEmitterKind::Wood,        FireyPaletteId::Flame,   FireyTimbreId::Stove,       FireyThermalMaterial::Wood,   0.48f,  0.47f,  1.10f, 0.040f,  23.0f, 1.25f,  5.86f},
    {FireySceneId::Spark,       "spark",       "Ignition spark",   "bench",   FireySceneGroup::SmallFlames, FireyEmitterKind::Spark,       FireyPaletteId::Flame,   FireyTimbreId::Arc,         FireyThermalMaterial::Steel,  0.023f, 0.060f, 1.00f, 0.014f,  32.0f, 0.70f,  0.114f},
    {FireySceneId::Match,       "match",       "Matchstick",       "desk",    FireySceneGroup::SmallFlames, FireyEmitterKind::Wick,        FireyPaletteId::Flame,   FireyTimbreId::Match,       FireyThermalMaterial::Wood,   0.020f, 0.041f, 1.45f, 0.035f,   0.0f, 0.80f,  4.84f},
    {FireySceneId::Lighter,     "lighter",     "Pocket lighter",   "desk",    FireySceneGroup::SmallFlames, FireyEmitterKind::Wick,        FireyPaletteId::Flame,   FireyTimbreId::Lighter,     FireyThermalMaterial::Steel,  0.016f, 0.036f, 1.22f, 0.000f,   0.0f, 0.78f,  1.60f},
    {FireySceneId::Candle,      "candle",      "Candle",           "desk",    FireySceneGroup::SmallFlames, FireyEmitterKind::Wick,        FireyPaletteId::Flame,   FireyTimbreId::Wick,        FireyThermalMaterial::Wax,    0.0133f,0.0352f,0.88f, 0.000f,   0.0f, 0.85f,  2.72f},
    {FireySceneId::Lamp,        "lamp",        "Oil lantern",      "desk",    FireySceneGroup::SmallFlames, FireyEmitterKind::Wick,        FireyPaletteId::Flame,   FireyTimbreId::Oil,         FireyThermalMaterial::Wax,    0.029f, 0.057f, 1.00f, 0.014f,   0.0f, 1.15f,  1.55f},
    {FireySceneId::Gas,         "gas",         "Gas ring",         "bench",   FireySceneGroup::Burners,     FireyEmitterKind::Gas,         FireyPaletteId::Gas,     FireyTimbreId::Gas,         FireyThermalMaterial::Steel,  0.014f, 0.030f, 1.70f, 0.000f,   0.0f, 0.37f,  4.42f},
    {FireySceneId::Balloon,     "balloon",     "Balloon burner",   "air",     FireySceneGroup::Burners,     FireyEmitterKind::Jet,         FireyPaletteId::Flame,   FireyTimbreId::Blast,       FireyThermalMaterial::Steel,  0.91f,  2.90f,  1.44f, 0.012f,   0.0f, 1.38f,  2.13f},
    {FireySceneId::Wall,        "wall",        "Wall of fire",     "yard",    FireySceneGroup::LargeFires,  FireyEmitterKind::Wood,        FireyPaletteId::Flame,   FireyTimbreId::Wall,        FireyThermalMaterial::Wood,   1.78f,  2.68f,  0.87f, 0.350f, 151.0f, 2.10f,  5.59f},
    {FireySceneId::Forest,      "forest",      "Forest fire",      "forest",  FireySceneGroup::LargeFires,  FireyEmitterKind::Wood,        FireyPaletteId::Flame,   FireyTimbreId::Wild,        FireyThermalMaterial::Wood,   5.20f,  9.40f,  0.57f, 0.940f, 172.0f, 1.20f,  4.38f},
    {FireySceneId::City,        "city",        "City fire",        "city",    FireySceneGroup::LargeFires,  FireyEmitterKind::Wood,        FireyPaletteId::Flame,   FireyTimbreId::City,        FireyThermalMaterial::Wood,   5.40f,  8.60f,  0.69f, 1.000f, 142.0f, 1.22f,  4.14f},
    {FireySceneId::Dragon,      "dragon",      "Dragon breath",    "myth",    FireySceneGroup::Fantasy,     FireyEmitterKind::Jet,         FireyPaletteId::Flame,   FireyTimbreId::Dragon,      FireyThermalMaterial::Copper, 2.80f,  6.70f,  1.32f, 0.350f,  97.0f, 1.10f,  3.50f},
    {FireySceneId::Magic,       "magic",       "Witchfire",        "myth",    FireySceneGroup::Fantasy,     FireyEmitterKind::Magic,       FireyPaletteId::Wisp,    FireyTimbreId::Magic,       FireyThermalMaterial::Copper, 0.68f,  1.12f,  0.74f, 0.088f,  58.0f, 1.86f,  3.82f},
    {FireySceneId::Forge,       "forge",       "Coal forge",       "shop",    FireySceneGroup::Metalwork,   FireyEmitterKind::Metalwork,   FireyPaletteId::Flame,   FireyTimbreId::Forge,       FireyThermalMaterial::Steel,  0.57f,  0.46f,  1.40f, 0.180f,  68.0f, 2.50f,  4.60f},
    {FireySceneId::Forging,     "forging",     "Hammer & anvil",   "shop",    FireySceneGroup::Metalwork,   FireyEmitterKind::Metalwork,   FireyPaletteId::Flame,   FireyTimbreId::Forge,       FireyThermalMaterial::Steel,  0.90f,  0.75f,  1.20f, 0.120f,  84.0f, 1.90f,  2.28f},
    {FireySceneId::Temper,      "temper",      "Temper colors",    "shop",    FireySceneGroup::Metalwork,   FireyEmitterKind::Metalwork,   FireyPaletteId::Sodium,  FireyTimbreId::Smelt,       FireyThermalMaterial::Steel,  0.95f,  0.32f,  0.95f, 0.020f,  12.0f, 0.90f,  4.38f},
    {FireySceneId::Weld,        "weld",        "Arc welding",      "shop",    FireySceneGroup::Metalwork,   FireyEmitterKind::Arc,         FireyPaletteId::Arc,     FireyTimbreId::Arc,         FireyThermalMaterial::Steel,  0.057f, 0.046f, 2.00f, 0.288f, 135.0f, 8.70f,  1.93f},
    {FireySceneId::Melt,        "melt",        "Melting metal",    "shop",    FireySceneGroup::Metalwork,   FireyEmitterKind::Metalwork,   FireyPaletteId::Sodium,  FireyTimbreId::Smelt,       FireyThermalMaterial::Copper, 0.65f,  0.60f,  0.90f, 0.100f,  26.0f, 1.65f,  4.33f},
    {FireySceneId::Cast,        "cast",        "Metal casting",    "shop",    FireySceneGroup::Metalwork,   FireyEmitterKind::Metalwork,   FireyPaletteId::Flame,   FireyTimbreId::Pour,        FireyThermalMaterial::Copper, 0.85f,  1.15f,  1.15f, 0.140f,  44.0f, 2.10f,  3.72f},
    {FireySceneId::Lava,        "lava",        "Lava flow",        "volcano", FireySceneGroup::Volcanic,    FireyEmitterKind::Lava,        FireyPaletteId::Flame,   FireyTimbreId::Lava,        FireyThermalMaterial::Basalt, 3.20f,  1.10f,  0.62f, 0.240f,  30.0f, 2.20f,  3.82f},
    {FireySceneId::Magma,       "magma",       "Magma chamber",    "volcano", FireySceneGroup::Volcanic,    FireyEmitterKind::Lava,        FireyPaletteId::Strontium,FireyTimbreId::Magma,      FireyThermalMaterial::Basalt, 4.40f,  1.35f,  0.54f, 0.300f,  36.0f, 2.40f,  2.15f},
    {FireySceneId::Ash,         "ash",         "Pyroclastic flow", "volcano", FireySceneGroup::Volcanic,    FireyEmitterKind::Pyroclastic, FireyPaletteId::Strontium,FireyTimbreId::Pyroclastic,FireyThermalMaterial::Basalt, 6.20f,  4.80f,  0.72f, 0.960f,  90.0f, 1.35f,  5.64f},
    {FireySceneId::Afterburner, "afterburner", "Afterburner",      "flight",  FireySceneGroup::Propulsion,  FireyEmitterKind::Afterburner, FireyPaletteId::Jet,     FireyTimbreId::Afterburner, FireyThermalMaterial::Steel,  3.08f,  6.70f,  1.15f, 0.000f,   0.0f, 0.34f,  1.70f},
    {FireySceneId::Methalox,    "methalox",    "Methalox engine",  "flight",  FireySceneGroup::Propulsion,  FireyEmitterKind::Methalox,    FireyPaletteId::Methane, FireyTimbreId::Methalox,    FireyThermalMaterial::Copper, 2.89f,  7.60f,  1.45f, 0.000f,   0.0f, 0.31f,  3.08f},
    {FireySceneId::Vacuum,      "vacuum",      "Vacuum nozzle",    "flight",  FireySceneGroup::Propulsion,  FireyEmitterKind::Vacuum,      FireyPaletteId::Vacuum,  FireyTimbreId::Vacuum,      FireyThermalMaterial::Steel,  5.62f,  9.70f,  0.61f, 0.000f,   0.0f, 0.097f, 2.82f},
    {FireySceneId::Hall,        "hall",        "Hall thruster",    "flight",  FireySceneGroup::Propulsion,  FireyEmitterKind::Hall,        FireyPaletteId::Xenon,   FireyTimbreId::Hall,        FireyThermalMaterial::Steel,  1.66f,  2.68f,  0.47f, 0.000f,   0.0f, 0.085f, 3.51f},
}};

} // namespace

const std::array<FireyPalette, static_cast<size_t>(FireyPaletteId::Count)>& GetFireyPalettes()
{
    return kPalettes;
}

const FireyPalette& GetFireyPalette(FireyPaletteId id)
{
    const auto idx = std::min(static_cast<size_t>(id), kPalettes.size() - 1u);
    return kPalettes[idx];
}

const std::array<FireyQualitySpec, static_cast<size_t>(FireyQuality::Count)>& GetFireyQualities()
{
    return kQualities;
}

const FireyQualitySpec& GetFireyQuality(FireyQuality quality)
{
    const auto idx = std::min(static_cast<size_t>(quality), kQualities.size() - 1u);
    return kQualities[idx];
}

const std::array<FireyTimbre, static_cast<size_t>(FireyTimbreId::Count)>& GetFireyTimbres()
{
    return kTimbres;
}

const FireyTimbre& GetFireyTimbre(FireyTimbreId id)
{
    const auto idx = std::min(static_cast<size_t>(id), kTimbres.size() - 1u);
    return kTimbres[idx];
}

const std::array<FireyScenePreset, static_cast<size_t>(FireySceneId::Count)>& GetFireySceneCatalog()
{
    return kSceneCatalog;
}

const FireyScenePreset& GetFireyScenePreset(FireySceneId id)
{
    const auto idx = std::min(static_cast<size_t>(id), kSceneCatalog.size() - 1u);
    return kSceneCatalog[idx];
}

const FireyScenePreset& FindFireySceneByKey(std::string_view key)
{
    for (const auto& entry : kSceneCatalog)
    {
        if (entry.Key == key)
            return entry;
    }
    return kSceneCatalog[0];
}

std::string_view SceneGroupLabel(FireySceneGroup group)
{
    switch (group)
    {
    case FireySceneGroup::Hearth:      return "Hearth";
    case FireySceneGroup::SmallFlames: return "Small flames";
    case FireySceneGroup::Burners:     return "Burners";
    case FireySceneGroup::LargeFires:  return "Large fires";
    case FireySceneGroup::Fantasy:     return "Fantasy";
    case FireySceneGroup::Metalwork:   return "Metalwork";
    case FireySceneGroup::Volcanic:    return "Volcanic";
    case FireySceneGroup::Propulsion:  return "Propulsion";
    default:                           return "Hearth";
    }
}

std::string_view EmitterKindLabel(FireyEmitterKind kind)
{
    switch (kind)
    {
    case FireyEmitterKind::Wood:        return "Wood";
    case FireyEmitterKind::Wick:        return "Wick";
    case FireyEmitterKind::Ember:       return "Ember";
    case FireyEmitterKind::Gas:         return "Gas";
    case FireyEmitterKind::Jet:         return "Jet";
    case FireyEmitterKind::Magic:       return "Magic";
    case FireyEmitterKind::Spark:       return "Spark";
    case FireyEmitterKind::Arc:         return "Arc";
    case FireyEmitterKind::Afterburner: return "Afterburner";
    case FireyEmitterKind::Methalox:    return "Methalox";
    case FireyEmitterKind::Vacuum:      return "Vacuum";
    case FireyEmitterKind::Hall:        return "Hall";
    case FireyEmitterKind::Lava:        return "Lava";
    case FireyEmitterKind::Pyroclastic: return "Pyroclastic";
    case FireyEmitterKind::Metalwork:   return "Metalwork";
    default:                            return "Wood";
    }
}

std::string_view ThermalMaterialLabel(FireyThermalMaterial material)
{
    switch (material)
    {
    case FireyThermalMaterial::Wood:   return "Wood";
    case FireyThermalMaterial::Wax:    return "Wax";
    case FireyThermalMaterial::Steel:  return "Steel";
    case FireyThermalMaterial::Copper: return "Copper";
    case FireyThermalMaterial::Basalt: return "Basalt";
    default:                           return "Wood";
    }
}

std::string_view ThermalPhaseLabel(FireyThermalPhase phase)
{
    switch (phase)
    {
    case FireyThermalPhase::Solid:     return "Solid";
    case FireyThermalPhase::Softening: return "Softening";
    case FireyThermalPhase::Liquid:    return "Liquid";
    case FireyThermalPhase::Crusting:  return "Crusting";
    case FireyThermalPhase::Cooled:    return "Cooled";
    default:                           return "Solid";
    }
}

FireyAudioParams ComputeFireyAudioParams(FireyTimbreId timbreId,
                                         float intensity,
                                         float wind,
                                         float distanceMeters,
                                         float pan,
                                         float gain)
{
    const FireyTimbre& t = GetFireyTimbre(timbreId);
    const float clampedIntensity = std::clamp(intensity, 0.0f, 1.0f);
    const float clampedWind = std::clamp(wind, 0.0f, 1.0f);
    const float clampedDist = std::max(0.0f, std::min(distanceMeters, 100000.0f));
    const float clampedPan = std::clamp(pan, -1.0f, 1.0f);
    const float clampedGain = std::clamp(gain, 0.0f, 1.0f);

    const float response = std::pow(clampedIntensity, 0.82f) * (0.25f + 0.75f * clampedIntensity);
    const float reach = (response * clampedGain) / (1.0f + clampedDist * 0.018f);
    const float windBoost = 1.0f + 0.45f * clampedWind;

    FireyAudioParams out{};
    out.EffectiveGain = t.Gain * reach;
    out.LowBandGain = t.Low * reach;
    out.MidBandGain = t.Mid * reach * (1.0f + 0.25f * clampedWind);
    out.AirBandGain = t.Air * reach * windBoost;
    out.PitchRateScale = 1.0f - t.Spool * 0.27f * (1.0f - clampedIntensity);
    out.AirCutoffHz = 15200.0f / (1.0f + clampedDist * 0.098f);
    out.LeftGain = std::sqrt(std::max(0.0f, 1.0f - clampedPan)) * reach;
    out.RightGain = std::sqrt(std::max(0.0f, 1.0f + clampedPan)) * reach;
    out.FractureRateHz = t.Rate * (0.35f + 0.65f * clampedIntensity) * (1.0f + 0.3f * clampedWind);
    out.SnapAmount = t.Snap * response;
    out.RoomSpace = t.Space;
    out.BreathAmount = t.Breath * windBoost;
    out.ModeHz = t.ModeHz;
    return out;
}

} // namespace GameEngine::FireyJs
