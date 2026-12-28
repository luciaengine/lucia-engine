#include "Assets/ModelAsset.h"
#include "Components/Transform.h"
#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "FlipGridSolver.h"
#include "FluidPhysicsComponent.h"
#include "FluidPhysicsSceneSchema.h"
#include "FluidPhysicsSystem.h"
#include "GranularSoilDeposition.h"
#include "Scene/SceneSchemaRegistry.h"
#include "SphFluidSolver.h"
#include "StiffRodSolver.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace GameEngine::FluidPhysics
{
namespace
{

// -----------------------------------------------------------------------------
// SPH Liquid Solver Tests
// -----------------------------------------------------------------------------

TEST(SphFluidSolverTests, SpatialHashMatchesBruteForceDensity)
{
    SphParameters params;
    params.SmoothingRadius = 0.22f;
    params.RestDensity = 1000.0f;
    SphFluidSolver solver(params);
    solver.InitializeBlock(
        Mathematics::Vector3{-0.25f, 0.1f, -0.25f},
        Mathematics::Vector3{0.25f, 0.5f, 0.25f},
        0.1f,
        true);

    solver.RecomputeDensities();
    const std::vector<float> bruteForce = solver.ComputeDensitiesBruteForce();
    const auto& particles = solver.GetParticles();

    ASSERT_EQ(particles.size(), bruteForce.size());
    ASSERT_GT(particles.size(), 50u);

    for (std::size_t i = 0; i < particles.size(); ++i)
    {
        EXPECT_NEAR(particles[i].Density, bruteForce[i], 1.0e-2f * std::max(1.0f, bruteForce[i]));
    }
}

TEST(SphFluidSolverTests, GravityAcceleratesUnsupportedParticleDownward)
{
    SphParameters params;
    params.Gravity = Mathematics::Vector3{0.0f, -9.81f, 0.0f};
    params.BoundsMin = Mathematics::Vector3{-2.0f, 0.0f, -2.0f};
    params.BoundsMax = Mathematics::Vector3{2.0f, 5.0f, 2.0f};
    SphFluidSolver solver(params);
    solver.AddParticle(Mathematics::Vector3{0.0f, 2.0f, 0.0f});

    const float startY = solver.GetParticles()[0].Position.y;
    for (int i = 0; i < 20; ++i)
    {
        solver.Step(1.0f / 60.0f);
    }

    EXPECT_LT(solver.GetParticles()[0].Position.y, startY - 0.3f);
    EXPECT_LT(solver.GetParticles()[0].Velocity.y, -2.0f);
}

TEST(SphFluidSolverTests, BoundaryContainmentAndHydrostaticStability)
{
    SphParameters params;
    params.SmoothingRadius = 0.2f;
    params.RestDensity = 1000.0f;
    params.PressureStiffness = 3.5f;
    params.Viscosity = 0.25f;
    params.SurfaceTension = 0.0728f;
    params.BoundaryRestitution = 0.2f;
    params.BoundaryFriction = 0.1f;
    params.BoundsMin = Mathematics::Vector3{-0.5f, 0.0f, -0.5f};
    params.BoundsMax = Mathematics::Vector3{0.5f, 1.5f, 0.5f};

    SphFluidSolver solver(params);
    solver.InitializeBlock(
        Mathematics::Vector3{-0.2f, 0.05f, -0.2f},
        Mathematics::Vector3{0.2f, 0.45f, 0.2f},
        0.1f,
        true);

    const float initialRestAvg = solver.ComputeDiagnostics().AverageDensity;
    ASSERT_GT(initialRestAvg, 100.0f);

    for (int step = 0; step < 120; ++step)
    {
        solver.StepSubsteps(1.0f / 60.0f, 2);
    }

    const SphDiagnostics diag = solver.ComputeDiagnostics();
    EXPECT_EQ(diag.OutOfBoundsCount, 0u);
    EXPECT_TRUE(std::isfinite(diag.AverageDensity));
    EXPECT_TRUE(std::isfinite(diag.KineticEnergy));
    EXPECT_GT(diag.AverageDensity, 100.0f);
    EXPECT_LT(diag.MaxDensity, params.RestDensity * 4.0f);
    EXPECT_LT(diag.MaxSpeed, params.MaxSpeed + 1.0e-3f);
}

TEST(SphFluidSolverTests, SurfaceTensionPullsOuterDropletShellInward)
{
    SphParameters params;
    params.SmoothingRadius = 0.25f;
    params.RestDensity = 1000.0f;
    params.PressureStiffness = 0.0f;
    params.Viscosity = 0.0f;
    params.SurfaceTension = 0.5f;
    params.SurfaceTensionThreshold = 0.5f;
    params.Gravity = Mathematics::Vector3{0.0f, 0.0f, 0.0f};
    params.BoundsMin = Mathematics::Vector3{-2.0f, -2.0f, -2.0f};
    params.BoundsMax = Mathematics::Vector3{2.0f, 2.0f, 2.0f};

    SphFluidSolver solver(params);
    solver.InitializeBlock(
        Mathematics::Vector3{-0.2f, -0.2f, -0.2f},
        Mathematics::Vector3{0.2f, 0.2f, 0.2f},
        0.1f,
        true);

    solver.RecomputeForces();

    int outwardCornerCount = 0;
    int inwardNormalCount = 0;
    for (const SphParticle& p : solver.GetParticles())
    {
        if (p.Position.Length() > 0.28f)
        {
            ++outwardCornerCount;
            // Color-field normal must point inward (opposite position vector).
            if (Mathematics::Vector3::Dot(p.SurfaceNormal, p.Position) < 0.0f)
            {
                ++inwardNormalCount;
            }
        }
    }

    EXPECT_GT(outwardCornerCount, 0);
    EXPECT_EQ(inwardNormalCount, outwardCornerCount);
}

// -----------------------------------------------------------------------------
// FLIP/PIC MAC-Grid Fluid Solver Tests
// -----------------------------------------------------------------------------

TEST(FlipGridSolverTests, UniformVelocityTransferPreservesMomentumAndMass)
{
    FlipParameters params;
    params.Nx = 10;
    params.Ny = 10;
    params.Nz = 10;
    params.CellSize = 0.1f;
    params.FlipRatio = 0.5f;
    params.ParticleMass = 2.0f;
    params.Gravity = Mathematics::Vector3{0.0f, 0.0f, 0.0f};

    FlipGridSolver solver(params);
    solver.InitializeBlock(
        Mathematics::Vector3{0.25f, 0.25f, 0.25f},
        Mathematics::Vector3{0.75f, 0.75f, 0.75f},
        2);

    const std::size_t initialCount = solver.GetParticles().size();
    const float initialMass = solver.ComputeDiagnostics().TotalMass;
    ASSERT_GT(initialCount, 100u);

    const Mathematics::Vector3 targetVel{1.5f, -0.75f, 0.5f};
    for (FlipParticle& p : solver.GetMutableParticles())
    {
        p.Velocity = targetVel;
    }

    solver.TransferParticlesToGrid();
    solver.TransferGridToParticles();

    const FlipDiagnostics diag = solver.ComputeDiagnostics();
    EXPECT_EQ(diag.ParticleCount, initialCount);
    EXPECT_NEAR(diag.TotalMass, initialMass, 1.0e-4f);
    EXPECT_NEAR(diag.AverageVelocity.x, targetVel.x, 1.0e-3f);
    EXPECT_NEAR(diag.AverageVelocity.y, targetVel.y, 1.0e-3f);
    EXPECT_NEAR(diag.AverageVelocity.z, targetVel.z, 1.0e-3f);
}

TEST(FlipGridSolverTests, PressureProjectionReducesDivergenceSignificantly)
{
    FlipParameters params;
    params.Nx = 12;
    params.Ny = 12;
    params.Nz = 1; // Exercise true 2D MAC-grid mode.
    params.CellSize = 0.1f;
    params.PressureIterations = 80;
    params.OverRelaxation = 1.65f;
    params.Gravity = Mathematics::Vector3{0.0f, 0.0f, 0.0f};

    FlipGridSolver solver(params);
    solver.InitializeBlock(
        Mathematics::Vector3{0.1f, 0.1f, 0.0f},
        Mathematics::Vector3{1.1f, 1.1f, 0.1f},
        2);

    // Mark fluid cells via P2G then inject a strongly divergent radial velocity burst.
    solver.TransferParticlesToGrid();
    for (int j = 0; j < params.Ny; ++j)
    {
        for (int i = 0; i <= params.Nx; ++i)
        {
            const float x = static_cast<float>(i) - 6.0f;
            solver.SetFaceVelocity(0, i, j, 0, x * 0.5f);
        }
    }
    for (int j = 0; j <= params.Ny; ++j)
    {
        for (int i = 0; i < params.Nx; ++i)
        {
            const float y = static_cast<float>(j) - 6.0f;
            solver.SetFaceVelocity(1, i, j, 0, y * 0.5f);
        }
    }

    const FlipDiagnostics before = solver.ComputeDiagnostics();
    ASSERT_GT(before.MaxDivergence, 5.0f);

    solver.ProjectPressure(1.0f / 60.0f);

    const FlipDiagnostics after = solver.ComputeDiagnostics();
    EXPECT_LT(after.RmsDivergence, before.RmsDivergence * 0.1f);
    EXPECT_LT(after.MaxDivergence, before.MaxDivergence * 0.15f);
}

TEST(FlipGridSolverTests, DensityFieldAndIsoSurfaceExtractionProduceValidMesh)
{
    FlipParameters params;
    params.Nx = 12;
    params.Ny = 12;
    params.Nz = 12;
    params.CellSize = 0.1f;
    params.ParticleMass = 1.0f;
    params.Gravity = Mathematics::Vector3{0.0f, -9.81f, 0.0f};

    FlipGridSolver solver(params);
    solver.InitializeBlock(
        Mathematics::Vector3{0.3f, 0.3f, 0.3f},
        Mathematics::Vector3{0.8f, 0.8f, 0.8f},
        2);

    std::vector<float> density;
    solver.ExtractScalarDensityField(density, 1);
    ASSERT_EQ(density.size(), static_cast<std::size_t>(12 * 12 * 12));
    EXPECT_GT(solver.SampleDensity(Mathematics::Vector3{0.55f, 0.55f, 0.55f}), 1.0f);
    EXPECT_NEAR(solver.SampleDensity(Mathematics::Vector3{0.05f, 0.05f, 0.05f}), 0.0f, 1.0e-5f);

    SurfaceMesh mesh;
    solver.ExtractIsoSurfaceMesh(2.0f, mesh);
    ASSERT_GT(mesh.Vertices.size(), 12u);
    ASSERT_EQ(mesh.Indices.size() % 3u, 0u);

    for (const SurfaceVertex& v : mesh.Vertices)
    {
        EXPECT_TRUE(std::isfinite(v.Position.x));
        EXPECT_TRUE(std::isfinite(v.Position.y));
        EXPECT_TRUE(std::isfinite(v.Position.z));
        EXPECT_NEAR(v.Normal.Length(), 1.0f, 1.0e-2f);
    }

    // Verify 3D stepping remains finite and moves downward under gravity.
    const float startComY = solver.ComputeDiagnostics().CenterOfMass.y;
    for (int s = 0; s < 10; ++s)
    {
        solver.Step(1.0f / 60.0f);
    }
    EXPECT_LT(solver.ComputeDiagnostics().CenterOfMass.y, startComY);
}

// -----------------------------------------------------------------------------
// Granular Soil Deposition Tests
// -----------------------------------------------------------------------------

TEST(GranularSoilTests, ColumnCacheMatchesBruteForceAfterDepositAndExcavate)
{
    SoilDepositionParameters params;
    params.Nx = 17;
    params.Ny = 16;
    params.Nz = 17;
    params.AngleOfReposeDeg = 35.0f;

    GranularSoilDeposition soil(params);
    soil.FillBedrockFloor(1);
    EXPECT_TRUE(soil.VerifyColumnCache());

    const int deposited = soil.DepositFromSource(8, 8, 90);
    EXPECT_EQ(deposited, 90);
    EXPECT_TRUE(soil.VerifyColumnCache());

    for (int i = 0; i < 10; ++i)
    {
        soil.ExcavateTopSoil(8, 8);
    }
    EXPECT_TRUE(soil.VerifyColumnCache());
}

TEST(GranularSoilTests, PreventsNeedleSpikesAndFloatingSoil)
{
    SoilDepositionParameters params;
    params.Nx = 21;
    params.Ny = 20;
    params.Nz = 21;
    params.AngleOfReposeDeg = 35.0f;
    params.PreventNeedleSpikes = true;

    GranularSoilDeposition soil(params);
    soil.FillBedrockFloor(1);
    soil.DepositFromSource(10, 10, 220);

    const SoilDiagnostics diag = soil.ComputeDiagnostics(10, 10);
    EXPECT_EQ(diag.SoilVoxelCount, 220u);
    EXPECT_EQ(diag.NeedleSpikeCount, 0);
    EXPECT_EQ(diag.FloatingSoilCount, 0);
    EXPECT_TRUE(diag.ColumnCacheValid);
    EXPECT_GT(diag.MaxHeight, 2);
}

TEST(GranularSoilTests, LowerAngleOfReposeBuildsFlatterPile)
{
    SoilDepositionParameters shallowParams;
    shallowParams.Nx = 25;
    shallowParams.Ny = 20;
    shallowParams.Nz = 25;
    shallowParams.AngleOfReposeDeg = 22.0f;

    SoilDepositionParameters steepParams = shallowParams;
    steepParams.AngleOfReposeDeg = 48.0f;

    GranularSoilDeposition shallow(shallowParams);
    GranularSoilDeposition steep(steepParams);
    shallow.FillBedrockFloor(1);
    steep.FillBedrockFloor(1);

    shallow.DepositFromSource(12, 12, 240);
    steep.DepositFromSource(12, 12, 240);

    const SoilDiagnostics shallowDiag = shallow.ComputeDiagnostics(12, 12);
    const SoilDiagnostics steepDiag = steep.ComputeDiagnostics(12, 12);

    EXPECT_EQ(shallowDiag.NeedleSpikeCount, 0);
    EXPECT_EQ(steepDiag.NeedleSpikeCount, 0);
    EXPECT_LT(shallowDiag.MaxHeight, steepDiag.MaxHeight);
    EXPECT_LT(shallowDiag.EstimatedSlopeDeg, steepDiag.EstimatedSlopeDeg);
}

// -----------------------------------------------------------------------------
// Stiff Rod Solver Tests
// -----------------------------------------------------------------------------

TEST(StiffRodSolverTests, TopologyValidatorAcceptsTreeAndRejectsCycle)
{
    StiffRodSolver solver;
    RodSegment root;
    root.ParentIndex = -1;
    root.Kinematic = true;
    EXPECT_EQ(solver.AddSegment(root), 0);

    RodSegment childA;
    childA.ParentIndex = 0;
    EXPECT_EQ(solver.AddSegment(childA), 1);

    RodSegment childB;
    childB.ParentIndex = 0;
    EXPECT_EQ(solver.AddSegment(childB), 2);

    EXPECT_TRUE(solver.IsTopologyValid());

    // Introduce a cycle 1 -> 2 -> 1.
    solver.GetMutableSegments()[1].ParentIndex = 2;
    solver.GetMutableSegments()[2].ParentIndex = 1;
    EXPECT_FALSE(solver.BuildTopology());
}

TEST(StiffRodSolverTests, LeafToRootEliminationMatchesDenseReferenceOnChainAndBranchingTree)
{
    // 1. Test on a linear cantilever chain perturbed away from rest.
    StiffRodSolver chain;
    chain.BuildCantileverChain(
        7,
        0.4f,
        Mathematics::Vector3{0.0f, 2.0f, 0.0f},
        Mathematics::Vector3{1.0f, 0.0f, 0.0f},
        0.6f,
        1.0e-5f,
        3.0e-4f,
        2.0e-4f);

    for (std::size_t i = 1; i < chain.GetSegmentCount(); ++i)
    {
        auto& seg = chain.GetMutableSegments()[i];
        seg.PredictedPosition = seg.Position + Mathematics::Vector3{0.02f * static_cast<float>(i), -0.08f * static_cast<float>(i), 0.03f};
        seg.Orientation = (Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3{0.0f, 0.0f, 1.0f}, 0.08f * static_cast<float>(i)) * seg.Orientation).Normalized();
    }

    RodLinearSystem chainSys;
    ASSERT_TRUE(chain.AssembleNewtonSystem(1.0f / 60.0f, chainSys));

    std::vector<std::array<double, 6>> treeSol;
    std::vector<std::array<double, 6>> denseSol;
    ASSERT_TRUE(StiffRodSolver::SolveBlockTreeElimination(chainSys, treeSol));
    ASSERT_TRUE(StiffRodSolver::SolveBlockTreeDenseReference(chainSys, denseSol));
    ASSERT_EQ(treeSol.size(), denseSol.size());

    for (std::size_t i = 0; i < treeSol.size(); ++i)
    {
        for (std::size_t k = 0; k < 6; ++k)
        {
            EXPECT_NEAR(treeSol[i][k], denseSol[i][k], 1.0e-7);
        }
    }

    // 2. Test on a branching acyclic tree (root -> trunk -> 2 branches -> 2 leaves).
    StiffRodSolver tree;
    RodSegment root;
    root.ParentIndex = -1;
    root.Kinematic = true;
    root.Position = Mathematics::Vector3{0.0f, 0.0f, 0.0f};
    tree.AddSegment(root);

    auto addBranch = [&](int parent, const Mathematics::Vector3& pos, const Mathematics::Vector3& anchorP) -> int
    {
        RodSegment seg;
        seg.ParentIndex = parent;
        seg.Position = pos;
        seg.PredictedPosition = pos + Mathematics::Vector3{0.05f, -0.09f, 0.04f};
        seg.ParentAnchor = anchorP;
        seg.ChildAnchor = Mathematics::Vector3{0.0f, -0.25f, 0.0f};
        seg.Mass = 0.7f;
        seg.StretchCompliance = 2.0e-5f;
        seg.BendCompliance = 5.0e-4f;
        seg.TwistCompliance = 5.0e-4f;
        return tree.AddSegment(seg);
    };

    const int trunk = addBranch(0, Mathematics::Vector3{0.0f, 0.5f, 0.0f}, Mathematics::Vector3{0.0f, 0.25f, 0.0f});
    const int left = addBranch(trunk, Mathematics::Vector3{-0.4f, 0.9f, 0.1f}, Mathematics::Vector3{-0.15f, 0.2f, 0.0f});
    const int right = addBranch(trunk, Mathematics::Vector3{0.4f, 0.9f, -0.1f}, Mathematics::Vector3{0.15f, 0.2f, 0.0f});
    addBranch(left, Mathematics::Vector3{-0.7f, 1.3f, 0.2f}, Mathematics::Vector3{0.0f, 0.25f, 0.0f});
    addBranch(right, Mathematics::Vector3{0.7f, 1.3f, -0.2f}, Mathematics::Vector3{0.0f, 0.25f, 0.0f});
    ASSERT_TRUE(tree.IsTopologyValid());

    RodLinearSystem treeSys;
    ASSERT_TRUE(tree.AssembleNewtonSystem(1.0f / 60.0f, treeSys));
    ASSERT_TRUE(StiffRodSolver::SolveBlockTreeElimination(treeSys, treeSol));
    ASSERT_TRUE(StiffRodSolver::SolveBlockTreeDenseReference(treeSys, denseSol));

    for (std::size_t i = 0; i < treeSol.size(); ++i)
    {
        for (std::size_t k = 0; k < 6; ++k)
        {
            EXPECT_NEAR(treeSol[i][k], denseSol[i][k], 1.0e-7);
        }
    }
}

TEST(StiffRodSolverTests, StiffRodResistsStretchAndDeflectsLessWhenBendStiffnessIncreases)
{
    RodSolverParameters params;
    params.NewtonIterations = 8;
    params.Gravity = Mathematics::Vector3{0.0f, -9.81f, 0.0f};
    params.LinearDamping = 0.04f;
    params.AngularDamping = 0.06f;

    StiffRodSolver softRod(params);
    StiffRodSolver stiffRod(params);

    softRod.BuildCantileverChain(
        6, 0.35f, Mathematics::Vector3{0.0f, 2.0f, 0.0f}, Mathematics::Vector3{1.0f, 0.0f, 0.0f},
        0.5f, 1.0e-6f, 5.0e-3f, 1.0e-3f);
    stiffRod.BuildCantileverChain(
        6, 0.35f, Mathematics::Vector3{0.0f, 2.0f, 0.0f}, Mathematics::Vector3{1.0f, 0.0f, 0.0f},
        0.5f, 1.0e-6f, 5.0e-5f, 1.0e-4f);

    const float initialTipY = softRod.GetSegments().back().Position.y;
    for (int step = 0; step < 60; ++step)
    {
        softRod.Step(1.0f / 60.0f);
        stiffRod.Step(1.0f / 60.0f);
    }

    const RodDiagnostics softDiag = softRod.ComputeDiagnostics();
    const RodDiagnostics stiffDiag = stiffRod.ComputeDiagnostics();

    EXPECT_LT(softDiag.MaxStretchError, 0.02f);
    EXPECT_LT(stiffDiag.MaxStretchError, 0.02f);

    const float softDeflection = initialTipY - softRod.GetSegments().back().Position.y;
    const float stiffDeflection = initialTipY - stiffRod.GetSegments().back().Position.y;
    EXPECT_GT(softDeflection, 0.0f);
    EXPECT_GT(stiffDeflection, 0.0f);
    EXPECT_LT(stiffDeflection, softDeflection);
}

TEST(StiffRodSolverTests, TwistConstraintRestoresTwistedSegmentTowardRest)
{
    RodSolverParameters params;
    params.Gravity = Mathematics::Vector3{0.0f, 0.0f, 0.0f};
    params.NewtonIterations = 6;
    params.AngularDamping = 0.08f;

    StiffRodSolver solver(params);
    solver.BuildCantileverChain(
        3, 0.4f, Mathematics::Vector3{0.0f, 0.0f, 0.0f}, Mathematics::Vector3{0.0f, 1.0f, 0.0f},
        0.5f, 1.0e-6f, 1.0e-4f, 1.0e-4f);

    // Twist tip segment by 0.6 radians around its Y axis.
    auto& tip = solver.GetMutableSegments().back();
    tip.Orientation = Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3{0.0f, 1.0f, 0.0f}, 0.6f);
    const float initialErr = solver.ComputeDiagnostics().MaxBendTwistError;
    ASSERT_GT(initialErr, 0.5f);

    for (int step = 0; step < 20; ++step)
    {
        solver.Step(1.0f / 60.0f);
    }

    EXPECT_LT(solver.ComputeDiagnostics().MaxBendTwistError, initialErr * 0.25f);
}

