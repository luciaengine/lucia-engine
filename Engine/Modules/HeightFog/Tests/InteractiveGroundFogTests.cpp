#include <gtest/gtest.h>

#include "HeightFog/InteractiveGroundFog.h"
#include "HeightFog/InteractiveGroundFogSystem.h"
#include "ECS/WorldTemplateImplementations.inl"

#include "Components/Transform.h"
#include "ECS/World.h"

#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::HeightFog;

namespace
{

InteractiveGroundFogConfig MakeDefaultConfig(uint32_t size = 32)
{
    InteractiveGroundFogConfig cfg{};
    cfg.gridWidth = size;
    cfg.gridHeight = size;
    cfg.worldMin = Mathematics::Vector2(-16.0f, -16.0f);
    cfg.worldMax = Mathematics::Vector2(16.0f, 16.0f);
    cfg.baseDensity = 0.8f;
    cfg.densityRelaxRate = 0.25f;
    cfg.velocityDamping = 0.90f;
    cfg.heightDisplacementDamping = 1.2f;
    cfg.curlNoiseStrength = 0.4f;
    cfg.ambientWind = Mathematics::Vector2(0.0f, 0.0f);
    cfg.pressureIterations = 32u;
    cfg.fogBaseHeight = 0.0f;
    cfg.fogLayerThickness = 2.0f;
    cfg.fogHeightFalloff = 1.0f;
    cfg.extinction = 0.25f;
    cfg.raymarchSteps = 32u;
    cfg.maxRayDistance = 64.0f;
    return cfg;
}

bool IsFiniteVec3(const Mathematics::Vector3& v)
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

} // namespace

TEST(InteractiveGroundFogTests, JacobiProjectionReducesDivergenceDramatically)
{
    InteractiveGroundFogConfig cfg = MakeDefaultConfig(32);
    cfg.curlNoiseStrength = 0.0f;
    InteractiveGroundFogSolver solver(cfg);

    // Inject a strongly divergent radial source burst directly into the velocity field.
    GroundFogRadialBurst burst{};
    burst.worldPosition = Mathematics::Vector2(0.0f, 0.0f);
    burst.radius = 6.0f;
    burst.velocityStrength = 14.0f;
    burst.densityClearing = 0.5f;
    burst.verticalLift = 1.5f;
    solver.ApplyRadialBurstImmediate(burst);

    // Measure initial divergence before projection via a 0-iteration diagnostic projection?
    // Compare 1 iteration vs 48 Jacobi iterations on identical initial states.
    InteractiveGroundFogSolver solverLow = solver;
    solverLow.ProjectIncompressible(1u);
    const GroundFogDivergenceStats statsBefore = solverLow.ComputeDivergenceStats();

    solver.ProjectIncompressible(48u);
    const GroundFogDivergenceStats statsAfter = solver.ComputeDivergenceStats();

    EXPECT_GT(statsBefore.rmsDivergence, 0.0f);
    EXPECT_LT(statsAfter.rmsDivergence, statsBefore.rmsDivergence * 0.25f);
    EXPECT_TRUE(std::isfinite(statsAfter.maxAbsDivergence));
    EXPECT_TRUE(std::isfinite(statsAfter.meanDivergence));
}

TEST(InteractiveGroundFogTests, RadialBurstClearsCoreAndLiftsFogRim)
{
    InteractiveGroundFogConfig cfg = MakeDefaultConfig(32);
    cfg.curlNoiseStrength = 0.0f;
    InteractiveGroundFogSolver solver(cfg);

    const float initialDensity = solver.SampleState(0.0f, 0.0f).density;
    GroundFogRadialBurst burst{};
    burst.worldPosition = Mathematics::Vector2(0.0f, 0.0f);
    burst.radius = 5.0f;
    burst.velocityStrength = 10.0f;
    burst.densityClearing = 0.9f;
    burst.verticalLift = 2.5f;
    solver.ApplyRadialBurstImmediate(burst);

    const GroundFogCellSample core = solver.SampleState(0.0f, 0.0f);
    const GroundFogCellSample eastRim = solver.SampleState(2.5f, 0.0f);
    const GroundFogCellSample westRim = solver.SampleState(-2.5f, 0.0f);

    EXPECT_LT(core.density, initialDensity * 0.25f);
    EXPECT_GT(eastRim.velocity.x, 1.0f);
    EXPECT_LT(westRim.velocity.x, -1.0f);
    EXPECT_GT(eastRim.heightOffset, 0.5f);
    EXPECT_GT(westRim.heightOffset, 0.5f);
}

