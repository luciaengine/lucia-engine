#include <gtest/gtest.h>
#include "Mathematics/Angle.h"
#include "Physics/PhysicsWorld.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <stdexcept>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Physics;

namespace
{
// Samples on a side of one page: the page size of streamed terrain, one sample shared with the next page.
constexpr uint32 kPageSamples = 129u;
// The world coordinate of the seam between page 0 and page 1, at 1 m between samples.
constexpr float32 kSeam = static_cast<float32>(kPageSamples - 1u);
constexpr float32 kGround = 10.0f;
constexpr float32 kHalfSize = 0.5f;
constexpr float32 kDt = 1.0f / 60.0f;
// A body's lowest point may be this far above or below the surface, in meters.
constexpr float32 kContactTolerance = 0.005f;
// A body that lands stays up to this far in the surface, in meters: the solver's penetration slop of
// 0.02 m and a margin. A body with no contact falls without limit.
constexpr float32 kLandingDepth = 0.025f;

using HeightFunction = float32 (*)(float32 x, float32 z);

float32 Flat(float32, float32)
{
    return kGround;
}

// A ridge along the seam X = kSeam, each side `degrees` down from level.
float32 Ridge(float32 x, float32 degrees)
{
    return kGround - std::abs(x - kSeam) * std::tan(Mathematics::ToRadians(degrees));
}

float32 GentleRidge(float32 x, float32)
{
    return Ridge(x, 1.5f);
}

float32 SteepRidge(float32 x, float32)
{
    return Ridge(x, 10.0f);
}

// A pyramid with its top on the corner the four pages share.
float32 Pyramid(float32 x, float32 z)
{
    return kGround - 0.1f * std::max(std::abs(x - kSeam), std::abs(z - kSeam));
}

enum class BodyShape
{
    Sphere,
    Box
};

enum class Apron
{
    None,
    FromSurface
};

// Four terrain pages around the corner (kSeam, kSeam), each one body, with a surface from a height function.
class PhysicsHeightFieldSeamTests : public ::testing::Test
{
protected:
    std::unique_ptr<PhysicsWorld> world;
    HeightFunction surface = &Flat;

    void SetUp() override
    {
        PhysicsWorldSettings settings;
        settings.numThreads = 1;
        settings.maxBodies = settings.maxBodyPairs = settings.maxContactConstraints = 1024;
        settings.tempAllocatorBytes = 16u * 1024u * 1024u;
        world = std::make_unique<PhysicsWorld>(settings);
    }

    // One page with its first sample at (originX, originZ). Its apron is the surface one sample past each border.
    void AddPage(float32 originX, float32 originZ, Apron apron)
    {
        HeightFieldShapeDef definition;
        definition.SampleCount = kPageSamples;
        definition.Samples.resize(static_cast<size_t>(kPageSamples) * kPageSamples);
        for (uint32 z = 0; z < kPageSamples; ++z)
            for (uint32 x = 0; x < kPageSamples; ++x)
                definition.Samples[static_cast<size_t>(z) * kPageSamples + x] =
                    surface(originX + static_cast<float32>(x), originZ + static_cast<float32>(z));
        if (apron == Apron::FromSurface)
        {
            // Sample -1 and sample kPageSamples of each axis lie one step past the page's borders.
            constexpr float32 kBefore = -1.0f;
            constexpr float32 kPast = static_cast<float32>(kPageSamples);
            definition.Apron.resize(HeightFieldApronSize(kPageSamples));
            for (uint32 along = 0; along < kPageSamples; ++along)
            {
                const float32 step = static_cast<float32>(along);
                definition.Apron[HeightFieldApronIndex(HeightFieldBorder::MinX, along, kPageSamples)] =
                    surface(originX + kBefore, originZ + step);
                definition.Apron[HeightFieldApronIndex(HeightFieldBorder::MaxX, along, kPageSamples)] =
                    surface(originX + kPast, originZ + step);
                definition.Apron[HeightFieldApronIndex(HeightFieldBorder::MinZ, along, kPageSamples)] =
                    surface(originX + step, originZ + kBefore);
                definition.Apron[HeightFieldApronIndex(HeightFieldBorder::MaxZ, along, kPageSamples)] =
                    surface(originX + step, originZ + kPast);
            }
            for (const bool maxZ : {false, true})
                for (const bool maxX : {false, true})
                    definition.Apron[HeightFieldApronCornerIndex(maxX, maxZ, kPageSamples)] =
                        surface(originX + (maxX ? kPast : kBefore), originZ + (maxZ ? kPast : kBefore));
        }
        BodySettings settings;
        settings.shape = world->CreateShape(definition);
        if (!settings.shape.IsValid())
            throw std::runtime_error("the page shape was not created");
        settings.motionType = MotionType::Static;
        settings.layer = Layers::Static;
        settings.position = {originX, 0.0, originZ};
        settings.restitution = 0.0f;
        if (!world->CreateBody(settings).IsValid())
            throw std::runtime_error("the page body was not created");
    }

