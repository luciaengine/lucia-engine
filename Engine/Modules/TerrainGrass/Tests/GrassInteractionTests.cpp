#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "GlslShim.h"
#include "PhysicsECS/Components/BoxColliderShape.h"
#include "PhysicsECS/Components/CharacterController.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/Components/PhysicsCollider.h"
#include "TerrainGrass/GrassInteractionModel.h"
#include "TerrainECS/GrassInteractionVolumeExtractor.h"
#include <gtest/gtest.h>
#include <cmath>
#include <vector>

namespace InteractionShader
{
using namespace GameEngine::GlslShim;
using GameEngine::GlslShim::abs;
using GameEngine::GlslShim::sqrt;
using GameEngine::GlslShim::length;
#include "GrassInteractionVolumesExtracted.h"
struct VolumeArray : std::vector<GrassInteractionVolume>
{
    int length() const { return static_cast<int>(size()); }
} grassInteractionVolumes;
#include "GrassInteractionApplyExtracted.h"
}

using namespace GameEngine;

namespace
{
InteractionShader::GrassInteractionVolume ToShader(const TerrainECS::GrassInteractionVolumeGPU& record)
{
    InteractionShader::GrassInteractionVolume out{};
    out.SegmentStartRadius = {record.SegmentStartX, record.SegmentStartY, record.SegmentStartZ, record.Radius};
    out.SegmentEndStrength = {record.SegmentEndX, record.SegmentEndY, record.SegmentEndZ, record.Strength};
    out.DirectionWeight = {record.DirectionX, record.DirectionY, record.DirectionZ, record.DirectionalWeight};
    return out;
}

TerrainECS::GrassInteractionVolumeGPU MakeCapsule(float x, float z, float radius, float strength,
                                                   float dirX, float dirZ, float share)
{
    TerrainECS::GrassInteractionVolumeGPU record{};
    record.SegmentStartX = x;
    record.SegmentStartY = 0.2f;
    record.SegmentStartZ = z;
    record.SegmentEndX = x;
    record.SegmentEndY = 1.4f;
    record.SegmentEndZ = z;
    record.Radius = radius;
    record.Strength = strength;
    record.DirectionX = dirX;
    record.DirectionZ = dirZ;
    record.DirectionalWeight = share;
    return record;
}
} // namespace

TEST(GrassInteraction, ShaderMatchesCpuModelForCapsulesAccumulationAndClamp)
{
    const std::vector<TerrainECS::GrassInteractionVolumeGPU> records = {
        MakeCapsule(0.0f, 0.0f, 1.3f, 0.9f, 0.0f, 0.0f, 0.0f),
        MakeCapsule(0.7f, 0.2f, 1.1f, 1.1f, 1.0f, 0.0f, 0.8f),
        MakeCapsule(-0.4f, 0.6f, 0.8f, 1.2f, 0.0f, -1.0f, 0.5f),
    };
    InteractionShader::grassInteractionVolumes.clear();
    for (const auto& record : records)
        InteractionShader::grassInteractionVolumes.push_back(ToShader(record));

    for (float x = -3.0f; x <= 3.0f; x += 0.25f)
    for (float y = 0.0f; y <= 2.0f; y += 0.5f)
    for (float z = -3.0f; z <= 3.0f; z += 0.25f)
    {
        TerrainGrass::GrassInteractionLean cpu{};
        for (const auto& record : records)
            cpu = TerrainGrass::GrassAccumulateInteraction(cpu, record, x, y, z);
        cpu = TerrainGrass::GrassClampInteractionLean(cpu);
        const InteractionShader::vec2 gpu = InteractionShader::GrassResolveInteractionLean({x, y, z});
        EXPECT_NEAR(cpu.X, gpu.x, 1e-5f);
        EXPECT_NEAR(cpu.Z, gpu.y, 1e-5f);
    }
}

TEST(GrassInteraction, FalloffReachesZeroAtRadiusAndAccumulationClamps)
{
    TerrainGrass::GrassInteractionLean lean{};
    const auto volume = MakeCapsule(0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f);
    lean = TerrainGrass::GrassAccumulateInteraction(lean, volume, 0.3f, 0.8f, 0.0f);
    EXPECT_GT(lean.X, 0.0f);
    const auto outside = TerrainGrass::GrassAccumulateInteraction({}, volume, 1.0f, 0.8f, 0.0f);
    EXPECT_FLOAT_EQ(outside.X, 0.0f);
    EXPECT_FLOAT_EQ(outside.Z, 0.0f);

    TerrainGrass::GrassInteractionLean sum{};
    for (int i = 0; i < 8; ++i)
        sum = TerrainGrass::GrassAccumulateInteraction(sum, volume, 0.3f, 0.8f, 0.0f);
    sum = TerrainGrass::GrassClampInteractionLean(sum);
    EXPECT_NEAR(std::sqrt(sum.X * sum.X + sum.Z * sum.Z), TerrainGrass::kGrassInteractionMaxLean, 1e-5f);
}

