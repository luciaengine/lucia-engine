#pragma once

#include "Mathematics/Vector3.h"

#include <cstdint>
#include <vector>

namespace GameEngine::FluidPhysics
{

enum class FlipCellType : std::uint8_t
{
    Air = 0,
    Fluid = 1,
    Solid = 2,
};

struct FlipParameters
{
    int Nx = 16;
    int Ny = 16;
    int Nz = 16; // Set Nz = 1 for true 2D mode on the XY plane.
    float CellSize = 0.1f;
    float FluidDensity = 1000.0f;
    float FlipRatio = 0.9f; // 0.0 = pure PIC, 1.0 = pure FLIP
    int PressureIterations = 40;
    float OverRelaxation = 1.7f;
    float ParticleMass = 1.0f;
    Mathematics::Vector3 Origin{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 Gravity{0.0f, -9.81f, 0.0f};
};

struct FlipParticle
{
    Mathematics::Vector3 Position{};
    Mathematics::Vector3 Velocity{};
};

struct SurfaceVertex
{
    Mathematics::Vector3 Position{};
    Mathematics::Vector3 Normal{};
};

struct SurfaceMesh
{
    std::vector<SurfaceVertex> Vertices;
    std::vector<std::uint32_t> Indices;
};

struct FlipDiagnostics
{
    std::size_t ParticleCount = 0;
    std::size_t FluidCellCount = 0;
    float TotalMass = 0.0f;
    float MaxDivergence = 0.0f;
    float RmsDivergence = 0.0f;
    Mathematics::Vector3 AverageVelocity{};
    Mathematics::Vector3 CenterOfMass{};
};

// Hybrid FLIP/PIC staggered MAC-grid fluid solver supporting both 2D (Nz == 1) and 3D modes,
// Red-Black Gauss-Seidel/SOR incompressible pressure projection, scalar density extraction,
// and clean-room 6-tetrahedra-per-voxel marching iso-surface mesh extraction.
class FlipGridSolver
{
public:
    explicit FlipGridSolver(const FlipParameters& params = {});

    void Configure(const FlipParameters& params);
    const FlipParameters& GetParameters() const { return m_Params; }

    void ClearParticles();
    void AddParticle(const Mathematics::Vector3& position,
                     const Mathematics::Vector3& velocity = Mathematics::Vector3{});
    void InitializeBlock(const Mathematics::Vector3& blockMin,
                         const Mathematics::Vector3& blockMax,
                         int particlesPerCellAxis = 2);

    // Full hybrid FLIP/PIC step: P2G -> gravity/boundaries -> pressure projection -> G2P -> advect.
    void Step(float dt);

    // Individual pipeline stages (exposed for diagnostics and targeted verification).
    void TransferParticlesToGrid();
    void ApplyExternalForces(float dt);
    void EnforceBoundaryVelocities();
    void ProjectPressure(float dt);
    void TransferGridToParticles();
    void AdvectParticles(float dt);

    // Direct velocity initialization helpers on the MAC grid (useful for divergence projection tests).
    void SetFaceVelocity(int axis, int i, int j, int k, float value);
    float GetFaceVelocity(int axis, int i, int j, int k) const;
    void SetCellSolid(int i, int j, int k, bool isSolid);
    FlipCellType GetCellType(int i, int j, int k) const;

    // Scalar density field extractor (normalized particle mass per cell, smoothed).
    void ExtractScalarDensityField(std::vector<float>& outDensity, int smoothingPasses = 1) const;
    float SampleDensity(const Mathematics::Vector3& worldPos) const;

    // Clean-room tetrahedral marching iso-surface extractor from the scalar density field.
    void ExtractIsoSurfaceMesh(float isoLevel, SurfaceMesh& outMesh) const;

    const std::vector<FlipParticle>& GetParticles() const { return m_Particles; }
    std::vector<FlipParticle>& GetMutableParticles() { return m_Particles; }

    float ComputeDivergence(int i, int j, int k) const;
    FlipDiagnostics ComputeDiagnostics() const;

private:
    std::size_t CellIndex(int i, int j, int k) const;
    std::size_t UIndex(int i, int j, int k) const;
    std::size_t VIndex(int i, int j, int k) const;
    std::size_t WIndex(int i, int j, int k) const;

    bool Is2D() const { return m_Params.Nz == 1; }
    bool IsInsideDomain(int i, int j, int k) const;
    bool IsSolidCell(int i, int j, int k) const;

    float SampleFaceComponent(const std::vector<float>& field, int axis,
                              const Mathematics::Vector3& worldPos) const;
    void ClampParticleToDomain(FlipParticle& particle) const;
    void UpdateDensityFromParticles();
    Mathematics::Vector3 SampleDensityGradient(const Mathematics::Vector3& worldPos) const;

    FlipParameters m_Params{};
    std::vector<FlipParticle> m_Particles;

    // Staggered MAC velocities and weight accumulators.
    std::vector<float> m_U;
    std::vector<float> m_V;
    std::vector<float> m_W;
    std::vector<float> m_UPrev;
    std::vector<float> m_VPrev;
    std::vector<float> m_WPrev;
    std::vector<float> m_UWeight;
    std::vector<float> m_VWeight;
    std::vector<float> m_WWeight;

    // Cell-centered quantities.
    std::vector<float> m_Pressure;
    std::vector<float> m_Divergence;
    std::vector<float> m_DensityField;
    std::vector<FlipCellType> m_CellType;
    std::vector<std::uint8_t> m_StaticSolid;
};

} // namespace GameEngine::FluidPhysics
