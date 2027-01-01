#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace GameEngine::ProcThreeTree
{

inline constexpr int32_t kCatalogThumbAtlasCols = 24;
inline constexpr int32_t kCatalogThumbAtlasRows = 24;
inline constexpr int32_t kCatalogThumbAtlasTilesPerPage = kCatalogThumbAtlasCols * kCatalogThumbAtlasRows;
inline constexpr int32_t kCatalogThumbAtlasPageCount = 4;
inline constexpr int32_t kCatalogThumbCatalogCount = 2237;
inline constexpr int32_t kCatalogThumbTileSizePx = 80;
inline constexpr int32_t kCatalogThumbAtlasSizePx = kCatalogThumbAtlasCols * kCatalogThumbTileSizePx;
inline constexpr int32_t kPresetThumbWidthPx = 144;
inline constexpr int32_t kPresetThumbHeightPx = 96;

/// Sprite-sheet location for one upstream species thumbnail (`catalog_thumbs_<Page>.png`).
struct CatalogThumbSlot
{
    int32_t Page = 0;
    int32_t Col = 0;
    int32_t Row = 0;
    float PosXPercent = 0.0f;
    float PosYPercent = 0.0f;
    std::string_view AtlasClass;
};

/// Package-scoped visual metadata for a preset dropdown row or inspector hero card.
struct PresetVisualInfo
{
    std::string_view Key;
    std::string_view Label;
    std::string_view PictureClass;
    std::string_view Description;
};

inline constexpr std::array<std::string_view, kCatalogThumbAtlasPageCount> kCatalogThumbAtlasClasses = {
    "ptt-catalog-atlas-0",
    "ptt-catalog-atlas-1",
    "ptt-catalog-atlas-2",
    "ptt-catalog-atlas-3",
};

inline constexpr std::array<PresetVisualInfo, 9> kGrassPresetVisuals = {{
    {"meadow", "Spring meadow", "ptt-grass-thumb--meadow",
     "Dense loam meadow turf with lime-green tips and moderate patchiness."},
    {"lawn", "Mown lawn", "ptt-grass-thumb--lawn",
     "Short, uniform dark-green lawn turf with minimal dry blades."},
    {"pasture", "Dry pasture", "ptt-grass-thumb--pasture",
     "Sun-cured olive pasture blades over cracked clay soil."},
    {"tussock", "Coastal tussock", "ptt-grass-thumb--tussock",
     "Tall arching coastal clumps rooted in warm dune sand."},
    {"prairie", "Tall prairie", "ptt-grass-thumb--prairie",
     "Deep upright prairie grasses with golden seed-head tips."},
    {"sedge", "Wetland sedge", "ptt-grass-thumb--sedge",
     "Broad glossy sedge blades springing from damp mud."},
    {"woodland", "Forest floor", "ptt-grass-thumb--woodland",
     "Sparse woodland tufts scattered across leaf litter."},
    {"alpine", "Alpine heath", "ptt-grass-thumb--alpine",
     "Low wind-pressed tufts tucked between stony gravel."},
    {"dirt", "Bare dirt", "ptt-grass-thumb--dirt",
     "Exposed loam soil surface with pebbles and no blades."},
}};

inline constexpr std::array<PresetVisualInfo, 10> kHangingPlantVisuals = {{
    {"English Ivy", "English Ivy", "ptt-hanging-thumb--english-ivy",
     "Classic deep-green lobed trailing ivy with pale veins."},
    {"Variegated Ivy", "Variegated Ivy", "ptt-hanging-thumb--variegated-ivy",
     "Cream-edged glacier ivy with silver-green center mottling."},
    {"Boston Ivy", "Boston Ivy", "ptt-hanging-thumb--boston-ivy",
     "Broad climbing foliage with bright young spring shoots."},
    {"Virginia Creeper", "Virginia Creeper", "ptt-hanging-thumb--virginia-creeper",
     "Five-leaflet vines with warm reddish-brown stems."},
    {"Creeping Jenny", "Creeping Jenny", "ptt-hanging-thumb--creeping-jenny",
     "Trailing chartreuse coin leaves with bright yellow cups."},
    {"Golden Pothos", "Golden Pothos", "ptt-hanging-thumb--golden-pothos",
     "Glossy heart-shaped leaves splashed with golden variegation."},
    {"Star Jasmine", "Star Jasmine", "ptt-hanging-thumb--star-jasmine",
     "Dark evergreen vines dotted with white pinwheel blossoms."},
    {"Bougainvillea", "Bougainvillea", "ptt-hanging-thumb--bougainvillea",
     "Cascading stems heavy with vivid magenta paper bracts."},
    {"Trailing Petunia", "Trailing Petunia", "ptt-hanging-thumb--trailing-petunia",
     "Lush trailing baskets bursting with bright trumpet blooms."},
    {"Ivy Geranium", "Ivy Geranium", "ptt-hanging-thumb--ivy-geranium",
     "Trailing lobed leaves topped with rose-pink petal clusters."},
}};

inline constexpr std::array<PresetVisualInfo, 9> kShaderPresetVisuals = {{
    {"anime", "Anime canopy", "ptt-shader-thumb--anime",
     "Unlit stepped cel shading with sky-tinted crown outlines."},
    {"realism", "Woodland daylight", "ptt-shader-thumb--realism",
     "Physically based pigment grading, crevice AO, and leaf wax."},
    {"sakura", "Cherry blossom", "ptt-shader-thumb--sakura",
     "Unlit blush-pink blossom cel bands with rose outlines."},
    {"woodcut", "Two-tone woodcut", "ptt-shader-thumb--woodcut",
     "Graphic ink-and-paper print hatching across bark and crown."},
    {"aurora", "Polar night", "ptt-shader-thumb--aurora",
     "Luminous cyan-violet gradient foliage with speckled highlights."},
    {"ember", "Ember crown", "ptt-shader-thumb--ember",
     "Unlit blazing amber-crimson canopy with fiery ember flecks."},
    {"copper", "Patinated copper", "ptt-shader-thumb--copper",
     "Oxidized verdigris foliage paired with burnished bronze bark."},
    {"porcelain", "Cobalt porcelain", "ptt-shader-thumb--porcelain",
     "Glossy cobalt-and-ivory ceramic glaze with crisp cel bands."},
    {"gale", "Wind-carved silhouette", "ptt-shader-thumb--gale",
     "Swept coastal canopy with sunlit ochre-warmed bark relief."},
}};

/// Map the native recipe order to the full catalog's thumbnail order without changing preset URIs.
inline constexpr int32_t NativeCatalogThumbnailIndex(int32_t recipeId)
{
    if (recipeId < 0)
        return -1;

    // Both catalogs keep the same order within each group. Each pair marks the
    // end (exclusive) of a native group and its first tile in the packed sheets.
    struct Group
    {
        int32_t End;
        int32_t FirstTile;
    };
    constexpr std::array<Group, 14> kGroups = {{
        {210, 0}, {456, 230}, {496, 498}, {517, 542}, {553, 568}, {561, 616}, {1457, 640},
        {1479, 476}, {1483, 538}, {1495, 604}, {1511, 624}, {1531, 210}, {1536, 563}, {2137, 1536},
    }};
    int32_t firstRecipe = 0;
    for (const Group& group : kGroups)
    {
        if (recipeId < group.End)
            return group.FirstTile + (recipeId - firstRecipe);
        firstRecipe = group.End;
    }
    return -1;
}

inline std::optional<CatalogThumbSlot> TryResolveCatalogThumbSlot(int32_t catalogId)
{
#if !GE_PROCTHREETREE_HAS_JS_RUNTIME
    catalogId = NativeCatalogThumbnailIndex(catalogId);
#endif
    if (catalogId < 0 || catalogId >= kCatalogThumbCatalogCount)
        return std::nullopt;
    const int32_t page = catalogId / kCatalogThumbAtlasTilesPerPage;
    if (page < 0 || page >= kCatalogThumbAtlasPageCount)
        return std::nullopt;
    const int32_t indexInPage = catalogId % kCatalogThumbAtlasTilesPerPage;
    const int32_t col = indexInPage % kCatalogThumbAtlasCols;
    const int32_t row = indexInPage / kCatalogThumbAtlasCols;
    const float denomX = static_cast<float>(kCatalogThumbAtlasCols - 1);
    const float denomY = static_cast<float>(kCatalogThumbAtlasRows - 1);
    return CatalogThumbSlot{
        page,
        col,
        row,
        static_cast<float>(col) * 100.0f / denomX,
        static_cast<float>(row) * 100.0f / denomY,
        kCatalogThumbAtlasClasses[static_cast<size_t>(page)],
    };
}

inline const PresetVisualInfo* FindGrassPresetVisual(std::string_view key)
{
    for (const PresetVisualInfo& entry : kGrassPresetVisuals)
    {
        if (entry.Key == key)
            return &entry;
    }
    return nullptr;
}

inline const PresetVisualInfo* FindHangingPlantVisual(std::string_view speciesName)
{
    for (const PresetVisualInfo& entry : kHangingPlantVisuals)
    {
        if (entry.Key == speciesName)
            return &entry;
    }
    return nullptr;
}

inline const PresetVisualInfo* FindShaderPresetVisual(std::string_view keyOrLabel)
{
    for (const PresetVisualInfo& entry : kShaderPresetVisuals)
    {
        if (entry.Key == keyOrLabel || entry.Label == keyOrLabel)
            return &entry;
    }
    return nullptr;
}

} // namespace GameEngine::ProcThreeTree
