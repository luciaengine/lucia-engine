#pragma once

#include "Mathematics/Matrix3x3.h"
#include "Mathematics/Vector3.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <vector>

namespace GameEngine::FluidPhysics
{

enum class MpmMaterialModel : std::uint8_t
{
    Elastic = 0,
    Snow = 1,
    DruckerPragerSandMud = 2,
    PlasticCrumple = 3,
};

enum class MpmBoundaryMode : std::uint8_t
{
    Slip = 0,
    Sticky = 1,
};

struct MpmConstitutiveParams
{
    MpmMaterialModel Model = MpmMaterialModel::Elastic;
    float YoungsModulus = 1.4e5f;
    float PoissonsRatio = 0.25f;

    // Snow principal-stretch plasticity with exponential hardening.
    float SnowCriticalCompression = 0.025f;
    float SnowCriticalStretch = 0.0075f;
    float SnowHardeningCoeff = 10.0f;
    float SnowMaxHardeningFactor = 20.0f;

    // Drucker-Prager granular yield (sand uses Cohesion = 0; mud sets Cohesion > 0).
    float FrictionAngleDeg = 35.0f;
    float Cohesion = 0.0f;

    // Von Mises deviatoric plastic-yield crumple with isotropic hardening.
    float YieldStress = 2.0e4f;
    float IsotropicHardeningModulus = 1.0e4f;

    // Brittle fracture threshold (0 disables the corresponding criterion).
    bool EnableBrittleFracture = false;
    float FractureStressThreshold = 0.0f;
    float FractureStretchThreshold = 0.0f;
    bool SoftenOnFracture = true;
};

struct MpmSolverParameters
{
    int Nx = 20;
    int Ny = 20;
    int Nz = 20;
    float CellSize = 0.1f;
    int BoundaryPadding = 2;
    MpmBoundaryMode BoundaryMode = MpmBoundaryMode::Slip;
    float BoundaryFriction = 0.25f;
    float ParticleDamping = 0.0f;
    Mathematics::Vector3 Origin{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 Gravity{0.0f, -9.81f, 0.0f};
    MpmConstitutiveParams DefaultMaterial{};
};

struct MpmParticle
{
    Mathematics::Vector3 Position{};
    Mathematics::Vector3 Velocity{};
    Mathematics::Matrix3x3 AffineVelocity{glm::mat3(0.0f)};
    Mathematics::Matrix3x3 DeformationGradient = Mathematics::Matrix3x3::Identity();
    float Mass = 1.0f;
    float Volume = 0.001f;
    float PlasticDeterminant = 1.0f;
    float PlasticStrain = 0.0f;
    float Damage = 0.0f;
    std::uint32_t Id = 0u;
    std::uint32_t MaterialId = 0u;
    bool Fractured = false;
};

struct MpmFractureEvent
{
    std::uint32_t ParticleId = 0u;
    std::uint32_t MaterialId = 0u;
    std::size_t ParticleIndex = 0u;
    Mathematics::Vector3 Position{};
    Mathematics::Vector3 Velocity{};
    Mathematics::Vector3 PrincipalDirection{0.0f, 1.0f, 0.0f};
    float PeakStress = 0.0f;
    float PeakStretch = 1.0f;
    float FragmentMass = 0.0f;
};

struct MpmCoupledBody
{
    std::uint32_t Id = 0u;
    Mathematics::Vector3 Position{};
    Mathematics::Vector3 Velocity{};
    float Radius = 0.25f;
    float Mass = 1.0f; // 0 denotes a kinematic body with infinite mass.
    float Friction = 0.2f;
    float Restitution = 0.0f;
    Mathematics::Vector3 OutImpulseApplied{};
};

struct MpmDiagnostics
{
    std::size_t ParticleCount = 0u;
    std::size_t ActiveNodeCount = 0u;
    std::size_t FracturedParticleCount = 0u;
    float TotalMass = 0.0f;
    float KineticEnergy = 0.0f;
    float MaxSpeed = 0.0f;
    Mathematics::Vector3 TotalMomentum{};
    Mathematics::Vector3 CenterOfMass{};
};

using MpmYieldCallback = std::function<void(MpmParticle& particle,
                                            const MpmConstitutiveParams& params,
                                            Mathematics::Vector3& inOutSingularValues)>;

using MpmGridImpulseHook = std::function<void(const Mathematics::Vector3& nodePosition,
                                              const Mathematics::Vector3& nodeVelocity,
                                              float nodeMass,
                                              Mathematics::Vector3& outImpulse)>;

/// Single-threaded unified Moving Least Squares Material Point Method (MLS-MPM) continuum solver
/// using quadratic B-spline P2G/G2P transfers, APIC affine velocity matrices, fixed-corotated
/// hyperelasticity, pluggable constitutive yield models, brittle fracture emission, and rigid/cloth
/// impulse-exchange hooks.
class MlsMpmSolver
{
public:
    explicit MlsMpmSolver(const MpmSolverParameters& params = {});

