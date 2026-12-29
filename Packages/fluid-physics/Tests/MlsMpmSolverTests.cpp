#include "MlsMpmSimulationSystem.h"
#include "MlsMpmSolver.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"

#include <algorithm>
#include <cmath>
#include <vector>

#include <gtest/gtest.h>

namespace GameEngine::FluidPhysics
{
namespace
{

float FrobeniusError(const Mathematics::Matrix3x3& left, const Mathematics::Matrix3x3& right)
{
    float sumSq = 0.0f;
    for (int col = 0; col < 3; ++col)
    {
        for (int row = 0; row < 3; ++row)
        {
            const float diff = left[col][row] - right[col][row];
            sumSq += diff * diff;
        }
    }
    return std::sqrt(sumSq);
}

Mathematics::Matrix3x3 ReconstructSvd(const Mathematics::Matrix3x3& uMatrix,
                                      const Mathematics::Vector3& singularValues,
                                      const Mathematics::Matrix3x3& vMatrix)
{
    glm::mat3 scaledU(0.0f);
    scaledU[0] = uMatrix[0] * singularValues.x;
    scaledU[1] = uMatrix[1] * singularValues.y;
    scaledU[2] = uMatrix[2] * singularValues.z;
    return Mathematics::Matrix3x3(scaledU * glm::transpose(vMatrix.GetGLM()));
}

Mathematics::Matrix3x3 MakeRotationMatrix(const Mathematics::Vector3& axis, float radians)
{
    const Mathematics::Vector3 unitAxis = axis.Normalize();
    const float cosine = std::cos(radians);
    const float sine = std::sin(radians);
    const float oneMinus = 1.0f - cosine;

    glm::mat3 rot(1.0f);
    rot[0][0] = cosine + unitAxis.x * unitAxis.x * oneMinus;
    rot[0][1] = unitAxis.y * unitAxis.x * oneMinus + unitAxis.z * sine;
    rot[0][2] = unitAxis.z * unitAxis.x * oneMinus - unitAxis.y * sine;

    rot[1][0] = unitAxis.x * unitAxis.y * oneMinus - unitAxis.z * sine;
    rot[1][1] = cosine + unitAxis.y * unitAxis.y * oneMinus;
    rot[1][2] = unitAxis.z * unitAxis.y * oneMinus + unitAxis.x * sine;

    rot[2][0] = unitAxis.x * unitAxis.z * oneMinus + unitAxis.y * sine;
    rot[2][1] = unitAxis.y * unitAxis.z * oneMinus - unitAxis.x * sine;
    rot[2][2] = cosine + unitAxis.z * unitAxis.z * oneMinus;
    return Mathematics::Matrix3x3(rot);
}

TEST(MlsMpmSolverTests, PolarSvdRecoversRotationAndHandlesReflections)
{
    const Mathematics::Matrix3x3 leftRot = MakeRotationMatrix(Mathematics::Vector3{0.3f, 0.8f, -0.5f}, 0.72f);
    const Mathematics::Matrix3x3 rightRot = MakeRotationMatrix(Mathematics::Vector3{-0.4f, 0.2f, 0.9f}, 1.15f);
    const Mathematics::Vector3 stretch{1.45f, 0.82f, 0.55f};
    const Mathematics::Matrix3x3 sample = ReconstructSvd(leftRot, stretch, rightRot);

    Mathematics::Matrix3x3 uMatrix{};
    Mathematics::Vector3 singularValues{};
    Mathematics::Matrix3x3 vMatrix{};
    ASSERT_TRUE(MlsMpmSolver::ComputePolarSvd(sample, uMatrix, singularValues, vMatrix));

    EXPECT_NEAR(glm::determinant(uMatrix.GetGLM()), 1.0f, 1.0e-4f);
    EXPECT_NEAR(glm::determinant(vMatrix.GetGLM()), 1.0f, 1.0e-4f);
    EXPECT_NEAR(FrobeniusError(ReconstructSvd(uMatrix, singularValues, vMatrix), sample), 0.0f, 1.0e-4f);
    EXPECT_NEAR(singularValues.x, 1.45f, 1.0e-4f);
    EXPECT_NEAR(singularValues.y, 0.82f, 1.0e-4f);
    EXPECT_NEAR(singularValues.z, 0.55f, 1.0e-4f);

    const Mathematics::Vector3 reflectedStretch{1.3f, 0.9f, -0.4f};
    const Mathematics::Matrix3x3 reflected = ReconstructSvd(leftRot, reflectedStretch, rightRot);
    ASSERT_TRUE(MlsMpmSolver::ComputePolarSvd(reflected, uMatrix, singularValues, vMatrix));
    EXPECT_NEAR(glm::determinant(uMatrix.GetGLM()), 1.0f, 1.0e-4f);
    EXPECT_NEAR(glm::determinant(vMatrix.GetGLM()), 1.0f, 1.0e-4f);
    EXPECT_LT(singularValues.z, 0.0f);
    EXPECT_NEAR(FrobeniusError(ReconstructSvd(uMatrix, singularValues, vMatrix), reflected), 0.0f, 1.0e-4f);
}

TEST(MlsMpmSolverTests, UniformVelocityPreservesLinearMomentumAndMass)
{
    MpmSolverParameters params{};
    params.Nx = 16;
    params.Ny = 16;
    params.Nz = 16;
    params.CellSize = 0.1f;
    params.Gravity = Mathematics::Vector3{0.0f, 0.0f, 0.0f};
    params.DefaultMaterial.Model = MpmMaterialModel::Elastic;

    MlsMpmSolver solver(params);
    const Mathematics::Vector3 initialVel{1.2f, -0.6f, 0.8f};
    solver.InitializeBlock(
        Mathematics::Vector3{0.5f, 0.5f, 0.5f},
        Mathematics::Vector3{0.9f, 0.9f, 0.9f},
        2,
        1000.0f,
        0u,
        initialVel);

    const MpmDiagnostics before = solver.ComputeDiagnostics();
    ASSERT_GT(before.ParticleCount, 100u);

    for (int step = 0; step < 5; ++step)
    {
        solver.Step(0.005f);
    }

    const MpmDiagnostics after = solver.ComputeDiagnostics();
    EXPECT_EQ(after.ParticleCount, before.ParticleCount);
    EXPECT_NEAR(after.TotalMass, before.TotalMass, 1.0e-4f * before.TotalMass);
    EXPECT_NEAR(after.TotalMomentum.x, before.TotalMomentum.x, 1.0e-4f * before.TotalMomentum.Length());
    EXPECT_NEAR(after.TotalMomentum.y, before.TotalMomentum.y, 1.0e-4f * before.TotalMomentum.Length());
    EXPECT_NEAR(after.TotalMomentum.z, before.TotalMomentum.z, 1.0e-4f * before.TotalMomentum.Length());
}

TEST(MlsMpmSolverTests, SnowYieldClampsPrincipalStretchAndHardensUnderCompression)
{
    MpmSolverParameters params{};
    params.Gravity = Mathematics::Vector3{0.0f, 0.0f, 0.0f};
    params.DefaultMaterial.Model = MpmMaterialModel::Snow;
    params.DefaultMaterial.YoungsModulus = 1.4e5f;
    params.DefaultMaterial.PoissonsRatio = 0.2f;
    params.DefaultMaterial.SnowCriticalCompression = 0.025f;
    params.DefaultMaterial.SnowCriticalStretch = 0.0075f;
    params.DefaultMaterial.SnowHardeningCoeff = 10.0f;

    MlsMpmSolver solver(params);
    MpmParticle particle{};
    particle.Position = Mathematics::Vector3{0.8f, 0.8f, 0.8f};
    particle.DeformationGradient = Mathematics::Matrix3x3(glm::mat3(
        glm::vec3(0.75f, 0.0f, 0.0f),
        glm::vec3(0.0f, 1.15f, 0.0f),
        glm::vec3(0.0f, 0.0f, 1.0f)));
    solver.AddParticle(particle);

    solver.GridToParticle(0.0f);
    const MpmParticle& updated = solver.GetParticles().front();

    Mathematics::Matrix3x3 uMatrix{};
    Mathematics::Vector3 singularValues{};
    Mathematics::Matrix3x3 vMatrix{};
    ASSERT_TRUE(MlsMpmSolver::ComputePolarSvd(updated.DeformationGradient, uMatrix, singularValues, vMatrix));

    EXPECT_LE(singularValues.x, 1.0f + params.DefaultMaterial.SnowCriticalStretch + 1.0e-4f);
    EXPECT_GE(singularValues.z, 1.0f - params.DefaultMaterial.SnowCriticalCompression - 1.0e-4f);
    EXPECT_LT(updated.PlasticDeterminant, 0.9f);

    const Mathematics::Matrix3x3 unhardenedStress = MlsMpmSolver::EvaluateKirchhoffStress(
        params.DefaultMaterial, uMatrix, Mathematics::Vector3{0.975f, 1.0f, 1.0f}, 1.0f);
    const Mathematics::Matrix3x3 hardenedStress = MlsMpmSolver::EvaluateKirchhoffStress(
        params.DefaultMaterial, uMatrix, Mathematics::Vector3{0.975f, 1.0f, 1.0f}, updated.PlasticDeterminant);
    EXPECT_GT(std::abs(hardenedStress[0][0]), std::abs(unhardenedStress[0][0]));
}

TEST(MlsMpmSolverTests, DruckerPragerDistinguishesDrySandFromCohesiveMud)
{
    MpmConstitutiveParams sand{};
    sand.Model = MpmMaterialModel::DruckerPragerSandMud;
    sand.YoungsModulus = 5.0e4f;
    sand.PoissonsRatio = 0.3f;
    sand.FrictionAngleDeg = 35.0f;
    sand.Cohesion = 0.0f;

    MpmConstitutiveParams mud = sand;
    mud.Cohesion = 1.5e4f;

    MpmSolverParameters params{};
    params.Gravity = Mathematics::Vector3{0.0f, 0.0f, 0.0f};
    MlsMpmSolver solver(params);
    const std::uint32_t sandId = solver.RegisterMaterial(sand);
    const std::uint32_t mudId = solver.RegisterMaterial(mud);

    const Mathematics::Matrix3x3 tensileDeform(glm::mat3(
        glm::vec3(1.12f, 0.0f, 0.0f),
        glm::vec3(0.0f, 1.05f, 0.0f),
        glm::vec3(0.0f, 0.0f, 1.02f)));

    MpmParticle sandParticle{};
    sandParticle.Position = Mathematics::Vector3{0.7f, 0.7f, 0.7f};
    sandParticle.MaterialId = sandId;
    sandParticle.DeformationGradient = tensileDeform;
    solver.AddParticle(sandParticle);

    MpmParticle mudParticle{};
    mudParticle.Position = Mathematics::Vector3{0.9f, 0.7f, 0.7f};
    mudParticle.MaterialId = mudId;
    mudParticle.DeformationGradient = tensileDeform;
    solver.AddParticle(mudParticle);

    solver.GridToParticle(0.0f);

    Mathematics::Matrix3x3 uMatrix{};
    Mathematics::Vector3 sandSigmas{};
    Mathematics::Vector3 mudSigmas{};
    Mathematics::Matrix3x3 vMatrix{};
    ASSERT_TRUE(MlsMpmSolver::ComputePolarSvd(solver.GetParticles()[0].DeformationGradient, uMatrix, sandSigmas, vMatrix));
    ASSERT_TRUE(MlsMpmSolver::ComputePolarSvd(solver.GetParticles()[1].DeformationGradient, uMatrix, mudSigmas, vMatrix));

    // Dry sand carries zero tension and snaps back to the cone apex (1, 1, 1).
    EXPECT_NEAR(sandSigmas.x, 1.0f, 1.0e-3f);
    EXPECT_NEAR(sandSigmas.y, 1.0f, 1.0e-3f);
    EXPECT_NEAR(sandSigmas.z, 1.0f, 1.0e-3f);
    // Cohesive mud resists tension up to its cohesion offset.
    EXPECT_GT(mudSigmas.x, 1.02f);

    // Under isotropic compression with strong shear, Drucker-Prager preserves trace(log(sigma)).
    solver.ClearParticles();
    MpmParticle shearedSand{};
    shearedSand.Position = Mathematics::Vector3{0.8f, 0.8f, 0.8f};
    shearedSand.MaterialId = sandId;
    shearedSand.DeformationGradient = Mathematics::Matrix3x3(glm::mat3(
        glm::vec3(1.5f, 0.0f, 0.0f),
        glm::vec3(0.0f, 0.8f, 0.0f),
        glm::vec3(0.0f, 0.0f, 0.7f)));
    const float initialDet = glm::determinant(shearedSand.DeformationGradient.GetGLM());
    solver.AddParticle(shearedSand);
    solver.GridToParticle(0.0f);

    const float finalDet = glm::determinant(solver.GetParticles()[0].DeformationGradient.GetGLM());
    EXPECT_NEAR(finalDet, initialDet, 1.0e-3f);
    ASSERT_TRUE(MlsMpmSolver::ComputePolarSvd(solver.GetParticles()[0].DeformationGradient, uMatrix, sandSigmas, vMatrix));
    EXPECT_LT(sandSigmas.x, 1.5f);
}

TEST(MlsMpmSolverTests, PlasticCrumpleEnforcesVonMisesYieldWithIsotropicHardening)
{
    MpmSolverParameters params{};
    params.Gravity = Mathematics::Vector3{0.0f, 0.0f, 0.0f};
    params.DefaultMaterial.Model = MpmMaterialModel::PlasticCrumple;
    params.DefaultMaterial.YoungsModulus = 2.0e5f;
    params.DefaultMaterial.PoissonsRatio = 0.25f;
    params.DefaultMaterial.YieldStress = 1.5e4f;
    params.DefaultMaterial.IsotropicHardeningModulus = 5.0e4f;

    MlsMpmSolver solver(params);
    MpmParticle particle{};
    particle.Position = Mathematics::Vector3{0.8f, 0.8f, 0.8f};
    const Mathematics::Matrix3x3 shearDeform(glm::mat3(
        glm::vec3(1.4f, 0.0f, 0.0f),
        glm::vec3(0.0f, 1.0f / 1.4f, 0.0f),
        glm::vec3(0.0f, 0.0f, 1.0f)));
    particle.DeformationGradient = shearDeform;
    solver.AddParticle(particle);

    solver.GridToParticle(0.0f);
    const float firstStrain = solver.GetParticles()[0].PlasticStrain;
    const float firstDet = glm::determinant(solver.GetParticles()[0].DeformationGradient.GetGLM());
    EXPECT_GT(firstStrain, 0.0f);
    EXPECT_NEAR(firstDet, 1.0f, 1.0e-3f);

    // Re-apply the same shear deformation; hardened yield stress must reduce the second increment.
    solver.GetMutableParticles()[0].DeformationGradient = shearDeform;
    solver.GridToParticle(0.0f);
    const float secondStrain = solver.GetParticles()[0].PlasticStrain;
    EXPECT_GT(secondStrain, firstStrain);
    EXPECT_LT(secondStrain - firstStrain, firstStrain);
}

TEST(MlsMpmSolverTests, BrittleFractureEmitsFragmentRecordOnceAndSoftensTension)
{
    MpmSolverParameters params{};
    params.Gravity = Mathematics::Vector3{0.0f, 0.0f, 0.0f};
    params.DefaultMaterial.Model = MpmMaterialModel::Elastic;
    params.DefaultMaterial.YoungsModulus = 1.0e5f;
    params.DefaultMaterial.PoissonsRatio = 0.25f;
    params.DefaultMaterial.EnableBrittleFracture = true;
    params.DefaultMaterial.FractureStressThreshold = 2.0e4f;
    params.DefaultMaterial.FractureStretchThreshold = 1.25f;
    params.DefaultMaterial.SoftenOnFracture = true;

    MlsMpmSolver solver(params);
    MpmParticle particle{};
    particle.Position = Mathematics::Vector3{0.8f, 0.8f, 0.8f};
    particle.Velocity = Mathematics::Vector3{0.2f, 0.5f, -0.1f};
    particle.Mass = 2.5f;
    particle.DeformationGradient = Mathematics::Matrix3x3(glm::mat3(
        glm::vec3(1.4f, 0.0f, 0.0f),
        glm::vec3(0.0f, 1.0f, 0.0f),
        glm::vec3(0.0f, 0.0f, 1.0f)));
    const std::uint32_t particleId = solver.AddParticle(particle);

    solver.GridToParticle(0.0f);
    const std::vector<MpmFractureEvent> events = solver.ConsumeFractureEvents();
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events[0].ParticleId, particleId);
    EXPECT_NEAR(events[0].FragmentMass, 2.5f, 1.0e-5f);
    EXPECT_GT(events[0].PeakStress, params.DefaultMaterial.FractureStressThreshold);
    EXPECT_NEAR(events[0].PrincipalDirection.Length(), 1.0f, 1.0e-4f);
    EXPECT_TRUE(solver.GetParticles()[0].Fractured);
    EXPECT_FLOAT_EQ(solver.GetParticles()[0].Damage, 1.0f);
    EXPECT_NEAR(FrobeniusError(solver.GetParticles()[0].DeformationGradient, Mathematics::Matrix3x3::Identity()), 0.0f, 1.0e-4f);

