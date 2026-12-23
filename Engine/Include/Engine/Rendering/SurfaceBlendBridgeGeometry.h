#pragma once

#include "Assets/ModelAsset.h"
#include "Components/Rendering/SurfaceBlendBridge.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector3.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

namespace GameEngine::Engine::Renderer
{

/// Abstract surface query used to conform the bridge's outer ring and intermediate vertices
/// to curved Terrain / CBTTerrain (or another underlying mesh/plane).
struct SurfaceBlendBridgeHeightSample
{
    float Height = 0.0f;
    Mathematics::Vector3 Normal{0.0f, 1.0f, 0.0f};
    bool Valid = false;
};

using SurfaceBlendBridgeHeightSampler = std::function<SurfaceBlendBridgeHeightSample(float worldX, float worldZ)>;

/// Input description for generating a conformed 3D blend-zone transition mesh in world space
/// (re-centered around `OutOriginWorld` so vertex coordinates stay float32-accurate anywhere).
struct SurfaceBlendBridgeInput
{
    Components::SurfaceBlendBridge Settings{};
    /// Optional source mesh in local coordinates (when null or empty, falls back to LocalBoundsMin/Max).
    const Mesh* SourceMesh = nullptr;
    /// Local-space bounds of the source mesh (used as fallback or contour anchor).
    Mathematics::Vector3 LocalBoundsMin{-0.5f, -0.5f, -0.5f};
    Mathematics::Vector3 LocalBoundsMax{0.5f, 0.5f, 0.5f};
    /// World transform of the host mesh (basis + translation relative to `WorldOrigin`).
    Mathematics::Matrix4x4 HostWorldMatrix = Mathematics::Matrix4x4::Identity();
    /// World-space horizontal center seed for polar contour tracing (defaults to HostWorldMatrix translation).
    Mathematics::Vector3 ContourSeedWorld{0.0f, 0.0f, 0.0f};
    /// Deterministic seed (e.g. entity id bits) for organic lobe phase and noise variation.
    uint32_t Seed = 1u;
    /// Curved terrain / underlying surface height + normal sampler.
    SurfaceBlendBridgeHeightSampler SampleSurface;
};

struct SurfaceBlendBridgeResult
{
    /// Generated bridge mesh in local coordinates relative to `OriginWorld`.
    Mesh GeneratedMesh;
    /// World-space origin to place on the generated bridge entity's Transform.
    Mathematics::Vector3 OriginWorld{0.0f, 0.0f, 0.0f};
    /// Diagnostic metrics useful for tests and UI status.
    uint32_t ContourPointCount = 0u;
    uint32_t MeshTracedSampleCount = 0u;
    float AverageInnerRadiusMeters = 0.0f;
    float AverageOuterRadiusMeters = 0.0f;
    bool Valid = false;
};

/// Traces the 3D intersection contour between the host mesh and the sampled curved surface,
/// then generates a manifold, watertight, normal-blended transition bridge mesh (ConcaveFillet,
/// SoilMound, RootCollar, or RubbleSkirt) tightly conformed to both surfaces.
SurfaceBlendBridgeResult GenerateSurfaceBlendBridgeMesh(const SurfaceBlendBridgeInput& input);

/// Exports a generated bridge `Mesh` to a self-contained binary glTF 2.0 `.glb` file
/// preserving POSITION, NORMAL, TEXCOORD_0, TANGENT, and triangle indices.
bool ExportSurfaceBlendBridgeToGlb(const Mesh& mesh, const std::filesystem::path& outputPath,
                                   std::string* outError = nullptr);

/// Exports a generated bridge `Mesh` to Wavefront `.obj` format (positions, UVs, normals, faces).
bool ExportSurfaceBlendBridgeToObj(const Mesh& mesh, const std::filesystem::path& outputPath,
                                   std::string* outError = nullptr);

} // namespace GameEngine::Engine::Renderer
