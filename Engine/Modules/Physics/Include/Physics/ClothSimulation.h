#pragma once

#include "Physics/PhysicsTypes.h"

#include <span>
#include <vector>

namespace GameEngine::Physics
{

struct ClothSettings
{
    uint32 cols = 8;
    uint32 rows = 8;
    float32 width = 1.0f;
    float32 height = 1.0f;
    float32 structuralCompliance = 1.0e-5f;
    float32 shearCompliance = 1.0e-4f;
    float32 bendCompliance = 1.0e-3f;
    float32 damping = 0.02f;
    float32 aerodynamicDrag = 0.5f;
    uint32 substeps = 4;
};

struct ClothSphereCollider
{
    Vector3 center{};
    float32 radius = 0.5f;
};

/// Lightweight XPBD cloth solver for flags, sails, curtains, and capes with aerodynamic wind coupling.
class ClothMesh
{
public:
    void InitializeGrid(const ClothSettings& settings, const Vector3& origin = Vector3{});

    void PinVertex(uint32 index, bool pinned);
    void SetPinnedPosition(uint32 index, const Vector3& position);

    void Step(float32 deltaTime,
              const Vector3& gravity,
              const Vector3& windVelocity,
              std::span<const ClothSphereCollider> spheres = {});

    void RecomputeNormals();

    uint32 VertexCount() const { return static_cast<uint32>(m_Positions.size()); }
    const std::vector<Vector3>& GetPositions() const { return m_Positions; }
    const std::vector<Vector3>& GetNormals() const { return m_Normals; }
    const std::vector<uint32>& GetIndices() const { return m_Indices; }

private:
    struct DistanceConstraint
    {
        uint32 a = 0;
        uint32 b = 0;
        float32 restLength = 0.0f;
        float32 compliance = 0.0f;
    };

    void AddDistanceConstraint(uint32 a, uint32 b, float32 compliance);
    void SolveDistanceConstraints(float32 substepDt);

    std::vector<Vector3> m_Positions;
    std::vector<Vector3> m_PrevPositions;
    std::vector<Vector3> m_Normals;
    std::vector<float32> m_InverseMasses;
    std::vector<uint32> m_Indices;
    std::vector<DistanceConstraint> m_Constraints;
    float32 m_Damping = 0.02f;
    float32 m_AerodynamicDrag = 0.5f;
    uint32 m_Substeps = 4;
};

} // namespace GameEngine::Physics
