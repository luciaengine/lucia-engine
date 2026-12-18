// PolyMesh representation and binary FXLM serialization adapted from Falcon
// (MIT, Copyright (c) 2026 Tebarem, https://github.com/Tebarem/falcon).

#pragma once

#include "Mathematics/Geometry.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Types/Types.h"

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::LevelDesign
{

inline constexpr uint32 kPolyMeshMagic = 0x4D4C5846u; // 'FXLM'
inline constexpr uint32 kPolyMeshVersion = 2u;

enum class UvMode : uint8
{
    Local = 0,
    World = 1,
    Manual = 2,
};

struct FaceUv
{
    UvMode Mode = UvMode::Local;
    Mathematics::Vector2 Offset{0.0f, 0.0f};
    Mathematics::Vector2 Scale{1.0f, 1.0f};
    float32 RotationDeg = 0.0f;
};

struct PolyFace
{
    uint32 FirstCorner = 0;
    uint32 CornerCount = 0;
    uint32 MaterialSlot = 0;
    uint32 SmoothingGroup = 0; // 0 = flat
    FaceUv Uv{};
};

struct PolyMesh
{
    std::vector<Mathematics::Vector3> Positions;
    std::vector<uint32> Corners;
    std::vector<PolyFace> Faces;
    std::vector<std::string> Materials;

    // Optional per-corner / per-vertex channels; empty or size == Corners.size() / Positions.size().
    std::vector<Mathematics::Vector2> CornerUvs;
    std::vector<Mathematics::Vector2> CornerUv1;
    std::vector<uint32> VertexColors; // Packed RGBA8 per vertex

    std::array<std::string, 3> LayerMaterials;
    float32 LayerBlend = 0.1f;

    bool Empty() const { return Positions.empty() || Faces.empty(); }
    Mathematics::AABB ComputeBounds() const;
    Mathematics::Vector3 ComputeFaceNormal(uint32 faceIndex) const;

    std::vector<uint8> SerializeBinary() const;
    bool DeserializeBinary(std::span<const uint8> bytes);

    std::string SerializeBase64() const;
    bool DeserializeBase64(std::string_view base64Text);
};

enum class GeometryAttribute : uint8
{
    Height, EdgeDistance, WindWeight, Curvature, Cavity, Convexity, Thickness, GroundProximity, BentNormal
};

struct GeometryAttributeOptions
{
    Mathematics::Vector3 Up{0.0f, 1.0f, 0.0f};
    float32 EdgeRadius = 1.0f;
    float32 WindHeightStart = 0.0f;
    float32 WindHeightEnd = 1.0f;
    float32 ThicknessRadius = 1.0f;
    float32 GroundHeight = 0.0f;
    float32 GroundFadeDistance = 1.0f;
    float32 BentNormalRadius = 1.0f;
};

/// Computes one value per source vertex. Curvature is signed in [-1, 1], with convex edges positive.
/// Edge distance follows mesh edges to the nearest open boundary. Scalar masks are in [0, 1].
/// Use ComputeBentNormals for BentNormal.
/// Thickness measures the nearest opposite surface in the inward normal direction.
std::vector<float32> ComputeGeometryAttribute(const PolyMesh& mesh, GeometryAttribute attribute,
                                              const GeometryAttributeOptions& options = {});

/// Averages unoccluded hemisphere samples around each source vertex normal in mesh-local space.
std::vector<Mathematics::Vector3> ComputeBentNormals(const PolyMesh& mesh,
                                                     const GeometryAttributeOptions& options = {});

/// Packs a scalar into one RGBA8 channel. Curvature maps zero to byte 128.
/// BentNormal packs octahedral X and Y in two consecutive channels, starting at channel.
bool WriteGeometryAttribute(PolyMesh& mesh, GeometryAttribute attribute, uint8 channel,
                            const GeometryAttributeOptions& options = {});

struct GeometryAttributeChannel
{
    GeometryAttribute Attribute = GeometryAttribute::Height;
    uint8 Channel = 0;
    GeometryAttributeOptions Options{};
};

struct LevelMeshVertex
{
    Mathematics::Vector3 Position{};
    Mathematics::Vector3 Normal{};
    Mathematics::Vector4 Tangent{1.0f, 0.0f, 0.0f, 1.0f};
    Mathematics::Vector2 Uv0{};
    Mathematics::Vector2 Uv1{};
    uint32 Color = 0xFFFFFFFFu;
};

struct BuiltLevelMesh
{
    std::vector<LevelMeshVertex> Vertices;
    std::vector<uint32> Indices;
    std::vector<uint32> TriangleMaterialSlots;
    Mathematics::AABB Bounds{};

    uint32 TriangleCount() const { return static_cast<uint32>(Indices.size() / 3u); }
};

BuiltLevelMesh BuildLevelMesh(const PolyMesh& mesh);

/// Bakes source attributes into RGBA8 before triangulation and vertex splitting.
BuiltLevelMesh BuildLevelMesh(const PolyMesh& mesh, std::span<const GeometryAttributeChannel> channels);

} // namespace GameEngine::LevelDesign