// -----------------------------------------------------------------------------
// ECS Component & Scene Schema Tests
// -----------------------------------------------------------------------------

TEST(FluidPhysicsComponentTests, RegistryFactoryWorldAndSchemaRoundTrip)
{
    using Comp = Components::FluidPhysics;
    RegisterFluidPhysicsSceneSchemas();
    const Comp defaults{};
    ECS::ComponentFactory::RegisterDefaultBytes(
        ECS::GetComponentTypeId<Comp>(), &defaults, sizeof(defaults), /*addable=*/true);

    const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Comp>();
    EXPECT_TRUE(ECS::ComponentFactory::Has(typeId));
    EXPECT_EQ(ECS::ComponentFactory::GetDefaultByteSize(typeId), sizeof(Comp));
    const auto registered = ECS::ComponentFactory::RegisteredTypes();
    EXPECT_NE(std::find(registered.begin(), registered.end(), typeId), registered.end());

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    ASSERT_TRUE(ECS::ComponentFactory::Create(world, entity, typeId));
    ASSERT_TRUE(world.HasComponent<Comp>(entity));

    Comp* comp = world.GetComponentForWrite<Comp>(entity);
    ASSERT_NE(comp, nullptr);
    comp->Mode = Components::FluidPhysicsMode::Soil;
    comp->SphSmoothingRadius = 0.31f;
    comp->FlipRatio = 0.72f;
    comp->SoilAngleOfReposeDeg = 42.5f;
    comp->SoilSourceX = 7;
    comp->SoilSourceZ = 14;
    comp->RodAngularDamping = 0.09f;

    const auto* schema = Scene::SceneSchemaRegistry::Find("FluidPhysics");
    ASSERT_NE(schema, nullptr);
    EXPECT_TRUE(schema->IsPresent(world, entity));

    std::vector<std::string> lines;
    schema->Serialize(world, entity, Scene::SceneWriteContext::WithoutWorld(), lines);
    EXPECT_FALSE(lines.empty());

    const ECS::EntityHandle restored = world.CreateEntity();
    const Scene::SceneReadContext readCtx{};
    for (const std::string& line : lines)
    {
        const std::size_t eq = line.find(" = ");
        ASSERT_NE(eq, std::string::npos);
        const std::string_view fullKey(line.data(), eq);
        const std::size_t dot = fullKey.find('.');
        ASSERT_NE(dot, std::string_view::npos);
        const std::string_view prop = fullKey.substr(dot + 1);
        const std::string_view val(line.data() + eq + 3, line.size() - eq - 3);
        std::string err;
        EXPECT_TRUE(schema->ApplyProperty(world, restored, readCtx, prop, val, &err)) << line << ": " << err;
    }

    const Comp* loaded = world.GetComponent<Comp>(restored);
    ASSERT_NE(loaded, nullptr);
    EXPECT_EQ(loaded->Mode, Components::FluidPhysicsMode::Soil);
    EXPECT_FLOAT_EQ(loaded->SphSmoothingRadius, 0.31f);
    EXPECT_FLOAT_EQ(loaded->FlipRatio, 0.72f);
    EXPECT_FLOAT_EQ(loaded->SoilAngleOfReposeDeg, 42.5f);
    EXPECT_EQ(loaded->SoilSourceX, 7);
    EXPECT_EQ(loaded->SoilSourceZ, 14);
    EXPECT_FLOAT_EQ(loaded->RodAngularDamping, 0.09f);
}

