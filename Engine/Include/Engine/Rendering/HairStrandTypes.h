#pragma once

#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"

#include <cstdint>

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

} // namespace GameEngine::Engine::Renderer
