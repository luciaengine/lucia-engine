// Two-stage wet fabric drying response (Includes/wet_fabric.glsl), compiled directly through GlslShim.h.

#include "GlslShim.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstring>

namespace WetFabricShader
{
using namespace GameEngine::GlslShim;
#include "WetFabricExtracted.h"
} // namespace WetFabricShader

namespace
{
namespace F = WetFabricShader;
using GameEngine::GlslShim::vec3;

bool SameBits(float a, float b)
{
    return std::memcmp(&a, &b, sizeof(float)) == 0;
}

TEST(WetFabric, DryFabricMatchesAuthoredMaterialBitForBit)
{
    const vec3 dryAlbedo(0.32f, 0.14f, 0.09f);
    const vec3 drySheen(0.75f, 0.72f, 0.68f);
    const float soak = F::GE_WetFabricWeaveSoak(0.0f, 1.0f);
    const float film = F::GE_WetFabricSurfaceFilm(0.0f, 0.0f);
    EXPECT_TRUE(SameBits(soak, 0.0f));
    EXPECT_TRUE(SameBits(film, 0.0f));
    const vec3 outAlbedo = F::GE_WetFabricAlbedo(dryAlbedo, soak);
    const vec3 outSheen = F::GE_WetFabricSheenTint(drySheen, soak);
    EXPECT_TRUE(SameBits(outAlbedo.x, dryAlbedo.x));
    EXPECT_TRUE(SameBits(outAlbedo.y, dryAlbedo.y));
    EXPECT_TRUE(SameBits(outAlbedo.z, dryAlbedo.z));
    EXPECT_TRUE(SameBits(outSheen.x, drySheen.x));
    EXPECT_TRUE(SameBits(outSheen.y, drySheen.y));
    EXPECT_TRUE(SameBits(outSheen.z, drySheen.z));
    EXPECT_TRUE(SameBits(F::GE_WetFabricRoughness(0.85f, soak, film), 0.85f));
    EXPECT_TRUE(SameBits(F::GE_WetFabricSheenRoughness(0.55f, soak), 0.55f));
}

TEST(WetFabric, StormHasFilmWhileDryingKeepsWeaveDarkAfterFilmClears)
{
    const float stormSoak = F::GE_WetFabricWeaveSoak(1.0f, 1.0f);
    const float stormFilm = F::GE_WetFabricSurfaceFilm(1.0f, 1.0f);
    EXPECT_FLOAT_EQ(stormSoak, 1.0f);
    EXPECT_FLOAT_EQ(stormFilm, 1.0f);
    EXPECT_LT(F::GE_WetFabricRoughness(0.85f, stormSoak, stormFilm), 0.20f);

    const float dryingSoak = F::GE_WetFabricWeaveSoak(0.40f, 1.0f);
    const float dryingFilm = F::GE_WetFabricSurfaceFilm(0.40f, 0.0f);
    EXPECT_TRUE(SameBits(dryingFilm, 0.0f));
    EXPECT_GT(dryingSoak, 0.65f);
    const vec3 dryAlbedo(0.32f, 0.14f, 0.09f);
    const vec3 dryingAlbedo = F::GE_WetFabricAlbedo(dryAlbedo, dryingSoak);
    EXPECT_LT(dryingAlbedo.x, dryAlbedo.x * 0.80f);
    EXPECT_GT(F::GE_WetFabricRoughness(0.85f, dryingSoak, dryingFilm), 0.70f);
}

TEST(WetFabric, DarkerDyeChannelsDeepenMoreAndSheenFlattens)
{
    const vec3 dry(0.60f, 0.30f, 0.10f);
    const vec3 wet = F::GE_WetFabricAlbedo(dry, 1.0f);
    EXPECT_LT(wet.z / dry.z, wet.y / dry.y);
    EXPECT_LT(wet.y / dry.y, wet.x / dry.x);
    const vec3 drySheen(0.8f, 0.8f, 0.8f);
    const vec3 wetSheen = F::GE_WetFabricSheenTint(drySheen, 1.0f);
    EXPECT_LT(wetSheen.x, drySheen.x * 0.35f);
    EXPECT_LT(F::GE_WetFabricSheenRoughness(0.6f, 1.0f), 0.6f);
}

} // namespace
