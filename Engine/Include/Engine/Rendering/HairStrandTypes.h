#pragma once

#include "Mathematics/Interpolation.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>
#include <vector>

namespace GameEngine::Engine::Renderer
{

/// Per-vertex strand simulation state aligned for std430 compute access (64 bytes).
struct alignas(16) HairStrandVertexGPU
{
    Mathematics::Vector4 PositionInvMass{0.0f, 0.0f, 0.0f, 1.0f};    // xyz = world pos, w = invMass (0 = pinned root)
    Mathematics::Vector4 PrevPositionRestLen{0.0f, 0.0f, 0.0f, 0.05f}; // xyz = prev pos, w = rest segment length
    Mathematics::Vector4 VelocityThickness{0.0f, 0.0f, 0.0f, 0.004f};  // xyz = velocity, w = radius (m)
    Mathematics::Vector4 TangentAndCoord{0.0f, -1.0f, 0.0f, 0.0f};   // xyz = unit tangent, w = [0..1] root-to-tip
};
static_assert(sizeof(HairStrandVertexGPU) == 64u, "HairStrandVertexGPU must match std430");

/// Per-strand slice descriptor pointing into the flat vertex SSBO (16 bytes).
struct alignas(16) HairStrandHeaderGPU
{
    uint32_t FirstVertex = 0u;
    uint32_t VertexCount = 0u;
    uint32_t MaterialIndex = 0u;
    uint32_t Flags = 0u;
};
static_assert(sizeof(HairStrandHeaderGPU) == 16u, "HairStrandHeaderGPU must match std430");

/// Capsule obstacle used by XPBD collision projection during strand simulation (32 bytes).
struct alignas(16) HairCapsuleColliderGPU
{
    Mathematics::Vector4 PointARadius{0.0f, 0.0f, 0.0f, 0.0f};
    Mathematics::Vector4 PointBFriction{0.0f, 0.0f, 0.0f, 0.1f};
};
static_assert(sizeof(HairCapsuleColliderGPU) == 32u, "HairCapsuleColliderGPU must match std430");

/// Marschner 2003 + dual-scattering hair material parameters (80 bytes).
struct alignas(16) HairMaterialParamsGPU
{
    Mathematics::Vector4 BaseColorAlpha{0.25f, 0.14f, 0.07f, 1.0f};
    Mathematics::Vector4 AbsorptionAndRoughnessM{0.35f, 0.72f, 1.25f, 0.22f};  // xyz = melanin sigma_a, w = beta_M
    Mathematics::Vector4 AzimuthalTiltIorScatter{0.32f, -0.052f, 1.55f, 0.35f}; // x = beta_N, y = cuticleTilt, z = ior, w = dualScatter
    Mathematics::Vector4 SunColorAndIntensity{1.0f, 0.96f, 0.90f, 3.0f};
    Mathematics::Vector4 WetnessParams{0.0f, 0.08f, 1.333f, 0.55f}; // x = wetness, y = wet beta_M, z = film IOR, w = clump darkening
};
static_assert(sizeof(HairMaterialParamsGPU) == 80u, "HairMaterialParamsGPU must match std430");

/// Runtime XPBD strand simulation settings.
struct HairSimSettings
{
    float DeltaTime = 1.0f / 60.0f;
    uint32_t Substeps = 4u;
    Mathematics::Vector3 Gravity{0.0f, -9.81f, 0.0f};
    Mathematics::Vector3 WindDirection{1.0f, 0.0f, 0.25f};
    float WindStrength = 0.0f;
    float WindTime = 0.0f;
    float Damping = 0.985f;
    float Stiffness = 0.95f;
    float BendingStiffness = 0.35f;
};

/// Marschner strand shading parameters for a view.
struct HairShadeSettings
{
    Mathematics::Matrix4x4 ViewProj{};
    Mathematics::Vector3 CameraPos{};
    float NearPlane = 0.1f;
    Mathematics::Vector3 SunDirection{0.4f, 0.85f, 0.3f};
    float SunIntensity = 3.0f;
    Mathematics::Vector3 AmbientColor{0.08f, 0.10f, 0.14f};
    uint32_t Width = 0u;
    uint32_t Height = 0u;
};

/// Groom representation tier mirroring kHairLod* constants in Includes/hair_lighting.glsl.
enum class HairLodTier : uint32_t
{
    Strands = 0u,
    Cards = 1u,
    Mesh = 2u,
    Culled = 3u,
};

/// Distance and screen-coverage thresholds with symmetric hysteresis preventing tier thrashing.
struct HairLodThresholds
{
    float StrandsMaxDistance = 8.0f;
    float CardsMaxDistance = 24.0f;
    float MeshMaxDistance = 60.0f;
    float StrandsMinCoverage = 0.08f;
    float CardsMinCoverage = 0.025f;
    float MeshMinCoverage = 0.005f;
    float HysteresisRatio = 0.12f;
};

/// Projects a groom bounding sphere into normalized viewport height coverage [0, 1].
constexpr float ComputeHairScreenCoverage(float boundingRadius, float cameraDistance, float projScaleY)
{
    const float radius = boundingRadius > 0.0f ? boundingRadius : 0.0f;
    const float scaleY = projScaleY > 0.01f ? projScaleY : 0.01f;
    const float dist = cameraDistance > 1.0e-4f ? cameraDistance : 1.0e-4f;
    return Math::Clamp01((radius * scaleY) / dist);
}

/// Deterministic Hair LOD selector with hysteresis around both distance and coverage boundaries.
constexpr HairLodTier SelectHairLodTier(
    float cameraDistance,
    float screenCoverage,
    HairLodTier previousTier,
    const HairLodThresholds& thresholds = {})
{
    const float h = std::clamp(thresholds.HysteresisRatio, 0.0f, 0.45f);
    const float d = cameraDistance >= 0.0f ? cameraDistance : 0.0f;
    const float cov = Math::Clamp01(screenCoverage);

    const float strandsMax = std::max(thresholds.StrandsMaxDistance, 0.1f);
    const float cardsMax = std::max(thresholds.CardsMaxDistance, strandsMax);
    const float meshMax = std::max(thresholds.MeshMaxDistance, cardsMax);

    const float strandsMinCov = Math::Clamp01(thresholds.StrandsMinCoverage);
    const float cardsMinCov = std::min(Math::Clamp01(thresholds.CardsMinCoverage), strandsMinCov);
    const float meshMinCov = std::min(Math::Clamp01(thresholds.MeshMinCoverage), cardsMinCov);

    // Upgrade thresholds are tighter (closer / larger on screen); downgrade thresholds are looser.
    const float strandsExitDist = strandsMax * (1.0f + h);
    const float strandsEnterDist = strandsMax * (1.0f - h);
    const float cardsExitDist = cardsMax * (1.0f + h);
    const float cardsEnterDist = cardsMax * (1.0f - h);
    const float meshExitDist = meshMax * (1.0f + h);
    const float meshEnterDist = meshMax * (1.0f - h);

    const float strandsExitCov = strandsMinCov * (1.0f - h);
    const float strandsEnterCov = strandsMinCov * (1.0f + h);
    const float cardsExitCov = cardsMinCov * (1.0f - h);
    const float cardsEnterCov = cardsMinCov * (1.0f + h);
    const float meshExitCov = meshMinCov * (1.0f - h);
    const float meshEnterCov = meshMinCov * (1.0f + h);

    const auto distBand = [&](float dStrands, float dCards, float dMesh) -> uint32_t
    {
        if (d <= dStrands)
            return 0u;
        if (d <= dCards)
            return 1u;
        if (d <= dMesh)
            return 2u;
        return 3u;
    };

    const auto covBand = [&](float cStrands, float cCards, float cMesh) -> uint32_t
    {
        if (cov >= cStrands)
            return 0u;
        if (cov >= cCards)
            return 1u;
        if (cov >= cMesh)
            return 2u;
        return 3u;
    };

    const uint32_t prev = static_cast<uint32_t>(previousTier);
    const uint32_t downTier = std::max(
        distBand(strandsExitDist, cardsExitDist, meshExitDist),
        covBand(strandsExitCov, cardsExitCov, meshExitCov));
    const uint32_t upTier = std::max(
        distBand(strandsEnterDist, cardsEnterDist, meshEnterDist),
        covBand(strandsEnterCov, cardsEnterCov, meshEnterCov));

    if (downTier > prev)
        return static_cast<HairLodTier>(downTier);
    if (upTier < prev)
        return static_cast<HairLodTier>(upTier);
    return previousTier;
}

/// Vertex generated for hair-card strips and simplified ribbon/tube mesh LODs.
struct HairCardVertex
{
    Mathematics::Vector3 Position{};
    Mathematics::Vector3 Normal{0.0f, 0.0f, 1.0f};
    Mathematics::Vector4 Tangent{0.0f, -1.0f, 0.0f, 1.0f}; // xyz = unit root-to-tip tangent, w = handedness
    Mathematics::Vector2 UV{};                              // x = across strip [0..1], y = root-to-tip [0..1]
};

/// Triangle geometry generated for hair-card or mesh LOD tiers.
struct HairCardGeometry
{
    std::vector<HairCardVertex> Vertices;
    std::vector<uint32_t> Indices;
    uint32_t StripCount = 0u;

