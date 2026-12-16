#include "Physics/ClothSimulation.h"
#include "Physics/PhysicsWorld.h"

#include <cmath>
#include <memory>
#include <stdexcept>
#include <vector>

#include <gtest/gtest.h>

using namespace GameEngine;
using namespace GameEngine::Physics;

namespace
{
SoftBodySettings MakeClothGridSoftBody(uint32 cols, uint32 rows, float32 spacing, bool pinTopRow)
{
    SoftBodySettings sb;
    sb.position = WorldPosition{0.0, 5.0, 0.0};
    sb.compliance = 1.0e-4f;
    sb.vertices.reserve(cols * rows);

    for (uint32 r = 0; r < rows; ++r)
    {
        for (uint32 c = 0; c < cols; ++c)
        {
            SoftBodyVertexDef v;
            v.position = Vector3{static_cast<float32>(c) * spacing, 0.0f, static_cast<float32>(r) * spacing};
            v.inverseMass = (pinTopRow && r == 0u) ? 0.0f : 1.0f;
            sb.vertices.push_back(v);
        }
    }

    for (uint32 r = 0; r + 1u < rows; ++r)
    {
        for (uint32 c = 0; c + 1u < cols; ++c)
        {
            const uint32 i00 = r * cols + c;
            const uint32 i10 = r * cols + (c + 1u);
            const uint32 i01 = (r + 1u) * cols + c;
            const uint32 i11 = (r + 1u) * cols + (c + 1u);
            sb.faces.push_back({i00, i10, i11});
            sb.faces.push_back({i00, i11, i01});
        }
    }
    return sb;
}

class PhysicsSoftBodyClothTests : public ::testing::Test
{
protected:
    std::unique_ptr<PhysicsWorld> world;

    void SetUp() override
    {
        PhysicsWorldSettings settings;
        settings.numThreads = 1;
        settings.maxBodies = settings.maxBodyPairs = settings.maxContactConstraints = 1024;
        settings.tempAllocatorBytes = 16u * 1024u * 1024u;
        settings.gravity = Vector3{0.0f, -9.81f, 0.0f};
        world = std::make_unique<PhysicsWorld>(settings, nullptr);
    }