TEST(GrassInteraction, ExtractsCharacterCapsulesAndBoundsTheList)
{
    ECS::World world;
    auto addCharacter = [&world](float x, float z) {
        const auto entity = world.CreateEntity();
        Components::CharacterController controller{};
        controller.radius = 0.4f;
        controller.height = 1.8f;
        Components::WorldTransform transform{};
        transform.Position = Mathematics::WorldPosition{x, 0.0, z};
        transform.Basis[0] = glm::vec3(1.0f, 0.0f, 0.0f);
        transform.Basis[1] = glm::vec3(0.0f, 1.0f, 0.0f);
        transform.Basis[2] = glm::vec3(0.0f, 0.0f, 1.0f);
        world.AddComponentImmediate(entity, controller);
        world.AddComponentImmediate(entity, transform);
    };
    addCharacter(2.0f, -1.0f);
    TerrainECS::GrassInteractionVolumeExtractor extractor;
    const auto& volumes = extractor.Extract(world, Mathematics::WorldPosition{});
    ASSERT_EQ(volumes.size(), 1u);
    EXPECT_FLOAT_EQ(volumes.front().SegmentStartX, 2.0f);
    EXPECT_FLOAT_EQ(volumes.front().SegmentStartZ, -1.0f);
    EXPECT_NEAR(volumes.front().Radius, 0.4f + TerrainGrass::kGrassInteractionReachMeters, 1e-5f);
    EXPECT_GT(volumes.front().Strength, 0.0f);
    EXPECT_FLOAT_EQ(volumes.front().DirectionalWeight, 0.0f);

    for (int i = 0; i < static_cast<int>(TerrainGrass::kMaxGrassInteractionVolumes) + 16; ++i)
        addCharacter(static_cast<float>(i) * 0.5f, 0.0f);
    const auto& bounded = extractor.Extract(world, Mathematics::WorldPosition{});
    EXPECT_EQ(bounded.size(), TerrainGrass::kMaxGrassInteractionVolumes);
}

TEST(GrassInteraction, SignedStrengthReversesBendForSpringBackOvershoot)
{
    const auto positive = MakeCapsule(0.0f, 0.0f, 1.3f, 0.8f, 0.0f, 0.0f, 0.0f);
    const auto negative = MakeCapsule(0.0f, 0.0f, 1.3f, -0.45f, 0.0f, 0.0f, 0.0f);
    const auto zero = MakeCapsule(0.0f, 0.0f, 1.3f, 0.0f, 0.0f, 0.0f, 0.0f);

    const auto cpuPos = TerrainGrass::GrassAccumulateInteraction({}, positive, 0.4f, 0.8f, 0.0f);
    const auto cpuNeg = TerrainGrass::GrassAccumulateInteraction({}, negative, 0.4f, 0.8f, 0.0f);
    const auto cpuZero = TerrainGrass::GrassAccumulateInteraction({}, zero, 0.4f, 0.8f, 0.0f);
    EXPECT_GT(cpuPos.X, 0.0f);
    EXPECT_LT(cpuNeg.X, 0.0f);
    EXPECT_FLOAT_EQ(cpuZero.X, 0.0f);
    EXPECT_FLOAT_EQ(cpuZero.Z, 0.0f);

    InteractionShader::grassInteractionVolumes.clear();
    InteractionShader::grassInteractionVolumes.push_back(ToShader(negative));
    const InteractionShader::vec2 gpuNeg = InteractionShader::GrassResolveInteractionLean({0.4f, 0.8f, 0.0f});
    EXPECT_NEAR(cpuNeg.X, gpuNeg.x, 1e-5f);
    EXPECT_NEAR(cpuNeg.Z, gpuNeg.y, 1e-5f);
}

TEST(GrassInteraction, AdvanceVegetationSpringIsFrameRateIndependent)
{
    float xSmall = 1.0f;
    float vSmall = 0.0f;
    for (int i = 0; i < 10; ++i)
        TerrainGrass::AdvanceVegetationSpring(xSmall, vSmall, 0.01f);

    float xBig = 1.0f;
    float vBig = 0.0f;
    TerrainGrass::AdvanceVegetationSpring(xBig, vBig, 0.1f);

    EXPECT_NEAR(xSmall, xBig, 1e-5f);
    EXPECT_NEAR(vSmall, vBig, 1e-5f);
}