    bool IsValid() const
    {
        return !Vertices.empty() && Indices.size() >= 3u && (Indices.size() % 3u) == 0u;
    }
};

/// Parameters controlling CPU hair-card strip generation from guide strands.
struct HairCardBuildSettings
{
    uint32_t StrandsPerCard = 4u;
    uint32_t SegmentsPerCard = 6u;
    float CardWidthScale = 2.5f;
    float MinCardHalfWidth = 0.006f;
    bool CrossedQuads = false;
    Mathematics::Vector3 UpHint{0.0f, 1.0f, 0.0f};
};

/// Parameters controlling simplified ribbon or closed-tube hair mesh LOD generation.
struct HairMeshLodSettings
{
    uint32_t MaxRibbonCount = 16u;
    uint32_t SegmentsPerRibbon = 3u;
    /// 0 emits flat simplified ribbons; values >= 3 emit closed N-sided tapered hair tubes.
    uint32_t SidesPerTube = 0u;
    float WidthMultiplier = 3.5f;
    float MinRadius = 0.01f;
    Mathematics::Vector3 UpHint{0.0f, 1.0f, 0.0f};
};

/// Generates deterministic card ribbon strips preserving root-to-tip UVs and parallel-transported tangent frames.
HairCardGeometry BuildHairCardsFromStrands(
    std::span<const HairStrandHeaderGPU> headers,
    std::span<const HairStrandVertexGPU> vertices,
    const HairCardBuildSettings& settings = {});

/// Generates a lower-triangle simplified ribbon or closed-tube mesh LOD from strand guides.
HairCardGeometry BuildHairMeshLodFromStrands(
    std::span<const HairStrandHeaderGPU> headers,
    std::span<const HairStrandVertexGPU> vertices,
    const HairMeshLodSettings& settings = {});

} // namespace GameEngine::Engine::Renderer
