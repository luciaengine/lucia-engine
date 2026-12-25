#pragma once

#include "Mathematics/Vector2.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace GameEngine::PixelAndTileTools
{

struct SpriteImageView
{
    std::uint32_t Width = 0;
    std::uint32_t Height = 0;
    std::span<const std::uint8_t> Alpha;

    bool IsValid() const
    {
        return Width > 0 && Height > 0 &&
               Alpha.size() >= (static_cast<std::size_t>(Width) * static_cast<std::size_t>(Height));
    }

    std::uint8_t AlphaAt(std::uint32_t x, std::uint32_t y) const
    {
        return Alpha[static_cast<std::size_t>(y) * static_cast<std::size_t>(Width) + static_cast<std::size_t>(x)];
    }
};

struct AutoMeshSettings
{
    std::uint8_t AlphaThreshold = 16;
    float PaddingPixels = 0.5f;
    float SimplifyEpsilon = 1.0f;
    bool InvertY = false;

    bool operator==(const AutoMeshSettings&) const = default;
    void Sanitize();
};

struct SpriteMeshVertex
{
    Mathematics::Vector2 Position{0.0f, 0.0f};
    Mathematics::Vector2 Uv{0.0f, 0.0f};
};

struct SpriteTriangleMesh
{
    std::vector<SpriteMeshVertex> Vertices;
    std::vector<std::uint32_t> Indices;
    std::vector<std::vector<Mathematics::Vector2>> Contours;

    std::size_t TriangleCount() const { return Indices.size() / 3u; }
    bool IsValid() const { return !Vertices.empty() && !Indices.empty() && (Indices.size() % 3u) == 0; }
};

struct BoneSegment2D
{
    std::uint16_t BoneIndex = 0;
    Mathematics::Vector2 Start{0.0f, 0.0f};
    Mathematics::Vector2 End{0.0f, 0.0f};
    float FalloffRadius = 0.0f;
};

struct SkinWeightEntry
{
    static constexpr std::size_t kMaxInfluences = 4;

    std::array<std::uint16_t, kMaxInfluences> BoneIndices{0, 0, 0, 0};
    std::array<float, kMaxInfluences> Weights{0.0f, 0.0f, 0.0f, 0.0f};
    std::uint8_t InfluenceCount = 0;

    float WeightSum() const;
};

struct SkinWeightSettings
{
    float WeightPower = 2.0f;
    float Epsilon = 0.25f;
    float PruneThreshold = 0.02f;
    int SmoothIterations = 2;
    float SmoothFactor = 0.35f;

    bool operator==(const SkinWeightSettings&) const = default;
    void Sanitize();
};

// Geometry helpers.
float SignedPolygonArea(std::span<const Mathematics::Vector2> polygon);
float DistancePointToSegment2D(Mathematics::Vector2 point,
                               Mathematics::Vector2 segStart,
                               Mathematics::Vector2 segEnd);

// Pipeline stages.
std::vector<std::vector<Mathematics::Vector2>> ExtractAlphaContours(const SpriteImageView& image,
                                                                    std::uint8_t alphaThreshold = 16);
std::vector<Mathematics::Vector2> ApplyNormalPadding(std::span<const Mathematics::Vector2> closedLoop,
                                                     float paddingPixels);
std::vector<Mathematics::Vector2> SimplifyContourRdp(std::span<const Mathematics::Vector2> closedLoop,
                                                     float epsilon);
std::vector<std::uint32_t> TriangulatePolygonEarClipping(std::span<const Mathematics::Vector2> polygon);
SpriteTriangleMesh BuildSpriteAutoMesh(const SpriteImageView& image,
                                       const AutoMeshSettings& settings = {});
std::vector<SkinWeightEntry> ComputeBoneSkinWeights(const SpriteTriangleMesh& mesh,
                                                    std::span<const BoneSegment2D> bones,
                                                    const SkinWeightSettings& settings = {});

} // namespace GameEngine::PixelAndTileTools
