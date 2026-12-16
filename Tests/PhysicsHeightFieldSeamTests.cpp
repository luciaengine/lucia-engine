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

// A ridge along Z = kMidSeam: it crosses the seam X = kSeam at a vertex of both pages.
constexpr float32 kMidSeam = 64.0f;
float32 CrossingRidge(float32, float32 z)
{
    return kGround - std::abs(z - kMidSeam) * std::tan(Mathematics::ToRadians(3.0f));
}

// A ridge on the diagonal through the vertex (kSeam, kMidSeam), each side 10 degrees down.
float32 DiagonalRidge(float32 x, float32 z)
{
    constexpr float32 kInverseRootTwo = 0.70710678f;
    return kGround - std::abs((x - kSeam) - (z - kMidSeam)) * kInverseRootTwo * std::tan(Mathematics::ToRadians(10.0f));
}

// A peak with its top on the vertex (kSeam, kMidSeam) of the seam.
float32 SeamPeak(float32 x, float32 z)
{
    return kGround - 0.1f * std::max(std::abs(x - kSeam), std::abs(z - kMidSeam));
}

// Level ground on the page at the origin. Past each border the surface drops by 0.2 m where the
// index along that border is even, and is level where it is odd.
float32 LevelPageWithARidgeAtEachEvenApronSample(float32 x, float32 z)
{
    constexpr float32 kDrop = 0.2f;
    const bool outsideX = x < 0.0f || x > kSeam;
    const bool outsideZ = z < 0.0f || z > kSeam;
    if (!outsideX && !outsideZ)
        return kGround;
    const int32 along = static_cast<int32>(std::lround(outsideX ? z : x));
    return along % 2 == 0 ? kGround - kDrop : kGround;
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
    // An apron with no surface at any sample: each border is the end of the surface.
    Holes,
    FromSurface
};

// Four terrain pages around the corner (kSeam, kSeam), each one body, with a surface from a height function.
class PhysicsHeightFieldSeamTests : public ::testing::Test
{
protected:
    std::unique_ptr<PhysicsWorld> world;
    HeightFunction surface = &Flat;
    // The page that AddPage made last.
    BodyHandle lastPage;
    ShapeHandle lastPageShape;
    std::vector<float32> lastPageSamples;

