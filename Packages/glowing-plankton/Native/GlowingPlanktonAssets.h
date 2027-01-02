#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace GameEngine::GlowingPlankton
{

// Unpacked 40-byte vertex for rocks (backend-agnostic float attributes).
struct RockVertex
{
    float px = 0.0f, py = 0.0f, pz = 0.0f, ao = 1.0f;
    float nx = 0.0f, ny = 1.0f, nz = 0.0f, nw = 0.0f;
    float u = 0.0f, v = 0.0f;
};
static_assert(sizeof(RockVertex) == 40u);

struct RockPart
{
    std::string Name;
    std::uint32_t StartIndex = 0u;
    std::uint32_t IndexCount = 0u;
};

struct StarVertex
{
    float dx = 0.0f, dy = 1.0f, dz = 0.0f, mag = 0.0f;
    float r = 1.0f, g = 1.0f, b = 1.0f;
};
static_assert(sizeof(StarVertex) == 28u);

struct RgbaImageData
{
    std::uint32_t Width = 0u;
    std::uint32_t Height = 0u;
    std::vector<std::uint8_t> Pixels; // RGBA8 top-row-first
    bool Valid() const noexcept
    {
        return Width > 0u && Height > 0u &&
               Pixels.size() == static_cast<std::size_t>(Width) * Height * 4u;
    }
};

struct PlanktonAssetBundle
{
    std::vector<RockVertex> RockVertices;
    std::vector<std::uint32_t> RockIndices;
    std::vector<RockPart> RockParts;
    std::vector<StarVertex> Stars;

    RgbaImageData Shore;
    RgbaImageData Milky; // Vertically flipped for upstream equirectangular layout
    RgbaImageData PebDiffuse;
    RgbaImageData PebNormal;
    std::vector<RgbaImageData> RockDiffuse; // Matches RockParts order
    std::vector<RgbaImageData> RockNormal;  // Matches RockParts order

    bool Valid() const noexcept
    {
        return !RockVertices.empty() && !RockIndices.empty() && !RockParts.empty() &&
               !Stars.empty() && Shore.Valid() && Milky.Valid() &&
               PebDiffuse.Valid() && PebNormal.Valid() &&
               RockDiffuse.size() == RockParts.size() &&
               RockNormal.size() == RockParts.size();
    }

    // Matches upstream shoreAt(x, z) over the 12m x 12m simulation square centered at (0, -5.2).
    float SampleShore(float x, float z) const noexcept;
};

std::filesystem::path ResolveDataDirectory();
bool LoadAssetBundle(PlanktonAssetBundle& outBundle, std::string* outError = nullptr);
bool LoadAssetBundleFromDir(const std::filesystem::path& dataDir,
                            PlanktonAssetBundle& outBundle,
                            std::string* outError = nullptr);

} // namespace GameEngine::GlowingPlankton