TEST(InteractiveGroundFogTests, DirectionalDragWakeCreatesForwardTrailAndSideParting)
{
    InteractiveGroundFogConfig cfg = MakeDefaultConfig(32);
    cfg.curlNoiseStrength = 0.0f;
    InteractiveGroundFogSolver solver(cfg);

    GroundFogDragWake wake{};
    wake.worldPosition = Mathematics::Vector2(0.0f, 0.0f);
    wake.velocity = Mathematics::Vector2(8.0f, 0.0f);
    wake.radius = 4.0f;
    wake.strength = 1.2f;
    wake.densityClearing = 0.7f;
    wake.verticalLift = 1.2f;
    solver.ApplyDragWakeImmediate(wake);

    const GroundFogCellSample center = solver.SampleState(0.0f, 0.0f);
    const GroundFogCellSample flankPlus = solver.SampleState(0.0f, 2.0f);
    const GroundFogCellSample flankMinus = solver.SampleState(0.0f, -2.0f);

    EXPECT_GT(center.velocity.x, 2.0f);
    EXPECT_LT(center.density, cfg.baseDensity * 0.45f);
    // Symmetric lateral bow-wave parting.
    EXPECT_GT(flankPlus.velocity.y, 0.5f);
    EXPECT_LT(flankMinus.velocity.y, -0.5f);
    EXPECT_GT(flankPlus.heightOffset, 0.1f);
    EXPECT_GT(flankMinus.heightOffset, 0.1f);
}

TEST(InteractiveGroundFogTests, CurlNoiseAmbientDriftIsDeterministicAndBounded)
{
    InteractiveGroundFogConfig cfg = MakeDefaultConfig(24);
    cfg.curlNoiseStrength = 1.2f;
    InteractiveGroundFogSolver solverA(cfg);
    InteractiveGroundFogSolver solverB(cfg);

    for (int i = 0; i < 10; ++i)
    {
        solverA.Step(0.03f);
        solverB.Step(0.03f);
    }

    const GroundFogCellSample a = solverA.SampleState(3.2f, -4.1f);
    const GroundFogCellSample b = solverB.SampleState(3.2f, -4.1f);
    EXPECT_FLOAT_EQ(a.velocity.x, b.velocity.x);
    EXPECT_FLOAT_EQ(a.velocity.y, b.velocity.y);
    EXPECT_FLOAT_EQ(a.density, b.density);
    EXPECT_GT(solverA.ComputeKineticEnergy(), 0.0f);
    EXPECT_TRUE(std::isfinite(solverA.ComputeTotalDensityMass()));
}

