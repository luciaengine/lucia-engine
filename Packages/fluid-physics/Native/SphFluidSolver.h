#pragma once

#include "Mathematics/Vector3.h"

#include <cstdint>
#include <vector>

namespace GameEngine::FluidPhysics
{

struct SphParameters
{
    float SmoothingRadius = 0.2f;
    float RestDensity = 1000.0f;
    float ParticleMass = 1.0f;
    float PressureStiffness = 3.0f;
    float Viscosity = 0.18f;
    float SurfaceTension = 0.0728f;
    float SurfaceTensionThreshold = 7.0f;
    float BoundaryRestitution = 0.25f;
    float BoundaryFriction = 0.08f;
    float MaxSpeed = 20.0f;
    float MaxAcceleration = 250.0f;
    bool AllowNegativePressure = false;
    Mathematics::Vector3 Gravity{0.0f, -9.81f, 0.0f};
    Mathematics::Vector3 BoundsMin{-1.0f, 0.0f, -1.0f};
    Mathematics::Vector3 BoundsMax{1.0f, 2.0f, 1.0f};
};

struct SphParticle
{
    Mathematics::Vector3 Position{};
    Mathematics::Vector3 Velocity{};
    Mathematics::Vector3 Acceleration{};
    float Density = 0.0f;
    float Pressure = 0.0f;
    float ColorLaplacian = 0.0f;
    Mathematics::Vector3 SurfaceNormal{};
};

struct SphDiagnostics
{
    std::size_t ParticleCount = 0;
    float AverageDensity = 0.0f;
    float MaxDensity = 0.0f;
    float KineticEnergy = 0.0f;
    float MaxSpeed = 0.0f;
    std::size_t OutOfBoundsCount = 0;
    Mathematics::Vector3 CenterOfMass{};
};

// Compact zero-allocation-per-step spatial-hash Smoothed Particle Hydrodynamics solver.
// Implements poly6 density, spiky pressure gradient, viscosity Laplacian, color-field
// surface tension, and axis-aligned bounding-box containment.
class SphFluidSolver
{
public:
    explicit SphFluidSolver(const SphParameters& params = {});

    void SetParameters(const SphParameters& params);
    const SphParameters& GetParameters() const { return m_Params; }

    void Clear();
    void Reserve(std::size_t capacity);
    void AddParticle(const Mathematics::Vector3& position,
                     const Mathematics::Vector3& velocity = Mathematics::Vector3{});

    // Seeds a regular lattice block of fluid particles and sets ParticleMass to match
    // RestDensity * spacing^3 when adjustMassToSpacing is true.
    void InitializeBlock(const Mathematics::Vector3& blockMin,
                         const Mathematics::Vector3& blockMax,
                         float spacing,
                         bool adjustMassToSpacing = true);

    void Step(float dt);
    void StepSubsteps(float dt, int substeps);

    // Evaluates densities and pressures using the spatial hash without advancing positions.
    void RecomputeDensities();

    // Evaluates full SPH forces (pressure, viscosity, surface tension, gravity) at current state.
    void RecomputeForces();

    // Brute-force O(N^2) density reference for validation against the spatial hash.
    std::vector<float> ComputeDensitiesBruteForce() const;

    const std::vector<SphParticle>& GetParticles() const { return m_Particles; }
    std::vector<SphParticle>& GetMutableParticles() { return m_Particles; }
    std::size_t GetParticleCount() const { return m_Particles.size(); }

    SphDiagnostics ComputeDiagnostics() const;

private:
    struct Int3
    {
        int x = 0;
        int y = 0;
        int z = 0;
    };

    void UpdateKernelConstants();
    void RebuildSpatialHash();
    void ComputeDensitiesHashed();
    void ComputeForcesHashed();
    void IntegrateAndEnforceBounds(float dt);

    Int3 PositionToCell(const Mathematics::Vector3& p) const;
    std::uint32_t HashCell(int cx, int cy, int cz) const;

    SphParameters m_Params{};
    std::vector<SphParticle> m_Particles;

    // Precomputed kernel coefficients derived from SmoothingRadius.
    float m_H = 0.2f;
    float m_InvH = 5.0f;
    float m_HSquared = 0.04f;
    float m_Poly6Coeff = 0.0f;
    float m_Poly6GradCoeff = 0.0f;
    float m_Poly6LapCoeff = 0.0f;
    float m_SpikyGradCoeff = 0.0f;
    float m_ViscLapCoeff = 0.0f;

    // Flat counting-sort spatial hash buffers (reused across steps).
    std::uint32_t m_HashTableSize = 0;
    std::vector<std::uint32_t> m_CellCounts;
    std::vector<std::uint32_t> m_CellOffsets;
    std::vector<std::uint32_t> m_CellCursors;
    std::vector<std::uint32_t> m_ParticleBuckets;
    std::vector<std::uint32_t> m_SortedIndices;
};

} // namespace GameEngine::FluidPhysics
