#pragma once

#include "Image/PixelImage.h"
#include "Mathematics/Matrix3x3.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Types/Color.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace GameEngine
{
struct Mesh;

namespace Tools
{

struct ScenePreviewCamera
{
    Mathematics::Vector3 Forward;
    Mathematics::Vector3 Right;
    Mathematics::Vector3 Up;
    float HalfTanX = 0.0f;
    float HalfTanY = 0.0f;
    float Near = 0.1f;
    float Far = 10000.0f;
    std::uint32_t Width = 640;
    std::uint32_t Height = 360;
};

enum class ScenePreviewWrap
{
    Clamp,
    Repeat,
    Mirror,
};

struct ScenePreviewTextureOptions
{
    std::array<float, 8> Transform{1, 0, 0, 0, 0, 1, 0, 0};
    int TexCoord = 0;
    ScenePreviewWrap WrapU = ScenePreviewWrap::Repeat;
    ScenePreviewWrap WrapV = ScenePreviewWrap::Repeat;
};

struct ScenePreviewMaterial
{
    ColorLinear BaseColor{0.65f, 0.65f, 0.65f};
    ColorLinear Emission;
    float AlphaCutoff = 0.0f;
    bool UseVertexColor = true;
    bool Unlit = false;
    const Image::Image8* Albedo = nullptr;
    ScenePreviewTextureOptions Sampling;
};

struct ScenePreviewDrawStats
{
    std::size_t SourceTriangles = 0;
    std::size_t ClippedTriangles = 0;
    std::size_t DrawnTriangles = 0;
    std::size_t InvalidTriangles = 0;
};

struct ScenePreviewImages
{
    std::string Ppm;
    std::string Png;
};

class ScenePreviewRasterizer
{
public:
    explicit ScenePreviewRasterizer(const ScenePreviewCamera& camera);

    ScenePreviewDrawStats Draw(const Mesh& mesh, const Mathematics::Matrix3x3& basis,
                               const Mathematics::Vector3& relativePosition, const ScenePreviewMaterial& material,
                               std::size_t owner, std::span<const float> skinPalette,
                               std::span<const float> morphWeights);
    std::vector<std::size_t> VisiblePixels(std::size_t ownerCount) const;
    ScenePreviewImages EncodeImages() const;

private:
    struct Vertex
    {
        Mathematics::Vector3 Position;
        Mathematics::Vector3 Tint;
        Mathematics::Vector2 Uv;
        float Opacity = 1.0f;
    };

    using Triangle = std::array<Vertex, 3>;
    /// A triangle clipped by the six planes can have at most nine vertices.
    using Polygon = std::array<Vertex, 9>;

    struct ScreenVertex
    {
        Mathematics::Vector3 Position;
        Mathematics::Vector3 TintOverDepth;
        Mathematics::Vector2 UvOverDepth;
        float OpacityOverDepth;
    };

    struct Pixel
    {
        ColorLinear Color;
        float InverseDepth = 0.0f;
        std::size_t Owner = static_cast<std::size_t>(-1);
    };

    Mathematics::Vector3 CameraSpace(const Mathematics::Vector3& offset) const;
    std::size_t ClipTriangle(const Triangle& input, Polygon& output) const;
    ScreenVertex Project(const Vertex& vertex) const;
    bool RasterizeTriangle(const Triangle& vertices, const ScenePreviewMaterial& material, float light,
                           std::size_t owner);

    ScenePreviewCamera m_Camera;
    std::vector<Pixel> m_Pixels;
    std::size_t m_Triangles = 0;
    std::size_t m_PixelChecks = 0;
    std::size_t m_TexturePixelChecks = 0;
};

} // namespace Tools
} // namespace GameEngine