TEST(InteractiveGroundFogTests, TerrainHuggingDensityAndDepthClippedRaymarch)
{
    InteractiveGroundFogConfig cfg = MakeDefaultConfig(32);
    cfg.curlNoiseStrength = 0.0f;
    cfg.fogBaseHeight = 0.0f;
    cfg.fogLayerThickness = 2.0f;
    cfg.fogHeightFalloff = 1.5f;
    InteractiveGroundFogSolver solver(cfg);

    // Raise terrain to y = 10.0m on the +X half, keep y = 0.0m on the -X half.
    std::vector<float> heights(32u * 32u, 0.0f);
    for (uint32_t z = 0; z < 32u; ++z)
    {
        for (uint32_t x = 16u; x < 32u; ++x)
            heights[z * 32u + x] = 10.0f;
    }
    ASSERT_TRUE(solver.SetTerrainHeights(heights));

    // Low point on +X side is underground; point just above y=10 is peak fog density.
    const float highSideJustAboveTerrain = solver.SampleDensityAtWorldPos(Mathematics::Vector3(8.0f, 10.2f, 0.0f));
    const float highSideWayAbove = solver.SampleDensityAtWorldPos(Mathematics::Vector3(8.0f, 22.0f, 0.0f));
    const float lowSideJustAboveTerrain = solver.SampleDensityAtWorldPos(Mathematics::Vector3(-8.0f, 0.2f, 0.0f));
    const float lowSideAtTenMeters = solver.SampleDensityAtWorldPos(Mathematics::Vector3(-8.0f, 10.2f, 0.0f));

    EXPECT_GT(highSideJustAboveTerrain, 0.5f);
    EXPECT_GT(lowSideJustAboveTerrain, 0.5f);
    EXPECT_LT(highSideWayAbove, 0.01f);
    EXPECT_LT(lowSideAtTenMeters, 0.01f);

    // Raymarch clipped to short scene depth has strictly lower optical depth than far depth.
    const Mathematics::Vector3 origin(-12.0f, 0.8f, 0.0f);
    const Mathematics::Vector3 dir(1.0f, 0.0f, 0.0f);
    const GroundFogRayResult nearHit = solver.EvaluateRaymarch(origin, dir, 2.0f);
    const GroundFogRayResult farHit = solver.EvaluateRaymarch(origin, dir, 10.0f);

    EXPECT_TRUE(IsFiniteVec3(nearHit.inScattering));
    EXPECT_TRUE(IsFiniteVec3(farHit.inScattering));
    EXPECT_GT(farHit.opticalDepth, nearHit.opticalDepth);
    EXPECT_LT(farHit.transmittance, nearHit.transmittance);
    EXPECT_GT(farHit.inScattering.x, nearHit.inScattering.x);

    // Degenerate zero depth / zero direction produce clean zero contribution without NaN/Inf.
    const GroundFogRayResult zeroDepth = solver.EvaluateRaymarch(origin, dir, 0.0f);
    EXPECT_FLOAT_EQ(zeroDepth.transmittance, 1.0f);
    EXPECT_FLOAT_EQ(zeroDepth.opticalDepth, 0.0f);

    const GroundFogRayResult badDir = solver.EvaluateRaymarch(origin, Mathematics::Vector3(0.0f, 0.0f, 0.0f), 10.0f);
    EXPECT_FLOAT_EQ(badDir.transmittance, 1.0f);
}

TEST(InteractiveGroundFogTests, MultiFrameStepWithQueuedImpulsesStaysFiniteAndRefills)
{
    InteractiveGroundFogConfig cfg = MakeDefaultConfig(32);
    cfg.densityRelaxRate = 1.5f;
    InteractiveGroundFogSolver solver(cfg);

    GroundFogRadialBurst burst{};
    burst.worldPosition = Mathematics::Vector2(0.0f, 0.0f);
    burst.radius = 4.0f;
    burst.velocityStrength = 18.0f;
    burst.densityClearing = 0.95f;
    burst.verticalLift = 3.0f;
    solver.EnqueueRadialBurst(burst);

    solver.Step(1.0f / 60.0f);
    const float clearedDensity = solver.SampleState(0.0f, 0.0f).density;
    EXPECT_LT(clearedDensity, cfg.baseDensity * 0.4f);

    for (int i = 0; i < 60; ++i)
    {
        if (i % 10 == 0)
        {
            GroundFogDragWake wake{};
            wake.worldPosition = Mathematics::Vector2(-6.0f + 0.2f * static_cast<float>(i), 0.0f);
            wake.velocity = Mathematics::Vector2(5.0f, 1.0f);
            wake.radius = 2.5f;
            solver.EnqueueDragWake(wake);
        }
        solver.Step(1.0f / 30.0f);
    }

    const float recoveredDensity = solver.SampleState(0.0f, 0.0f).density;
    EXPECT_GT(recoveredDensity, clearedDensity);
    EXPECT_TRUE(std::isfinite(recoveredDensity));
    EXPECT_TRUE(std::isfinite(solver.ComputeKineticEnergy()));
    EXPECT_TRUE(std::isfinite(solver.ComputeDivergenceStats().rmsDivergence));

    // Guard against NaN deltaTime.
    solver.Step(std::numeric_limits<float>::quiet_NaN());
    EXPECT_TRUE(std::isfinite(solver.ComputeTotalDensityMass()));
}

