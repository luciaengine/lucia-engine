// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT
// Free-form deformation (FFD) lattice cage solver and presets adapted from Arakuma-Studio/JasperEngine.

#include "Lattice/Lattice.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Lattice
{
namespace
{

float32 Bernstein(int32 i, int32 n, float32 t)
{
    if (n <= 0)
        return 1.0f;
    // Binomial coefficient C(n, i)
    float32 binom = 1.0f;
    for (int32 k = 1; k <= i; ++k)
        binom = binom * static_cast<float32>(n - k + 1) / static_cast<float32>(k);
    return binom * std::pow(t, static_cast<float32>(i)) * std::pow(1.0f - t, static_cast<float32>(n - i));
}

} // namespace

LatticeCage::LatticeCage(int32 resX,
                         int32 resY,
                         int32 resZ,
                         const Mathematics::Vector3& boundsMin,
                         const Mathematics::Vector3& boundsMax)
    : m_ResX(std::max(2, resX))
    , m_ResY(std::max(2, resY))
    , m_ResZ(std::max(2, resZ))
    , m_BoundsMin(boundsMin)
    , m_BoundsMax(boundsMax)
{
    const size_t total = static_cast<size_t>(m_ResX) * m_ResY * m_ResZ;
    m_RestPoints.resize(total);
    for (int32 z = 0; z < m_ResZ; ++z)
    {
        const float32 fz = static_cast<float32>(z) / static_cast<float32>(m_ResZ - 1);
        for (int32 y = 0; y < m_ResY; ++y)
        {
            const float32 fy = static_cast<float32>(y) / static_cast<float32>(m_ResY - 1);
            for (int32 x = 0; x < m_ResX; ++x)
            {
                const float32 fx = static_cast<float32>(x) / static_cast<float32>(m_ResX - 1);
                m_RestPoints[Index(x, y, z)] = Mathematics::Vector3(
                    m_BoundsMin.x + (m_BoundsMax.x - m_BoundsMin.x) * fx,
                    m_BoundsMin.y + (m_BoundsMax.y - m_BoundsMin.y) * fy,
                    m_BoundsMin.z + (m_BoundsMax.z - m_BoundsMin.z) * fz);
            }
        }
    }
    ResetToRest();
}

size_t LatticeCage::Index(int32 x, int32 y, int32 z) const
{
    return (static_cast<size_t>(z) * m_ResY + y) * m_ResX + x;
}

void LatticeCage::ResetToRest()
{
    m_TargetPoints = m_RestPoints;
    m_CurrentPoints = m_RestPoints;
    m_Velocities.assign(m_RestPoints.size(), Mathematics::Vector3{});
}

Mathematics::Vector3 LatticeCage::GetControlPoint(int32 x, int32 y, int32 z) const
{
    return m_CurrentPoints[Index(std::clamp(x, 0, m_ResX - 1),
                                 std::clamp(y, 0, m_ResY - 1),
                                 std::clamp(z, 0, m_ResZ - 1))];
}

void LatticeCage::SetControlPoint(int32 x, int32 y, int32 z, const Mathematics::Vector3& worldPos)
{
    const size_t idx = Index(std::clamp(x, 0, m_ResX - 1),
                             std::clamp(y, 0, m_ResY - 1),
                             std::clamp(z, 0, m_ResZ - 1));
    m_TargetPoints[idx] = worldPos;
    m_CurrentPoints[idx] = worldPos;
}

void LatticeCage::ApplyPreset(LatticePreset preset, float32 amount)
{
    ResetToRest();
    if (preset == LatticePreset::Identity)
        return;

    const Mathematics::Vector3 center = (m_BoundsMin + m_BoundsMax) * 0.5f;
    for (int32 z = 0; z < m_ResZ; ++z)
    {
        for (int32 y = 0; y < m_ResY; ++y)
        {
            const float32 fy = static_cast<float32>(y) / static_cast<float32>(m_ResY - 1);
            for (int32 x = 0; x < m_ResX; ++x)
            {
                const size_t idx = Index(x, y, z);
                Mathematics::Vector3 p = m_RestPoints[idx];
                const float32 relX = p.x - center.x;
                const float32 relZ = p.z - center.z;

                switch (preset)
                {
                    case LatticePreset::Bend:
                        p.x += (fy * fy) * amount * 0.75f;
                        break;
                    case LatticePreset::Twist:
                    {
                        const float32 ang = (fy - 0.5f) * amount * 1.5707963f;
                        const float32 c = std::cos(ang);
                        const float32 s = std::sin(ang);
                        p.x = center.x + relX * c - relZ * s;
                        p.z = center.z + relX * s + relZ * c;
                        break;
                    }
                    case LatticePreset::Taper:
                    {
                        const float32 scale = std::max(0.1f, 1.0f - fy * amount * 0.6f);
                        p.x = center.x + relX * scale;
                        p.z = center.z + relZ * scale;
                        break;
                    }
                    case LatticePreset::SquashStretch:
                    {
                        const float32 stretch = 1.0f + amount * 0.4f;
                        const float32 invSqrt = 1.0f / std::sqrt(std::max(0.2f, stretch));
                        p.y = center.y + (p.y - center.y) * stretch;
                        p.x = center.x + relX * invSqrt;
                        p.z = center.z + relZ * invSqrt;
                        break;
                    }
                    case LatticePreset::Wave:
                        p.x += std::sin(fy * 6.2831853f) * amount * 0.25f;
                        break;
                    case LatticePreset::Identity:
                        break;
                }
                m_TargetPoints[idx] = p;
                m_CurrentPoints[idx] = p;
            }
        }
    }
}

Mathematics::Vector3 LatticeCage::EvaluateNormalized(float32 u, float32 v, float32 w) const
{
    const float32 cu = std::clamp(u, 0.0f, 1.0f);
    const float32 cv = std::clamp(v, 0.0f, 1.0f);
    const float32 cw = std::clamp(w, 0.0f, 1.0f);

    Mathematics::Vector3 sum{};
    for (int32 z = 0; z < m_ResZ; ++z)
    {
        const float32 bz = Bernstein(z, m_ResZ - 1, cw);
        for (int32 y = 0; y < m_ResY; ++y)
        {
            const float32 by = Bernstein(y, m_ResY - 1, cv);
            for (int32 x = 0; x < m_ResX; ++x)
            {
                const float32 bx = Bernstein(x, m_ResX - 1, cu);
                sum = sum + m_CurrentPoints[Index(x, y, z)] * (bx * by * bz);
            }
        }
    }
    return sum;
}

Mathematics::Vector3 LatticeCage::EvaluatePosition(const Mathematics::Vector3& restPos) const
{
    const float32 sx = std::max(1e-5f, m_BoundsMax.x - m_BoundsMin.x);
    const float32 sy = std::max(1e-5f, m_BoundsMax.y - m_BoundsMin.y);
    const float32 sz = std::max(1e-5f, m_BoundsMax.z - m_BoundsMin.z);
    return EvaluateNormalized((restPos.x - m_BoundsMin.x) / sx,
                              (restPos.y - m_BoundsMin.y) / sy,
                              (restPos.z - m_BoundsMin.z) / sz);
}

LatticeVertex LatticeCage::EvaluateVertex(const LatticeVertex& restVertex) const
{
    const float32 sx = std::max(1e-5f, m_BoundsMax.x - m_BoundsMin.x);
    const float32 sy = std::max(1e-5f, m_BoundsMax.y - m_BoundsMin.y);
    const float32 sz = std::max(1e-5f, m_BoundsMax.z - m_BoundsMin.z);
    const float32 u = std::clamp((restVertex.Position.x - m_BoundsMin.x) / sx, 0.0f, 1.0f);
    const float32 v = std::clamp((restVertex.Position.y - m_BoundsMin.y) / sy, 0.0f, 1.0f);
    const float32 w = std::clamp((restVertex.Position.z - m_BoundsMin.z) / sz, 0.0f, 1.0f);

    const Mathematics::Vector3 p0 = EvaluateNormalized(u, v, w);
    constexpr float32 kEps = 1e-3f;
    const float32 uLo = std::max(0.0f, u - kEps), uHi = std::min(1.0f, u + kEps);
    const float32 vLo = std::max(0.0f, v - kEps), vHi = std::min(1.0f, v + kEps);
    const float32 wLo = std::max(0.0f, w - kEps), wHi = std::min(1.0f, w + kEps);
    const Mathematics::Vector3 dU = (EvaluateNormalized(uHi, v, w) - EvaluateNormalized(uLo, v, w)) * (1.0f / std::max(1e-6f, (uHi - uLo) * sx));
    const Mathematics::Vector3 dV = (EvaluateNormalized(u, vHi, w) - EvaluateNormalized(u, vLo, w)) * (1.0f / std::max(1e-6f, (vHi - vLo) * sy));
    const Mathematics::Vector3 dW = (EvaluateNormalized(u, v, wHi) - EvaluateNormalized(u, v, wLo)) * (1.0f / std::max(1e-6f, (wHi - wLo) * sz));

    const glm::mat3 J(
        glm::vec3(dU.x, dU.y, dU.z),
        glm::vec3(dV.x, dV.y, dV.z),
        glm::vec3(dW.x, dW.y, dW.z));
    const float32 det = glm::determinant(J);
    Mathematics::Vector3 outN = restVertex.Normal;
    if (std::fabs(det) > 1e-7f)
    {
        const glm::mat3 invT = glm::transpose(glm::inverse(J));
        const glm::vec3 n = invT * glm::vec3(restVertex.Normal.x, restVertex.Normal.y, restVertex.Normal.z);
        outN = Mathematics::Vector3(n.x, n.y, n.z).NormalizeOr(restVertex.Normal);
    }
    return LatticeVertex{p0, outN};
}

void LatticeCage::StepJiggle(float32 deltaSeconds, float32 stiffness, float32 damping)
{
    const float32 dt = std::clamp(deltaSeconds, 0.0f, 0.05f);
    for (size_t i = 0; i < m_CurrentPoints.size(); ++i)
    {
        const Mathematics::Vector3 disp = m_TargetPoints[i] - m_CurrentPoints[i];
        const Mathematics::Vector3 accel = disp * stiffness - m_Velocities[i] * damping;
        m_Velocities[i] = m_Velocities[i] + accel * dt;
        m_CurrentPoints[i] = m_CurrentPoints[i] + m_Velocities[i] * dt;
    }
}

std::vector<LatticeVertex> LatticeCage::BakeMesh(const std::vector<LatticeVertex>& restVertices) const
{
    std::vector<LatticeVertex> out;
    out.reserve(restVertices.size());
    for (const auto& v : restVertices)
        out.push_back(EvaluateVertex(v));
    return out;
}

} // namespace GameEngine::Lattice
