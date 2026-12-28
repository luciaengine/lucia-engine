#pragma once

#include "Mathematics/Matrix3x3.h"
#include "Mathematics/Vector3.h"
#include "SdfAndProcgeoTypes.h"
#include "SdfScene.h"

#include <cstdint>

namespace GameEngine::SdfAndProcgeo
{

struct QefSolveResult
{
    Mathematics::Vector3 Position = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
    float Residual = 0.0f;
    bool Clamped = false;
    std::uint32_t SampleCount = 0;
};

// Accumulates plane constraints (Hermite positions and unit normals) and solves
// the Tikhonov-regularized quadratic error function via symmetric 3x3 Jacobi eigendecomposition.
class QefAccumulator
{
public:
    void Reset();
    void AddSample(const Mathematics::Vector3& position, const Mathematics::Vector3& normal);
    std::uint32_t GetSampleCount() const noexcept { return m_SampleCount; }

    QefSolveResult Solve(const Mathematics::Vector3& cellMin,
                         const Mathematics::Vector3& cellMax,
                         float regularization = 0.02f,
                         bool clampToCellBounds = true) const;

private:
    Mathematics::Matrix3x3 m_AtA = Mathematics::Matrix3x3(glm::mat3(0.0f));
    Mathematics::Vector3 m_AtB = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
    Mathematics::Vector3 m_MassSum = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
    float m_Btb = 0.0f;
    std::uint32_t m_SampleCount = 0;
};

struct DualContourSettings
{
    Bounds3D Bounds{
        Mathematics::Vector3(-2.0f, -2.0f, -2.0f),
        Mathematics::Vector3(2.0f, 2.0f, 2.0f),
        true};
    std::uint32_t Resolution = 24;
    float QefRegularization = 0.02f;
    bool ClampToCellBounds = true;
    std::uint32_t RootFindIterations = 6;
    float NormalEpsilon = 1.0e-3f;
    bool DropDegenerateTriangles = true;
    float DegenerateAreaEpsilon = 1.0e-12f;

    void Sanitize();
};

struct DualContourStats
{
    std::uint32_t ActiveCells = 0;
    std::uint32_t ClampedVertices = 0;
    std::uint32_t EmittedQuads = 0;
    std::uint32_t DroppedDegenerateTriangles = 0;
    std::uint32_t DroppedZeroQuads = 0;
};

struct DualContourResult
{
    TriangleMeshData Mesh;
    EdgeTopologyStats Topology;
    DualContourStats Stats;
};

// Extracts a sharp-feature triangle mesh from a finalized SDF program using Hermite QEF dual contouring.
DualContourResult ExtractDualContourMesh(const SdfProgram& program,
                                         const DualContourSettings& settings = {});

} // namespace GameEngine::SdfAndProcgeo