TEST(FluidPhysicsSystemTests, HeadlessExtractionBuildsAndStepsAllModes)
{
    ECS::World world(nullptr);
    const std::uint64_t worldId = world.GetWorldId();
    FluidPhysicsSystem::ClearWorld(worldId);

    const ECS::EntityHandle entity = world.CreateEntity();
    Components::WorldTransform wt{};
    wt.Position = Mathematics::WorldPosition{0.0, 0.0, 0.0};
    wt.Basis = Mathematics::Matrix3x3::Identity();
    wt.Version = 1u;
    world.AddComponentImmediate(entity, wt);

    FluidPhysicsSystem system(nullptr);
    auto& meshService = Engine::Renderer::ProceduralMeshInstanceService::Get();

    const Components::FluidPhysicsMode modes[] = {
        Components::FluidPhysicsMode::Sph,
        Components::FluidPhysicsMode::Flip,
        Components::FluidPhysicsMode::Soil,
        Components::FluidPhysicsMode::Rod,
    };

    std::uint64_t prevRev = 0u;
    for (Components::FluidPhysicsMode mode : modes)
    {
        Components::FluidPhysics comp{};
        comp.Mode = mode;
        world.AddComponentImmediate(entity, comp);

        system.Update(world, 0.0f);
        Engine::Renderer::ExternalProceduralMeshInfo initialInfo{};
        ASSERT_TRUE(meshService.ResolveExternalMesh(kProceduralProviderId, world, entity, initialInfo));
        ASSERT_NE(initialInfo.CpuMesh, nullptr);
        ASSERT_FALSE(initialInfo.CpuMesh->Vertices.empty());
        ASSERT_FALSE(initialInfo.CpuMesh->Indices.empty());
        ASSERT_EQ(initialInfo.CpuMesh->Indices.size() % 3u, 0u);
        EXPECT_GT(initialInfo.GeometryRevision, prevRev);
        EXPECT_GT(initialInfo.LocalBoundingRadiusMeters, 0.05f);

        const std::size_t vertCount = initialInfo.CpuMesh->Vertices.size();
        for (std::uint32_t idx : initialInfo.CpuMesh->Indices)
            EXPECT_LT(idx, static_cast<std::uint32_t>(vertCount));

        for (const GameEngine::Vertex& v : initialInfo.CpuMesh->Vertices)
        {
            const float nLen = std::sqrt(
                v.Normal[0] * v.Normal[0] + v.Normal[1] * v.Normal[1] + v.Normal[2] * v.Normal[2]);
            EXPECT_TRUE(std::isfinite(nLen));
            EXPECT_NEAR(nLen, 1.0f, 1.0e-2f);
        }

        for (int step = 0; step < 3; ++step)
            system.Update(world, 1.0f / 60.0f);

        Engine::Renderer::ExternalProceduralMeshInfo steppedInfo{};
        ASSERT_TRUE(meshService.ResolveExternalMesh(kProceduralProviderId, world, entity, steppedInfo));
        EXPECT_GT(steppedInfo.GeometryRevision, initialInfo.GeometryRevision);
        prevRev = steppedInfo.GeometryRevision;
    }

    world.DestroyEntityImmediate(entity);
    system.Update(world, 1.0f / 60.0f);
    Engine::Renderer::ExternalProceduralMeshInfo goneInfo{};
    EXPECT_FALSE(meshService.ResolveExternalMesh(kProceduralProviderId, world, entity, goneInfo));
}

} // namespace
} // namespace GameEngine::FluidPhysics