    void AddFourPages(HeightFunction heights, Apron apron = Apron::FromSurface)
    {
        surface = heights;
        for (const float32 originZ : {0.0f, kSeam})
            for (const float32 originX : {0.0f, kSeam})
                AddPage(originX, originZ, apron);
        world->OptimizeBroadphase();
    }

    // A sphere of radius kHalfSize or a box of that half size, its lowest point `lift` above the surface.
    // A sphere starts in a roll.
    BodyHandle AddBody(BodyShape shape, float32 x, float32 z, const Vector3& velocity, float32 lift = 0.0f,
                       bool continuousCollision = false)
    {
        BodySettings settings;
        if (shape == BodyShape::Sphere)
            settings.shape = world->CreateShape(SphereShapeDef{kHalfSize});
        else
            settings.shape = world->CreateShape(BoxShapeDef{{kHalfSize, kHalfSize, kHalfSize}});
        settings.motionType = MotionType::Dynamic;
        settings.layer = Layers::Dynamic;
        settings.mass = 1.0f;
        settings.restitution = 0.0f;
        settings.friction = 0.5f;
        settings.allowSleep = false;
        settings.continuousCollision = continuousCollision;
        settings.position = {x, surface(x, z) + kHalfSize + lift, z};
        settings.linearVelocity = velocity;
        // The spin of a sphere that rolls at `velocity` and does not slip.
        if (shape == BodyShape::Sphere)
            settings.angularVelocity = {velocity.z / kHalfSize, 0.0f, -velocity.x / kHalfSize};
        const BodyHandle body = world->CreateBody(settings);
        if (!body.IsValid())
            throw std::runtime_error("the body was not created");
        return body;
    }

    // The height of the body's lowest point above the surface under its center, on level ground.
    float32 HeightAboveSurface(BodyHandle body) const
    {
        const WorldPosition position = world->GetBodyTransform(body).position;
        const float32 ground = surface(static_cast<float32>(position.X), static_cast<float32>(position.Z));
        return static_cast<float32>(position.Y) - kHalfSize - ground;
    }

    // Steps `frames` frames and expects the body on the surface in each of them.
    void ExpectOnTheSurface(BodyHandle body, int frames, const char* what)
    {
        float32 highest = 0.0f;
        float32 lowest = 0.0f;
        for (int frame = 0; frame < frames; ++frame)
        {
            world->Step(kDt, 1);
            const float32 height = HeightAboveSurface(body);
            highest = std::max(highest, height);
            lowest = std::min(lowest, height);
        }
        EXPECT_LE(highest, kContactTolerance) << what << ": the body leaves the surface, " << highest << " m above it";
        EXPECT_GE(lowest, -kContactTolerance) << what << ": the body sinks into the surface, " << -lowest << " m below it";
    }

