#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "GlslShim.h"
#include "PhysicsECS/Components/CharacterController.h"
#include "TerrainGrass/GrassInteractionModel.h"
#include "TerrainECS/GrassInteractionVolumeExtractor.h"
#include <gtest/gtest.h>
#include <cmath>
#include <vector>

namespace InteractionShader
{
using namespace GameEngine::GlslShim;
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

    for (int i = 0; i < 48; ++i)
        addCharacter(static_cast<float>(i) * 0.5f, 0.0f);
    const auto& bounded = extractor.Extract(world, Mathematics::WorldPosition{});
    EXPECT_EQ(bounded.size(), TerrainGrass::kMaxGrassInteractionVolumes);
}
