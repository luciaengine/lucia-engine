#pragma once

#include "Assets/ModelAsset.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Vector4.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace GameEngine::ThreeJsRuntime
{

inline constexpr std::uint32_t kBundleFlagDoubleSided   = 1u;
inline constexpr std::uint32_t kBundleFlagAlphaMask     = 2u;
inline constexpr std::uint32_t kBundleFlagCastsShadows  = 4u;
inline constexpr std::uint32_t kBundleFlagHasColor0     = 8u;
inline constexpr std::uint32_t kBundleFlagFoliage       = 16u;
inline constexpr std::uint32_t kBundleFlagTintablePaint = 32u;
inline constexpr std::uint32_t kBundleFlagUnlit         = 64u;

struct ThreeJsBundleMaterial
{
    std::string AlbedoPath;
    std::string NormalPath;
    Mathematics::Vector4 BaseColor{1.0f, 1.0f, 1.0f, 1.0f};
    float Emissive[3]{0.0f, 0.0f, 0.0f};
    float EmissionNits = 0.0f;
    float Roughness = 0.65f;
    float Metallic = 0.0f;
    float ClearCoat = 0.0f;
    float ClearCoatRoughness = 0.1f;
    float AlphaCutoff = 0.5f;
    std::uint32_t Flags = kBundleFlagDoubleSided | kBundleFlagHasColor0;

    bool DoubleSided() const { return (Flags & kBundleFlagDoubleSided) != 0u; }
    bool AlphaMask() const { return (Flags & kBundleFlagAlphaMask) != 0u; }
    bool CastsShadows() const { return (Flags & kBundleFlagCastsShadows) != 0u; }
    bool HasColor0() const { return (Flags & kBundleFlagHasColor0) != 0u; }
    bool Foliage() const { return (Flags & kBundleFlagFoliage) != 0u; }
    bool TintablePaint() const { return (Flags & kBundleFlagTintablePaint) != 0u; }
    bool Unlit() const { return (Flags & kBundleFlagUnlit) != 0u; }
};

struct ThreeJsBundleBatch
{
    std::string Name;
    ThreeJsBundleMaterial Material{};
    std::shared_ptr<Mesh> CpuMesh;
    Mathematics::BoundingBox Bounds{};
};

struct ThreeJsInstancePose
{
    float Matrix[16]{
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f};
    float Color[4]{1.0f, 1.0f, 1.0f, 1.0f};
};

struct ThreeJsInstancedBatch
{
    std::string Name;
    ThreeJsBundleMaterial Material{};
    std::shared_ptr<Mesh> CpuMesh;
    Mathematics::BoundingBox Bounds{};
    std::vector<ThreeJsInstancePose> Instances;
};

struct ThreeJsWorldBundle
{
    std::vector<ThreeJsBundleBatch> Batches;
    std::vector<ThreeJsInstancedBatch> InstancedBatches;
    Mathematics::BoundingBox TotalBounds{};
    std::uint64_t TotalVertices = 0;
    std::uint64_t TotalTriangles = 0;
};

/// Loads a pre-exported Three.js scene/model bundle (.t3wb, magic "T3WB" v1 static or "T3W2" v2 static+instanced)
/// containing left-handed positions, normals, UVs, optional linear Color0, and PBR material metadata.
bool LoadThreeJsWorldBundle(const std::string& path,
                            ThreeJsWorldBundle& outBundle,
                            std::string* outError = nullptr);

} // namespace GameEngine::ThreeJsRuntime