    void Configure(const MpmSolverParameters& params);
    const MpmSolverParameters& GetParameters() const { return m_Params; }

    std::uint32_t RegisterMaterial(const MpmConstitutiveParams& material);
    void SetMaterial(std::uint32_t materialId, const MpmConstitutiveParams& material);
    const MpmConstitutiveParams& GetMaterial(std::uint32_t materialId) const;

    void SetCustomYieldModel(MpmYieldCallback callback);
    void SetGridImpulseHook(MpmGridImpulseHook hook);

    void ClearParticles();
    std::uint32_t AddParticle(const MpmParticle& particle);
    void InitializeBlock(const Mathematics::Vector3& blockMin,
                         const Mathematics::Vector3& blockMax,
                         int particlesPerCellAxis = 2,
                         float density = 1000.0f,
                         std::uint32_t materialId = 0u,
                         const Mathematics::Vector3& initialVelocity = Mathematics::Vector3{});

    /// Queues an external impulse (from a coupled rigid body or cloth vertex) distributed over
    /// the surrounding quadratic B-spline grid stencil during the next grid update.
    void QueueExternalImpulse(const Mathematics::Vector3& worldPosition,
                              const Mathematics::Vector3& impulse);

    /// Advances the continuum by one step: P2G -> grid update/coupling -> G2P/constitutive yield.
    void Step(float dt, std::span<MpmCoupledBody> coupledBodies = {});

    /// Individual pipeline stages exposed for diagnostics and targeted verification.
    void ParticleToGrid(float dt);
    void UpdateGrid(float dt, std::span<MpmCoupledBody> coupledBodies = {});
    void GridToParticle(float dt);

    const std::vector<MpmParticle>& GetParticles() const { return m_Particles; }
    std::vector<MpmParticle>& GetMutableParticles() { return m_Particles; }

    const std::vector<MpmFractureEvent>& GetFractureEvents() const { return m_FractureEvents; }
    std::vector<MpmFractureEvent> ConsumeFractureEvents();

    MpmDiagnostics ComputeDiagnostics() const;

    /// Proper-rotation SVD: matrix = U * diag(singularValues) * V^T with det(U) = det(V) = +1.
    static bool ComputePolarSvd(const Mathematics::Matrix3x3& matrix,
                                Mathematics::Matrix3x3& outU,
                                Mathematics::Vector3& outSingularValues,
                                Mathematics::Matrix3x3& outV);

    /// Evaluates symmetric fixed-corotated Kirchhoff stress tau = P * F^T from an SVD factor.
    static Mathematics::Matrix3x3 EvaluateKirchhoffStress(const MpmConstitutiveParams& params,
                                                          const Mathematics::Matrix3x3& uMatrix,
                                                          const Mathematics::Vector3& singularValues,
                                                          float plasticDeterminant = 1.0f);

private:
    struct GridNode
    {
        Mathematics::Vector3 Momentum{};
        float Mass = 0.0f;
    };

    struct PendingImpulse
    {
        Mathematics::Vector3 WorldPosition{};
        Mathematics::Vector3 Impulse{};
    };

    std::size_t NodeIndex(int cellX, int cellY, int cellZ) const;
    Mathematics::Vector3 NodePosition(int cellX, int cellY, int cellZ) const;
    void ResetGrid();
    void ApplyBoundaryConditions(int cellX, int cellY, int cellZ, Mathematics::Vector3& velocity) const;
    void ApplyCoupledBodiesToNode(const Mathematics::Vector3& nodePos,
                                  float nodeMass,
                                  Mathematics::Vector3& velocity,
                                  std::span<MpmCoupledBody> coupledBodies) const;
    void ApplyConstitutiveYield(MpmParticle& particle,
                                const MpmConstitutiveParams& params,
                                std::size_t particleIndex);
    void ClampParticlePosition(Mathematics::Vector3& position, Mathematics::Vector3& velocity) const;

    MpmSolverParameters m_Params{};
    std::vector<MpmConstitutiveParams> m_Materials;
    std::vector<MpmParticle> m_Particles;
    std::vector<GridNode> m_Grid;
    std::vector<PendingImpulse> m_PendingImpulses;
    std::vector<MpmFractureEvent> m_FractureEvents;
    MpmYieldCallback m_CustomYieldModel;
    MpmGridImpulseHook m_GridImpulseHook;
    std::uint32_t m_NextParticleId = 1u;
    std::size_t m_ActiveNodeCount = 0u;
};

} // namespace GameEngine::FluidPhysics
