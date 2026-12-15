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

} // namespace GameEngine::LevelDesign
