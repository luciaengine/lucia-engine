// Volume-conserving puddle hollow solver (Includes/puddle_volume.glsl), compiled directly
// through GlslShim.h so host tests execute the shipped shader math.

#include "GlslShim.h"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstring>

namespace PuddleVolumeShader
{
using namespace GameEngine::GlslShim;
using GameEngine::GlslShim::pow;
#include "PuddleVolumeExtracted.h"
} // namespace PuddleVolumeShader

namespace
{
namespace P = PuddleVolumeShader;
using GameEngine::GlslShim::vec2;
using GameEngine::GlslShim::vec3;

bool SameBits(float a, float b)
{
    return std::memcmp(&a, &b, sizeof(float)) == 0;
}

TEST(PuddleVolume, DryAndFloodedEndpointsAreExact)
{
    const std::array<vec3, 4> profiles = {
        vec3(1.0f, 0.0f, 0.0f),
        vec3(0.0f, 1.0f, 0.0f),
        vec3(0.0f, 0.0f, 1.0f),
        vec3(0.3f, 0.4f, 0.3f),
    };
    for (const vec3& w : profiles)
    {
        EXPECT_TRUE(SameBits(P::GE_SolvePuddleWaterLine(0.0f, w.x, w.y, w.z), 0.0f));
        EXPECT_TRUE(SameBits(P::GE_SolvePuddleWaterLine(1.0f, w.x, w.y, w.z), 1.0f));
        const vec2 dry = P::GE_PuddleSubmersionAndDamp(0.95f, 0.0f, 0.08f);
        EXPECT_TRUE(SameBits(dry.x, 0.0f));
        EXPECT_TRUE(SameBits(dry.y, 0.0f));
        const vec2 flooded = P::GE_PuddleSubmersionAndDamp(0.0f, 1.0f, 0.08f);
        EXPECT_TRUE(SameBits(flooded.x, 1.0f));
        EXPECT_TRUE(SameBits(flooded.y, 1.0f));
    }
}

TEST(PuddleVolume, SolverConservesVolumeAndIsStrictlyMonotonic)
{
    const std::array<vec3, 4> profiles = {
        vec3(1.0f, 0.0f, 0.0f),
        vec3(0.0f, 1.0f, 0.0f),
        vec3(0.0f, 0.0f, 1.0f),
        vec3(0.25f, 0.35f, 0.40f),
    };
    for (const vec3& w : profiles)
    {
        float prevH = -1.0f;
        for (int step = 0; step <= 20; ++step)
        {
            const float volume = float(step) / 20.0f;
            const float h = P::GE_SolvePuddleWaterLine(volume, w.x, w.y, w.z);
            EXPECT_GT(h, prevH);
            prevH = h;
            const float recovered = P::GE_PuddleHollowVolume(h, w.x, w.y, w.z);
            EXPECT_NEAR(recovered, volume, 1.0e-5f);
        }
    }
}

TEST(PuddleVolume, NarrowCracksRiseFasterThanBroadBowlsForSameVolume)
{
    constexpr float kSmallVolume = 0.1f;
    const float bowl = P::GE_SolvePuddleWaterLine(kSmallVolume, 1.0f, 0.0f, 0.0f);
    const float parabola = P::GE_SolvePuddleWaterLine(kSmallVolume, 0.0f, 1.0f, 0.0f);
    const float crack = P::GE_SolvePuddleWaterLine(kSmallVolume, 0.0f, 0.0f, 1.0f);
    EXPECT_NEAR(bowl, 0.1f, 1.0e-4f);
    EXPECT_NEAR(parabola, std::sqrt(kSmallVolume), 1.0e-4f);
    EXPECT_NEAR(crack, std::cbrt(kSmallVolume), 1.0e-4f);
    EXPECT_GT(crack, parabola);
    EXPECT_GT(parabola, bowl);
}

TEST(PuddleVolume, OctaveClassifierDistinguishesCracksFromBroadBasins)
{
    const vec3 basin = P::GE_PuddleHollowProfileFromOctaves(0.95f, 0.15f, 0.05f);
    const vec3 crack = P::GE_PuddleHollowProfileFromOctaves(0.10f, 0.25f, 0.95f);
    EXPECT_NEAR(basin.x + basin.y + basin.z, 1.0f, 1.0e-5f);
    EXPECT_NEAR(crack.x + crack.y + crack.z, 1.0f, 1.0e-5f);
    EXPECT_GT(basin.x, crack.x);
    EXPECT_GT(crack.z, basin.z);
}

} // namespace
