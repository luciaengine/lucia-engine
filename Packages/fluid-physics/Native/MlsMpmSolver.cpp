#include "MlsMpmSolver.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <utility>

namespace GameEngine::FluidPhysics
{
namespace
{

constexpr float kMinNodeMass = 1.0e-10f;
constexpr float kMinStretch = 1.0e-4f;
constexpr float kMaxStretch = 1.0e3f;
constexpr double kJacobiTolerance = 1.0e-12;
constexpr int kMaxJacobiSweeps = 24;
constexpr double kRankEpsilon = 1.0e-10;
constexpr float kSqrtTwoThirds = 0.8164965809f;
constexpr float kSqrtThreeHalves = 1.2247448714f;

struct BsplineWeights
{
    int BaseX = 0;
    int BaseY = 0;
    int BaseZ = 0;
    Mathematics::Vector3 WeightsX{};
    Mathematics::Vector3 WeightsY{};
    Mathematics::Vector3 WeightsZ{};
};

void ComputeAxisWeights(float gridCoord, int nodeCount, int& outBase, Mathematics::Vector3& outWeights)
{
    const int maxBase = std::max(0, nodeCount - 3);
    const int base = std::clamp(static_cast<int>(std::floor(gridCoord - 0.5f)), 0, maxBase);
    const float offset = gridCoord - static_cast<float>(base);
    outBase = base;
    outWeights.x = 0.5f * (1.5f - offset) * (1.5f - offset);
    outWeights.y = 0.75f - (offset - 1.0f) * (offset - 1.0f);
    outWeights.z = 0.5f * (offset - 0.5f) * (offset - 0.5f);
}

BsplineWeights ComputeStencilWeights(const Mathematics::Vector3& position,
                                     const Mathematics::Vector3& origin,
                                     float invCellSize,
                                     int countX,
                                     int countY,
                                     int countZ)
{
    const Mathematics::Vector3 gridPos = (position - origin) * invCellSize;
    BsplineWeights stencil{};
    ComputeAxisWeights(gridPos.x, countX, stencil.BaseX, stencil.WeightsX);
    ComputeAxisWeights(gridPos.y, countY, stencil.BaseY, stencil.WeightsY);
    ComputeAxisWeights(gridPos.z, countZ, stencil.BaseZ, stencil.WeightsZ);
    return stencil;
}

void ComputeLameParameters(const MpmConstitutiveParams& params, float& outMu, float& outLambda)
{
    const float youngs = std::max(params.YoungsModulus, 1.0f);
    const float poisson = std::clamp(params.PoissonsRatio, -0.45f, 0.49f);
    outMu = youngs / (2.0f * (1.0f + poisson));
    outLambda = (youngs * poisson) / ((1.0f + poisson) * (1.0f - 2.0f * poisson));
}

float ComputeSnowHardening(const MpmConstitutiveParams& params, float plasticDeterminant)
{
    if (params.Model != MpmMaterialModel::Snow)
    {
        return 1.0f;
    }
    const float exponent = std::clamp(params.SnowHardeningCoeff * (1.0f - plasticDeterminant), -8.0f, 8.0f);
    const float maxFactor = std::max(params.SnowMaxHardeningFactor, 1.0f);
    return std::clamp(std::exp(exponent), 0.1f, maxFactor);
}

Mathematics::Matrix3x3 OuterProduct(const Mathematics::Vector3& left, const Mathematics::Vector3& right)
{
    glm::mat3 result(0.0f);
    result[0] = glm::vec3(left.x * right.x, left.y * right.x, left.z * right.x);
    result[1] = glm::vec3(left.x * right.y, left.y * right.y, left.z * right.y);
    result[2] = glm::vec3(left.x * right.z, left.y * right.z, left.z * right.z);
    return Mathematics::Matrix3x3(result);
}

Mathematics::Matrix3x3 BuildFromSvd(const Mathematics::Matrix3x3& uMatrix,
                                    const Mathematics::Vector3& singularValues,
                                    const Mathematics::Matrix3x3& vMatrix)
{
    glm::mat3 scaledU(0.0f);
    scaledU[0] = uMatrix[0] * singularValues.x;
    scaledU[1] = uMatrix[1] * singularValues.y;
    scaledU[2] = uMatrix[2] * singularValues.z;
    return Mathematics::Matrix3x3(scaledU * glm::transpose(vMatrix.GetGLM()));
}

void SymmetricJacobiEigen3x3(const glm::dmat3& symmetricMatrix,
                              glm::dmat3& outEigenvectors,
                              glm::dvec3& outEigenvalues)
{
    glm::dmat3 work = symmetricMatrix;
    glm::dmat3 vectors(1.0);

    for (int sweep = 0; sweep < kMaxJacobiSweeps; ++sweep)
    {
        int pivotRow = 0;
        int pivotCol = 1;
        double maxOffDiag = std::abs(work[1][0]);

        const double off02 = std::abs(work[2][0]);
        if (off02 > maxOffDiag)
        {
            maxOffDiag = off02;
            pivotRow = 0;
            pivotCol = 2;
        }
        const double off12 = std::abs(work[2][1]);
        if (off12 > maxOffDiag)
        {
            maxOffDiag = off12;
            pivotRow = 1;
            pivotCol = 2;
        }

        if (maxOffDiag <= kJacobiTolerance)
        {
            break;
        }

        const double diagP = work[pivotRow][pivotRow];
        const double diagQ = work[pivotCol][pivotCol];
        const double offPQ = work[pivotCol][pivotRow];
        const double tau = (diagQ - diagP) / (2.0 * offPQ);
        const double signTau = (tau >= 0.0) ? 1.0 : -1.0;
        const double tangent = signTau / (std::abs(tau) + std::sqrt(1.0 + tau * tau));
        const double cosine = 1.0 / std::sqrt(1.0 + tangent * tangent);
        const double sine = tangent * cosine;

        work[pivotRow][pivotRow] = diagP - tangent * offPQ;
        work[pivotCol][pivotCol] = diagQ + tangent * offPQ;
        work[pivotCol][pivotRow] = 0.0;
        work[pivotRow][pivotCol] = 0.0;

        for (int axis = 0; axis < 3; ++axis)
        {
            if (axis == pivotRow || axis == pivotCol)
            {
                continue;
            }
            const double valP = work[pivotRow][axis];
            const double valQ = work[pivotCol][axis];
            const double nextP = cosine * valP - sine * valQ;
            const double nextQ = sine * valP + cosine * valQ;
            work[pivotRow][axis] = nextP;
            work[axis][pivotRow] = nextP;
            work[pivotCol][axis] = nextQ;
            work[axis][pivotCol] = nextQ;
        }

        for (int row = 0; row < 3; ++row)
        {
            const double vecP = vectors[pivotRow][row];
            const double vecQ = vectors[pivotCol][row];
            vectors[pivotRow][row] = cosine * vecP - sine * vecQ;
            vectors[pivotCol][row] = sine * vecP + cosine * vecQ;
        }
    }

    outEigenvectors = vectors;
    outEigenvalues = glm::dvec3(work[0][0], work[1][1], work[2][2]);
}

glm::dvec3 PickOrthogonalUnit(const glm::dvec3& axis)
{
    const glm::dvec3 reference = (std::abs(axis.x) < 0.8)
                                     ? glm::dvec3(1.0, 0.0, 0.0)
                                     : glm::dvec3(0.0, 1.0, 0.0);
    return glm::normalize(glm::cross(axis, reference));
}

void CompleteRightHandedBasis(glm::dmat3& basis, int validCount)
{
    if (validCount == 0)
    {
        basis = glm::dmat3(1.0);
        return;
    }
    if (validCount == 1)
    {
        basis[1] = PickOrthogonalUnit(basis[0]);
        basis[2] = glm::normalize(glm::cross(basis[0], basis[1]));
        return;
    }
    if (validCount == 2)
    {
        basis[2] = glm::normalize(glm::cross(basis[0], basis[1]));
    }
}

void ApplySnowYield(const MpmConstitutiveParams& params,
                    MpmParticle& particle,
                    Mathematics::Vector3& singularValues)
{
    const float minSigma = std::max(kMinStretch, 1.0f - std::clamp(params.SnowCriticalCompression, 0.0f, 0.95f));
    const float maxSigma = std::max(minSigma, 1.0f + std::max(params.SnowCriticalStretch, 0.0f));
    float plasticRatio = 1.0f;

    for (std::size_t axis = 0u; axis < 3u; ++axis)
    {
        const float raw = std::max(singularValues[axis], kMinStretch);
        const float clamped = std::clamp(raw, minSigma, maxSigma);
        plasticRatio *= raw / clamped;
        singularValues[axis] = clamped;
    }

    particle.PlasticDeterminant = std::clamp(particle.PlasticDeterminant * plasticRatio, 0.05f, 10.0f);
}

void ApplyDruckerPragerYield(const MpmConstitutiveParams& params,
                             Mathematics::Vector3& singularValues)
{
    float mu = 0.0f;
    float lambda = 0.0f;
    ComputeLameParameters(params, mu, lambda);

    const float phiRad = std::clamp(params.FrictionAngleDeg, 0.0f, 80.0f) * (std::numbers::pi_v<float> / 180.0f);
    const float sinPhi = std::sin(phiRad);
    const float alpha = std::sqrt(2.0f / 3.0f) * (2.0f * sinPhi / std::max(3.0f - sinPhi, 1.0e-3f));
    const float bulkScale = (3.0f * lambda + 2.0f * mu) / std::max(2.0f * mu, 1.0e-4f);
    const float cohesionOffset = std::max(params.Cohesion, 0.0f) / std::max(2.0f * mu, 1.0e-4f);

    const float logEps0 = std::log(std::max(singularValues.x, kMinStretch));
    const float logEps1 = std::log(std::max(singularValues.y, kMinStretch));
    const float logEps2 = std::log(std::max(singularValues.z, kMinStretch));
    const float traceEps = logEps0 + logEps1 + logEps2;
    const float meanEps = traceEps / 3.0f;

    const float dev0 = logEps0 - meanEps;
    const float dev1 = logEps1 - meanEps;
    const float dev2 = logEps2 - meanEps;
    const float devNorm = std::sqrt(dev0 * dev0 + dev1 * dev1 + dev2 * dev2);

    const float maxTrace = (alpha > 1.0e-6f) ? (cohesionOffset / (alpha * bulkScale)) : 0.0f;
    if (traceEps >= maxTrace)
    {
        const float apexSigma = std::exp(maxTrace / 3.0f);
        singularValues = Mathematics::Vector3(apexSigma, apexSigma, apexSigma);
        return;
    }

    const float deltaGamma = devNorm + (bulkScale * alpha * traceEps - cohesionOffset);
    if (deltaGamma <= 0.0f || devNorm <= 1.0e-8f)
    {
        return;
    }

    const float scale = std::max(0.0f, 1.0f - deltaGamma / devNorm);
    singularValues.x = std::clamp(std::exp(meanEps + dev0 * scale), kMinStretch, kMaxStretch);
    singularValues.y = std::clamp(std::exp(meanEps + dev1 * scale), kMinStretch, kMaxStretch);
    singularValues.z = std::clamp(std::exp(meanEps + dev2 * scale), kMinStretch, kMaxStretch);
}

void ApplyPlasticCrumpleYield(const MpmConstitutiveParams& params,
                              MpmParticle& particle,
                              Mathematics::Vector3& singularValues)
{
    float mu = 0.0f;
    float lambda = 0.0f;
    ComputeLameParameters(params, mu, lambda);

    const float logEps0 = std::log(std::max(singularValues.x, kMinStretch));
    const float logEps1 = std::log(std::max(singularValues.y, kMinStretch));
    const float logEps2 = std::log(std::max(singularValues.z, kMinStretch));
    const float meanEps = (logEps0 + logEps1 + logEps2) / 3.0f;

    const float dev0 = logEps0 - meanEps;
    const float dev1 = logEps1 - meanEps;
    const float dev2 = logEps2 - meanEps;
    const float devNorm = std::sqrt(dev0 * dev0 + dev1 * dev1 + dev2 * dev2);
    if (devNorm <= 1.0e-8f)
    {
        return;
    }

    const float vonMisesStress = kSqrtThreeHalves * 2.0f * mu * devNorm;
    const float hardening = std::max(params.IsotropicHardeningModulus, 0.0f);
    const float currentYield = std::max(params.YieldStress, 0.0f) + hardening * particle.PlasticStrain;
    if (vonMisesStress <= currentYield)
    {
        return;
    }

    const float yieldStrain = kSqrtTwoThirds * (currentYield / std::max(2.0f * mu, 1.0e-4f));
    const float denominator = 1.0f + hardening / std::max(3.0f * mu, 1.0e-4f);
    const float deltaGamma = std::max(0.0f, (devNorm - yieldStrain) / denominator);
    const float scale = std::max(0.0f, 1.0f - deltaGamma / devNorm);

    singularValues.x = std::clamp(std::exp(meanEps + dev0 * scale), kMinStretch, kMaxStretch);
    singularValues.y = std::clamp(std::exp(meanEps + dev1 * scale), kMinStretch, kMaxStretch);
    singularValues.z = std::clamp(std::exp(meanEps + dev2 * scale), kMinStretch, kMaxStretch);
    particle.PlasticStrain += kSqrtTwoThirds * deltaGamma;
}

float ComputePeakCauchyStress(const MpmConstitutiveParams& params,
                              const Mathematics::Vector3& singularValues,
                              float plasticDeterminant,
                              std::size_t& outPrincipalAxis)
{
    float mu = 0.0f;
    float lambda = 0.0f;
    ComputeLameParameters(params, mu, lambda);
    const float hardening = ComputeSnowHardening(params, plasticDeterminant);
    mu *= hardening;
    lambda *= hardening;

    const float s0 = singularValues.x;
    const float s1 = singularValues.y;
    const float s2 = singularValues.z;
    const float det = std::max(std::abs(s0 * s1 * s2), kMinStretch);

    Mathematics::Vector3 principalStresses{};
    float maxAbsStress = 0.0f;
    outPrincipalAxis = 0u;

    for (std::size_t axis = 0u; axis < 3u; ++axis)
    {
        const float sigma = singularValues[axis];
        const float kirchhoffDiag = 2.0f * mu * sigma * (sigma - 1.0f) + lambda * (det - 1.0f) * det;
        const float cauchyDiag = kirchhoffDiag / det;
        principalStresses[axis] = cauchyDiag;
        if (std::abs(cauchyDiag) > maxAbsStress)
        {
            maxAbsStress = std::abs(cauchyDiag);
            outPrincipalAxis = axis;
        }
    }

    const float diff01 = principalStresses.x - principalStresses.y;
    const float diff12 = principalStresses.y - principalStresses.z;
    const float diff20 = principalStresses.z - principalStresses.x;
    const float vonMises = std::sqrt(0.5f * (diff01 * diff01 + diff12 * diff12 + diff20 * diff20));
    const float maxTensile = std::max({principalStresses.x, principalStresses.y, principalStresses.z, 0.0f});
    return std::max(vonMises, maxTensile);
}

void ApplyWallFriction(float normalDelta,
                       float frictionCoeff,
                       float& tangentialA,
                       float& tangentialB)
{
    if (frictionCoeff <= 0.0f || normalDelta <= 0.0f)
    {
        return;
    }
    const float tangentialSpeed = std::sqrt(tangentialA * tangentialA + tangentialB * tangentialB);
    if (tangentialSpeed <= 1.0e-8f)
    {
        return;
    }
    const float maxDrop = frictionCoeff * normalDelta;
    const float scale = std::max(0.0f, 1.0f - maxDrop / tangentialSpeed);
    tangentialA *= scale;
    tangentialB *= scale;
}

} // namespace

MlsMpmSolver::MlsMpmSolver(const MpmSolverParameters& params)
{
    Configure(params);
}

void MlsMpmSolver::Configure(const MpmSolverParameters& params)
{
    m_Params = params;
    m_Params.Nx = std::max(m_Params.Nx, 6);
    m_Params.Ny = std::max(m_Params.Ny, 6);
    m_Params.Nz = std::max(m_Params.Nz, 6);
    m_Params.CellSize = std::max(m_Params.CellSize, 1.0e-4f);
    const int maxPadding = std::max(1, (std::min({m_Params.Nx, m_Params.Ny, m_Params.Nz}) - 2) / 2);
    m_Params.BoundaryPadding = std::clamp(m_Params.BoundaryPadding, 1, maxPadding);
    m_Params.BoundaryFriction = Math::Clamp01(m_Params.BoundaryFriction);
    m_Params.ParticleDamping = Math::Clamp01(m_Params.ParticleDamping);

    m_Materials.clear();
    m_Materials.push_back(m_Params.DefaultMaterial);

    const std::size_t nodeCount =
        static_cast<std::size_t>(m_Params.Nx) *
        static_cast<std::size_t>(m_Params.Ny) *
        static_cast<std::size_t>(m_Params.Nz);
    m_Grid.assign(nodeCount, GridNode{});
    m_PendingImpulses.clear();
    m_FractureEvents.clear();
    m_ActiveNodeCount = 0u;
}

std::uint32_t MlsMpmSolver::RegisterMaterial(const MpmConstitutiveParams& material)
{
    const std::uint32_t materialId = static_cast<std::uint32_t>(m_Materials.size());
    m_Materials.push_back(material);
    return materialId;
}

void MlsMpmSolver::SetMaterial(std::uint32_t materialId, const MpmConstitutiveParams& material)
{
    if (materialId >= m_Materials.size())
    {
        m_Materials.resize(static_cast<std::size_t>(materialId) + 1u, m_Params.DefaultMaterial);
    }
    m_Materials[materialId] = material;
}

const MpmConstitutiveParams& MlsMpmSolver::GetMaterial(std::uint32_t materialId) const
{
    if (materialId < m_Materials.size())
    {
        return m_Materials[materialId];
    }
    return m_Materials.front();
}

void MlsMpmSolver::SetCustomYieldModel(MpmYieldCallback callback)
{
    m_CustomYieldModel = std::move(callback);
}

void MlsMpmSolver::SetGridImpulseHook(MpmGridImpulseHook hook)
{
    m_GridImpulseHook = std::move(hook);
}

void MlsMpmSolver::ClearParticles()
{
    m_Particles.clear();
    m_FractureEvents.clear();
    m_PendingImpulses.clear();
    m_NextParticleId = 1u;
    ResetGrid();
}

std::uint32_t MlsMpmSolver::AddParticle(const MpmParticle& particle)
{
    MpmParticle copy = particle;
    if (copy.Id == 0u)
    {
        copy.Id = m_NextParticleId++;
    }
    else if (copy.Id >= m_NextParticleId)
    {
        m_NextParticleId = copy.Id + 1u;
    }
    copy.Mass = std::max(copy.Mass, 1.0e-6f);
    copy.Volume = std::max(copy.Volume, 1.0e-9f);
    copy.PlasticDeterminant = std::max(copy.PlasticDeterminant, 0.05f);
    ClampParticlePosition(copy.Position, copy.Velocity);
    m_Particles.push_back(copy);
    return copy.Id;
}

void MlsMpmSolver::InitializeBlock(const Mathematics::Vector3& blockMin,
                                   const Mathematics::Vector3& blockMax,
                                   int particlesPerCellAxis,
                                   float density,
                                   std::uint32_t materialId,
                                   const Mathematics::Vector3& initialVelocity)
{
    const int ppc = std::max(particlesPerCellAxis, 1);
    const float spacing = m_Params.CellSize / static_cast<float>(ppc);
    const float halfStep = spacing * 0.5f;
    const float particleVolume = spacing * spacing * spacing;
    const float particleMass = std::max(density, 1.0e-3f) * particleVolume;

    const int countX = std::max(1, static_cast<int>(std::floor((blockMax.x - blockMin.x) / spacing + 1.0e-4f)));
    const int countY = std::max(1, static_cast<int>(std::floor((blockMax.y - blockMin.y) / spacing + 1.0e-4f)));
    const int countZ = std::max(1, static_cast<int>(std::floor((blockMax.z - blockMin.z) / spacing + 1.0e-4f)));

    for (int cellZ = 0; cellZ < countZ; ++cellZ)
    {
        for (int cellY = 0; cellY < countY; ++cellY)
        {
            for (int cellX = 0; cellX < countX; ++cellX)
            {
                MpmParticle particle{};
                particle.Position = Mathematics::Vector3{
                    blockMin.x + halfStep + static_cast<float>(cellX) * spacing,
                    blockMin.y + halfStep + static_cast<float>(cellY) * spacing,
                    blockMin.z + halfStep + static_cast<float>(cellZ) * spacing};
                particle.Velocity = initialVelocity;
                particle.Mass = particleMass;
                particle.Volume = particleVolume;
                particle.MaterialId = materialId;
                AddParticle(particle);
            }
        }
    }
}

void MlsMpmSolver::QueueExternalImpulse(const Mathematics::Vector3& worldPosition,
                                        const Mathematics::Vector3& impulse)
{
    m_PendingImpulses.push_back(PendingImpulse{worldPosition, impulse});
}

void MlsMpmSolver::Step(float dt, std::span<MpmCoupledBody> coupledBodies)
{
    if (dt <= 0.0f || m_Particles.empty())
    {
        return;
    }

    ParticleToGrid(dt);
    UpdateGrid(dt, coupledBodies);
    GridToParticle(dt);
}

void MlsMpmSolver::ParticleToGrid(float dt)
{
    ResetGrid();
    const float cellSize = m_Params.CellSize;
    const float invCellSize = 1.0f / cellSize;
    const float invInertia = 4.0f * invCellSize * invCellSize;

    for (const MpmParticle& particle : m_Particles)
    {
        const MpmConstitutiveParams& material = GetMaterial(particle.MaterialId);
        Mathematics::Matrix3x3 uMatrix = Mathematics::Matrix3x3::Identity();
        Mathematics::Vector3 singularValues{1.0f, 1.0f, 1.0f};
        Mathematics::Matrix3x3 vMatrix = Mathematics::Matrix3x3::Identity();
        ComputePolarSvd(particle.DeformationGradient, uMatrix, singularValues, vMatrix);

        if (particle.Fractured && material.SoftenOnFracture)
        {
            singularValues.x = std::min(singularValues.x, 1.0f);
            singularValues.y = std::min(singularValues.y, 1.0f);
            singularValues.z = std::min(singularValues.z, 1.0f);
        }

        const Mathematics::Matrix3x3 kirchhoffStress =
            EvaluateKirchhoffStress(material, uMatrix, singularValues, particle.PlasticDeterminant);

        const glm::mat3 affineGlm =
            (-dt * invInertia * particle.Volume) * kirchhoffStress.GetGLM() +
            particle.Mass * particle.AffineVelocity.GetGLM();
        const Mathematics::Matrix3x3 affineMomentum(affineGlm);

        const BsplineWeights stencil = ComputeStencilWeights(
            particle.Position, m_Params.Origin, invCellSize,
            m_Params.Nx, m_Params.Ny, m_Params.Nz);

        for (int offsetZ = 0; offsetZ < 3; ++offsetZ)
        {
            const int cellZ = stencil.BaseZ + offsetZ;
            const float weightZ = stencil.WeightsZ[static_cast<std::size_t>(offsetZ)];
            for (int offsetY = 0; offsetY < 3; ++offsetY)
            {
                const int cellY = stencil.BaseY + offsetY;
                const float weightYZ = weightZ * stencil.WeightsY[static_cast<std::size_t>(offsetY)];
                for (int offsetX = 0; offsetX < 3; ++offsetX)
                {
                    const int cellX = stencil.BaseX + offsetX;
                    const float weight = weightYZ * stencil.WeightsX[static_cast<std::size_t>(offsetX)];
                    if (weight <= 0.0f)
                    {
                        continue;
                    }
                    const Mathematics::Vector3 deltaPos =
                        NodePosition(cellX, cellY, cellZ) - particle.Position;
                    const Mathematics::Vector3 momentumContribution =
                        (particle.Velocity * particle.Mass + affineMomentum.Transform(deltaPos)) * weight;

                    GridNode& node = m_Grid[NodeIndex(cellX, cellY, cellZ)];
                    node.Mass += particle.Mass * weight;
                    node.Momentum = node.Momentum + momentumContribution;
                }
            }
        }
    }
}

void MlsMpmSolver::UpdateGrid(float dt, std::span<MpmCoupledBody> coupledBodies)
{
    for (MpmCoupledBody& body : coupledBodies)
    {
        body.OutImpulseApplied = Mathematics::Vector3{};
    }

    const float invCellSize = 1.0f / m_Params.CellSize;
    for (const PendingImpulse& pending : m_PendingImpulses)
    {
        const BsplineWeights stencil = ComputeStencilWeights(
            pending.WorldPosition, m_Params.Origin, invCellSize,
            m_Params.Nx, m_Params.Ny, m_Params.Nz);
        for (int offsetZ = 0; offsetZ < 3; ++offsetZ)
        {
            const float weightZ = stencil.WeightsZ[static_cast<std::size_t>(offsetZ)];
            for (int offsetY = 0; offsetY < 3; ++offsetY)
            {
                const float weightYZ = weightZ * stencil.WeightsY[static_cast<std::size_t>(offsetY)];
                for (int offsetX = 0; offsetX < 3; ++offsetX)
                {
                    const float weight = weightYZ * stencil.WeightsX[static_cast<std::size_t>(offsetX)];
                    GridNode& node = m_Grid[NodeIndex(stencil.BaseX + offsetX,
                                                      stencil.BaseY + offsetY,
                                                      stencil.BaseZ + offsetZ)];
                    if (node.Mass > kMinNodeMass)
                    {
                        node.Momentum = node.Momentum + pending.Impulse * weight;
                    }
                }
            }
        }
    }
    m_PendingImpulses.clear();

    std::size_t activeNodes = 0u;
    for (int cellZ = 0; cellZ < m_Params.Nz; ++cellZ)
    {
        for (int cellY = 0; cellY < m_Params.Ny; ++cellY)
        {
            for (int cellX = 0; cellX < m_Params.Nx; ++cellX)
            {
                GridNode& node = m_Grid[NodeIndex(cellX, cellY, cellZ)];
                if (node.Mass <= kMinNodeMass)
                {
                    node.Momentum = Mathematics::Vector3{};
                    node.Mass = 0.0f;
                    continue;
                }

                ++activeNodes;
                Mathematics::Vector3 velocity = node.Momentum / node.Mass + m_Params.Gravity * dt;
                const Mathematics::Vector3 nodePos = NodePosition(cellX, cellY, cellZ);

                if (m_GridImpulseHook)
                {
                    Mathematics::Vector3 externalImpulse{};
                    m_GridImpulseHook(nodePos, velocity, node.Mass, externalImpulse);
                    velocity = velocity + externalImpulse / node.Mass;
                }

                if (!coupledBodies.empty())
                {
                    ApplyCoupledBodiesToNode(nodePos, node.Mass, velocity, coupledBodies);
                }

                ApplyBoundaryConditions(cellX, cellY, cellZ, velocity);
                node.Momentum = velocity;
            }
        }
    }

    for (MpmCoupledBody& body : coupledBodies)
    {
        if (body.Mass > 0.0f)
        {
            body.Velocity = body.Velocity + body.OutImpulseApplied / body.Mass;
        }
    }

    m_ActiveNodeCount = activeNodes;
}

void MlsMpmSolver::GridToParticle(float dt)
{
    const float cellSize = m_Params.CellSize;
    const float invCellSize = 1.0f / cellSize;
    const float invInertia = 4.0f * invCellSize * invCellSize;
    const float dampingScale = 1.0f - m_Params.ParticleDamping;

    for (std::size_t particleIndex = 0u; particleIndex < m_Particles.size(); ++particleIndex)
    {
        MpmParticle& particle = m_Particles[particleIndex];
        const BsplineWeights stencil = ComputeStencilWeights(
            particle.Position, m_Params.Origin, invCellSize,
            m_Params.Nx, m_Params.Ny, m_Params.Nz);

        Mathematics::Vector3 newVelocity{};
        glm::mat3 newAffine(0.0f);

        for (int offsetZ = 0; offsetZ < 3; ++offsetZ)
        {
            const int cellZ = stencil.BaseZ + offsetZ;
            const float weightZ = stencil.WeightsZ[static_cast<std::size_t>(offsetZ)];
            for (int offsetY = 0; offsetY < 3; ++offsetY)
            {
                const int cellY = stencil.BaseY + offsetY;
                const float weightYZ = weightZ * stencil.WeightsY[static_cast<std::size_t>(offsetY)];
                for (int offsetX = 0; offsetX < 3; ++offsetX)
                {
                    const int cellX = stencil.BaseX + offsetX;
                    const float weight = weightYZ * stencil.WeightsX[static_cast<std::size_t>(offsetX)];
                    if (weight <= 0.0f)
                    {
                        continue;
                    }
                    const GridNode& node = m_Grid[NodeIndex(cellX, cellY, cellZ)];
                    const Mathematics::Vector3 nodeVelocity = node.Momentum;
                    const Mathematics::Vector3 deltaPos =
                        NodePosition(cellX, cellY, cellZ) - particle.Position;

                    newVelocity = newVelocity + nodeVelocity * weight;
                    newAffine += (invInertia * weight) * OuterProduct(nodeVelocity, deltaPos).GetGLM();
                }
            }
        }

        particle.Velocity = newVelocity * dampingScale;
        particle.AffineVelocity = Mathematics::Matrix3x3(newAffine * dampingScale);
        particle.Position = particle.Position + particle.Velocity * dt;
        ClampParticlePosition(particle.Position, particle.Velocity);

        const glm::mat3 trialDeformation =
            (glm::mat3(1.0f) + dt * particle.AffineVelocity.GetGLM()) * particle.DeformationGradient.GetGLM();
        particle.DeformationGradient = Mathematics::Matrix3x3(trialDeformation);

        const MpmConstitutiveParams& material = GetMaterial(particle.MaterialId);
        ApplyConstitutiveYield(particle, material, particleIndex);
    }
}

std::vector<MpmFractureEvent> MlsMpmSolver::ConsumeFractureEvents()
{
    std::vector<MpmFractureEvent> drained;
    drained.swap(m_FractureEvents);
    return drained;
}

MpmDiagnostics MlsMpmSolver::ComputeDiagnostics() const
{
    MpmDiagnostics diag{};
    diag.ParticleCount = m_Particles.size();
    diag.ActiveNodeCount = m_ActiveNodeCount;

    Mathematics::Vector3 weightedPos{};
    for (const MpmParticle& particle : m_Particles)
    {
        if (particle.Fractured)
        {
            ++diag.FracturedParticleCount;
        }
        const float speedSq = particle.Velocity.LengthSquared();
        diag.TotalMass += particle.Mass;
        diag.KineticEnergy += 0.5f * particle.Mass * speedSq;
        diag.MaxSpeed = std::max(diag.MaxSpeed, std::sqrt(speedSq));
        diag.TotalMomentum = diag.TotalMomentum + particle.Velocity * particle.Mass;
        weightedPos = weightedPos + particle.Position * particle.Mass;
    }

    if (diag.TotalMass > 0.0f)
    {
        diag.CenterOfMass = weightedPos / diag.TotalMass;
    }
    return diag;
}

bool MlsMpmSolver::ComputePolarSvd(const Mathematics::Matrix3x3& matrix,
                                   Mathematics::Matrix3x3& outU,
                                   Mathematics::Vector3& outSingularValues,
                                   Mathematics::Matrix3x3& outV)
{
    const glm::dmat3 input(matrix.GetGLM());
    const glm::dmat3 gram = glm::transpose(input) * input;

    glm::dmat3 eigenVecs(1.0);
    glm::dvec3 eigenVals(0.0);
    SymmetricJacobiEigen3x3(gram, eigenVecs, eigenVals);

    std::array<int, 3> order{0, 1, 2};
    std::sort(order.begin(), order.end(), [&eigenVals](int first, int second) {
        return eigenVals[first] > eigenVals[second];
    });

    glm::dmat3 vMat(1.0);
    glm::dvec3 sigmas(0.0);
    for (int col = 0; col < 3; ++col)
    {
        vMat[col] = glm::normalize(eigenVecs[order[static_cast<std::size_t>(col)]]);
        sigmas[col] = std::sqrt(std::max(eigenVals[order[static_cast<std::size_t>(col)]], 0.0));
    }

    if (glm::determinant(vMat) < 0.0)
    {
        vMat[2] = -vMat[2];
    }

    const glm::dmat3 projected = input * vMat;
    glm::dmat3 uMat(0.0);
    int validCount = 0;
    for (int col = 0; col < 3; ++col)
    {
        glm::dvec3 candidate = projected[col];
        for (int prev = 0; prev < validCount; ++prev)
        {
            candidate -= glm::dot(candidate, uMat[prev]) * uMat[prev];
        }
        const double length = glm::length(candidate);
        if (length > kRankEpsilon)
        {
            uMat[validCount] = candidate / length;
            ++validCount;
        }
    }

    CompleteRightHandedBasis(uMat, validCount);
    if (glm::determinant(uMat) < 0.0)
    {
        uMat[2] = -uMat[2];
        sigmas[2] = -sigmas[2];
    }

    outU = Mathematics::Matrix3x3(glm::mat3(uMat));
    outV = Mathematics::Matrix3x3(glm::mat3(vMat));
    outSingularValues = Mathematics::Vector3(
        static_cast<float>(sigmas[0]),
        static_cast<float>(sigmas[1]),
        static_cast<float>(sigmas[2]));
    return true;
}

Mathematics::Matrix3x3 MlsMpmSolver::EvaluateKirchhoffStress(const MpmConstitutiveParams& params,
                                                             const Mathematics::Matrix3x3& uMatrix,
                                                             const Mathematics::Vector3& singularValues,
                                                             float plasticDeterminant)
{
    float mu = 0.0f;
    float lambda = 0.0f;
    ComputeLameParameters(params, mu, lambda);

    const float hardening = ComputeSnowHardening(params, plasticDeterminant);
    mu *= hardening;
    lambda *= hardening;

    const float s0 = singularValues.x;
    const float s1 = singularValues.y;
    const float s2 = singularValues.z;
    const float det = s0 * s1 * s2;
    const float volTerm = lambda * (det - 1.0f) * det;

    const float diag0 = 2.0f * mu * s0 * (s0 - 1.0f) + volTerm;
    const float diag1 = 2.0f * mu * s1 * (s1 - 1.0f) + volTerm;
    const float diag2 = 2.0f * mu * s2 * (s2 - 1.0f) + volTerm;

    glm::mat3 scaledU(0.0f);
    scaledU[0] = uMatrix[0] * diag0;
    scaledU[1] = uMatrix[1] * diag1;
    scaledU[2] = uMatrix[2] * diag2;
    return Mathematics::Matrix3x3(scaledU * glm::transpose(uMatrix.GetGLM()));
}

std::size_t MlsMpmSolver::NodeIndex(int cellX, int cellY, int cellZ) const
{
    return (static_cast<std::size_t>(cellZ) * static_cast<std::size_t>(m_Params.Ny) +
            static_cast<std::size_t>(cellY)) *
               static_cast<std::size_t>(m_Params.Nx) +
           static_cast<std::size_t>(cellX);
}

Mathematics::Vector3 MlsMpmSolver::NodePosition(int cellX, int cellY, int cellZ) const
{
    const float dx = m_Params.CellSize;
    return Mathematics::Vector3{
        m_Params.Origin.x + static_cast<float>(cellX) * dx,
        m_Params.Origin.y + static_cast<float>(cellY) * dx,
        m_Params.Origin.z + static_cast<float>(cellZ) * dx};
}

void MlsMpmSolver::ResetGrid()
{
    for (GridNode& node : m_Grid)
    {
        node.Momentum = Mathematics::Vector3{};
        node.Mass = 0.0f;
    }
    m_ActiveNodeCount = 0u;
}

void MlsMpmSolver::ApplyBoundaryConditions(int cellX,
                                           int cellY,
                                           int cellZ,
                                           Mathematics::Vector3& velocity) const
{
    const int pad = m_Params.BoundaryPadding;
    const bool sticky = (m_Params.BoundaryMode == MpmBoundaryMode::Sticky);
    const float friction = m_Params.BoundaryFriction;

    auto enforceAxis = [sticky, friction](bool hitMin, bool hitMax,
                                          float& normalVel, float& tangentA, float& tangentB)
    {
        if (hitMin && normalVel < 0.0f)
        {
            const float delta = -normalVel;
            normalVel = 0.0f;
            if (sticky)
            {
                tangentA = 0.0f;
                tangentB = 0.0f;
            }
            else
            {
                ApplyWallFriction(delta, friction, tangentA, tangentB);
            }
        }
        else if (hitMax && normalVel > 0.0f)
        {
            const float delta = normalVel;
            normalVel = 0.0f;
            if (sticky)
            {
                tangentA = 0.0f;
                tangentB = 0.0f;
            }
            else
            {
                ApplyWallFriction(delta, friction, tangentA, tangentB);
            }
        }
    };

    enforceAxis(cellX < pad, cellX >= m_Params.Nx - pad, velocity.x, velocity.y, velocity.z);
    enforceAxis(cellY < pad, cellY >= m_Params.Ny - pad, velocity.y, velocity.x, velocity.z);
    enforceAxis(cellZ < pad, cellZ >= m_Params.Nz - pad, velocity.z, velocity.x, velocity.y);
}

void MlsMpmSolver::ApplyCoupledBodiesToNode(const Mathematics::Vector3& nodePos,
                                            float nodeMass,
                                            Mathematics::Vector3& velocity,
                                            std::span<MpmCoupledBody> coupledBodies) const
{
    for (MpmCoupledBody& body : coupledBodies)
    {
        const float radius = std::max(body.Radius, 1.0e-4f);
        const Mathematics::Vector3 offset = nodePos - body.Position;
        const float distSq = offset.LengthSquared();
        if (distSq > radius * radius)
        {
            continue;
        }

        const Mathematics::Vector3 normal = (distSq > 1.0e-12f)
                                                ? (offset / std::sqrt(distSq))
                                                : Mathematics::Vector3{0.0f, 1.0f, 0.0f};
        const Mathematics::Vector3 relVel = velocity - body.Velocity;
        const float normalSpeed = Mathematics::Vector3::Dot(relVel, normal);
        if (normalSpeed >= 0.0f)
        {
            continue;
        }

        const float invNodeMass = 1.0f / nodeMass;
        const float invBodyMass = (body.Mass > 0.0f) ? (1.0f / body.Mass) : 0.0f;
        const float restitution = Math::Clamp01(body.Restitution);
        const float normalImpulseMag = -(1.0f + restitution) * normalSpeed / (invNodeMass + invBodyMass);

        Mathematics::Vector3 tangent = relVel - normal * normalSpeed;
        const float tangentSpeed = tangent.Length();
        Mathematics::Vector3 impulse = normal * normalImpulseMag;
        if (tangentSpeed > 1.0e-6f && body.Friction > 0.0f)
        {
            const Mathematics::Vector3 tangentDir = tangent / tangentSpeed;
            const float maxFriction = body.Friction * normalImpulseMag;
            const float frictionMag = std::min(tangentSpeed / (invNodeMass + invBodyMass), maxFriction);
            impulse = impulse - tangentDir * frictionMag;
        }

        velocity = velocity + impulse * invNodeMass;
        body.OutImpulseApplied = body.OutImpulseApplied - impulse;
    }
}

void MlsMpmSolver::ApplyConstitutiveYield(MpmParticle& particle,
                                          const MpmConstitutiveParams& params,
                                          std::size_t particleIndex)
{
    Mathematics::Matrix3x3 uMatrix = Mathematics::Matrix3x3::Identity();
    Mathematics::Vector3 singularValues{1.0f, 1.0f, 1.0f};
    Mathematics::Matrix3x3 vMatrix = Mathematics::Matrix3x3::Identity();
    ComputePolarSvd(particle.DeformationGradient, uMatrix, singularValues, vMatrix);

    if (params.EnableBrittleFracture && !particle.Fractured)
    {
        std::size_t principalAxis = 0u;
        const float peakStress = ComputePeakCauchyStress(
            params, singularValues, particle.PlasticDeterminant, principalAxis);
        const float peakStretch = std::max({singularValues.x, singularValues.y, singularValues.z});
        const bool stressTripped =
            params.FractureStressThreshold > 0.0f && peakStress >= params.FractureStressThreshold;
        const bool stretchTripped =
            params.FractureStretchThreshold > 1.0f && peakStretch >= params.FractureStretchThreshold;

        if (stressTripped || stretchTripped)
        {
            particle.Fractured = true;
            particle.Damage = 1.0f;

            MpmFractureEvent event{};
            event.ParticleId = particle.Id;
            event.MaterialId = particle.MaterialId;
            event.ParticleIndex = particleIndex;
            event.Position = particle.Position;
            event.Velocity = particle.Velocity;
            event.PrincipalDirection = Mathematics::Vector3(uMatrix[static_cast<int>(principalAxis)]).NormalizeOr(
                Mathematics::Vector3{0.0f, 1.0f, 0.0f});
            event.PeakStress = peakStress;
            event.PeakStretch = peakStretch;
            event.FragmentMass = particle.Mass;
            m_FractureEvents.push_back(event);

            if (params.SoftenOnFracture)
            {
                singularValues = Mathematics::Vector3{1.0f, 1.0f, 1.0f};
                particle.DeformationGradient = Mathematics::Matrix3x3::Identity();
                return;
            }
        }
    }

    switch (params.Model)
    {
    case MpmMaterialModel::Elastic:
        break;
    case MpmMaterialModel::Snow:
        ApplySnowYield(params, particle, singularValues);
        break;
    case MpmMaterialModel::DruckerPragerSandMud:
        ApplyDruckerPragerYield(params, singularValues);
        break;
    case MpmMaterialModel::PlasticCrumple:
        ApplyPlasticCrumpleYield(params, particle, singularValues);
        break;
    }

    if (m_CustomYieldModel)
    {
        m_CustomYieldModel(particle, params, singularValues);
    }

    if (particle.Fractured && params.SoftenOnFracture)
    {
        singularValues.x = std::min(singularValues.x, 1.0f);
        singularValues.y = std::min(singularValues.y, 1.0f);
        singularValues.z = std::min(singularValues.z, 1.0f);
    }

    particle.DeformationGradient = BuildFromSvd(uMatrix, singularValues, vMatrix);
}

void MlsMpmSolver::ClampParticlePosition(Mathematics::Vector3& position,
                                         Mathematics::Vector3& velocity) const
{
    const float dx = m_Params.CellSize;
    const float padDist = static_cast<float>(m_Params.BoundaryPadding) * dx;
    const float minSafe = 0.55f * dx;

    const float minX = m_Params.Origin.x + std::max(minSafe, padDist * 0.5f);
    const float minY = m_Params.Origin.y + std::max(minSafe, padDist * 0.5f);
    const float minZ = m_Params.Origin.z + std::max(minSafe, padDist * 0.5f);
    const float maxX = m_Params.Origin.x + static_cast<float>(m_Params.Nx - 1) * dx - std::max(minSafe, padDist * 0.5f);
    const float maxY = m_Params.Origin.y + static_cast<float>(m_Params.Ny - 1) * dx - std::max(minSafe, padDist * 0.5f);
    const float maxZ = m_Params.Origin.z + static_cast<float>(m_Params.Nz - 1) * dx - std::max(minSafe, padDist * 0.5f);

    if (position.x < minX)
    {
        position.x = minX;
        if (velocity.x < 0.0f) velocity.x = 0.0f;
    }
    else if (position.x > maxX)
    {
        position.x = maxX;
        if (velocity.x > 0.0f) velocity.x = 0.0f;
    }

    if (position.y < minY)
    {
        position.y = minY;
        if (velocity.y < 0.0f) velocity.y = 0.0f;
    }
    else if (position.y > maxY)
    {
        position.y = maxY;
        if (velocity.y > 0.0f) velocity.y = 0.0f;
    }

    if (position.z < minZ)
    {
        position.z = minZ;
        if (velocity.z < 0.0f) velocity.z = 0.0f;
    }
    else if (position.z > maxZ)
    {
        position.z = maxZ;
        if (velocity.z > 0.0f) velocity.z = 0.0f;
    }
}

} // namespace GameEngine::FluidPhysics