TEST(GrassInteraction, StatefulSpringBackWakeOscillatesAndSettles)
{
    ECS::World world;
    const auto entity = world.CreateEntity();
    Components::CharacterController controller{};
    controller.radius = 0.4f;
    controller.height = 1.8f;
    Components::WorldTransform transform{};
    transform.Position = Mathematics::WorldPosition{0.0, 0.0, 0.0};
    transform.Basis[0] = glm::vec3(1.0f, 0.0f, 0.0f);
    transform.Basis[1] = glm::vec3(0.0f, 1.0f, 0.0f);
    transform.Basis[2] = glm::vec3(0.0f, 0.0f, 1.0f);
    world.AddComponentImmediate(entity, controller);
    world.AddComponentImmediate(entity, transform);

    TerrainECS::GrassInteractionVolumeExtractor extractor;
    constexpr float dt = 0.016f;
    // Frame 0: establish character at origin.
    (void)extractor.Extract(world, Mathematics::WorldPosition{}, dt);

    // Move character past wake step threshold to deposit a wake at origin.
    world.GetComponentForWrite<Components::WorldTransform>(entity)->Position = Mathematics::WorldPosition{0.55, 0.0, 0.0};
    const auto& afterStep = extractor.Extract(world, Mathematics::WorldPosition{}, dt);
    ASSERT_GE(afterStep.size(), 2u);
    EXPECT_NEAR(afterStep[1].SegmentStartX, 0.0f, 1e-4f);
    EXPECT_GT(afterStep[1].Strength, 0.0f);

    // Remove character and step time: wake must overshoot negative, rebound positive, and settle.
    world.DestroyEntityImmediate(entity);
    bool sawPositiveAfterInitial = false;
    bool sawNegativeOvershoot = false;
    bool sawSecondPositive = false;
    for (int frame = 0; frame < 240; ++frame)
    {
        const auto& vols = extractor.Extract(world, Mathematics::WorldPosition{}, dt);
        for (const auto& v : vols)
        {
            if (std::abs(v.SegmentStartX) < 0.05f)
            {
                if (!sawNegativeOvershoot && v.Strength > 0.01f)
                    sawPositiveAfterInitial = true;
                else if (sawPositiveAfterInitial && v.Strength < -0.01f)
                    sawNegativeOvershoot = true;
                else if (sawNegativeOvershoot && v.Strength > 0.01f)
                    sawSecondPositive = true;
            }
        }
    }
    EXPECT_TRUE(sawPositiveAfterInitial);
    EXPECT_TRUE(sawNegativeOvershoot);
    EXPECT_TRUE(sawSecondPositive);
    const auto& settled = extractor.Extract(world, Mathematics::WorldPosition{}, dt);
    EXPECT_TRUE(settled.empty());
}

TEST(GrassInteraction, CrateCrushAndRemovalProduceRestingCrushAndSpringBack)
{
    ECS::World world;
    const auto crate = world.CreateEntity();
    Components::WorldTransform transform{};
    transform.Position = Mathematics::WorldPosition{1.0, 0.5, 2.0};
    transform.Basis[0] = glm::vec3(1.0f, 0.0f, 0.0f);
    transform.Basis[1] = glm::vec3(0.0f, 1.0f, 0.0f);
    transform.Basis[2] = glm::vec3(0.0f, 0.0f, 1.0f);
    Components::PhysicsBody body{};
    body.motionType = Physics::MotionType::Dynamic;
    Components::PhysicsCollider collider{};
    Components::BoxColliderShape box{};
    box.halfExtentsX = 0.5f;
    box.halfExtentsY = 0.5f;
    box.halfExtentsZ = 0.5f;
    world.AddComponentImmediate(crate, transform);
    world.AddComponentImmediate(crate, body);
    world.AddComponentImmediate(crate, collider);
    world.AddComponentImmediate(crate, box);

    TerrainECS::GrassInteractionVolumeExtractor extractor;
    constexpr float dt = 0.016f;
    const auto& resting = extractor.Extract(world, Mathematics::WorldPosition{}, dt);
    ASSERT_EQ(resting.size(), 1u);
    EXPECT_GT(resting[0].DirectionY, 0.0f);
    EXPECT_GT(resting[0].Strength, 0.0f);

    // Simulate falling via transform finite difference (vy = -5 m/s) then landing (vy = 0 m/s).
    world.GetComponentForWrite<Components::WorldTransform>(crate)->Position = Mathematics::WorldPosition{1.0, 0.5 - 5.0 * dt, 2.0};
    (void)extractor.Extract(world, Mathematics::WorldPosition{}, dt);
    const auto& landed = extractor.Extract(world, Mathematics::WorldPosition{}, dt);
    ASSERT_GE(landed.size(), 2u);
    bool foundImpactWake = false;
    for (std::size_t i = 1; i < landed.size(); ++i)
    {
        if (landed[i].DirectionalWeight == 0.0f && landed[i].DirectionY > 0.5f && landed[i].Radius > landed[0].Radius)
            foundImpactWake = true;
    }
    EXPECT_TRUE(foundImpactWake);

    // Lift/remove crate and ensure a release spring-back wake remains.
    world.DestroyEntityImmediate(crate);
    const auto& afterRemove = extractor.Extract(world, Mathematics::WorldPosition{}, dt);
    ASSERT_FALSE(afterRemove.empty());
    bool foundReleaseWake = false;
    for (const auto& v : afterRemove)
    {
        if (std::abs(v.SegmentStartX - 1.0f) < 0.05f && std::abs(v.SegmentStartZ - 2.0f) < 0.05f)
            foundReleaseWake = true;
    }
    EXPECT_TRUE(foundReleaseWake);
}

