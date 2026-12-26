#include "FlipGridSolver.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace GameEngine::FluidPhysics
{
namespace
{

constexpr float kMinWeight = 1.0e-6f;
constexpr float kMinGradSq = 1.0e-12f;

// Six-tetrahedra decomposition of the unit cube [0,1]^3 sharing diagonal (0, 6).
// Corners: 0=(0,0,0), 1=(1,0,0), 2=(1,1,0), 3=(0,1,0),
//          4=(0,0,1), 5=(1,0,1), 6=(1,1,1), 7=(0,1,1).
constexpr std::array<std::array<int, 4>, 6> kCubeTetrahedra{{
    {0, 5, 1, 6},
    {0, 1, 2, 6},
    {0, 2, 3, 6},
    {0, 3, 7, 6},
    {0, 7, 4, 6},
    {0, 4, 5, 6},
}};

Mathematics::Vector3 LerpVec(const Mathematics::Vector3& a,
                             const Mathematics::Vector3& b,
                             float va,
                             float vb,
                             float isoLevel)
{
    const float denom = vb - va;
    if (std::abs(denom) < 1.0e-8f)
    {
        return (a + b) * 0.5f;
    }
    const float t = std::clamp((isoLevel - va) / denom, 0.0f, 1.0f);
    return a + (b - a) * t;
}

void EmitOrientedTriangle(SurfaceMesh& mesh,
                          const Mathematics::Vector3& p0,
                          const Mathematics::Vector3& p1,
                          const Mathematics::Vector3& p2,
                          const Mathematics::Vector3& n0,
                          const Mathematics::Vector3& n1,
                          const Mathematics::Vector3& n2)
{
    const Mathematics::Vector3 faceNormal = Mathematics::Vector3::Cross(p1 - p0, p2 - p0);
    const Mathematics::Vector3 avgGradNormal = n0 + n1 + n2;
    const std::uint32_t baseIndex = static_cast<std::uint32_t>(mesh.Vertices.size());

    if (Mathematics::Vector3::Dot(faceNormal, avgGradNormal) >= 0.0f)
    {
        mesh.Vertices.push_back({p0, n0});
        mesh.Vertices.push_back({p1, n1});
        mesh.Vertices.push_back({p2, n2});
    }
    else
    {
        mesh.Vertices.push_back({p0, n0});
        mesh.Vertices.push_back({p2, n2});
        mesh.Vertices.push_back({p1, n1});
    }
    mesh.Indices.push_back(baseIndex + 0u);
    mesh.Indices.push_back(baseIndex + 1u);
    mesh.Indices.push_back(baseIndex + 2u);
}

} // namespace

FlipGridSolver::FlipGridSolver(const FlipParameters& params)
{
    Configure(params);
}

void FlipGridSolver::Configure(const FlipParameters& params)
{
    m_Params = params;
    m_Params.Nx = std::max(m_Params.Nx, 2);
    m_Params.Ny = std::max(m_Params.Ny, 2);
    m_Params.Nz = std::max(m_Params.Nz, 1);
    m_Params.CellSize = std::max(m_Params.CellSize, 1.0e-4f);
    m_Params.FluidDensity = std::max(m_Params.FluidDensity, 1.0e-4f);
    m_Params.FlipRatio = std::clamp(m_Params.FlipRatio, 0.0f, 1.0f);
    m_Params.PressureIterations = std::max(m_Params.PressureIterations, 1);
    m_Params.OverRelaxation = std::clamp(m_Params.OverRelaxation, 1.0f, 1.95f);
    m_Params.ParticleMass = std::max(m_Params.ParticleMass, 1.0e-8f);

    const std::size_t nx = static_cast<std::size_t>(m_Params.Nx);
    const std::size_t ny = static_cast<std::size_t>(m_Params.Ny);
    const std::size_t nz = static_cast<std::size_t>(m_Params.Nz);

    const std::size_t cellCount = nx * ny * nz;
    const std::size_t uCount = (nx + 1u) * ny * nz;
    const std::size_t vCount = nx * (ny + 1u) * nz;
    const std::size_t wCount = nx * ny * (nz + 1u);

    m_U.assign(uCount, 0.0f);
    m_V.assign(vCount, 0.0f);
    m_W.assign(wCount, 0.0f);
    m_UPrev.assign(uCount, 0.0f);
    m_VPrev.assign(vCount, 0.0f);
    m_WPrev.assign(wCount, 0.0f);
    m_UWeight.assign(uCount, 0.0f);
    m_VWeight.assign(vCount, 0.0f);
    m_WWeight.assign(wCount, 0.0f);

    m_Pressure.assign(cellCount, 0.0f);
    m_Divergence.assign(cellCount, 0.0f);
    m_DensityField.assign(cellCount, 0.0f);
    m_CellType.assign(cellCount, FlipCellType::Air);
    m_StaticSolid.assign(cellCount, 0u);
}

std::size_t FlipGridSolver::CellIndex(int i, int j, int k) const
{
    return (static_cast<std::size_t>(k) * static_cast<std::size_t>(m_Params.Ny) +
            static_cast<std::size_t>(j)) *
               static_cast<std::size_t>(m_Params.Nx) +
           static_cast<std::size_t>(i);
}

std::size_t FlipGridSolver::UIndex(int i, int j, int k) const
{
    return (static_cast<std::size_t>(k) * static_cast<std::size_t>(m_Params.Ny) +
            static_cast<std::size_t>(j)) *
               static_cast<std::size_t>(m_Params.Nx + 1) +
           static_cast<std::size_t>(i);
}

std::size_t FlipGridSolver::VIndex(int i, int j, int k) const
{
    return (static_cast<std::size_t>(k) * static_cast<std::size_t>(m_Params.Ny + 1) +
            static_cast<std::size_t>(j)) *
               static_cast<std::size_t>(m_Params.Nx) +
           static_cast<std::size_t>(i);
}

std::size_t FlipGridSolver::WIndex(int i, int j, int k) const
{
    return (static_cast<std::size_t>(k) * static_cast<std::size_t>(m_Params.Ny) +
            static_cast<std::size_t>(j)) *
               static_cast<std::size_t>(m_Params.Nx) +
           static_cast<std::size_t>(i);
}

bool FlipGridSolver::IsInsideDomain(int i, int j, int k) const
{
    return i >= 0 && i < m_Params.Nx &&
           j >= 0 && j < m_Params.Ny &&
           k >= 0 && k < m_Params.Nz;
}

bool FlipGridSolver::IsSolidCell(int i, int j, int k) const
{
    if (!IsInsideDomain(i, j, k))
    {
        return true;
    }
    return m_StaticSolid[CellIndex(i, j, k)] != 0u;
}

void FlipGridSolver::ClearParticles()
{
    m_Particles.clear();
}

void FlipGridSolver::AddParticle(const Mathematics::Vector3& position,
                                 const Mathematics::Vector3& velocity)
{
    m_Particles.push_back({position, velocity});
}

void FlipGridSolver::InitializeBlock(const Mathematics::Vector3& blockMin,
                                     const Mathematics::Vector3& blockMax,
                                     int particlesPerCellAxis)
{
    ClearParticles();
    const int ppc = std::max(particlesPerCellAxis, 1);
    const float spacing = m_Params.CellSize / static_cast<float>(ppc);
    const float halfStep = spacing * 0.5f;

    const int zCount = Is2D() ? 1 : std::max(1, static_cast<int>(std::floor((blockMax.z - blockMin.z) / spacing)));
    const int yCount = std::max(1, static_cast<int>(std::floor((blockMax.y - blockMin.y) / spacing)));
    const int xCount = std::max(1, static_cast<int>(std::floor((blockMax.x - blockMin.x) / spacing)));

    const float fixedZ = Is2D()
                             ? m_Params.Origin.z + 0.5f * m_Params.CellSize
                             : blockMin.z + halfStep;

    for (int k = 0; k < zCount; ++k)
    {
        for (int j = 0; j < yCount; ++j)
        {
            for (int i = 0; i < xCount; ++i)
            {
                const float zPos = Is2D() ? fixedZ : (blockMin.z + halfStep + static_cast<float>(k) * spacing);
                const Mathematics::Vector3 pos{
                    blockMin.x + halfStep + static_cast<float>(i) * spacing,
                    blockMin.y + halfStep + static_cast<float>(j) * spacing,
                    zPos};
                AddParticle(pos);
            }
        }
    }

    UpdateDensityFromParticles();
}

void FlipGridSolver::SetFaceVelocity(int axis, int i, int j, int k, float value)
{
    if (axis == 0 && i >= 0 && i <= m_Params.Nx && j >= 0 && j < m_Params.Ny && k >= 0 && k < m_Params.Nz)
    {
        m_U[UIndex(i, j, k)] = value;
    }
    else if (axis == 1 && i >= 0 && i < m_Params.Nx && j >= 0 && j <= m_Params.Ny && k >= 0 && k < m_Params.Nz)
    {
        m_V[VIndex(i, j, k)] = value;
    }
    else if (axis == 2 && i >= 0 && i < m_Params.Nx && j >= 0 && j < m_Params.Ny && k >= 0 && k <= m_Params.Nz)
    {
        m_W[WIndex(i, j, k)] = value;
    }
}

float FlipGridSolver::GetFaceVelocity(int axis, int i, int j, int k) const
{
    if (axis == 0 && i >= 0 && i <= m_Params.Nx && j >= 0 && j < m_Params.Ny && k >= 0 && k < m_Params.Nz)
    {
        return m_U[UIndex(i, j, k)];
    }
    if (axis == 1 && i >= 0 && i < m_Params.Nx && j >= 0 && j <= m_Params.Ny && k >= 0 && k < m_Params.Nz)
    {
        return m_V[VIndex(i, j, k)];
    }
    if (axis == 2 && i >= 0 && i < m_Params.Nx && j >= 0 && j < m_Params.Ny && k >= 0 && k <= m_Params.Nz)
    {
        return m_W[WIndex(i, j, k)];
    }
    return 0.0f;
}

void FlipGridSolver::SetCellSolid(int i, int j, int k, bool isSolid)
{
    if (!IsInsideDomain(i, j, k))
    {
        return;
    }
    const std::size_t idx = CellIndex(i, j, k);
    m_StaticSolid[idx] = isSolid ? 1u : 0u;
    m_CellType[idx] = isSolid ? FlipCellType::Solid : FlipCellType::Air;
}

FlipCellType FlipGridSolver::GetCellType(int i, int j, int k) const
{
    if (!IsInsideDomain(i, j, k))
    {
        return FlipCellType::Solid;
    }
    return m_CellType[CellIndex(i, j, k)];
}

void FlipGridSolver::TransferParticlesToGrid()
{
    std::fill(m_U.begin(), m_U.end(), 0.0f);
    std::fill(m_V.begin(), m_V.end(), 0.0f);
    std::fill(m_W.begin(), m_W.end(), 0.0f);
    std::fill(m_UWeight.begin(), m_UWeight.end(), 0.0f);
    std::fill(m_VWeight.begin(), m_VWeight.end(), 0.0f);
    std::fill(m_WWeight.begin(), m_WWeight.end(), 0.0f);

    for (std::size_t idx = 0; idx < m_CellType.size(); ++idx)
    {
        m_CellType[idx] = (m_StaticSolid[idx] != 0u) ? FlipCellType::Solid : FlipCellType::Air;
    }

    const float invDx = 1.0f / m_Params.CellSize;
    const bool is2D = Is2D();

    auto splatFace = [&](std::vector<float>& values,
                         std::vector<float>& weights,
                         int axis,
                         const Mathematics::Vector3& pos,
                         float velComponent)
    {
        const float offsetX = (axis == 0) ? 0.0f : 0.5f;
        const float offsetY = (axis == 1) ? 0.0f : 0.5f;
        const float offsetZ = (is2D || axis == 2) ? 0.0f : 0.5f;

        const float gx = (pos.x - m_Params.Origin.x) * invDx - offsetX;
        const float gy = (pos.y - m_Params.Origin.y) * invDx - offsetY;
        const float gz = is2D ? 0.0f : ((pos.z - m_Params.Origin.z) * invDx - offsetZ);

        const int i0 = static_cast<int>(std::floor(gx));
        const int j0 = static_cast<int>(std::floor(gy));
        const int k0 = is2D ? 0 : static_cast<int>(std::floor(gz));

        const float fx = gx - static_cast<float>(i0);
        const float fy = gy - static_cast<float>(j0);
        const float fz = is2D ? 0.0f : (gz - static_cast<float>(k0));

        const int maxI = (axis == 0) ? m_Params.Nx : (m_Params.Nx - 1);
        const int maxJ = (axis == 1) ? m_Params.Ny : (m_Params.Ny - 1);
        const int maxK = (axis == 2) ? m_Params.Nz : (m_Params.Nz - 1);
        const int dkEnd = is2D ? 0 : 1;

        for (int dk = 0; dk <= dkEnd; ++dk)
        {
            const int k = k0 + dk;
            if (k < 0 || k > maxK)
            {
                continue;
            }
            const float wz = is2D ? 1.0f : (dk == 0 ? (1.0f - fz) : fz);

            for (int dj = 0; dj <= 1; ++dj)
            {
                const int j = j0 + dj;
                if (j < 0 || j > maxJ)
                {
                    continue;
                }
                const float wy = (dj == 0) ? (1.0f - fy) : fy;

                for (int di = 0; di <= 1; ++di)
                {
                    const int i = i0 + di;
                    if (i < 0 || i > maxI)
                    {
                        continue;
                    }
                    const float wx = (di == 0) ? (1.0f - fx) : fx;
                    const float w = wx * wy * wz;

                    const std::size_t faceIdx =
                        (axis == 0) ? UIndex(i, j, k) :
                        (axis == 1) ? VIndex(i, j, k) :
                                      WIndex(i, j, k);
                    values[faceIdx] += velComponent * w;
                    weights[faceIdx] += w;
                }
            }
        }
    };

    for (const FlipParticle& p : m_Particles)
    {
        const int ci = std::clamp(static_cast<int>(std::floor((p.Position.x - m_Params.Origin.x) * invDx)),
                                  0, m_Params.Nx - 1);
        const int cj = std::clamp(static_cast<int>(std::floor((p.Position.y - m_Params.Origin.y) * invDx)),
                                  0, m_Params.Ny - 1);
        const int ck = is2D ? 0
                            : std::clamp(static_cast<int>(std::floor((p.Position.z - m_Params.Origin.z) * invDx)),
                                         0, m_Params.Nz - 1);
        if (m_StaticSolid[CellIndex(ci, cj, ck)] == 0u)
        {
            m_CellType[CellIndex(ci, cj, ck)] = FlipCellType::Fluid;
        }

        splatFace(m_U, m_UWeight, 0, p.Position, p.Velocity.x);
        splatFace(m_V, m_VWeight, 1, p.Position, p.Velocity.y);
        if (!is2D)
        {
            splatFace(m_W, m_WWeight, 2, p.Position, p.Velocity.z);
        }
    }

    for (std::size_t i = 0; i < m_U.size(); ++i)
    {
        if (m_UWeight[i] > kMinWeight)
        {
            m_U[i] /= m_UWeight[i];
        }
    }
    for (std::size_t i = 0; i < m_V.size(); ++i)
    {
        if (m_VWeight[i] > kMinWeight)
        {
            m_V[i] /= m_VWeight[i];
        }
    }
    for (std::size_t i = 0; i < m_W.size(); ++i)
    {
        if (m_WWeight[i] > kMinWeight)
        {
            m_W[i] /= m_WWeight[i];
        }
    }

    // Save pre-force/pre-projection grid velocities for FLIP delta transfer.
    m_UPrev = m_U;
    m_VPrev = m_V;
    m_WPrev = m_W;

    UpdateDensityFromParticles();
}

void FlipGridSolver::ApplyExternalForces(float dt)
{
    if (dt <= 0.0f)
    {
        return;
    }

    for (int k = 0; k < m_Params.Nz; ++k)
    {
        for (int j = 0; j < m_Params.Ny; ++j)
        {
            for (int i = 0; i <= m_Params.Nx; ++i)
            {
                const std::size_t idx = UIndex(i, j, k);
                if (m_UWeight[idx] > kMinWeight)
                {
                    m_U[idx] += m_Params.Gravity.x * dt;
                }
            }
        }
    }

    for (int k = 0; k < m_Params.Nz; ++k)
    {
        for (int j = 0; j <= m_Params.Ny; ++j)
        {
            for (int i = 0; i < m_Params.Nx; ++i)
            {
                const std::size_t idx = VIndex(i, j, k);
                if (m_VWeight[idx] > kMinWeight)
                {
                    m_V[idx] += m_Params.Gravity.y * dt;
                }
            }
        }
    }

    if (!Is2D())
    {
        for (int k = 0; k <= m_Params.Nz; ++k)
        {
            for (int j = 0; j < m_Params.Ny; ++j)
            {
                for (int i = 0; i < m_Params.Nx; ++i)
                {
                    const std::size_t idx = WIndex(i, j, k);
                    if (m_WWeight[idx] > kMinWeight)
                    {
                        m_W[idx] += m_Params.Gravity.z * dt;
                    }
                }
            }
        }
    }
}

void FlipGridSolver::EnforceBoundaryVelocities()
{
    for (int k = 0; k < m_Params.Nz; ++k)
    {
        for (int j = 0; j < m_Params.Ny; ++j)
        {
            for (int i = 0; i <= m_Params.Nx; ++i)
            {
                if (IsSolidCell(i - 1, j, k) || IsSolidCell(i, j, k))
                {
                    m_U[UIndex(i, j, k)] = 0.0f;
                }
            }
        }
    }

    for (int k = 0; k < m_Params.Nz; ++k)
    {
        for (int j = 0; j <= m_Params.Ny; ++j)
        {
            for (int i = 0; i < m_Params.Nx; ++i)
            {
                if (IsSolidCell(i, j - 1, k) || IsSolidCell(i, j, k))
                {
                    m_V[VIndex(i, j, k)] = 0.0f;
                }
            }
        }
    }

    if (!Is2D())
    {
        for (int k = 0; k <= m_Params.Nz; ++k)
        {
            for (int j = 0; j < m_Params.Ny; ++j)
            {
                for (int i = 0; i < m_Params.Nx; ++i)
                {
                    if (IsSolidCell(i, j, k - 1) || IsSolidCell(i, j, k))
                    {
                        m_W[WIndex(i, j, k)] = 0.0f;
                    }
                }
            }
        }
    }
}

float FlipGridSolver::ComputeDivergence(int i, int j, int k) const
{
    if (!IsInsideDomain(i, j, k) || IsSolidCell(i, j, k))
    {
        return 0.0f;
    }
    const float du = m_U[UIndex(i + 1, j, k)] - m_U[UIndex(i, j, k)];
    const float dv = m_V[VIndex(i, j + 1, k)] - m_V[VIndex(i, j, k)];
    const float dw = Is2D() ? 0.0f : (m_W[WIndex(i, j, k + 1)] - m_W[WIndex(i, j, k)]);
    return (du + dv + dw) / m_Params.CellSize;
}

void FlipGridSolver::ProjectPressure(float dt)
{
    if (dt <= 0.0f)
    {
        return;
    }

    EnforceBoundaryVelocities();

    const float dx = m_Params.CellSize;
    const float cp = (m_Params.FluidDensity * dx) / dt;
    const float omega = m_Params.OverRelaxation;
    const bool is2D = Is2D();

    std::fill(m_Pressure.begin(), m_Pressure.end(), 0.0f);

    for (int k = 0; k < m_Params.Nz; ++k)
    {
        for (int j = 0; j < m_Params.Ny; ++j)
        {
            for (int i = 0; i < m_Params.Nx; ++i)
            {
                const std::size_t idx = CellIndex(i, j, k);
                if (m_CellType[idx] != FlipCellType::Fluid)
                {
                    m_Divergence[idx] = 0.0f;
                    continue;
                }
                const float du = m_U[UIndex(i + 1, j, k)] - m_U[UIndex(i, j, k)];
                const float dv = m_V[VIndex(i, j + 1, k)] - m_V[VIndex(i, j, k)];
                const float dw = is2D ? 0.0f : (m_W[WIndex(i, j, k + 1)] - m_W[WIndex(i, j, k)]);
                m_Divergence[idx] = du + dv + dw;
            }
        }
    }

    // Red-Black Gauss-Seidel / SOR solve on fluid cells (air cells carry p = 0 Dirichlet boundary).
    for (int iter = 0; iter < m_Params.PressureIterations; ++iter)
    {
        for (int color = 0; color < 2; ++color)
        {
            for (int k = 0; k < m_Params.Nz; ++k)
            {
                for (int j = 0; j < m_Params.Ny; ++j)
                {
                    for (int i = 0; i < m_Params.Nx; ++i)
                    {
                        if (((i + j + k) & 1) != color)
                        {
                            continue;
                        }
                        const std::size_t idx = CellIndex(i, j, k);
                        if (m_CellType[idx] != FlipCellType::Fluid)
                        {
                            continue;
                        }

                        int openNeighbors = 0;
                        float pSum = 0.0f;

                        auto accumulateNeighbor = [&](int ni, int nj, int nk)
                        {
                            if (!IsSolidCell(ni, nj, nk))
                            {
                                ++openNeighbors;
                                if (m_CellType[CellIndex(ni, nj, nk)] == FlipCellType::Fluid)
                                {
                                    pSum += m_Pressure[CellIndex(ni, nj, nk)];
                                }
                            }
                        };

                        accumulateNeighbor(i - 1, j, k);
                        accumulateNeighbor(i + 1, j, k);
                        accumulateNeighbor(i, j - 1, k);
                        accumulateNeighbor(i, j + 1, k);
                        if (!is2D)
                        {
                            accumulateNeighbor(i, j, k - 1);
                            accumulateNeighbor(i, j, k + 1);
                        }

                        if (openNeighbors == 0)
                        {
                            continue;
                        }

                        const float target = (pSum - cp * m_Divergence[idx]) / static_cast<float>(openNeighbors);
                        m_Pressure[idx] = m_Pressure[idx] + omega * (target - m_Pressure[idx]);
                    }
                }
            }
        }
    }

    const float gradScale = dt / (m_Params.FluidDensity * dx);

    for (int k = 0; k < m_Params.Nz; ++k)
    {
        for (int j = 0; j < m_Params.Ny; ++j)
        {
            for (int i = 1; i < m_Params.Nx; ++i)
            {
                const bool leftSolid = IsSolidCell(i - 1, j, k);
                const bool rightSolid = IsSolidCell(i, j, k);
                if (leftSolid || rightSolid)
                {
                    m_U[UIndex(i, j, k)] = 0.0f;
                    continue;
                }
                const FlipCellType leftType = m_CellType[CellIndex(i - 1, j, k)];
                const FlipCellType rightType = m_CellType[CellIndex(i, j, k)];
                if (leftType == FlipCellType::Fluid || rightType == FlipCellType::Fluid)
                {
                    const float pLeft = (leftType == FlipCellType::Fluid) ? m_Pressure[CellIndex(i - 1, j, k)] : 0.0f;
                    const float pRight = (rightType == FlipCellType::Fluid) ? m_Pressure[CellIndex(i, j, k)] : 0.0f;
                    m_U[UIndex(i, j, k)] -= gradScale * (pRight - pLeft);
                }
            }
        }
    }

    for (int k = 0; k < m_Params.Nz; ++k)
    {
        for (int j = 1; j < m_Params.Ny; ++j)
        {
            for (int i = 0; i < m_Params.Nx; ++i)
            {
                const bool bottomSolid = IsSolidCell(i, j - 1, k);
                const bool topSolid = IsSolidCell(i, j, k);
                if (bottomSolid || topSolid)
                {
                    m_V[VIndex(i, j, k)] = 0.0f;
                    continue;
                }
                const FlipCellType bottomType = m_CellType[CellIndex(i, j - 1, k)];
                const FlipCellType topType = m_CellType[CellIndex(i, j, k)];
                if (bottomType == FlipCellType::Fluid || topType == FlipCellType::Fluid)
                {
                    const float pBottom = (bottomType == FlipCellType::Fluid) ? m_Pressure[CellIndex(i, j - 1, k)] : 0.0f;
                    const float pTop = (topType == FlipCellType::Fluid) ? m_Pressure[CellIndex(i, j, k)] : 0.0f;
                    m_V[VIndex(i, j, k)] -= gradScale * (pTop - pBottom);
                }
            }
        }
    }

    if (!is2D)
    {
        for (int k = 1; k < m_Params.Nz; ++k)
        {
            for (int j = 0; j < m_Params.Ny; ++j)
            {
                for (int i = 0; i < m_Params.Nx; ++i)
                {
                    const bool backSolid = IsSolidCell(i, j, k - 1);
                    const bool frontSolid = IsSolidCell(i, j, k);
                    if (backSolid || frontSolid)
                    {
                        m_W[WIndex(i, j, k)] = 0.0f;
                        continue;
                    }
                    const FlipCellType backType = m_CellType[CellIndex(i, j, k - 1)];
                    const FlipCellType frontType = m_CellType[CellIndex(i, j, k)];
                    if (backType == FlipCellType::Fluid || frontType == FlipCellType::Fluid)
                    {
                        const float pBack = (backType == FlipCellType::Fluid) ? m_Pressure[CellIndex(i, j, k - 1)] : 0.0f;
                        const float pFront = (frontType == FlipCellType::Fluid) ? m_Pressure[CellIndex(i, j, k)] : 0.0f;
                        m_W[WIndex(i, j, k)] -= gradScale * (pFront - pBack);
                    }
                }
            }
        }
    }

    EnforceBoundaryVelocities();
}

float FlipGridSolver::SampleFaceComponent(const std::vector<float>& field,
                                          int axis,
                                          const Mathematics::Vector3& worldPos) const
{
    const bool is2D = Is2D();
    const float invDx = 1.0f / m_Params.CellSize;
    const float offsetX = (axis == 0) ? 0.0f : 0.5f;
    const float offsetY = (axis == 1) ? 0.0f : 0.5f;
    const float offsetZ = (is2D || axis == 2) ? 0.0f : 0.5f;

    const int maxI = (axis == 0) ? m_Params.Nx : (m_Params.Nx - 1);
    const int maxJ = (axis == 1) ? m_Params.Ny : (m_Params.Ny - 1);
    const int maxK = (axis == 2) ? m_Params.Nz : (m_Params.Nz - 1);

    const float gx = std::clamp((worldPos.x - m_Params.Origin.x) * invDx - offsetX, 0.0f, static_cast<float>(maxI));
    const float gy = std::clamp((worldPos.y - m_Params.Origin.y) * invDx - offsetY, 0.0f, static_cast<float>(maxJ));
    const float gz = is2D ? 0.0f
                          : std::clamp((worldPos.z - m_Params.Origin.z) * invDx - offsetZ, 0.0f, static_cast<float>(maxK));

    const int i0 = std::clamp(static_cast<int>(std::floor(gx)), 0, std::max(0, maxI - 1));
    const int j0 = std::clamp(static_cast<int>(std::floor(gy)), 0, std::max(0, maxJ - 1));
    const int k0 = is2D ? 0 : std::clamp(static_cast<int>(std::floor(gz)), 0, std::max(0, maxK - 1));

    const int i1 = std::min(i0 + 1, maxI);
    const int j1 = std::min(j0 + 1, maxJ);
    const int k1 = is2D ? 0 : std::min(k0 + 1, maxK);

    const float fx = std::clamp(gx - static_cast<float>(i0), 0.0f, 1.0f);
    const float fy = std::clamp(gy - static_cast<float>(j0), 0.0f, 1.0f);
    const float fz = is2D ? 0.0f : std::clamp(gz - static_cast<float>(k0), 0.0f, 1.0f);

    auto fetch = [&](int i, int j, int k) -> float
    {
        const std::size_t idx =
            (axis == 0) ? UIndex(i, j, k) :
            (axis == 1) ? VIndex(i, j, k) :
                          WIndex(i, j, k);
        return field[idx];
    };

    const float c000 = fetch(i0, j0, k0);
    const float c100 = fetch(i1, j0, k0);
    const float c010 = fetch(i0, j1, k0);
    const float c110 = fetch(i1, j1, k0);
    const float c001 = fetch(i0, j0, k1);
    const float c101 = fetch(i1, j0, k1);
    const float c011 = fetch(i0, j1, k1);
    const float c111 = fetch(i1, j1, k1);

    const float c00 = c000 + fx * (c100 - c000);
    const float c10 = c010 + fx * (c110 - c010);
    const float c01 = c001 + fx * (c101 - c001);
    const float c11 = c011 + fx * (c111 - c011);

    const float c0 = c00 + fy * (c10 - c00);
    const float c1 = c01 + fy * (c11 - c01);
    return c0 + fz * (c1 - c0);
}

void FlipGridSolver::TransferGridToParticles()
{
    const float alpha = m_Params.FlipRatio;
    const bool is2D = Is2D();

    for (FlipParticle& p : m_Particles)
    {
        const float picU = SampleFaceComponent(m_U, 0, p.Position);
        const float picV = SampleFaceComponent(m_V, 1, p.Position);
        const float picW = is2D ? 0.0f : SampleFaceComponent(m_W, 2, p.Position);

        const float prevU = SampleFaceComponent(m_UPrev, 0, p.Position);
        const float prevV = SampleFaceComponent(m_VPrev, 1, p.Position);
        const float prevW = is2D ? 0.0f : SampleFaceComponent(m_WPrev, 2, p.Position);

        const float flipU = p.Velocity.x + (picU - prevU);
        const float flipV = p.Velocity.y + (picV - prevV);
        const float flipW = is2D ? 0.0f : (p.Velocity.z + (picW - prevW));

        p.Velocity.x = (1.0f - alpha) * picU + alpha * flipU;
        p.Velocity.y = (1.0f - alpha) * picV + alpha * flipV;
        p.Velocity.z = is2D ? 0.0f : ((1.0f - alpha) * picW + alpha * flipW);
    }
}

void FlipGridSolver::ClampParticleToDomain(FlipParticle& p) const
{
    const float eps = m_Params.CellSize * 0.05f;
    const float minX = m_Params.Origin.x + eps;
    const float minY = m_Params.Origin.y + eps;
    const float maxX = m_Params.Origin.x + static_cast<float>(m_Params.Nx) * m_Params.CellSize - eps;
    const float maxY = m_Params.Origin.y + static_cast<float>(m_Params.Ny) * m_Params.CellSize - eps;

    if (p.Position.x < minX)
    {
        p.Position.x = minX;
        if (p.Velocity.x < 0.0f) p.Velocity.x = 0.0f;
    }
    else if (p.Position.x > maxX)
    {
        p.Position.x = maxX;
        if (p.Velocity.x > 0.0f) p.Velocity.x = 0.0f;
    }

    if (p.Position.y < minY)
    {
        p.Position.y = minY;
        if (p.Velocity.y < 0.0f) p.Velocity.y = 0.0f;
    }
    else if (p.Position.y > maxY)
    {
        p.Position.y = maxY;
        if (p.Velocity.y > 0.0f) p.Velocity.y = 0.0f;
    }

    if (Is2D())
    {
        p.Position.z = m_Params.Origin.z + 0.5f * m_Params.CellSize;
        p.Velocity.z = 0.0f;
    }
    else
    {
        const float minZ = m_Params.Origin.z + eps;
        const float maxZ = m_Params.Origin.z + static_cast<float>(m_Params.Nz) * m_Params.CellSize - eps;
        if (p.Position.z < minZ)
        {
            p.Position.z = minZ;
            if (p.Velocity.z < 0.0f) p.Velocity.z = 0.0f;
        }
        else if (p.Position.z > maxZ)
        {
            p.Position.z = maxZ;
            if (p.Velocity.z > 0.0f) p.Velocity.z = 0.0f;
        }
    }
}

void FlipGridSolver::AdvectParticles(float dt)
{
    if (dt <= 0.0f)
    {
        return;
    }

    for (FlipParticle& p : m_Particles)
    {
        p.Position = p.Position + p.Velocity * dt;
        ClampParticleToDomain(p);
    }
}

void FlipGridSolver::Step(float dt)
{
    if (dt <= 0.0f || m_Particles.empty())
    {
        return;
    }
    TransferParticlesToGrid();
    ApplyExternalForces(dt);
    EnforceBoundaryVelocities();
    ProjectPressure(dt);
    TransferGridToParticles();
    AdvectParticles(dt);
}

void FlipGridSolver::UpdateDensityFromParticles()
{
    std::fill(m_DensityField.begin(), m_DensityField.end(), 0.0f);
    const float invDx = 1.0f / m_Params.CellSize;
    const bool is2D = Is2D();

    for (const FlipParticle& p : m_Particles)
    {
        const float gx = (p.Position.x - m_Params.Origin.x) * invDx - 0.5f;
        const float gy = (p.Position.y - m_Params.Origin.y) * invDx - 0.5f;
        const float gz = is2D ? 0.0f : ((p.Position.z - m_Params.Origin.z) * invDx - 0.5f);

        const int i0 = static_cast<int>(std::floor(gx));
        const int j0 = static_cast<int>(std::floor(gy));
        const int k0 = is2D ? 0 : static_cast<int>(std::floor(gz));

        const float fx = gx - static_cast<float>(i0);
        const float fy = gy - static_cast<float>(j0);
        const float fz = is2D ? 0.0f : (gz - static_cast<float>(k0));

        const int dkEnd = is2D ? 0 : 1;
        for (int dk = 0; dk <= dkEnd; ++dk)
        {
            const int k = k0 + dk;
            if (k < 0 || k >= m_Params.Nz) continue;
            const float wz = is2D ? 1.0f : (dk == 0 ? (1.0f - fz) : fz);

            for (int dj = 0; dj <= 1; ++dj)
            {
                const int j = j0 + dj;
                if (j < 0 || j >= m_Params.Ny) continue;
                const float wy = (dj == 0) ? (1.0f - fy) : fy;

                for (int di = 0; di <= 1; ++di)
                {
                    const int i = i0 + di;
                    if (i < 0 || i >= m_Params.Nx) continue;
                    const float wx = (di == 0) ? (1.0f - fx) : fx;
                    m_DensityField[CellIndex(i, j, k)] += m_Params.ParticleMass * wx * wy * wz;
                }
            }
        }
    }
}

void FlipGridSolver::ExtractScalarDensityField(std::vector<float>& outDensity, int smoothingPasses) const
{
    outDensity = m_DensityField;
    if (smoothingPasses <= 0)
    {
        return;
    }

    std::vector<float> scratch(outDensity.size(), 0.0f);
    const int kRadius = Is2D() ? 0 : 1;

    for (int pass = 0; pass < smoothingPasses; ++pass)
    {
        for (int k = 0; k < m_Params.Nz; ++k)
        {
            for (int j = 0; j < m_Params.Ny; ++j)
            {
                for (int i = 0; i < m_Params.Nx; ++i)
                {
                    float sum = outDensity[CellIndex(i, j, k)] * 2.0f;
                    float weightSum = 2.0f;

                    for (int dk = -kRadius; dk <= kRadius; ++dk)
                    {
                        for (int dj = -1; dj <= 1; ++dj)
                        {
                            for (int di = -1; di <= 1; ++di)
                            {
                                if (di == 0 && dj == 0 && dk == 0)
                                {
                                    continue;
                                }
                                const int ni = i + di;
                                const int nj = j + dj;
                                const int nk = k + dk;
                                if (!IsInsideDomain(ni, nj, nk))
                                {
                                    continue;
                                }
                                sum += outDensity[CellIndex(ni, nj, nk)];
                                weightSum += 1.0f;
                            }
                        }
                    }
                    scratch[CellIndex(i, j, k)] = sum / weightSum;
                }
            }
        }
        outDensity.swap(scratch);
    }
}

float FlipGridSolver::SampleDensity(const Mathematics::Vector3& worldPos) const
{
    const bool is2D = Is2D();
    const float invDx = 1.0f / m_Params.CellSize;
    const float gx = (worldPos.x - m_Params.Origin.x) * invDx - 0.5f;
    const float gy = (worldPos.y - m_Params.Origin.y) * invDx - 0.5f;
    const float gz = is2D ? 0.0f : ((worldPos.z - m_Params.Origin.z) * invDx - 0.5f);

    if (gx < -1.0f || gy < -1.0f || (!is2D && gz < -1.0f) ||
        gx > static_cast<float>(m_Params.Nx) ||
        gy > static_cast<float>(m_Params.Ny) ||
        (!is2D && gz > static_cast<float>(m_Params.Nz)))
    {
        return 0.0f;
    }

    const int i0 = static_cast<int>(std::floor(gx));
    const int j0 = static_cast<int>(std::floor(gy));
    const int k0 = is2D ? 0 : static_cast<int>(std::floor(gz));

    const float fx = gx - static_cast<float>(i0);
    const float fy = gy - static_cast<float>(j0);
    const float fz = is2D ? 0.0f : (gz - static_cast<float>(k0));

    auto fetch = [&](int i, int j, int k) -> float
    {
        if (!IsInsideDomain(i, j, k))
        {
            return 0.0f;
        }
        return m_DensityField[CellIndex(i, j, k)];
    };

    const float c000 = fetch(i0, j0, k0);
    const float c100 = fetch(i0 + 1, j0, k0);
    const float c010 = fetch(i0, j0 + 1, k0);
    const float c110 = fetch(i0 + 1, j0 + 1, k0);
    const float c001 = is2D ? c000 : fetch(i0, j0, k0 + 1);
    const float c101 = is2D ? c100 : fetch(i0 + 1, j0, k0 + 1);
    const float c011 = is2D ? c010 : fetch(i0, j0 + 1, k0 + 1);
    const float c111 = is2D ? c110 : fetch(i0 + 1, j0 + 1, k0 + 1);

    const float c00 = c000 + fx * (c100 - c000);
    const float c10 = c010 + fx * (c110 - c010);
    const float c01 = c001 + fx * (c101 - c001);
    const float c11 = c011 + fx * (c111 - c011);

    const float c0 = c00 + fy * (c10 - c00);
    const float c1 = c01 + fy * (c11 - c01);
    return c0 + fz * (c1 - c0);
}

Mathematics::Vector3 FlipGridSolver::SampleDensityGradient(const Mathematics::Vector3& worldPos) const
{
    const float eps = m_Params.CellSize * 0.5f;
    // Outward normal points down the density gradient (from dense interior toward air).
    const float gx = SampleDensity(worldPos - Mathematics::Vector3{eps, 0.0f, 0.0f}) -
                     SampleDensity(worldPos + Mathematics::Vector3{eps, 0.0f, 0.0f});
    const float gy = SampleDensity(worldPos - Mathematics::Vector3{0.0f, eps, 0.0f}) -
                     SampleDensity(worldPos + Mathematics::Vector3{0.0f, eps, 0.0f});
    const float gz = SampleDensity(worldPos - Mathematics::Vector3{0.0f, 0.0f, eps}) -
                     SampleDensity(worldPos + Mathematics::Vector3{0.0f, 0.0f, eps});
    const Mathematics::Vector3 grad{gx, gy, gz};
    if (grad.LengthSquared() < kMinGradSq)
    {
        return Mathematics::Vector3{0.0f, 1.0f, 0.0f};
    }
    return grad.Normalize();
}

void FlipGridSolver::ExtractIsoSurfaceMesh(float isoLevel, SurfaceMesh& outMesh) const
{
    outMesh.Vertices.clear();
    outMesh.Indices.clear();

    if (Is2D())
    {
        return;
    }

    const float dx = m_Params.CellSize;
    std::array<Mathematics::Vector3, 8> corners{};
    std::array<float, 8> values{};

    auto cellCenter = [&](int i, int j, int k) -> Mathematics::Vector3
    {
        return Mathematics::Vector3{
            m_Params.Origin.x + (static_cast<float>(i) + 0.5f) * dx,
            m_Params.Origin.y + (static_cast<float>(j) + 0.5f) * dx,
            m_Params.Origin.z + (static_cast<float>(k) + 0.5f) * dx};
    };

    auto fetchDensity = [&](int i, int j, int k) -> float
    {
        if (!IsInsideDomain(i, j, k))
        {
            return 0.0f;
        }
        return m_DensityField[CellIndex(i, j, k)];
    };

    for (int k = -1; k < m_Params.Nz; ++k)
    {
        for (int j = -1; j < m_Params.Ny; ++j)
        {
            for (int i = -1; i < m_Params.Nx; ++i)
            {
                values[0] = fetchDensity(i, j, k);
                values[1] = fetchDensity(i + 1, j, k);
                values[2] = fetchDensity(i + 1, j + 1, k);
                values[3] = fetchDensity(i, j + 1, k);
                values[4] = fetchDensity(i, j, k + 1);
                values[5] = fetchDensity(i + 1, j, k + 1);
                values[6] = fetchDensity(i + 1, j + 1, k + 1);
                values[7] = fetchDensity(i, j + 1, k + 1);

                int insideCount = 0;
                for (float v : values)
                {
                    if (v >= isoLevel)
                    {
                        ++insideCount;
                    }
                }
                if (insideCount == 0 || insideCount == 8)
                {
                    continue;
                }

                corners[0] = cellCenter(i, j, k);
                corners[1] = cellCenter(i + 1, j, k);
                corners[2] = cellCenter(i + 1, j + 1, k);
                corners[3] = cellCenter(i, j + 1, k);
                corners[4] = cellCenter(i, j, k + 1);
                corners[5] = cellCenter(i + 1, j, k + 1);
                corners[6] = cellCenter(i + 1, j + 1, k + 1);
                corners[7] = cellCenter(i, j + 1, k + 1);

                for (const auto& tet : kCubeTetrahedra)
                {
                    std::array<int, 4> inside{};
                    std::array<int, 4> outside{};
                    int nIn = 0;
                    int nOut = 0;

                    for (int vi : tet)
                    {
                        if (values[vi] >= isoLevel)
                        {
                            inside[nIn++] = vi;
                        }
                        else
                        {
                            outside[nOut++] = vi;
                        }
                    }

                    if (nIn == 0 || nIn == 4)
                    {
                        continue;
                    }

                    auto emitTriFromPoints = [&](const Mathematics::Vector3& a,
                                                 const Mathematics::Vector3& b,
                                                 const Mathematics::Vector3& c)
                    {
                        EmitOrientedTriangle(outMesh,
                                             a, b, c,
                                             SampleDensityGradient(a),
                                             SampleDensityGradient(b),
                                             SampleDensityGradient(c));
                    };

                    if (nIn == 1)
                    {
                        const int a = inside[0];
                        const int b = outside[0];
                        const int c = outside[1];
                        const int d = outside[2];
                        emitTriFromPoints(
                            LerpVec(corners[a], corners[b], values[a], values[b], isoLevel),
                            LerpVec(corners[a], corners[c], values[a], values[c], isoLevel),
                            LerpVec(corners[a], corners[d], values[a], values[d], isoLevel));
                    }
                    else if (nIn == 3)
                    {
                        const int a = outside[0];
                        const int b = inside[0];
                        const int c = inside[1];
                        const int d = inside[2];
                        emitTriFromPoints(
                            LerpVec(corners[a], corners[b], values[a], values[b], isoLevel),
                            LerpVec(corners[a], corners[c], values[a], values[c], isoLevel),
                            LerpVec(corners[a], corners[d], values[a], values[d], isoLevel));
                    }
                    else
                    {
                        // 2 inside, 2 outside -> quad split into 2 triangles.
                        const int i0 = inside[0];
                        const int i1 = inside[1];
                        const int o0 = outside[0];
                        const int o1 = outside[1];
                        const Mathematics::Vector3 p0 = LerpVec(corners[i0], corners[o0], values[i0], values[o0], isoLevel);
                        const Mathematics::Vector3 p1 = LerpVec(corners[i0], corners[o1], values[i0], values[o1], isoLevel);
                        const Mathematics::Vector3 p2 = LerpVec(corners[i1], corners[o1], values[i1], values[o1], isoLevel);
                        const Mathematics::Vector3 p3 = LerpVec(corners[i1], corners[o0], values[i1], values[o0], isoLevel);
                        emitTriFromPoints(p0, p1, p2);
                        emitTriFromPoints(p0, p2, p3);
                    }
                }
            }
        }
    }
}

FlipDiagnostics FlipGridSolver::ComputeDiagnostics() const
{
    FlipDiagnostics diag;
    diag.ParticleCount = m_Particles.size();
    diag.TotalMass = static_cast<float>(m_Particles.size()) * m_Params.ParticleMass;

    double sumSqDiv = 0.0;
    std::size_t fluidCount = 0;

    for (int k = 0; k < m_Params.Nz; ++k)
    {
        for (int j = 0; j < m_Params.Ny; ++j)
        {
            for (int i = 0; i < m_Params.Nx; ++i)
            {
                if (m_CellType[CellIndex(i, j, k)] == FlipCellType::Fluid)
                {
                    ++fluidCount;
                    const float div = std::abs(ComputeDivergence(i, j, k));
                    diag.MaxDivergence = std::max(diag.MaxDivergence, div);
                    sumSqDiv += static_cast<double>(div) * static_cast<double>(div);
                }
            }
        }
    }

    diag.FluidCellCount = fluidCount;
    if (fluidCount > 0)
    {
        diag.RmsDivergence = static_cast<float>(std::sqrt(sumSqDiv / static_cast<double>(fluidCount)));
    }

    if (!m_Particles.empty())
    {
        double vx = 0.0, vy = 0.0, vz = 0.0;
        double px = 0.0, py = 0.0, pz = 0.0;
        for (const FlipParticle& p : m_Particles)
        {
            vx += p.Velocity.x;
            vy += p.Velocity.y;
            vz += p.Velocity.z;
            px += p.Position.x;
            py += p.Position.y;
            pz += p.Position.z;
        }
        const float invN = 1.0f / static_cast<float>(m_Particles.size());
        diag.AverageVelocity = Mathematics::Vector3{
            static_cast<float>(vx * invN),
            static_cast<float>(vy * invN),
            static_cast<float>(vz * invN)};
        diag.CenterOfMass = Mathematics::Vector3{
            static_cast<float>(px * invN),
            static_cast<float>(py * invN),
            static_cast<float>(pz * invN)};
    }

    return diag;
}

} // namespace GameEngine::FluidPhysics