    void StepFrames(int frames, float32 dt = 1.0f / 60.0f)
    {
        for (int i = 0; i < frames; ++i)
            world->Step(dt, 1);
    }
};

TEST_F(PhysicsSoftBodyClothTests, JoltSoftBodyFallsOntoFloorAndDeforms)
{
    BoxShapeDef floorBox;
    floorBox.halfExtents = Vector3{20.0f, 1.0f, 20.0f};
    BodySettings floorSettings;
    floorSettings.shape = world->CreateShape(floorBox);
    floorSettings.position = WorldPosition{0.0, -1.0, 0.0};
    floorSettings.motionType = MotionType::Static;
    floorSettings.layer = Layers::Static;
    ASSERT_TRUE(world->CreateBody(floorSettings).IsValid());

    SoftBodySettings sb = MakeClothGridSoftBody(4, 4, 0.5f, false);
    sb.position = WorldPosition{0.0, 2.0, 0.0};
    const SoftBodyHandle handle = world->CreateSoftBody(sb);
    ASSERT_TRUE(handle.IsValid());
    EXPECT_TRUE(world->IsSoftBodyValid(handle));
    EXPECT_EQ(world->GetSoftBodyCount(), 1u);

    StepFrames(90);

    std::vector<WorldPosition> verts;
    ASSERT_TRUE(world->GetSoftBodyVertexPositions(handle, verts));
    ASSERT_EQ(verts.size(), 16u);
    for (const WorldPosition& p : verts)
    {
        EXPECT_GT(p.Y, -0.2);
        EXPECT_LT(p.Y, 0.6);
    }

    world->DestroySoftBody(handle);
    EXPECT_FALSE(world->IsSoftBodyValid(handle));
    EXPECT_EQ(world->GetSoftBodyCount(), 0u);
}

TEST_F(PhysicsSoftBodyClothTests, JoltSoftBodyPinnedVertexStaysFixed)
{
    SoftBodySettings sb = MakeClothGridSoftBody(3, 3, 1.0f, true);
    const SoftBodyHandle handle = world->CreateSoftBody(sb);
    ASSERT_TRUE(handle.IsValid());

    std::vector<WorldPosition> initial;
    ASSERT_TRUE(world->GetSoftBodyVertexPositions(handle, initial));

    StepFrames(90);

    std::vector<WorldPosition> after;
    ASSERT_TRUE(world->GetSoftBodyVertexPositions(handle, after));
    ASSERT_EQ(after.size(), initial.size());

    // Row 0 vertices are pinned (inverseMass == 0)
    for (uint32 c = 0; c < 3u; ++c)
    {
        EXPECT_NEAR(after[c].X, initial[c].X, 1.0e-3);
        EXPECT_NEAR(after[c].Y, initial[c].Y, 1.0e-3);
        EXPECT_NEAR(after[c].Z, initial[c].Z, 1.0e-3);
    }
    // Bottom row hangs down under gravity
    EXPECT_LT(after[7].Y, initial[7].Y - 0.25);

    // Unpin vertex 0 and step -> it falls
    world->SetSoftBodyVertexInverseMass(handle, 0u, 1.0f);
    StepFrames(30);
    std::vector<WorldPosition> unpinned;
    ASSERT_TRUE(world->GetSoftBodyVertexPositions(handle, unpinned));
    EXPECT_LT(unpinned[0].Y, initial[0].Y - 0.1);
}

TEST_F(PhysicsSoftBodyClothTests, JoltSoftBodyInvalidInputRejected)
{
    SoftBodySettings empty;
    EXPECT_FALSE(world->CreateSoftBody(empty).IsValid());

    SoftBodySettings badIndex = MakeClothGridSoftBody(3, 3, 0.5f, false);
    badIndex.faces[0].v2 = 999u;
    EXPECT_FALSE(world->CreateSoftBody(badIndex).IsValid());

    SoftBodySettings degenerate = MakeClothGridSoftBody(3, 3, 0.5f, false);
    degenerate.faces[0] = {0u, 0u, 1u};
    EXPECT_FALSE(world->CreateSoftBody(degenerate).IsValid());

    EXPECT_EQ(world->GetSoftBodyCount(), 0u);
}

TEST_F(PhysicsSoftBodyClothTests, ClothMeshDrapesUnderGravityWithPins)
{
    ClothMesh cloth;
    ClothSettings cfg;
    cfg.cols = 6;
    cfg.rows = 6;
    cfg.width = 2.0f;
    cfg.height = 2.0f;
    cloth.InitializeGrid(cfg, Vector3{0.0f, 3.0f, 0.0f});
    cloth.PinVertex(0, true);
    cloth.PinVertex(5, true);

    for (int i = 0; i < 60; ++i)
        cloth.Step(1.0f / 60.0f, Vector3{0.0f, -9.81f, 0.0f}, Vector3{});

    const auto& pos = cloth.GetPositions();
    EXPECT_NEAR(pos[0].y, 3.0f, 1.0e-5f);
    EXPECT_NEAR(pos[5].y, 3.0f, 1.0e-5f);
    // Middle bottom vertex hangs down but does not stretch infinitely
    const uint32 bottomMid = 5u * 6u + 2u;
    EXPECT_LT(pos[bottomMid].y, 2.0f);
    EXPECT_GT(pos[bottomMid].y, 0.5f);
}

TEST_F(PhysicsSoftBodyClothTests, ClothMeshDeflectsUnderCrossWind)
{
    ClothMesh cloth;
    ClothSettings cfg;
    cfg.cols = 6;
    cfg.rows = 5;
    cloth.InitializeGrid(cfg, Vector3{0.0f, 2.0f, 0.0f});
    for (uint32 r = 0; r < cfg.rows; ++r)
        cloth.PinVertex(r * cfg.cols, true);

    for (int i = 0; i < 60; ++i)
        cloth.Step(1.0f / 60.0f, Vector3{0.0f, -9.81f, 0.0f}, Vector3{0.0f, 0.0f, 12.0f});

    const uint32 freeCorner = cfg.cols - 1u;
    EXPECT_GT(cloth.GetPositions()[freeCorner].z, 0.35f);
}

TEST_F(PhysicsSoftBodyClothTests, ClothMeshCollidesWithSphereCollider)
{
    ClothMesh cloth;
    ClothSettings cfg;
    cfg.cols = 7;
    cfg.rows = 7;
    cfg.width = 2.0f;
    cfg.height = 2.0f;
    cloth.InitializeGrid(cfg, Vector3{-1.0f, 3.0f, 0.0f});
    cloth.PinVertex(0, true);
    cloth.PinVertex(6, true);

    const ClothSphereCollider sphere{Vector3{0.0f, 1.8f, 0.4f}, 0.6f};
    for (int i = 0; i < 60; ++i)
        cloth.Step(1.0f / 60.0f, Vector3{0.0f, -9.81f, 0.0f}, Vector3{0.0f, 0.0f, 2.0f}, std::span{&sphere, 1});

    for (size_t i = 0; i < cloth.VertexCount(); ++i)
    {
        if (i == 0 || i == 6)
            continue;
        const float32 dist = (cloth.GetPositions()[i] - sphere.center).Length();
        EXPECT_GE(dist, sphere.radius - 0.02f);
    }
}

TEST_F(PhysicsSoftBodyClothTests, ClothMeshRecomputesUnitNormals)
{
    ClothMesh cloth;
    ClothSettings cfg;
    cfg.cols = 4;
    cfg.rows = 4;
    cloth.InitializeGrid(cfg);
    cloth.RecomputeNormals();

    for (const Vector3& n : cloth.GetNormals())
        EXPECT_NEAR(n.Length(), 1.0f, 1.0e-4f);
}

} // namespace

int main(int argc, char** argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