TEST(GrassInteraction, KinematicTransformMovementProducesDirectionalVelocityAndWake)
{
    ECS::World world;
    const auto entity = world.CreateEntity();
    Components::WorldTransform transform{};
    transform.Position = Mathematics::WorldPosition{0.0, 0.5, 0.0};
    transform.Basis[0] = glm::vec3(1.0f, 0.0f, 0.0f);
    transform.Basis[1] = glm::vec3(0.0f, 1.0f, 0.0f);
    transform.Basis[2] = glm::vec3(0.0f, 0.0f, 1.0f);
    Components::PhysicsBody body{};
    body.motionType = Physics::MotionType::Kinematic;
    Components::PhysicsCollider collider{};
    Components::BoxColliderShape box{};
    box.halfExtentsX = 0.4f;
    box.halfExtentsY = 0.4f;
    box.halfExtentsZ = 0.4f;
    world.AddComponentImmediate(entity, transform);
    world.AddComponentImmediate(entity, body);
    world.AddComponentImmediate(entity, collider);
    world.AddComponentImmediate(entity, box);

    TerrainECS::GrassInteractionVolumeExtractor extractor;
    constexpr float dt = 0.05f;
    (void)extractor.Extract(world, Mathematics::WorldPosition{}, dt);
    world.GetComponentForWrite<Components::WorldTransform>(entity)->Position = Mathematics::WorldPosition{0.5, 0.5, 0.0};
    const auto& moved = extractor.Extract(world, Mathematics::WorldPosition{}, dt);
    ASSERT_GE(moved.size(), 2u);
    EXPECT_GT(moved[0].DirectionX, 0.9f);
    EXPECT_GT(moved[0].DirectionalWeight, 0.1f);
    EXPECT_NEAR(moved[1].SegmentStartX, 0.0f, 1e-4f);
}

TEST(GrassInteraction, WorldIsolationPreventsCrossWorldWakeBleed)
{
    ECS::World worldA;
    ECS::World worldB;
    ASSERT_NE(worldA.GetWorldId(), worldB.GetWorldId());

    const auto charA = worldA.CreateEntity();
    Components::CharacterController controller{};
    controller.radius = 0.4f;
    controller.height = 1.8f;
    Components::WorldTransform transform{};
    transform.Position = Mathematics::WorldPosition{0.0, 0.0, 0.0};
    transform.Basis[0] = glm::vec3(1.0f, 0.0f, 0.0f);
    transform.Basis[1] = glm::vec3(0.0f, 1.0f, 0.0f);
    transform.Basis[2] = glm::vec3(0.0f, 0.0f, 1.0f);
    worldA.AddComponentImmediate(charA, controller);
    worldA.AddComponentImmediate(charA, transform);

    TerrainECS::GrassInteractionVolumeExtractor extractor;
    constexpr float dt = 0.016f;
    (void)extractor.Extract(worldA, Mathematics::WorldPosition{}, dt);
    worldA.DestroyEntityImmediate(charA);
    const std::vector<TerrainECS::GrassInteractionVolumeGPU> volsA =
        extractor.Extract(worldA, Mathematics::WorldPosition{}, dt);
    const std::vector<TerrainECS::GrassInteractionVolumeGPU> volsB =
        extractor.Extract(worldB, Mathematics::WorldPosition{}, dt);
    EXPECT_FALSE(volsA.empty());
    EXPECT_TRUE(volsB.empty());
}
