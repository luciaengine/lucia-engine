#pragma once

#include "Types/Color.h"

#include <array>
#include <cstddef>
#include <cstdint>

#include <nlohmann/json_fwd.hpp>

namespace GameEngine::ProcThreeTree
{

struct GeneratedTextureSet;
struct GeneratedAsset;

/// Row-major slots in the four-by-four atlas. Each face stays in one slot.
enum class Paint : uint8_t
{
    Bark, Leaf, Petal, Moss,
    Spots, Gills, Grass, Stone,
    Pine, Stem, Fruit, Cap,
    Birch, Cactus, Rings, Snow
};

/// Short angular strokes in local grain coordinates on timber and its macro study.
float BarkStrokes(float across, float along, float detail, uint32_t seed);

float StoneStrokes(float u, float v, uint32_t seed);

inline constexpr size_t kStylePaletteSize = 8;

class VegetationPaint
{
public:
    explicit VegetationPaint(const nlohmann::json& recipe);

    /// Map an sRGB 0xRRGGBB tint to the reference palette, keeping value variation.
    uint32_t Tint(uint32_t rgb) const;
    /// Illustrations bake the material relief into color and omit the extra 3D maps.
    void Generate(GeneratedTextureSet& maps, bool pixel, const GeneratedAsset* illustration = nullptr) const;

private:
    std::array<ColorHSV, kStylePaletteSize> m_Palette{};
    size_t m_Count = 0;
    uint32_t m_Seed = 0;
    uint32_t m_TileSize = 256;
    ColorSRGB m_Cap;
    ColorSRGB m_Fleck;
    int m_Specimen = -1;
    bool m_Canopy = false;
    bool m_Oak = false;
    bool m_Caverns = false;
    bool m_Redwoods = false;
    bool m_CherryGrove = false;
    ColorSRGB m_Shadow{0.70f, 0.79f, 1.0f};
    float m_Influence = 0.0f;
    float m_Contrast = 1.0f;
    float m_BrushDetail = 1.0f;
};

} // namespace GameEngine::ProcThreeTree