    void SetUp() override
    {
        PhysicsWorldSettings settings;
        settings.numThreads = 1;
        settings.maxBodies = settings.maxBodyPairs = settings.maxContactConstraints = 1024;
        settings.tempAllocatorBytes = 16u * 1024u * 1024u;
        world = std::make_unique<PhysicsWorld>(settings, nullptr);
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
        if (apron == Apron::Holes)
            definition.Apron.assign(HeightFieldApronSize(kPageSamples), kHeightFieldNoCollision);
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
        lastPageShape = settings.shape;
        lastPageSamples = definition.Samples;
        lastPage = world->CreateBody(settings);
        if (!lastPage.IsValid())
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

TEST_F(PhysicsHeightFieldSeamTests, SingleHitRayFindsEitherSideOfTheSurface)
{
    AddPage(0.0f, 0.0f, Apron::FromSurface);
    for (float32 direction : {-1.0f, 1.0f})
    {
        RayCastQuery ray{};
        ray.origin = {30.25f, kGround - direction, 30.5f};
        ray.direction = {0.0f, direction, 0.0f};
        ray.maxDistance = 2.0f;
        RayCastResult hit{};
        ASSERT_TRUE(world->RayCast(ray, hit)) << direction;
        EXPECT_EQ(hit.body, lastPage);
    }
}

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

// The contact is with a vertex of the border: the ridge's own edge ends there, not only the border edge.
TEST_F(PhysicsHeightFieldSeamTests, ASphereAtRestWhereARidgeCrossesASeamDoesNotFallThrough)
{
    AddFourPages(&CrossingRidge);
    ExpectNotBelowTheSurface(AddBody(BodyShape::Sphere, kSeam, kMidSeam, {}), 300, "a sphere on the seam");
    ExpectNotBelowTheSurface(AddBody(BodyShape::Sphere, kSeam + 0.0005f, kMidSeam, {}, 0.5f), 300,
                             "a sphere dropped beside the seam");
}

// Each contact of the box is on the seam line, with a normal that is not a face normal.
TEST_F(PhysicsHeightFieldSeamTests, ABoxThrownEdgeFirstAtAFlatSeamDoesNotFallThrough)
{
    AddFourPages(&Flat);
    std::vector<BodyHandle> boxes;
    for (const float32 speed : {20.0f, 40.0f})
        for (const float32 pastTheSeam : {0.0f, 0.02f, 0.05f})
        {
            BodySettings settings;
            settings.shape = world->CreateShape(BoxShapeDef{{kHalfSize, kHalfSize, kHalfSize}});
            settings.motionType = MotionType::Dynamic;
            settings.layer = Layers::Dynamic;
            settings.restitution = 0.0f;
            settings.allowSleep = false;
            // An edge of the box points down, along Z.
            settings.rotation = Quaternion::FromAxisAngle({0, 0, 1}, Mathematics::ToRadians(45.0f));
            settings.position = {kSeam + pastTheSeam, kGround + 3.0f, 20.0f + 4.0f * static_cast<float32>(boxes.size())};
            settings.linearVelocity = {0.0f, -speed, 0.0f};
            boxes.push_back(world->CreateBody(settings));
            ASSERT_TRUE(boxes.back().IsValid());
        }
    for (int frame = 0; frame < 120; ++frame)
        world->Step(kDt, 1);
    for (std::size_t index = 0; index < boxes.size(); ++index)
        EXPECT_GT(world->GetBodyTransform(boxes[index]).position.Y, kGround) << "box " << index << " fell through";
}

TEST_F(PhysicsHeightFieldSeamTests, ASphereOnAPeakOnASeamDoesNotFallThrough)
{
    AddFourPages(&SeamPeak);
    ExpectNotBelowTheSurface(AddBody(BodyShape::Sphere, kSeam, kMidSeam, {}, 0.01f), 300, "a sphere on the peak");
}

TEST_F(PhysicsHeightFieldSeamTests, BoxesDroppedOnARidgeThatCrossesASeamDoNotFallThrough)
{
    AddFourPages(&DiagonalRidge);
    std::vector<BodyHandle> boxes;
    // Along the ridge, from 0.5 m before the seam to 0.5 m past it.
    for (int step = -5; step <= 5; ++step)
    {
        const float32 along = 0.1f * static_cast<float32>(step);
        boxes.push_back(AddBody(BodyShape::Box, kSeam + along, kMidSeam + along, {}, 0.3f));
    }
    for (int frame = 0; frame < 300; ++frame)
        world->Step(kDt, 1);
    // A box rests on the ridge or slides down one side; the ground within its reach is above this.
    constexpr float32 kLowestGround = kGround - 5.0f;
    for (std::size_t index = 0; index < boxes.size(); ++index)
        EXPECT_GT(world->GetBodyTransform(boxes[index]).position.Y, kLowestGround) << "box " << index << " fell through";
}

// One page, and no body past its borders: the border edge is the only support of a sphere whose
// center is 0.05 m past it. The apron makes that edge a ridge at each even sample past the border
// and level ground at each odd one, so a rule that reads the wrong apron sample drops the sphere.
TEST_F(PhysicsHeightFieldSeamTests, ASphereJustPastEachBorderRestsOnTheRidgeThatTheApronGives)
{
    surface = &LevelPageWithARidgeAtEachEvenApronSample;
    AddPage(0.0f, 0.0f, Apron::FromSurface);
    world->OptimizeBroadphase();
    constexpr float32 kPast = 0.05f;
    // The height of the center of a sphere that touches the border edge from kPast to its side.
    const float32 centerY = kGround + std::sqrt(kHalfSize * kHalfSize - kPast * kPast);
    // The triangle past a low border has the apron sample of the cell's first index; past a high
    // border, of its next index. Each cell here has the even index there.
    const std::vector<WorldPosition> centers{{-kPast, centerY, 32.5f},
                                             {kSeam + kPast, centerY, 31.5f},
                                             {42.5f, centerY, -kPast},
                                             {41.5f, centerY, kSeam + kPast}};
    std::vector<BodyHandle> spheres;
    for (const WorldPosition& center : centers)
    {
        BodySettings settings;
        settings.shape = world->CreateShape(SphereShapeDef{kHalfSize});
        settings.motionType = MotionType::Dynamic;
        settings.layer = Layers::Dynamic;
        settings.restitution = 0.0f;
        settings.allowSleep = false;
        settings.position = center;
        spheres.push_back(world->CreateBody(settings));
        ASSERT_TRUE(spheres.back().IsValid());
    }
    // Without the edge, a sphere falls 0.5 m in this time. On the edge it starts to roll off it.
    constexpr int kFrames = 20;
    constexpr float32 kRollOff = 0.05f;
    for (int frame = 0; frame < kFrames; ++frame)
        world->Step(kDt, 1);
    for (std::size_t index = 0; index < spheres.size(); ++index)
        EXPECT_GT(world->GetBodyTransform(spheres[index]).position.Y, centerY - kRollOff)
            << "sphere " << index << " fell off its border";
}

TEST_F(PhysicsHeightFieldSeamTests, QueriesIgnoreAnApronPastTheOwnedPage)
{
    AddPage(0.0f, 0.0f, Apron::FromSurface);
    world->OptimizeBroadphase();

    RayCastQuery ray;
    ray.origin = {kSeam + 0.5f, kGround + 5.0f, 30.0f};
    ray.direction = {0.0f, -1.0f, 0.0f};
    ray.maxDistance = 10.0f;
    RayCastResult closest;
    std::vector<RayCastResult> all;
    EXPECT_FALSE(world->RayCast(ray, closest));
    EXPECT_FALSE(world->RayCastAll(ray, all));

    BoxOverlapQuery box;
    box.center = {ray.origin.X, kGround + 0.05f, ray.origin.Z};
    box.halfExtents = {0.1f, 0.1f, 0.1f};
    std::vector<OverlapResult> overlaps;
    EXPECT_FALSE(world->BoxOverlap(box, overlaps));

    ray.origin.X = kSeam - 0.5f;
    box.center.X = ray.origin.X;
    ASSERT_TRUE(world->RayCast(ray, closest));
    EXPECT_EQ(closest.body, lastPage);
    ASSERT_TRUE(world->RayCastAll(ray, all));
    ASSERT_EQ(all.size(), 1u);
    EXPECT_EQ(all.front().body, lastPage);
    ASSERT_TRUE(world->BoxOverlap(box, overlaps));
    ASSERT_EQ(overlaps.size(), 1u);
    EXPECT_EQ(overlaps.front().body, lastPage);
}

TEST_F(PhysicsHeightFieldSeamTests, AKinematicCharacterFallsPastAnApronWithoutANeighbor)
{
    AddPage(0.0f, 0.0f, Apron::FromSurface);
    world->OptimizeBroadphase();

    CharacterSettings settings;
    settings.motor = CharacterMotor::Kinematic;
    settings.layer = Layers::Kinematic;
    settings.radius = 0.4f;
    settings.height = 1.8f;
    settings.position = {kSeam + 0.65f, kGround + 0.1f, 30.0f};
    const CharacterHandle character = world->CreateCharacter(settings);
    ASSERT_TRUE(character.IsValid());
    constexpr int kFrames = 30;
    for (int frame = 0; frame < kFrames; ++frame)
        world->Step(kDt, 1);

    EXPECT_FALSE(world->IsCharacterGrounded(character));
    EXPECT_LT(world->GetCharacterTransform(character).position.Y, kGround - 0.5f);
}

TEST_F(PhysicsHeightFieldSeamTests, AContinuousBodyFallsPastAnApronWithoutANeighbor)
{
    AddPage(0.0f, 0.0f, Apron::FromSurface);
    world->OptimizeBroadphase();

    // The center is more than one sphere radius beyond the owned page.
    constexpr float32 kPastThePage = 0.65f;
    constexpr float32 kFallSpeed = 60.0f;
    const BodyHandle body = AddBody(BodyShape::Sphere, kSeam + kPastThePage, 30.0f,
                                    {0.0f, -kFallSpeed, 0.0f}, 0.35f, true);
    world->Step(kDt, 1);
    EXPECT_LT(world->GetBodyTransform(body).position.Y, kGround);
    EXPECT_LT(world->GetLinearVelocity(body).y, -kFallSpeed);
}

// A region update with a new apron changes a built page in place: its -X border is a ledge, then a seam.
TEST_F(PhysicsHeightFieldSeamTests, ANewApronOnABuiltPageTurnsItsLedgeIntoASeam)
{
    surface = &Flat;
    AddPage(0.0f, 0.0f, Apron::Holes);
    world->OptimizeBroadphase();
    const BodyHandle pastTheLedge = AddBody(BodyShape::Sphere, -0.2f, 30.0f, {}, 1.0f);
    for (int frame = 0; frame < 60; ++frame)
        world->Step(kDt, 1);
    EXPECT_LT(world->GetLinearVelocity(pastTheLedge).x, -0.5f) << "the ledge did not push the sphere away";

    const std::vector<float32> flatApron(HeightFieldApronSize(kPageSamples), kGround);
    ASSERT_TRUE(world->UpdateHeightFieldRegion(lastPage, lastPageShape, lastPageSamples.data(), kPageSamples, 0u, 0u, 1u, 1u,
                                               flatApron));
    const BodyHandle pastTheSeam = AddBody(BodyShape::Sphere, -0.2f, 40.0f, {}, 1.0f);
    for (int frame = 0; frame < 60; ++frame)
        world->Step(kDt, 1);
    EXPECT_NEAR(world->GetLinearVelocity(pastTheSeam).x, 0.0f, 0.01f) << "the seam border touched the sphere";
}

TEST_F(PhysicsHeightFieldSeamTests, ARegionUpdateCannotWriteOutsideThePageGrid)
{
    AddPage(0.0f, 0.0f, Apron::Holes);
    const std::vector<float32> holes(HeightFieldApronSize(kPageSamples), kHeightFieldNoCollision);
    const std::vector<float32> flat(HeightFieldApronSize(kPageSamples), kGround);
    EXPECT_FALSE(world->UpdateHeightFieldRegion(lastPage, lastPageShape, lastPageSamples.data(), kPageSamples,
                                                kPageSamples, 0u, 1u, 1u, holes));
    EXPECT_FALSE(world->UpdateHeightFieldRegion(lastPage, lastPageShape, lastPageSamples.data(), kPageSamples,
                                                0u, kPageSamples, 1u, 1u, flat));
    EXPECT_FALSE(world->UpdateHeightFieldRegion(lastPage, lastPageShape, lastPageSamples.data(), kPageSamples - 1u,
                                                0u, 0u, 1u, 1u, {}));
}

TEST_F(PhysicsHeightFieldSeamTests, ARegionUpdateCannotMoveAnotherPage)
{
    AddPage(0.0f, 0.0f, Apron::Holes);
    const BodyHandle firstPage = lastPage;
    AddPage(kSeam, 0.0f, Apron::Holes);
    const std::vector<float32> holes(HeightFieldApronSize(kPageSamples), kHeightFieldNoCollision);
    EXPECT_FALSE(world->UpdateHeightFieldRegion(firstPage, lastPageShape, lastPageSamples.data(), kPageSamples,
                                                0u, 0u, 1u, 1u, holes));
}

// A page with an apron has one more cell on each side inside the backend. A region update of one
// sample of the page changes the surface at that sample, and not one sample beside it.
TEST_F(PhysicsHeightFieldSeamTests, ARegionUpdateOfAPageWithAnApronChangesTheSampleItNames)
{
    // A page with a slope keeps a height range that takes the raised sample in place.
    surface = &SteepRidge;
    AddPage(0.0f, 0.0f, Apron::Holes);
    world->OptimizeBroadphase();
    // Odd indices: the backend rewrites whole blocks of two samples, and an odd sample is the last of its block.
    constexpr uint32 kSampleX = 51u;
    constexpr uint32 kSampleZ = 61u;
    constexpr float32 kRaise = 2.0f;
    constexpr float32 kNear = 0.01f;
    const float32 before = surface(static_cast<float32>(kSampleX), static_cast<float32>(kSampleZ));
    const float32 beside = surface(static_cast<float32>(kSampleX - 1u), static_cast<float32>(kSampleZ - 1u));
    lastPageSamples[static_cast<size_t>(kSampleZ) * kPageSamples + kSampleX] += kRaise;
    const std::vector<float32> apron(HeightFieldApronSize(kPageSamples), kHeightFieldNoCollision);
    ASSERT_TRUE(world->UpdateHeightFieldRegion(lastPage, lastPageShape, lastPageSamples.data(), kPageSamples, kSampleX,
                                               kSampleZ, 1u, 1u, apron));

    constexpr float32 kRayTop = 100.0f;
    RayCastQuery query;
    query.direction = {0.0f, -1.0f, 0.0f};
    query.maxDistance = 2.0f * kRayTop;
    RayCastResult hit;
    query.origin = {static_cast<float32>(kSampleX), kRayTop, static_cast<float32>(kSampleZ)};
    ASSERT_TRUE(world->RayCast(query, hit));
    EXPECT_NEAR(kRayTop - hit.distance, before + kRaise, kNear) << "the named sample is not raised";
    query.origin = {static_cast<float32>(kSampleX - 1u), kRayTop, static_cast<float32>(kSampleZ - 1u)};
    ASSERT_TRUE(world->RayCast(query, hit));
    EXPECT_NEAR(kRayTop - hit.distance, beside, kNear) << "the sample beside the named one is raised";
}

// The ring cells of a page are ground of the next page. Inside a compound, or behind a center of mass
// offset, nothing keeps them out of contacts and queries, so the backend refuses both.
TEST_F(PhysicsHeightFieldSeamTests, APageWithAnApronIsRefusedAsACompoundChildAndWithACenterOfMassOffset)
{
    surface = &Flat;
    AddPage(0.0f, 0.0f, Apron::FromSurface);
    const ShapeHandle withApron = lastPageShape;
    AddPage(0.0f, 400.0f, Apron::None);
    const ShapeHandle withoutApron = lastPageShape;

    CompoundShapeDef compound;
    compound.children.push_back({withApron});
    EXPECT_FALSE(world->CreateShape(compound).IsValid()) << "a compound took a page with an apron";
    compound.children[0].shape = withoutApron;
    EXPECT_TRUE(world->CreateShape(compound).IsValid()) << "a compound refused a page without an apron";

    BodySettings settings;
    settings.motionType = MotionType::Static;
    settings.layer = Layers::Static;
    settings.position = {0.0, 0.0, 800.0};
    settings.centerOfMassOffset = {0.0f, 1.0f, 0.0f};
    settings.shape = withApron;
    EXPECT_FALSE(world->CreateBody(settings).IsValid()) << "a body with an offset took a page with an apron";
    settings.shape = withoutApron;
    EXPECT_TRUE(world->CreateBody(settings).IsValid()) << "a body with an offset refused a page without an apron";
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
