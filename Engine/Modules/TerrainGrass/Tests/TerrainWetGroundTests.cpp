// The ground's response to surface wetness (Includes/terrain_wet_ground.glsl), compiled from the
// shipped shader through GlslShim.h: the functions the ground (cbt_surface.glsl) and the blade root
// (terrain_grass_surface.glsl) both run.

#include "GlslShim.h"

#include <gtest/gtest.h>

#include <array>
#include <cstring>

namespace TerrainWetGroundShader
{
using namespace GameEngine::GlslShim;
#include "TerrainWetGroundExtracted.h"
} // namespace TerrainWetGroundShader

namespace
{
namespace W = TerrainWetGroundShader;
using GameEngine::GlslShim::vec3;

bool SameBits(float a, float b)
{
    return std::memcmp(&a, &b, sizeof(float)) == 0;
}

// Untextured turf, dry soil, pale sand and dark loam, in linear albedo.
const std::array<vec3, 4> kGrounds = {vec3(0.10f, 0.16f, 0.035f), vec3(0.10f, 0.075f, 0.045f),
                                      vec3(0.45f, 0.38f, 0.28f), vec3(0.04f, 0.035f, 0.03f)};

// Dry ground is the dry material bit for bit, at any porosity and any dial: a terrain under no
// weather renders as it did before the wet response existed.
TEST(TerrainWetGround, DryGroundIsTheDryMaterialBitForBit)
{
    for (const vec3& ground : kGrounds)
        for (const float porosity : {0.0f, 0.5f, 1.0f})
        {
            const vec3 out = W::TerrainWetAlbedo(ground, 0.0f, porosity, 1.0f);
            EXPECT_TRUE(SameBits(out.x, ground.x) && SameBits(out.y, ground.y) && SameBits(out.z, ground.z));
            for (const float roughness : {0.2f, 0.6f, 1.0f})
                EXPECT_TRUE(SameBits(W::TerrainWetRoughness(roughness, 0.0f, porosity, 1.0f), roughness));
        }
}

// Rough natural ground is porous; smooth ground and metal are not.
TEST(TerrainWetGround, PorosityFollowsRoughnessAndExcludesMetal)
{
    EXPECT_EQ(W::TerrainWetPorosity(0.9f, 0.0f), 1.0f);
    EXPECT_EQ(W::TerrainWetPorosity(0.25f, 0.0f), 0.0f);
    EXPECT_GT(W::TerrainWetPorosity(0.6f, 0.0f), 0.0f);
    EXPECT_LT(W::TerrainWetPorosity(0.6f, 0.0f), 1.0f);
    EXPECT_EQ(W::TerrainWetPorosity(0.9f, 1.0f), 0.0f);
}

// One colour channel: its dry albedo and the share of it the soaked channel keeps.
struct WetChannel
{
    float Dry;
    float Ratio;
};

// Float rounding allowed on a kept share.
constexpr float kRatioTolerance = 1e-6f;

// Soaked porous ground is darker in every channel, keeps at least the dark share of its albedo,
// and a darker channel loses a larger share than a brighter one, so wet ground is more saturated.
TEST(TerrainWetGround, SoakedPorousGroundIsDarkerAndMoreSaturated)
{
    for (const vec3& ground : kGrounds)
    {
        const vec3 wet = W::TerrainWetAlbedo(ground, 1.0f, 1.0f, 1.0f);
        const std::array<WetChannel, 3> channels = {WetChannel{ground.x, wet.x / ground.x},
                                                    WetChannel{ground.y, wet.y / ground.y},
                                                    WetChannel{ground.z, wet.z / ground.z}};
        for (const WetChannel& channel : channels)
        {
            EXPECT_LT(channel.Ratio, 1.0f);
            EXPECT_GE(channel.Ratio, W::kTerrainWetDarkAlbedoRatio - kRatioTolerance);
        }
        for (const WetChannel& darker : channels)
            for (const WetChannel& brighter : channels)
                if (darker.Dry < brighter.Dry)
                    EXPECT_LT(darker.Ratio, brighter.Ratio) << "a darker channel kept as large a share";
    }
    // The pores are full at kTerrainWetSoakFull: more water darkens no further.
    const vec3 full = W::TerrainWetAlbedo(kGrounds[1], W::kTerrainWetSoakFull, 1.0f, 1.0f);
    const vec3 flooded = W::TerrainWetAlbedo(kGrounds[1], 1.0f, 1.0f, 1.0f);
    EXPECT_FLOAT_EQ(full.y, flooded.y);
}

// Ground with no pores does not darken; a film still glosses it, down to the film roughness.
TEST(TerrainWetGround, CompactGroundDoesNotDarkenButGlosses)
{
    const float porosity = W::TerrainWetPorosity(0.9f, 1.0f);
    const vec3 wet = W::TerrainWetAlbedo(kGrounds[2], 1.0f, porosity, 1.0f);
    EXPECT_EQ(wet.x, kGrounds[2].x);
    EXPECT_FLOAT_EQ(W::TerrainWetRoughness(0.9f, 1.0f, porosity, 1.0f), W::kTerrainWetFilmRoughness);
}

// A porous ground takes the water in: it glosses less than a compact ground under the same water,
// and both glosses grow with the water.
TEST(TerrainWetGround, PorousGroundGlossesLessThanCompactGround)
{
    const float porous = W::TerrainWetRoughness(0.9f, 1.0f, 1.0f, 1.0f);
    const float compact = W::TerrainWetRoughness(0.9f, 1.0f, 0.0f, 1.0f);
    EXPECT_LT(porous, 0.9f);
    EXPECT_GT(porous, compact);
    float previous = 0.9f;
    for (float wetness = 0.1f; wetness <= 1.0f; wetness += 0.1f)
    {
        const float r = W::TerrainWetRoughness(0.9f, wetness, 1.0f, 1.0f);
        EXPECT_LE(r, previous) << "roughness rose with more water at wetness " << wetness;
        previous = r;
    }
}

// The terrain's dials: each at 0 keeps its dry value bit for bit.
TEST(TerrainWetGround, TheDialsTurnEachResponseOff)
{
    for (const vec3& ground : kGrounds)
    {
        const vec3 out = W::TerrainWetAlbedo(ground, 1.0f, 1.0f, 0.0f);
        EXPECT_TRUE(SameBits(out.x, ground.x) && SameBits(out.y, ground.y) && SameBits(out.z, ground.z));
    }
    EXPECT_TRUE(SameBits(W::TerrainWetRoughness(0.9f, 1.0f, 1.0f, 0.0f), 0.9f));
    EXPECT_TRUE(SameBits(W::TerrainWetRoughness(0.9f, 1.0f, 0.0f, 0.0f), 0.9f));
}

} // namespace
