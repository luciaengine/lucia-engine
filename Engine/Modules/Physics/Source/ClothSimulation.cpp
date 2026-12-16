#include "Physics/ClothSimulation.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Physics
{

void ClothMesh::InitializeGrid(const ClothSettings& settings, const Vector3& origin)
{
    m_Positions.clear();
    m_PrevPositions.clear();
    m_Normals.clear();
    m_InverseMasses.clear();
    m_Indices.clear();
    m_Constraints.clear();

    const uint32 cols = std::max(settings.cols, 2u);
    const uint32 rows = std::max(settings.rows, 2u);
    const float32 width = std::max(settings.width, 1.0e-3f);
    const float32 height = std::max(settings.height, 1.0e-3f);
    m_Damping = Math::Clamp01(settings.damping);
    m_AerodynamicDrag = std::max(settings.aerodynamicDrag, 0.0f);
    m_Substeps = std::max(settings.substeps, 1u);

    const uint32 vertexCount = cols * rows;
    m_Positions.resize(vertexCount);
    m_PrevPositions.resize(vertexCount);
    m_Normals.assign(vertexCount, Vector3{0.0f, 0.0f, 1.0f});
    m_InverseMasses.assign(vertexCount, 1.0f);

    const float32 dx = width / static_cast<float32>(cols - 1u);
    const float32 dy = height / static_cast<float32>(rows - 1u);

    for (uint32 r = 0; r < rows; ++r)
    {
        for (uint32 c = 0; c < cols; ++c)
        {
            const uint32 idx = r * cols + c;
            const Vector3 p = origin + Vector3{static_cast<float32>(c) * dx, -static_cast<float32>(r) * dy, 0.0f};
            m_Positions[idx] = p;
            m_PrevPositions[idx] = p;
        }
    }

    for (uint32 r = 0; r + 1u < rows; ++r)
    {
        for (uint32 c = 0; c + 1u < cols; ++c)
        {
            const uint32 i00 = r * cols + c;
            const uint32 i10 = r * cols + (c + 1u);
            const uint32 i01 = (r + 1u) * cols + c;
            const uint32 i11 = (r + 1u) * cols + (c + 1u);

            m_Indices.push_back(i00);
            m_Indices.push_back(i10);
            m_Indices.push_back(i11);

            m_Indices.push_back(i00);
            m_Indices.push_back(i11);
            m_Indices.push_back(i01);
        }
    }

    for (uint32 r = 0; r < rows; ++r)
    {
        for (uint32 c = 0; c < cols; ++c)
        {
            const uint32 idx = r * cols + c;
            if (c + 1u < cols)
                AddDistanceConstraint(idx, idx + 1u, settings.structuralCompliance);
            if (r + 1u < rows)
                AddDistanceConstraint(idx, idx + cols, settings.structuralCompliance);
            if (c + 1u < cols && r + 1u < rows)
            {
                AddDistanceConstraint(idx, idx + cols + 1u, settings.shearCompliance);
                AddDistanceConstraint(idx + 1u, idx + cols, settings.shearCompliance);
            }
            if (c + 2u < cols)
                AddDistanceConstraint(idx, idx + 2u, settings.bendCompliance);
            if (r + 2u < rows)
                AddDistanceConstraint(idx, idx + 2u * cols, settings.bendCompliance);
        }
    }

    RecomputeNormals();
}

void ClothMesh::AddDistanceConstraint(uint32 a, uint32 b, float32 compliance)
{
    const float32 restLength = (m_Positions[b] - m_Positions[a]).Length();
    if (restLength > 1.0e-6f)
        m_Constraints.push_back(DistanceConstraint{a, b, restLength, std::max(compliance, 0.0f)});
}

void ClothMesh::PinVertex(uint32 index, bool pinned)
{
    if (index >= m_InverseMasses.size())
        return;
    m_InverseMasses[index] = pinned ? 0.0f : 1.0f;
}

void ClothMesh::SetPinnedPosition(uint32 index, const Vector3& position)
{
    if (index >= m_Positions.size())
        return;
    m_Positions[index] = position;
    m_PrevPositions[index] = position;
}

void ClothMesh::Step(float32 deltaTime,
                     const Vector3& gravity,
                     const Vector3& windVelocity,
                     std::span<const ClothSphereCollider> spheres)
{
    if (!(deltaTime > 0.0f) || m_Positions.empty())
        return;

    RecomputeNormals();

    const float32 sdt = deltaTime / static_cast<float32>(m_Substeps);
    const float32 velocityScale = std::max(0.0f, 1.0f - m_Damping);

    for (uint32 step = 0; step < m_Substeps; ++step)
    {
        for (size_t i = 0; i < m_Positions.size(); ++i)
        {
            if (m_InverseMasses[i] <= 0.0f)
                continue;

            const Vector3 velocity = (m_Positions[i] - m_PrevPositions[i]) * (1.0f / sdt);
            const Vector3 relWind = windVelocity - velocity;
            const Vector3 n = m_Normals[i];
            const float32 windProj = Vector3::Dot(relWind, n);
            const Vector3 aeroAccel = n * (windProj * m_AerodynamicDrag) + relWind * (0.25f * m_AerodynamicDrag);
            const Vector3 accel = gravity + aeroAccel;

            const Vector3 nextPos =
                m_Positions[i] + (m_Positions[i] - m_PrevPositions[i]) * velocityScale + accel * (sdt * sdt);
            m_PrevPositions[i] = m_Positions[i];
            m_Positions[i] = nextPos;
        }

        SolveDistanceConstraints(sdt);

        for (const ClothSphereCollider& sphere : spheres)
        {
            const float32 r = sphere.radius;
            if (!(r > 0.0f))
                continue;
            const float32 rSq = r * r;
            for (size_t i = 0; i < m_Positions.size(); ++i)
            {
                if (m_InverseMasses[i] <= 0.0f)
                    continue;
                const Vector3 delta = m_Positions[i] - sphere.center;
                const float32 distSq = delta.LengthSquared();
                if (distSq < rSq)
                {
                    const float32 dist = std::sqrt(distSq);
                    const Vector3 pushDir = dist > 1.0e-6f ? (delta * (1.0f / dist)) : Vector3{0.0f, 1.0f, 0.0f};
                    m_Positions[i] = sphere.center + pushDir * r;
                }
            }
        }
    }

    RecomputeNormals();
}

void ClothMesh::SolveDistanceConstraints(float32 substepDt)
{
    const float32 invDtSq = 1.0f / std::max(substepDt * substepDt, 1.0e-12f);
    for (const DistanceConstraint& c : m_Constraints)
    {
        const float32 wA = m_InverseMasses[c.a];
        const float32 wB = m_InverseMasses[c.b];
        const float32 wSum = wA + wB;
        if (wSum <= 0.0f)
            continue;

        const Vector3 delta = m_Positions[c.b] - m_Positions[c.a];
        const float32 len = delta.Length();
        if (len <= 1.0e-6f)
            continue;

        const float32 error = len - c.restLength;
        const float32 alpha = c.compliance * invDtSq;
        const float32 lambda = -error / (wSum + alpha);
        const Vector3 corr = delta * (lambda / len);

        if (wA > 0.0f)
            m_Positions[c.a] = m_Positions[c.a] - corr * wA;
        if (wB > 0.0f)
            m_Positions[c.b] = m_Positions[c.b] + corr * wB;
    }
}

void ClothMesh::RecomputeNormals()
{
    std::fill(m_Normals.begin(), m_Normals.end(), Vector3{0.0f, 0.0f, 0.0f});
    for (size_t i = 0; i + 2 < m_Indices.size(); i += 3)
    {
        const uint32 i0 = m_Indices[i];
        const uint32 i1 = m_Indices[i + 1];
        const uint32 i2 = m_Indices[i + 2];
        const Vector3 e1 = m_Positions[i1] - m_Positions[i0];
        const Vector3 e2 = m_Positions[i2] - m_Positions[i0];
        const Vector3 fn = Vector3::Cross(e1, e2);
        m_Normals[i0] = m_Normals[i0] + fn;
        m_Normals[i1] = m_Normals[i1] + fn;
        m_Normals[i2] = m_Normals[i2] + fn;
    }
    for (Vector3& n : m_Normals)
        n = n.NormalizeOr(Vector3{0.0f, 0.0f, 1.0f});
}

} // namespace GameEngine::Physics