    // Subsequent step must not re-emit duplicate fracture records for the same particle.
    solver.GridToParticle(0.0f);
    EXPECT_TRUE(solver.GetFractureEvents().empty());
}

TEST(MlsMpmSolverTests, CoupledBodyExchangeConservesTotalMomentumAndExternalHooksTransferImpulse)
{
    MpmSolverParameters params{};
    params.Nx = 16;
    params.Ny = 16;
    params.Nz = 16;
    params.CellSize = 0.1f;
    params.Gravity = Mathematics::Vector3{0.0f, 0.0f, 0.0f};
    params.DefaultMaterial.Model = MpmMaterialModel::Elastic;

    MlsMpmSolver solver(params);
    MpmParticle particle{};
    particle.Position = Mathematics::Vector3{0.6f, 0.8f, 0.8f};
    particle.Velocity = Mathematics::Vector3{2.0f, 0.0f, 0.0f};
    particle.Mass = 4.0f;
    solver.AddParticle(particle);

    MpmCoupledBody body{};
    body.Id = 7u;
    body.Position = Mathematics::Vector3{0.7f, 0.8f, 0.8f};
    body.Velocity = Mathematics::Vector3{-1.0f, 0.0f, 0.0f};
    body.Radius = 0.35f;
    body.Mass = 6.0f;
    body.Restitution = 0.4f;

    const Mathematics::Vector3 totalMomentumBefore =
        solver.ComputeDiagnostics().TotalMomentum + body.Velocity * body.Mass;

    std::vector<MpmCoupledBody> bodies{body};
    solver.Step(0.005f, bodies);

    const Mathematics::Vector3 totalMomentumAfter =
        solver.ComputeDiagnostics().TotalMomentum + bodies[0].Velocity * bodies[0].Mass;
    EXPECT_GT(bodies[0].OutImpulseApplied.x, 0.0f);
    EXPECT_GT(bodies[0].Velocity.x, -1.0f);
    EXPECT_NEAR(totalMomentumAfter.x, totalMomentumBefore.x, 1.0e-3f);
    EXPECT_NEAR(totalMomentumAfter.y, totalMomentumBefore.y, 1.0e-3f);
    EXPECT_NEAR(totalMomentumAfter.z, totalMomentumBefore.z, 1.0e-3f);

    // Queue an external impulse and verify the particle picks up the exact delta momentum.
    const float momentumYBefore = solver.ComputeDiagnostics().TotalMomentum.y;
    solver.QueueExternalImpulse(solver.GetParticles()[0].Position, Mathematics::Vector3{0.0f, 3.0f, 0.0f});
    solver.Step(0.005f);
    const float momentumYAfter = solver.ComputeDiagnostics().TotalMomentum.y;
    EXPECT_NEAR(momentumYAfter - momentumYBefore, 3.0f, 1.0e-2f);

    // Verify grid impulse hook applies external cloth/rigid force directly.
    solver.SetGridImpulseHook([](const Mathematics::Vector3& /*nodePos*/,
                                 const Mathematics::Vector3& /*nodeVel*/,
                                 float nodeMass,
                                 Mathematics::Vector3& outImpulse) {
        outImpulse = Mathematics::Vector3{0.0f, 0.0f, 0.5f * nodeMass};
    });
    const float velZBefore = solver.GetParticles()[0].Velocity.z;
    solver.Step(0.005f);
    EXPECT_NEAR(solver.GetParticles()[0].Velocity.z - velZBefore, 0.5f, 1.0e-3f);
}

TEST(MlsMpmSolverTests, CustomYieldCallbackOverridesConstitutiveStretch)
{
    MpmSolverParameters params{};
    params.Gravity = Mathematics::Vector3{0.0f, 0.0f, 0.0f};
    MlsMpmSolver solver(params);
    solver.SetCustomYieldModel([](MpmParticle& particle,
                                  const MpmConstitutiveParams& /*material*/,
                                  Mathematics::Vector3& inOutSingularValues) {
        inOutSingularValues.x = std::min(inOutSingularValues.x, 1.05f);
        particle.Damage = 0.25f;
    });

    MpmParticle particle{};
    particle.Position = Mathematics::Vector3{0.8f, 0.8f, 0.8f};
    particle.DeformationGradient = Mathematics::Matrix3x3(glm::mat3(
        glm::vec3(1.5f, 0.0f, 0.0f),
        glm::vec3(0.0f, 1.0f, 0.0f),
        glm::vec3(0.0f, 0.0f, 1.0f)));
    solver.AddParticle(particle);

    solver.GridToParticle(0.0f);
    Mathematics::Matrix3x3 uMatrix{};
    Mathematics::Vector3 singularValues{};
    Mathematics::Matrix3x3 vMatrix{};
    ASSERT_TRUE(MlsMpmSolver::ComputePolarSvd(solver.GetParticles()[0].DeformationGradient, uMatrix, singularValues, vMatrix));
    EXPECT_NEAR(singularValues.x, 1.05f, 1.0e-4f);
    EXPECT_FLOAT_EQ(solver.GetParticles()[0].Damage, 0.25f);
}

TEST(MlsMpmSolverTests, GravityAcceleratesBlockAndBoundaryContainsParticles)
{
    MpmSolverParameters params{};
    params.Nx = 16;
    params.Ny = 16;
    params.Nz = 16;
    params.CellSize = 0.1f;
    params.BoundaryPadding = 2;
    params.Gravity = Mathematics::Vector3{0.0f, -9.81f, 0.0f};
    params.DefaultMaterial.Model = MpmMaterialModel::Elastic;

    MlsMpmSolver solver(params);
    solver.InitializeBlock(
        Mathematics::Vector3{0.5f, 0.7f, 0.5f},
        Mathematics::Vector3{0.9f, 1.1f, 0.9f},
        2,
        1000.0f);

    const float startComY = solver.ComputeDiagnostics().CenterOfMass.y;
    for (int step = 0; step < 30; ++step)
    {
        solver.Step(0.005f);
    }

    const MpmDiagnostics diag = solver.ComputeDiagnostics();
    EXPECT_LT(diag.CenterOfMass.y, startComY);
    EXPECT_TRUE(std::isfinite(diag.KineticEnergy));
    EXPECT_GT(diag.ActiveNodeCount, 0u);
    for (const MpmParticle& particle : solver.GetParticles())
    {
        EXPECT_GE(particle.Position.y, params.Origin.y + params.CellSize * 0.5f);
        EXPECT_TRUE(std::isfinite(particle.Position.y));
    }
}

TEST(MlsMpmSolverTests, SimulationSystemAccumulatesFixedStepsDrainsFracturesAndSyncsBodies)
{
    MlsMpmSimulationSystem system;
    MlsMpmVolumeConfig config{};
    config.SolverParams.Nx = 16;
    config.SolverParams.Ny = 16;
    config.SolverParams.Nz = 16;
    config.SolverParams.CellSize = 0.1f;
    config.SolverParams.Gravity = Mathematics::Vector3{0.0f, -9.81f, 0.0f};
    config.SolverParams.DefaultMaterial.Model = MpmMaterialModel::Elastic;
    config.SolverParams.DefaultMaterial.EnableBrittleFracture = true;
    config.SolverParams.DefaultMaterial.FractureStretchThreshold = 1.05f;
    config.FixedTimeStep = 0.005f;
    config.MaxFrameDelta = 0.02f;
    config.MaxSubstepsPerTick = 4u;
    config.Active = true;
    config.DrainFractureEvents = true;

    constexpr std::uint64_t kVolumeId = 42u;
    system.RegisterVolume(kVolumeId, config);
    ASSERT_TRUE(system.HasVolume(kVolumeId));

    MlsMpmSolver* solver = system.GetSolver(kVolumeId);
    ASSERT_NE(solver, nullptr);
    MpmParticle stretched{};
    stretched.Position = Mathematics::Vector3{0.8f, 0.8f, 0.8f};
    stretched.Velocity = Mathematics::Vector3{2.0f, 0.0f, 0.0f};
    stretched.Mass = 2.0f;
    stretched.DeformationGradient = Mathematics::Matrix3x3(glm::mat3(
        glm::vec3(1.4f, 0.0f, 0.0f),
        glm::vec3(0.0f, 1.0f, 0.0f),
        glm::vec3(0.0f, 0.0f, 1.0f)));
    solver->AddParticle(stretched);

    std::size_t fractureCount = 0u;
    std::uint64_t fractureVolumeId = 0u;
    system.SetFractureCallback([&](const MlsMpmFractureNotification& notification) {
        ++fractureCount;
        fractureVolumeId = notification.VolumeId;
    });

    int pullCalls = 0;
    int pushCalls = 0;
    float lastImpulseLength = 0.0f;
    system.SetCoupledBodySyncCallbacks(
        [&](std::uint64_t volumeId, std::vector<MpmCoupledBody>& bodies) {
            EXPECT_EQ(volumeId, kVolumeId);
            ++pullCalls;
            ASSERT_EQ(bodies.size(), 1u);
            bodies[0].Position = Mathematics::Vector3{0.85f, 0.8f, 0.8f};
        },
        [&](std::uint64_t volumeId, std::span<const MpmCoupledBody> bodies) {
            EXPECT_EQ(volumeId, kVolumeId);
            ++pushCalls;
            ASSERT_EQ(bodies.size(), 1u);
            lastImpulseLength = bodies[0].OutImpulseApplied.Length();
        });

    MpmCoupledBody body{};
    body.Id = 7u;
    body.Position = Mathematics::Vector3{0.85f, 0.8f, 0.8f};
    body.Velocity = Mathematics::Vector3{-1.0f, 0.0f, 0.0f};
    body.Radius = 0.35f;
    body.Mass = 1.0f;
    system.SetCoupledBodies(kVolumeId, std::span<const MpmCoupledBody>(&body, 1u));

    // Sub-step smaller than FixedTimeStep accumulates without stepping.
    const MlsMpmTickResult waitTick = system.Tick(0.002f);
    EXPECT_EQ(waitTick.VolumesStepped, 0u);
    EXPECT_EQ(waitTick.TotalSubsteps, 0u);
    EXPECT_EQ(pullCalls, 0);
    EXPECT_EQ(pushCalls, 0);
    EXPECT_NEAR(system.GetAccumulator(kVolumeId), 0.002f, 1.0e-6f);

    // Next tick pushes accumulator past two fixed steps, drains fractures, and syncs the body.
    const MlsMpmTickResult stepTick = system.Tick(0.009f);
    EXPECT_EQ(stepTick.VolumesStepped, 1u);
    EXPECT_EQ(stepTick.TotalSubsteps, 2u);
    EXPECT_EQ(stepTick.FractureEventsEmitted, 1u);
    EXPECT_EQ(stepTick.CoupledBodiesSynced, 1u);
    EXPECT_EQ(fractureCount, 1u);
    EXPECT_EQ(fractureVolumeId, kVolumeId);
    EXPECT_EQ(pullCalls, 1);
    EXPECT_EQ(pushCalls, 1);
    EXPECT_GT(lastImpulseLength, 0.0f);
    EXPECT_TRUE(solver->GetFractureEvents().empty());

    // Inactive volume skips stepping via ECS Update.
    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    Components::MlsMpmVolumeComponent comp{};
    comp.VolumeId = kVolumeId;
    comp.FixedTimeStep = 0.005f;
    comp.MaxFrameDelta = 0.02f;
    comp.MaxSubstepsPerTick = 4u;
    comp.Active = false;
    world.AddComponentImmediate(entity, comp);
    system.Update(world, 0.01f);
    EXPECT_EQ(pullCalls, 1);
    EXPECT_EQ(pushCalls, 1);

    EXPECT_TRUE(system.UnregisterVolume(kVolumeId));
    EXPECT_EQ(system.GetVolumeCount(), 0u);
}

} // namespace
} // namespace GameEngine::FluidPhysics