TEST(InteractiveGroundFogTests, SystemTicksMovingEntitiesAndPublishesSnapshot)
{
    InteractiveGroundFogSystemConfig sysCfg{};
    sysCfg.SolverConfig = MakeDefaultConfig(24);
    sysCfg.SolverConfig.curlNoiseStrength = 0.0f;
    sysCfg.EntityWakeRadius = 3.0f;
    sysCfg.EntityWakeStrength = 1.5f;
    sysCfg.EntityDensityClearing = 0.8f;

    InteractiveGroundFogSystem system(sysCfg);
    EXPECT_STREQ(system.GetName(), "InteractiveGroundFogSystem");
    const uint64 initialGen = system.GetSnapshotGeneration();
    ASSERT_GE(initialGen, 1u);

    ECS::World world;
    const ECS::EntityHandle mover = world.CreateEntity();
    Components::WorldTransform xform{};
    xform.Position = Mathematics::WorldPosition{ 0.0, 0.0, 0.0 };
    xform.Version = 1u;
    world.AddComponentImmediate(mover, xform);

    // First frame registers entity pose without waking fog.
    system.Update(world, 1.0f / 60.0f);
    EXPECT_EQ(system.GetLastWakeCount(), 0u);

    // Move entity along +X; system emits a directional drag wake and updates snapshot.
    auto* mutXform = world.GetComponentForWrite<Components::WorldTransform>(mover);
    ASSERT_NE(mutXform, nullptr);
    mutXform->Position = Mathematics::WorldPosition{ 1.5, 0.0, 0.0 };
    mutXform->Version = 2u;

    const auto prevSnapshot = system.AcquireSnapshot();
    ASSERT_NE(prevSnapshot, nullptr);

    system.Update(world, 1.0f / 30.0f);
    EXPECT_EQ(system.GetLastWakeCount(), 1u);
    EXPECT_GT(system.GetSnapshotGeneration(), initialGen);

    const auto nextSnapshot = system.AcquireSnapshot();
    ASSERT_NE(nextSnapshot, nullptr);
    EXPECT_GT(nextSnapshot->Generation, prevSnapshot->Generation);
    EXPECT_EQ(nextSnapshot->Width, 24u);
    EXPECT_EQ(nextSnapshot->Height, 24u);
    EXPECT_EQ(nextSnapshot->Cells.size(), 24u * 24u);

    float maxSpeedInSnapshot = 0.0f;
    for (const Mathematics::Vector4& cell : nextSnapshot->Cells)
    {
        EXPECT_TRUE(std::isfinite(cell.x));
        EXPECT_TRUE(std::isfinite(cell.y));
        EXPECT_TRUE(std::isfinite(cell.z));
        EXPECT_TRUE(std::isfinite(cell.w));
        maxSpeedInSnapshot = std::max(maxSpeedInSnapshot, std::hypot(cell.x, cell.y));
    }
    EXPECT_GT(maxSpeedInSnapshot, 0.5f);

    // Queued radial burst advances snapshot even with zero moving entities.
    GroundFogRadialBurst burst{};
    burst.worldPosition = Mathematics::Vector2(0.0f, 0.0f);
    burst.radius = 4.0f;
    burst.velocityStrength = 8.0f;
    const uint64 genBeforeBurst = system.GetSnapshotGeneration();
    system.EnqueueRadialBurst(burst);
    system.Update(world, 0.0f);
    EXPECT_GT(system.GetSnapshotGeneration(), genBeforeBurst);
}