    // Steps `frames` frames and expects the body's lowest point no deeper than a landing puts it in each of them.
    void ExpectNotBelowTheSurface(BodyHandle body, int frames, const char* what)
    {
        for (int frame = 0; frame < frames; ++frame)
        {
            world->Step(kDt, 1);
            ASSERT_GE(HeightAboveSurface(body), -kLandingDepth) << what << " sinks into the surface at frame " << frame;
        }
    }
};

TEST_F(PhysicsHeightFieldSeamTests, ASphereRollsAcrossAFlatSeamInEachDirectionWithoutAHop)
{
    AddFourPages(&Flat);
    constexpr float32 kAcross = 30.0f;
    ExpectOnTheSurface(AddBody(BodyShape::Sphere, kSeam - 10.0f, kAcross, {6.0f, 0.0f, 0.0f}), 240, "toward +X");
    ExpectOnTheSurface(AddBody(BodyShape::Sphere, kSeam + 10.0f, kAcross + 5.0f, {-6.0f, 0.0f, 0.0f}), 240, "toward -X");
    ExpectOnTheSurface(AddBody(BodyShape::Sphere, kAcross, kSeam - 10.0f, {0.0f, 0.0f, 6.0f}), 240, "toward +Z");
    ExpectOnTheSurface(AddBody(BodyShape::Sphere, kAcross + 5.0f, kSeam + 10.0f, {0.0f, 0.0f, -6.0f}), 240, "toward -Z");
}

TEST_F(PhysicsHeightFieldSeamTests, AFastSphereWithContinuousCollisionCrossesAFlatSeamWithoutAHop)
{
    AddFourPages(&Flat);
    ExpectOnTheSurface(AddBody(BodyShape::Sphere, kSeam + 10.0f, 30.0f, {-6.0f, 0.0f, 0.0f}, 0.0f, true), 240,
                       "toward -X");
}

TEST_F(PhysicsHeightFieldSeamTests, ASphereRollsAcrossTheCornerOfFourPagesWithoutAHop)
{
    AddFourPages(&Flat);
    ExpectOnTheSurface(AddBody(BodyShape::Sphere, kSeam - 7.0f, kSeam - 7.0f, {4.0f, 0.0f, 4.0f}), 240, "toward +X +Z");
    ExpectOnTheSurface(AddBody(BodyShape::Sphere, kSeam + 9.0f, kSeam + 9.0f, {-4.0f, 0.0f, -4.0f}), 240, "toward -X -Z");
}

// The ridge line is the border edge of both pages: the contact with that edge is the only support.
TEST_F(PhysicsHeightFieldSeamTests, ABodyAtRestOnAGentleRidgeAlongASeamStaysOnIt)
{
    AddFourPages(&GentleRidge);
    ExpectOnTheSurface(AddBody(BodyShape::Sphere, kSeam, 30.0f, {}), 300, "a sphere on the ridge");
    ExpectNotBelowTheSurface(AddBody(BodyShape::Sphere, kSeam, 40.0f, {}, 1.0f), 300, "a sphere dropped on the ridge");
}

TEST_F(PhysicsHeightFieldSeamTests, ASphereAtRestOnASteepRidgeAlongASeamDoesNotFallThrough)
{
    AddFourPages(&SteepRidge);
    ExpectNotBelowTheSurface(AddBody(BodyShape::Sphere, kSeam, 30.0f, {}, 0.01f), 300, "a sphere on the ridge");
}

TEST_F(PhysicsHeightFieldSeamTests, ABoxAtRestOnARidgeAlongASeamDoesNotFallThrough)
{
    AddFourPages(&SteepRidge);
    const BodyHandle onTheRidge = AddBody(BodyShape::Box, kSeam, 30.0f, {}, 0.01f);
    const BodyHandle besideTheRidge = AddBody(BodyShape::Box, kSeam + 0.2f, 40.0f, {}, 0.3f);
    for (int frame = 0; frame < 300; ++frame)
        world->Step(kDt, 1);
    // A box on a ridge rests or slides down one side; its center stays above the ridge's lower ground.
    constexpr float32 kLowestGround = kGround - 3.0f;
    EXPECT_GT(world->GetBodyTransform(onTheRidge).position.Y, kLowestGround) << "the box on the ridge fell through";
    EXPECT_GT(world->GetBodyTransform(besideTheRidge).position.Y, kLowestGround) << "the box beside the ridge fell through";
}

TEST_F(PhysicsHeightFieldSeamTests, ASphereOnTheTopOfAPyramidOnTheCornerOfFourPagesDoesNotFallThrough)
{
    AddFourPages(&Pyramid);
    ExpectNotBelowTheSurface(AddBody(BodyShape::Sphere, kSeam, kSeam, {}, 0.01f), 300, "a sphere on the pyramid");
}

// A sphere falls past the -X border of one page, its center 0.2 m outside. Without an apron the border
// is a ledge and pushes the sphere away. With a flat apron the border is a seam and does not touch it.
TEST_F(PhysicsHeightFieldSeamTests, ABorderWithoutAnApronIsALedgeAndWithAFlatApronIsNot)
{
    surface = &Flat;
    constexpr float32 kLedgePageZ = 0.0f;
    constexpr float32 kSeamPageZ = 400.0f;
    AddPage(0.0f, kLedgePageZ, Apron::None);
    AddPage(0.0f, kSeamPageZ, Apron::FromSurface);
    world->OptimizeBroadphase();
    const BodyHandle pastTheLedge = AddBody(BodyShape::Sphere, -0.2f, kLedgePageZ + 30.0f, {}, 1.0f);
    const BodyHandle pastTheSeam = AddBody(BodyShape::Sphere, -0.2f, kSeamPageZ + 30.0f, {}, 1.0f);
    for (int frame = 0; frame < 60; ++frame)
        world->Step(kDt, 1);
    EXPECT_LT(world->GetLinearVelocity(pastTheLedge).x, -0.5f) << "the ledge did not push the sphere away";
    EXPECT_NEAR(world->GetLinearVelocity(pastTheSeam).x, 0.0f, 0.01f) << "the seam border touched the sphere";
}
} // namespace

int main(int argc, char** argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
