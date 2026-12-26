#include "SphFluidSolver.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>

namespace GameEngine::FluidPhysics
{
namespace
{

constexpr float kMinDistanceSq = 1.0e-12f;
constexpr float kMinDensity = 1.0e-5f;
constexpr std::uint32_t kHashPrimeX = 73856093u;
constexpr std::uint32_t kHashPrimeY = 19349663u;
constexpr std::uint32_t kHashPrimeZ = 83492791u;

bool MarkBucketVisited(std::array<std::uint32_t, 27>& visited, std::size_t& count, std::uint32_t bucket)
{
    for (std::size_t i = 0; i < count; ++i)
    {
        if (visited[i] == bucket)
        {
            return false;
        }
    }
    visited[count++] = bucket;
    return true;
}

std::uint32_t NextPowerOfTwo(std::uint32_t value)
{
    std::uint32_t result = 64u;
    while (result < value && result < (1u << 24))
    {
        result <<= 1u;
    }
    return result;
}

Mathematics::Vector3 ClampVectorLength(const Mathematics::Vector3& value, float maxLength)
{
    const float lenSq = value.LengthSquared();
    if (lenSq <= maxLength * maxLength || lenSq <= kMinDistanceSq)
    {
        return value;
    }
    return value * (maxLength / std::sqrt(lenSq));
}

} // namespace

SphFluidSolver::SphFluidSolver(const SphParameters& params)
{
    SetParameters(params);
}

void SphFluidSolver::SetParameters(const SphParameters& params)
{
    m_Params = params;
    m_Params.SmoothingRadius = std::max(m_Params.SmoothingRadius, 1.0e-4f);
    m_Params.RestDensity = std::max(m_Params.RestDensity, kMinDensity);
    m_Params.ParticleMass = std::max(m_Params.ParticleMass, 1.0e-8f);
    m_Params.PressureStiffness = std::max(m_Params.PressureStiffness, 0.0f);
    m_Params.Viscosity = std::max(m_Params.Viscosity, 0.0f);
    m_Params.SurfaceTension = std::max(m_Params.SurfaceTension, 0.0f);
    m_Params.SurfaceTensionThreshold = std::max(m_Params.SurfaceTensionThreshold, 1.0e-4f);
    m_Params.BoundaryRestitution = std::clamp(m_Params.BoundaryRestitution, 0.0f, 1.0f);
    m_Params.BoundaryFriction = std::clamp(m_Params.BoundaryFriction, 0.0f, 1.0f);
    m_Params.MaxSpeed = std::max(m_Params.MaxSpeed, 0.01f);
    m_Params.MaxAcceleration = std::max(m_Params.MaxAcceleration, 0.01f);
    UpdateKernelConstants();
}

void SphFluidSolver::UpdateKernelConstants()
{
    m_H = m_Params.SmoothingRadius;
    m_InvH = 1.0f / m_H;
    m_HSquared = m_H * m_H;

    const double h = static_cast<double>(m_H);
    const double h3 = h * h * h;
    const double h6 = h3 * h3;
    const double h9 = h6 * h3;
    const double pi = std::numbers::pi_v<double>;

    m_Poly6Coeff = static_cast<float>(315.0 / (64.0 * pi * h9));
    m_Poly6GradCoeff = static_cast<float>(-945.0 / (32.0 * pi * h9));
    m_Poly6LapCoeff = static_cast<float>(-945.0 / (32.0 * pi * h9));
    m_SpikyGradCoeff = static_cast<float>(-45.0 / (pi * h6));
    m_ViscLapCoeff = static_cast<float>(45.0 / (pi * h6));
}

void SphFluidSolver::Clear()
{
    m_Particles.clear();
}

void SphFluidSolver::Reserve(std::size_t capacity)
{
    m_Particles.reserve(capacity);
    const std::uint32_t neededTable = NextPowerOfTwo(static_cast<std::uint32_t>(capacity * 2u));
    if (neededTable > m_HashTableSize)
    {
        m_HashTableSize = neededTable;
        m_CellCounts.resize(m_HashTableSize);
        m_CellOffsets.resize(m_HashTableSize + 1u);
        m_CellCursors.resize(m_HashTableSize);
    }
    m_ParticleBuckets.reserve(capacity);
    m_SortedIndices.reserve(capacity);
}

void SphFluidSolver::AddParticle(const Mathematics::Vector3& position,
                                 const Mathematics::Vector3& velocity)
{
    SphParticle particle;
    particle.Position = position;
    particle.Velocity = velocity;
    particle.Density = m_Params.RestDensity;
    m_Particles.push_back(particle);
}

void SphFluidSolver::InitializeBlock(const Mathematics::Vector3& blockMin,
                                     const Mathematics::Vector3& blockMax,
                                     float spacing,
                                     bool adjustMassToSpacing)
{
    Clear();
    const float safeSpacing = std::max(spacing, 1.0e-4f);

    if (adjustMassToSpacing)
    {
        m_Params.ParticleMass = m_Params.RestDensity * safeSpacing * safeSpacing * safeSpacing;
    }

    const int nx = std::max(1, static_cast<int>(std::floor((blockMax.x - blockMin.x) / safeSpacing)) + 1);
    const int ny = std::max(1, static_cast<int>(std::floor((blockMax.y - blockMin.y) / safeSpacing)) + 1);
    const int nz = std::max(1, static_cast<int>(std::floor((blockMax.z - blockMin.z) / safeSpacing)) + 1);

    Reserve(static_cast<std::size_t>(nx) * static_cast<std::size_t>(ny) * static_cast<std::size_t>(nz));

    for (int iz = 0; iz < nz; ++iz)
    {
        for (int iy = 0; iy < ny; ++iy)
        {
            for (int ix = 0; ix < nx; ++ix)
            {
                const Mathematics::Vector3 pos{
                    blockMin.x + static_cast<float>(ix) * safeSpacing,
                    blockMin.y + static_cast<float>(iy) * safeSpacing,
                    blockMin.z + static_cast<float>(iz) * safeSpacing};
                AddParticle(pos);
            }
        }
    }

    RecomputeDensities();
}

SphFluidSolver::Int3 SphFluidSolver::PositionToCell(const Mathematics::Vector3& p) const
{
    return Int3{
        static_cast<int>(std::floor(p.x * m_InvH)),
        static_cast<int>(std::floor(p.y * m_InvH)),
        static_cast<int>(std::floor(p.z * m_InvH))};
}

std::uint32_t SphFluidSolver::HashCell(int cx, int cy, int cz) const
{
    const std::uint32_t hx = static_cast<std::uint32_t>(cx) * kHashPrimeX;
    const std::uint32_t hy = static_cast<std::uint32_t>(cy) * kHashPrimeY;
    const std::uint32_t hz = static_cast<std::uint32_t>(cz) * kHashPrimeZ;
    return (hx ^ hy ^ hz) & (m_HashTableSize - 1u);
}

void SphFluidSolver::RebuildSpatialHash()
{
    const std::size_t count = m_Particles.size();
    const std::uint32_t desiredTable = NextPowerOfTwo(static_cast<std::uint32_t>(count * 2u));
    if (desiredTable > m_HashTableSize)
    {
        m_HashTableSize = desiredTable;
        m_CellCounts.resize(m_HashTableSize);
        m_CellOffsets.resize(m_HashTableSize + 1u);
        m_CellCursors.resize(m_HashTableSize);
    }

    std::fill(m_CellCounts.begin(), m_CellCounts.end(), 0u);
    m_ParticleBuckets.resize(count);
    m_SortedIndices.resize(count);

    for (std::size_t i = 0; i < count; ++i)
    {
        const Int3 cell = PositionToCell(m_Particles[i].Position);
        const std::uint32_t bucket = HashCell(cell.x, cell.y, cell.z);
        m_ParticleBuckets[i] = bucket;
        ++m_CellCounts[bucket];
    }

    std::uint32_t running = 0u;
    for (std::uint32_t b = 0u; b < m_HashTableSize; ++b)
    {
        m_CellOffsets[b] = running;
        m_CellCursors[b] = running;
        running += m_CellCounts[b];
    }
    m_CellOffsets[m_HashTableSize] = running;

    for (std::size_t i = 0; i < count; ++i)
    {
        const std::uint32_t bucket = m_ParticleBuckets[i];
        const std::uint32_t dst = m_CellCursors[bucket]++;
        m_SortedIndices[dst] = static_cast<std::uint32_t>(i);
    }
}

void SphFluidSolver::ComputeDensitiesHashed()
{
    const std::size_t count = m_Particles.size();
    const float mass = m_Params.ParticleMass;
    const float h2 = m_HSquared;
    const float selfDensity = mass * m_Poly6Coeff * h2 * h2 * h2;

    for (std::size_t i = 0; i < count; ++i)
    {
        SphParticle& pi = m_Particles[i];
        const Int3 cell = PositionToCell(pi.Position);
        float density = selfDensity;
        std::array<std::uint32_t, 27> visitedBuckets{};
        std::size_t visitedCount = 0u;

        for (int dz = -1; dz <= 1; ++dz)
        {
            for (int dy = -1; dy <= 1; ++dy)
            {
                for (int dx = -1; dx <= 1; ++dx)
                {
                    const std::uint32_t bucket = HashCell(cell.x + dx, cell.y + dy, cell.z + dz);
                    if (!MarkBucketVisited(visitedBuckets, visitedCount, bucket))
                    {
                        continue;
                    }
                    const std::uint32_t begin = m_CellOffsets[bucket];
                    const std::uint32_t end = m_CellOffsets[bucket + 1u];

                    for (std::uint32_t k = begin; k < end; ++k)
                    {
                        const std::uint32_t j = m_SortedIndices[k];
                        if (j == static_cast<std::uint32_t>(i))
                        {
                            continue;
                        }
                        const Mathematics::Vector3 diff = pi.Position - m_Particles[j].Position;
                        const float r2 = diff.LengthSquared();
                        if (r2 < h2)
                        {
                            const float term = h2 - r2;
                            density += mass * m_Poly6Coeff * term * term * term;
                        }
                    }
                }
            }
        }

        pi.Density = std::max(density, kMinDensity);
        float pressure = m_Params.PressureStiffness * (pi.Density - m_Params.RestDensity);
        if (!m_Params.AllowNegativePressure && pressure < 0.0f)
        {
            pressure = 0.0f;
        }
        pi.Pressure = pressure;
    }
}

void SphFluidSolver::ComputeForcesHashed()
{
    const std::size_t count = m_Particles.size();
    const float mass = m_Params.ParticleMass;
    const float h = m_H;
    const float h2 = m_HSquared;

    for (std::size_t i = 0; i < count; ++i)
    {
        SphParticle& pi = m_Particles[i];
        const Int3 cell = PositionToCell(pi.Position);

        Mathematics::Vector3 pressureForce{};
        Mathematics::Vector3 viscosityForce{};
        Mathematics::Vector3 colorNormal{};
        float colorLaplacian = 0.0f;
        std::array<std::uint32_t, 27> visitedBuckets{};
        std::size_t visitedCount = 0u;

        for (int dz = -1; dz <= 1; ++dz)
        {
            for (int dy = -1; dy <= 1; ++dy)
            {
                for (int dx = -1; dx <= 1; ++dx)
                {
                    const std::uint32_t bucket = HashCell(cell.x + dx, cell.y + dy, cell.z + dz);
                    if (!MarkBucketVisited(visitedBuckets, visitedCount, bucket))
                    {
                        continue;
                    }
                    const std::uint32_t begin = m_CellOffsets[bucket];
                    const std::uint32_t end = m_CellOffsets[bucket + 1u];

                    for (std::uint32_t k = begin; k < end; ++k)
                    {
                        const std::uint32_t j = m_SortedIndices[k];
                        if (j == static_cast<std::uint32_t>(i))
                        {
                            continue;
                        }
                        const SphParticle& pj = m_Particles[j];
                        const Mathematics::Vector3 diff = pi.Position - pj.Position;
                        const float r2 = diff.LengthSquared();
                        if (r2 >= h2)
                        {
                            continue;
                        }

                        const float invRhoJ = 1.0f / std::max(pj.Density, kMinDensity);
                        const float volumeJ = mass * invRhoJ;

                        // Color-field gradient and Laplacian for surface tension.
                        const float h2MinusR2 = h2 - r2;
                        const float gradScale = m_Poly6GradCoeff * h2MinusR2 * h2MinusR2;
                        colorNormal = colorNormal + diff * (volumeJ * gradScale);
                        colorLaplacian += volumeJ * m_Poly6LapCoeff * h2MinusR2 * (3.0f * h2 - 7.0f * r2);

                        if (r2 <= kMinDistanceSq)
                        {
                            continue;
                        }

                        const float r = std::sqrt(r2);
                        const float hMinusR = h - r;

                        // Symmetric spiky pressure gradient force.
                        const float avgPressure = 0.5f * (pi.Pressure + pj.Pressure);
                        const float spikyScalar = m_SpikyGradCoeff * hMinusR * hMinusR / r;
                        pressureForce = pressureForce - diff * (volumeJ * avgPressure * spikyScalar);

                        // Viscosity Laplacian diffusion force.
                        const float viscScalar = m_ViscLapCoeff * hMinusR;
                        viscosityForce = viscosityForce + (pj.Velocity - pi.Velocity) * (m_Params.Viscosity * volumeJ * viscScalar);
                    }
                }
            }
        }

        // Include self contribution to color Laplacian for balanced surface tension.
        colorLaplacian += (mass / std::max(pi.Density, kMinDensity)) * m_Poly6LapCoeff * h2 * (3.0f * h2);

        pi.SurfaceNormal = colorNormal;
        pi.ColorLaplacian = colorLaplacian;

        Mathematics::Vector3 surfaceForce{};
        const float normalLenSq = colorNormal.LengthSquared();
        if (m_Params.SurfaceTension > 0.0f &&
            normalLenSq >= m_Params.SurfaceTensionThreshold * m_Params.SurfaceTensionThreshold)
        {
            const float normalLen = std::sqrt(normalLenSq);
            surfaceForce = colorNormal * (-m_Params.SurfaceTension * colorLaplacian / normalLen);
        }

        const float invRhoI = 1.0f / std::max(pi.Density, kMinDensity);
        Mathematics::Vector3 accel = m_Params.Gravity + (pressureForce + viscosityForce + surfaceForce) * invRhoI;
        pi.Acceleration = ClampVectorLength(accel, m_Params.MaxAcceleration);
    }
}

void SphFluidSolver::IntegrateAndEnforceBounds(float dt)
{
    const Mathematics::Vector3& bMin = m_Params.BoundsMin;
    const Mathematics::Vector3& bMax = m_Params.BoundsMax;
    const float restitution = m_Params.BoundaryRestitution;
    const float tangentialDamp = 1.0f - m_Params.BoundaryFriction;

    for (SphParticle& p : m_Particles)
    {
        p.Velocity = ClampVectorLength(p.Velocity + p.Acceleration * dt, m_Params.MaxSpeed);
        p.Position = p.Position + p.Velocity * dt;

        // X bounds
        if (p.Position.x < bMin.x)
        {
            p.Position.x = bMin.x;
            if (p.Velocity.x < 0.0f)
            {
                p.Velocity.x = -p.Velocity.x * restitution;
                p.Velocity.y *= tangentialDamp;
                p.Velocity.z *= tangentialDamp;
            }
        }
        else if (p.Position.x > bMax.x)
        {
            p.Position.x = bMax.x;
            if (p.Velocity.x > 0.0f)
            {
                p.Velocity.x = -p.Velocity.x * restitution;
                p.Velocity.y *= tangentialDamp;
                p.Velocity.z *= tangentialDamp;
            }
        }

        // Y bounds
        if (p.Position.y < bMin.y)
        {
            p.Position.y = bMin.y;
            if (p.Velocity.y < 0.0f)
            {
                p.Velocity.y = -p.Velocity.y * restitution;
                p.Velocity.x *= tangentialDamp;
                p.Velocity.z *= tangentialDamp;
            }
        }
        else if (p.Position.y > bMax.y)
        {
            p.Position.y = bMax.y;
            if (p.Velocity.y > 0.0f)
            {
                p.Velocity.y = -p.Velocity.y * restitution;
                p.Velocity.x *= tangentialDamp;
                p.Velocity.z *= tangentialDamp;
            }
        }

        // Z bounds
        if (p.Position.z < bMin.z)
        {
            p.Position.z = bMin.z;
            if (p.Velocity.z < 0.0f)
            {
                p.Velocity.z = -p.Velocity.z * restitution;
                p.Velocity.x *= tangentialDamp;
                p.Velocity.y *= tangentialDamp;
            }
        }
        else if (p.Position.z > bMax.z)
        {
            p.Position.z = bMax.z;
            if (p.Velocity.z > 0.0f)
            {
                p.Velocity.z = -p.Velocity.z * restitution;
                p.Velocity.x *= tangentialDamp;
                p.Velocity.y *= tangentialDamp;
            }
        }
    }
}

void SphFluidSolver::RecomputeDensities()
{
    if (m_Particles.empty())
    {
        return;
    }
    RebuildSpatialHash();
    ComputeDensitiesHashed();
}

void SphFluidSolver::RecomputeForces()
{
    if (m_Particles.empty())
    {
        return;
    }
    RebuildSpatialHash();
    ComputeDensitiesHashed();
    ComputeForcesHashed();
}

void SphFluidSolver::Step(float dt)
{
    if (dt <= 0.0f || m_Particles.empty())
    {
        return;
    }
    RebuildSpatialHash();
    ComputeDensitiesHashed();
    ComputeForcesHashed();
    IntegrateAndEnforceBounds(dt);
}

void SphFluidSolver::StepSubsteps(float dt, int substeps)
{
    const int safeSubsteps = std::max(substeps, 1);
    const float subDt = dt / static_cast<float>(safeSubsteps);
    for (int s = 0; s < safeSubsteps; ++s)
    {
        Step(subDt);
    }
}

std::vector<float> SphFluidSolver::ComputeDensitiesBruteForce() const
{
    const std::size_t count = m_Particles.size();
    std::vector<float> densities(count, 0.0f);
    const float mass = m_Params.ParticleMass;
    const float h2 = m_HSquared;

    for (std::size_t i = 0; i < count; ++i)
    {
        float density = 0.0f;
        const Mathematics::Vector3& posI = m_Particles[i].Position;
        for (std::size_t j = 0; j < count; ++j)
        {
            const Mathematics::Vector3 diff = posI - m_Particles[j].Position;
            const float r2 = diff.LengthSquared();
            if (r2 < h2)
            {
                const float term = h2 - r2;
                density += mass * m_Poly6Coeff * term * term * term;
            }
        }
        densities[i] = std::max(density, kMinDensity);
    }

    return densities;
}

SphDiagnostics SphFluidSolver::ComputeDiagnostics() const
{
    SphDiagnostics diag;
    diag.ParticleCount = m_Particles.size();
    if (m_Particles.empty())
    {
        return diag;
    }

    double sumDensity = 0.0;
    double sumKinetic = 0.0;
    double comX = 0.0;
    double comY = 0.0;
    double comZ = 0.0;

    for (const SphParticle& p : m_Particles)
    {
        sumDensity += p.Density;
        diag.MaxDensity = std::max(diag.MaxDensity, p.Density);

        const float speedSq = p.Velocity.LengthSquared();
        const float speed = std::sqrt(speedSq);
        diag.MaxSpeed = std::max(diag.MaxSpeed, speed);
        sumKinetic += 0.5 * static_cast<double>(m_Params.ParticleMass) * static_cast<double>(speedSq);

        comX += p.Position.x;
        comY += p.Position.y;
        comZ += p.Position.z;

        const bool out =
            p.Position.x < m_Params.BoundsMin.x - 1.0e-4f ||
            p.Position.x > m_Params.BoundsMax.x + 1.0e-4f ||
            p.Position.y < m_Params.BoundsMin.y - 1.0e-4f ||
            p.Position.y > m_Params.BoundsMax.y + 1.0e-4f ||
            p.Position.z < m_Params.BoundsMin.z - 1.0e-4f ||
            p.Position.z > m_Params.BoundsMax.z + 1.0e-4f;
        if (out)
        {
            ++diag.OutOfBoundsCount;
        }
    }

    const float invCount = 1.0f / static_cast<float>(m_Particles.size());
    diag.AverageDensity = static_cast<float>(sumDensity * invCount);
    diag.KineticEnergy = static_cast<float>(sumKinetic);
    diag.CenterOfMass = Mathematics::Vector3{
        static_cast<float>(comX * invCount),
        static_cast<float>(comY * invCount),
        static_cast<float>(comZ * invCount)};
    return diag;
}

} // namespace GameEngine::FluidPhysics
