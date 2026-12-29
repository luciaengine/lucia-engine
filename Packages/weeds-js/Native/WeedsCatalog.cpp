#include "WeedsCatalog.h"

// Adapted from WeedsJS (https://github.com/maxliebscher/WeedsJS, MIT License,
// commit 67726edff2b001a8e9339b94774af5aaf0f39a2b).

#include <algorithm>
#include <array>
#include <cmath>

namespace GameEngine::WeedsJs
{
namespace
{

constexpr float kPi = 3.14159265358979323846f;

// Ordered so row-crop indices sit together at the start for clean UI iteration.
// Grass, tall grass, flowers, and surface profiles have dedicated enums as well.
constexpr std::array<PlantProfile, 45> kPlantCatalog = {{
    // --- Core & heritage crops (0..19) ---
    {"wheat", "Wheat", "Triticum aestivum", SpeciesGroup::Crop, 0.98f, 0.16f, 0.063f, 0.017f, 0.42f, 2.85f, 6.70f, 0.022f, 0.0f, 0.0f, 0x647C38u, 0xC29848u, 0x493A24u, 0u, false, true, false, false, false, false, false, false},
    {"barley", "Barley", "Hordeum vulgare", SpeciesGroup::Crop, 0.92f, 0.16f, 0.071f, 0.019f, 0.48f, 2.95f, 6.90f, 0.022f, 0.0f, 0.0f, 0x749247u, 0xD9B063u, 0x503B26u, 0u, false, true, false, false, false, false, false, false},
    {"maize", "Maize", "Zea mays", SpeciesGroup::Crop, 2.28f, 0.74f, 0.225f, 0.115f, 0.24f, 4.70f, 10.40f, 0.022f, 0.0f, 0.0f, 0x42642Du, 0x9B7A39u, 0x493622u, 0u, false, true, false, false, false, false, false, false},
    {"sunflower", "Sunflower", "Helianthus annuus", SpeciesGroup::Crop, 1.90f, 0.70f, 0.320f, 0.238f, 0.30f, 4.00f, 9.00f, 0.022f, 0.0f, 0.0f, 0x446930u, 0x9B7138u, 0x493622u, 0xF7C62Au, true, true, false, false, false, false, false, false},
    {"rapeseed", "Rapeseed", "Brassica napus", SpeciesGroup::Crop, 1.24f, 0.285f, 0.155f, 0.054f, 0.34f, 3.45f, 7.60f, 0.022f, 0.0f, 0.0f, 0x577837u, 0x947B3Du, 0x443620u, 0xF5D224u, true, true, false, false, false, false, false, false},
    {"oats", "Oats", "Avena sativa", SpeciesGroup::Crop, 1.04f, 0.16f, 0.085f, 0.025f, 0.49f, 2.56f, 6.25f, 0.022f, 0.0f, 0.0f, 0x71924Au, 0xCFA45Eu, 0x493A24u, 0u, false, true, false, false, false, false, false, false},
    {"rye", "Rye", "Secale cereale", SpeciesGroup::Crop, 1.41f, 0.15f, 0.072f, 0.021f, 0.45f, 2.78f, 6.42f, 0.022f, 0.0f, 0.0f, 0x5D8055u, 0xB18A43u, 0x493A24u, 0u, false, true, false, false, false, false, false, false},
    {"flax", "Flax", "Linum usitatissimum", SpeciesGroup::Crop, 0.82f, 0.16f, 0.090f, 0.025f, 0.43f, 2.80f, 6.41f, 0.022f, 0.0f, 0.0f, 0x5C8546u, 0xAC864Du, 0x443621u, 0x628CF2u, true, true, false, false, false, false, false, false},
    {"buckwheat", "Buckwheat", "Fagopyrum esculentum", SpeciesGroup::Crop, 1.02f, 0.25f, 0.150f, 0.057f, 0.36f, 2.97f, 7.34f, 0.022f, 0.0f, 0.0f, 0x638D41u, 0xA37647u, 0x493521u, 0xF5EFE2u, true, true, false, false, false, false, false, false},
    {"spelt", "Spelt", "Triticum spelta", SpeciesGroup::Crop, 1.25f, 0.17f, 0.073f, 0.021f, 0.46f, 2.95f, 6.45f, 0.022f, 0.0f, 0.0f, 0x748547u, 0xBD8B52u, 0x493A24u, 0u, false, true, false, false, false, false, false, false},
    {"einkorn", "Einkorn", "Triticum monococcum", SpeciesGroup::Crop, 1.07f, 0.16f, 0.069f, 0.018f, 0.48f, 2.80f, 6.22f, 0.022f, 0.0f, 0.0f, 0x829250u, 0xDDB66Cu, 0x493A24u, 0u, false, true, false, false, false, false, false, false},
    {"emmer", "Emmer", "Triticum dicoccum", SpeciesGroup::Crop, 1.18f, 0.18f, 0.076f, 0.022f, 0.44f, 2.88f, 6.40f, 0.022f, 0.0f, 0.0f, 0x76804Cu, 0xB87A3Eu, 0x493A24u, 0u, false, true, false, false, false, false, false, false},
    {"millet", "Proso Millet", "Panicum miliaceum", SpeciesGroup::Crop, 0.91f, 0.24f, 0.113f, 0.034f, 0.42f, 2.74f, 6.31f, 0.022f, 0.0f, 0.0f, 0x789641u, 0xD7AC59u, 0x493A24u, 0u, false, true, false, false, false, false, false, false},
    {"foxtailMillet", "Foxtail Millet", "Setaria italica", SpeciesGroup::Crop, 1.06f, 0.23f, 0.105f, 0.032f, 0.45f, 2.70f, 6.42f, 0.022f, 0.0f, 0.0f, 0x6A8C3Du, 0xC58B39u, 0x493A24u, 0u, false, true, false, false, false, false, false, false},
    {"triticale", "Triticale", "x Triticosecale", SpeciesGroup::Crop, 1.19f, 0.16f, 0.069f, 0.020f, 0.43f, 2.90f, 6.56f, 0.022f, 0.0f, 0.0f, 0x577C4Bu, 0xC29D58u, 0x493A24u, 0u, false, true, false, false, false, false, false, false},
    {"sorghum", "Grain Sorghum", "Sorghum bicolor", SpeciesGroup::Crop, 1.61f, 0.51f, 0.157f, 0.068f, 0.27f, 3.54f, 8.35f, 0.022f, 0.0f, 0.0f, 0x487031u, 0xA98045u, 0x493A24u, 0u, false, true, false, false, false, false, false, false},
    {"potato", "Potato", "Solanum tuberosum", SpeciesGroup::Crop, 0.65f, 0.75f, 0.320f, 0.173f, 0.195f, 3.30f, 7.90f, 0.022f, 0.0f, 0.0f, 0x477F37u, 0x916A3Du, 0x49311Fu, 0xF0EBF5u, true, true, false, false, false, false, false, false},
    {"beet", "Sugar Beet", "Beta vulgaris", SpeciesGroup::Crop, 0.47f, 0.50f, 0.220f, 0.150f, 0.164f, 3.08f, 7.60f, 0.022f, 0.0f, 0.0f, 0x579332u, 0x9A833Fu, 0x49311Fu, 0u, false, true, false, false, false, false, false, false},
    {"fieldBean", "Field Bean", "Vicia faba", SpeciesGroup::Crop, 1.04f, 0.38f, 0.178f, 0.073f, 0.267f, 2.18f, 5.66f, 0.022f, 0.0f, 0.0f, 0x457649u, 0x997743u, 0x493620u, 0xF7EED3u, true, true, false, false, false, false, false, false},
    {"pea", "Field Pea", "Pisum sativum", SpeciesGroup::Crop, 0.73f, 0.28f, 0.158f, 0.059f, 0.325f, 1.90f, 4.35f, 0.022f, 0.0f, 0.0f, 0x5C8D54u, 0xB49958u, 0x493620u, 0xFFEDDEu, true, true, false, false, false, false, false, false},
    {"lentil", "Lentil", "Lens culinaris", SpeciesGroup::Crop, 0.402f, 0.229f, 0.131f, 0.040f, 0.392f, 1.20f, 3.81f, 0.022f, 0.0f, 0.0f, 0x628941u, 0xB79155u, 0x493620u, 0xDEDAFFu, true, true, false, false, false, false, false, false},
    {"lupin", "Lupin", "Lupinus angustifolius", SpeciesGroup::Crop, 1.12f, 0.372f, 0.204f, 0.082f, 0.290f, 2.27f, 5.35f, 0.022f, 0.0f, 0.0f, 0x3E754Bu, 0x968349u, 0x493620u, 0x7358DCu, true, true, false, false, false, false, false, false},
    {"crimsonClover", "Crimson Clover", "Trifolium incarnatum", SpeciesGroup::Crop, 0.496f, 0.243f, 0.153f, 0.040f, 0.403f, 1.54f, 3.83f, 0.022f, 0.0f, 0.0f, 0x568337u, 0xA48D4Du, 0x493620u, 0xF12B40u, true, true, false, false, false, false, false, false},
    {"soybean", "Soybean", "Glycine max", SpeciesGroup::Crop, 0.817f, 0.392f, 0.170f, 0.073f, 0.238f, 1.76f, 5.26f, 0.022f, 0.0f, 0.0f, 0x4C7934u, 0xB38B43u, 0x493620u, 0xE3BFFBu, true, true, false, false, false, false, false, false},
    {"mustard", "White Mustard", "Sinapis alba", SpeciesGroup::Crop, 0.938f, 0.259f, 0.168f, 0.064f, 0.343f, 2.14f, 4.87f, 0.022f, 0.0f, 0.0f, 0x608530u, 0xB18A3Du, 0x493620u, 0xFFDF26u, true, true, false, false, false, false, false, false},
    {"phacelia", "Phacelia", "Phacelia tanacetifolia", SpeciesGroup::Crop, 0.728f, 0.248f, 0.148f, 0.050f, 0.402f, 1.93f, 4.54f, 0.022f, 0.0f, 0.0f, 0x527F46u, 0xA37E4Bu, 0x493620u, 0x9A83FFu, true, true, false, false, false, false, false, false},
    {"tobacco", "Tobacco", "Nicotiana tabacum", SpeciesGroup::Crop, 1.72f, 0.754f, 0.407f, 0.224f, 0.190f, 3.54f, 8.85f, 0.022f, 0.0f, 0.0f, 0x69903Au, 0xC8893Fu, 0x493620u, 0xF5A697u, true, true, false, false, false, false, false, false},
    {"hemp", "Fiber Hemp", "Cannabis sativa", SpeciesGroup::Crop, 2.12f, 0.399f, 0.241f, 0.093f, 0.281f, 2.54f, 6.22f, 0.022f, 0.0f, 0.0f, 0x487833u, 0x989143u, 0x493620u, 0xADC26Cu, true, true, false, false, false, false, false, false},
    {"hops", "Hops", "Humulus lupulus", SpeciesGroup::Crop, 4.70f, 2.86f, 1.040f, 0.420f, 0.062f, 4.36f, 9.33f, 0.022f, 0.0f, 0.0f, 0x467C32u, 0x958447u, 0x493620u, 0xC0D964u, true, true, false, false, false, false, false, false},
    {"stubble", "Cereal Stubble", "Triticum (stubble)", SpeciesGroup::Crop, 0.17f, 0.176f, 0.136f, 0.045f, 0.158f, 1.90f, 4.78f, 0.022f, 0.0f, 0.0f, 0x978345u, 0xBA884Du, 0x53341Fu, 0u, false, false, false, false, false, false, false, false},

    // --- Grass styles (30..32) ---
    {"meadow", "Wild Meadow", "Poaceae", SpeciesGroup::Grass, 0.51f, 0.18f, 0.18f, 0.02f, 0.55f, 6.20f, 11.00f, 0.065f, 0.66f, 0.083f, 0x5F9738u, 0xCDAF57u, 0x1B3C27u, 0u, false, false, false, true, false, false, false, false},
    {"painterly", "Painterly", "Poaceae", SpeciesGroup::Grass, 0.44f, 0.18f, 0.18f, 0.02f, 0.50f, 6.20f, 11.00f, 0.065f, 0.77f, 0.050f, 0x43A04Cu, 0xFFC344u, 0x123F2Du, 0u, false, false, false, true, false, false, false, false},
    {"lawn", "Lawn", "Festuca", SpeciesGroup::Grass, 0.088f, 0.12f, 0.12f, 0.01f, 0.25f, 6.20f, 11.00f, 0.032f, 0.055f, 0.0f, 0x478529u, 0xA2BD46u, 0x183F19u, 0u, false, false, true, true, false, false, false, false},

    // --- Tall grasses (33..34) ---
    {"hay", "Hay Grass", "Arrhenatherum elatius", SpeciesGroup::TallGrass, 0.93f, 0.144f, 0.155f, 0.032f, 0.54f, 3.10f, 7.50f, 0.022f, 0.0f, 0.0f, 0x689244u, 0xC9A45Bu, 0x493A24u, 0u, false, false, false, false, false, false, false, false},
    {"reeds", "Common Reed", "Phragmites australis", SpeciesGroup::TallGrass, 1.88f, 0.246f, 0.233f, 0.069f, 0.32f, 4.00f, 9.60f, 0.022f, 0.0f, 0.0f, 0x49713Au, 0xB89952u, 0x392F21u, 0u, false, false, false, false, false, false, false, false},

    // --- Wildflowers (35..37) ---
    {"poppy", "Field Poppy", "Papaver rhoeas", SpeciesGroup::Flower, 0.735f, 0.24f, 0.22f, 0.044f, 0.37f, 4.00f, 8.00f, 0.022f, 0.0f, 0.0f, 0x4A7A32u, 0x9C8645u, 0x3C3020u, 0xD93326u, true, true, false, false, false, false, false, false},
    {"cornflower", "Cornflower", "Centaurea cyanus", SpeciesGroup::Flower, 0.685f, 0.24f, 0.22f, 0.044f, 0.37f, 4.00f, 8.00f, 0.022f, 0.0f, 0.0f, 0x567E4Au, 0x9E8E52u, 0x3C3020u, 0x4B75D9u, true, true, false, false, false, false, false, false},
    {"chamomile", "Chamomile", "Matricaria chamomilla", SpeciesGroup::Flower, 0.551f, 0.22f, 0.20f, 0.044f, 0.37f, 4.00f, 8.00f, 0.022f, 0.0f, 0.0f, 0x578338u, 0x9C8C48u, 0x3C3020u, 0xF4F2E8u, true, true, false, false, false, false, false, false},

    // --- Vineyard (38) ---
    {"vineyard", "Grapevine", "Vitis vinifera", SpeciesGroup::Vineyard, 1.75f, 2.25f, 1.10f, 0.35f, 0.14f, 1.52f, 5.08f, 0.022f, 0.0f, 0.0f, 0x3B6E2Au, 0xD58C29u, 0x413C34u, 0x4E284Cu, true, false, false, false, false, true, false, false},

    // --- Understory & wild highlights (39..44) ---
    {"bramble", "Blackberry", "Rubus fruticosus", SpeciesGroup::Understory, 1.18f, 0.69f, 0.64f, 0.22f, 0.115f, 3.30f, 8.45f, 0.022f, 0.0f, 0.0f, 0x40662Eu, 0x946735u, 0x493621u, 0xF4EAEFu, true, false, false, false, false, false, false, false},
    {"nettle", "Stinging Nettle", "Urtica dioica", SpeciesGroup::Understory, 1.04f, 0.305f, 0.28f, 0.082f, 0.26f, 2.55f, 6.42f, 0.022f, 0.0f, 0.0f, 0x527E28u, 0x989143u, 0x3C341Bu, 0u, false, false, false, false, false, false, false, false},
    {"hollyhock", "Hollyhock", "Alcea rosea", SpeciesGroup::Understory, 1.90f, 0.57f, 0.54f, 0.22f, 0.155f, 3.45f, 8.25f, 0.022f, 0.0f, 0.0f, 0x427636u, 0x9A7849u, 0x40321Fu, 0xE06F8Bu, true, false, false, false, false, false, false, false},
    {"lavender", "Lavender", "Lavandula angustifolia", SpeciesGroup::WildPlant, 0.59f, 0.523f, 0.476f, 0.228f, 0.226f, 3.00f, 7.75f, 0.022f, 0.0f, 0.0f, 0x67826Cu, 0x8E835Au, 0x493821u, 0x8B75C7u, true, false, true, false, false, false, false, false},
    {"dandelion", "Dandelion", "Taraxacum officinale", SpeciesGroup::WildPlant, 0.125f, 0.216f, 0.197f, 0.082f, 0.20f, 1.44f, 3.75f, 0.022f, 0.0f, 0.0f, 0x648933u, 0xB19047u, 0x493821u, 0xF5C72Au, true, false, false, true, false, false, false, false},
    {"cattail", "Cattail", "Typha latifolia", SpeciesGroup::WildPlant, 1.65f, 0.304f, 0.277f, 0.104f, 0.23f, 3.30f, 7.84f, 0.022f, 0.0f, 0.0f, 0x50732Au, 0xAB8B3Eu, 0x3C3225u, 0x72442Cu, false, false, false, false, false, false, false, false},
}};

constexpr int32_t kCropCatalogCount = 30;

constexpr std::array<SurfaceProfile, 6> kSurfaceCatalog = {{
    {"cushionMoss", "Cushion Moss", 0x214618u, 0xACC948u, 0x8C7139u, 0.042f, 0.82f, 0.44f},
    {"featherMoss", "Feather Moss", 0x0D402Bu, 0x73AD43u, 0x977044u, 0.023f, 1.18f, 0.39f},
    {"starMoss", "Star Moss", 0x113920u, 0x8EBE3Bu, 0xB78036u, 0.022f, 1.00f, 0.43f},
    {"silverLichen", "Silver Crust", 0x737E72u, 0xD4D8C6u, 0xBFB8A4u, 0.0032f, 0.42f, 0.09f},
    {"goldenLichen", "Golden Crust", 0x9D5616u, 0xF5BD29u, 0xC38932u, 0.0037f, 0.49f, 0.11f},
    {"reindeerLichen", "Reindeer Lichen", 0x556950u, 0xC2CEB0u, 0xBFB491u, 0.017f, 0.62f, 0.19f},
}};

} // namespace

const char* FieldModeLabel(FieldMode mode) noexcept
{
    switch (mode)
    {
    case FieldMode::Grass: return "Grass Meadow";
    case FieldMode::RowCrop: return "Row Crop";
    case FieldMode::Vineyard: return "Vineyard";
    case FieldMode::Wildflowers: return "Wildflower Strip";
    case FieldMode::TallGrass: return "Tall Grass & Reeds";
    case FieldMode::SurfaceCover: return "Moss & Lichen";
    default: return "Grass Meadow";
    }
}

const char* GrassStyleLabel(GrassStyle style) noexcept
{
    switch (style)
    {
    case GrassStyle::Meadow: return "Wild Meadow";
    case GrassStyle::Painterly: return "Painterly";
    case GrassStyle::Lawn: return "Lawn";
    default: return "Wild Meadow";
    }
}

const char* VineyardTrainingLabel(VineyardTraining training) noexcept
{
    switch (training)
    {
    case VineyardTraining::SingleArch: return "Single Arch";
    case VineyardTraining::DoubleArch: return "Double Arch (Y)";
    case VineyardTraining::Lyre: return "Lyre (Open V)";
    default: return "Single Arch";
    }
}

const char* SeasonLabel(Season season) noexcept
{
    switch (season)
    {
    case Season::Peak: return "Peak";
    case Season::Spring: return "Spring";
    case Season::Summer: return "Summer";
    case Season::Autumn: return "Autumn";
    case Season::Winter: return "Winter";
    default: return "Peak";
    }
}

const char* CultivationStyleLabel(CultivationStyle style) noexcept
{
    switch (style)
    {
    case CultivationStyle::Rows: return "Rows";
    case CultivationStyle::Broadcast: return "Broadcast";
    case CultivationStyle::Tramlines: return "Tramlines";
    case CultivationStyle::Storm: return "Storm Lodging";
    case CultivationStyle::Uneven: return "Uneven Soil";
    default: return "Rows";
    }
}

const char* SurfaceKindLabel(SurfaceKind kind) noexcept
{
    const auto idx = static_cast<std::size_t>(kind);
    return (idx < kSurfaceCatalog.size()) ? kSurfaceCatalog[idx].Label : kSurfaceCatalog[0].Label;
}

std::span<const PlantProfile> GetPlantCatalog() noexcept
{
    return kPlantCatalog;
}

std::span<const SurfaceProfile> GetSurfaceCatalog() noexcept
{
    return kSurfaceCatalog;
}

const PlantProfile* FindPlantProfile(std::string_view id) noexcept
{
    for (const auto& entry : kPlantCatalog)
    {
        if (id == entry.Id)
            return &entry;
    }
    return nullptr;
}

const PlantProfile& GetPlantProfileByIndex(int32_t index) noexcept
{
    const int32_t clamped = std::clamp(index, 0, static_cast<int32_t>(kPlantCatalog.size()) - 1);
    return kPlantCatalog[static_cast<std::size_t>(clamped)];
}

int32_t GetCropCatalogCount() noexcept
{
    return kCropCatalogCount;
}

const PlantProfile& GetGrassProfile(GrassStyle style) noexcept
{
    switch (style)
    {
    case GrassStyle::Painterly: return kPlantCatalog[31];
    case GrassStyle::Lawn: return kPlantCatalog[32];
    case GrassStyle::Meadow:
    default: return kPlantCatalog[30];
    }
}

const SurfaceProfile& GetSurfaceProfile(SurfaceKind kind) noexcept
{
    const auto idx = static_cast<std::size_t>(kind);
    return (idx < kSurfaceCatalog.size()) ? kSurfaceCatalog[idx] : kSurfaceCatalog[0];
}

CultivationParams GetCultivationParams(CultivationStyle style) noexcept
{
    CultivationParams p{};
    switch (style)
    {
    case CultivationStyle::Broadcast:
        p.Broadcast = true;
        p.Gaps = 0.53f;
        p.Ripening = 0.91f;
        p.Lodging = 0.18f;
        break;
    case CultivationStyle::Tramlines:
        p.Tramlines = 8.0f;
        p.Headland = 2.1f;
        p.Gaps = 0.21f;
        p.Ripening = 0.58f;
        break;
    case CultivationStyle::Storm:
        p.Gaps = 0.37f;
        p.Ripening = 0.72f;
        p.Lodging = 1.0f;
        p.BearingRad = 0.49f;
        break;
    case CultivationStyle::Uneven:
        p.Gaps = 0.94f;
        p.Ripening = 1.0f;
        p.Lodging = 0.24f;
        break;
    case CultivationStyle::Rows:
    default:
        break;
    }
    return p;
}

VineyardLayoutResult ComputeVineyardLayout(VineyardTraining training,
                                           float rowSpacingOverride,
                                           float spacingOverride,
                                           float density) noexcept
{
    constexpr float kDefaultRow = 2.25f;
    constexpr float kLyreRow = 3.20f;
    constexpr float kDefaultSpacing = 1.10f;
    constexpr float kDefaultSpan = 3.30f;
    constexpr float kSingleHead = 0.70f;
    constexpr float kSinglePost = 1.66f;
    constexpr float kLyreFork = 0.46f;
    constexpr float kLyreAngleDeg = 18.0f;

    constexpr float kDoubleSpacing = 1.40f;
    constexpr float kDoubleSpan = 4.20f;
    constexpr float kDoubleHead = 0.54f;
    constexpr float kDoublePostLength = 2.50f;
    constexpr float kDoubleBuried = 0.70f;

    const float safeDensity = (std::isfinite(density) && density > 0.05f) ? density : 1.0f;
    const float defaultRow = (training == VineyardTraining::Lyre) ? kLyreRow : kDefaultRow;
    const float defaultSpacing = (training == VineyardTraining::DoubleArch) ? kDoubleSpacing : kDefaultSpacing;
    const float targetSpan = (training == VineyardTraining::DoubleArch) ? kDoubleSpan : kDefaultSpan;

    const float rowSpacing = (std::isfinite(rowSpacingOverride) && rowSpacingOverride > 0.5f)
        ? rowSpacingOverride
        : defaultRow;
    const float baseSpacing = (std::isfinite(spacingOverride) && spacingOverride > 0.25f)
        ? spacingOverride
        : defaultSpacing;
    const float nominal = baseSpacing / safeDensity;
    const float spacing = (training == VineyardTraining::DoubleArch)
        ? std::max(0.80f, nominal)
        : nominal;

    const int32_t target = static_cast<int32_t>(std::lround(targetSpan / spacing));
    const int32_t capped = (training == VineyardTraining::DoubleArch)
        ? std::min(target, static_cast<int32_t>(std::floor(4.5f / spacing)))
        : target;
    const int32_t vinesPerBay = std::max<int32_t>(1, capped);

    VineyardLayoutResult out{};
    out.Training = training;
    out.RowSpacing = rowSpacing;
    out.Spacing = spacing;
    out.VinesPerBay = vinesPerBay;
    out.Span = spacing * static_cast<float>(vinesPerBay);
    out.HeadHeight = (training == VineyardTraining::SingleArch)
        ? kSingleHead
        : ((training == VineyardTraining::DoubleArch) ? kDoubleHead : kLyreFork);
    out.PostHeight = (training == VineyardTraining::DoubleArch)
        ? (kDoublePostLength - kDoubleBuried)
        : kSinglePost;
    out.LyreTiltRad = (training == VineyardTraining::Lyre)
        ? (kLyreAngleDeg * (kPi / 180.0f))
        : 0.0f;
    return out;
}

bool IsSpeciesInSeason(const PlantProfile& profile, Season season) noexcept
{
    if (season == Season::Peak)
        return true;
    if (profile.SpringOnly)
        return season == Season::Spring;
    return season != Season::Winter || !(profile.Annual || profile.Floating || profile.Dormant);
}

float SeasonalDrying(Season season) noexcept
{
    if (season == Season::Winter)
        return 1.0f;
    if (season == Season::Autumn)
        return 0.58f;
    return 0.0f;
}

float WinterLeafRetention(const PlantProfile& profile) noexcept
{
    if (profile.Submerged)
        return 1.0f;
    if (profile.Evergreen)
        return 0.88f;
    if (profile.Basal)
        return 0.67f;
    const std::string_view id(profile.Id);
    if (id == "reeds" || id == "hay")
        return 0.78f;
    if (id == "cattail")
        return 0.53f;
    return 0.0f;
}

float WinterFruitRetention(std::string_view id) noexcept
{
    if (id == "redCurrant" || id == "dandelion" || id == "bramble")
        return 0.0f;
    if (id == "shrubRose")
        return 0.59f;
    if (id == "teasel" || id == "dryStems")
        return 1.0f;
    return 0.37f;
}

} // namespace GameEngine::WeedsJs
