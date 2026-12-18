#include "ScenePreviewRasterizer.h"
#include "PreviewInputs.h"

#include "Mathematics/Matrix4x4.h"

#include <glm/gtc/type_ptr.hpp>

#include "Assets/ModelAsset.h"
#include "Image/Encode.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace GameEngine::Tools
{
namespace
{
using Mathematics::Vector2;
using Mathematics::Vector3;

constexpr std::size_t kMaxTriangles = 2'000'000;
constexpr std::size_t kMaxVertices = 6'000'000;
constexpr std::size_t kMaxTexturePixelChecks = 50'000'000;
constexpr std::size_t kMaxPixelChecks = 200'000'000;
constexpr ColorLinear kBackground(0.010f, 0.016f, 0.026f);

float Edge(const Vector3& a, const Vector3& b, float x, float y)
{
    return (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x);
}

void AccumulateSkinInfluences(Mathematics::Matrix4x4& blend, std::span<const float> palette,
                              std::span<const uint16> joints, std::span<const float> weights)
{
    constexpr std::size_t kMatrixElements = 16;
    for (std::size_t index = 0; index < joints.size(); ++index)
    {
        const auto offset = static_cast<std::size_t>(joints[index]) * kMatrixElements;
        const float weight = weights[index];
        if (offset < palette.size() && weight > 0.0f && std::isfinite(weight))
            blend.GetGLM() += weight * glm::make_mat4(palette.data() + offset);
    }
}

float NormalizeUv(float value, ScenePreviewWrap mode)
{
    if (!std::isfinite(value))
        return 0.0f;
    if (mode == ScenePreviewWrap::Clamp)
        return std::clamp(value, 0.0f, 1.0f);
    const float period = mode == ScenePreviewWrap::Mirror ? 2.0f : 1.0f;
    value = std::fmod(value, period);
    if (value < 0.0f)
        value += period;
    return mode == ScenePreviewWrap::Mirror && value > 1.0f ? 2.0f - value : value;
}

int ResolveTexel(int index, int size, ScenePreviewWrap mode)
{
    if (mode != ScenePreviewWrap::Repeat)
        return std::clamp(index, 0, size - 1);
    return (index + size) % size;
}

const std::array<float, 256>& SrgbTable()
{
    static const auto table = [] {
        std::array<float, 256> values{};
        for (std::size_t i = 0; i < values.size(); ++i)
            values[i] = ColorSRGB::FromSRGB255(static_cast<std::uint8_t>(i), 0, 0).ToLinear().r;
        return values;
    }();
    return table;
}

ColorLinear ReadTexel(const Image::Image8& image, int x, int y, const ScenePreviewTextureOptions& options)
{
    x = ResolveTexel(x, static_cast<int>(image.Width), options.WrapU);
    y = ResolveTexel(y, static_cast<int>(image.Height), options.WrapV);
    const auto offset = (static_cast<std::size_t>(y) * image.Width + static_cast<std::size_t>(x)) * 4;
    const auto& srgb = SrgbTable();
    const auto* rgba = image.Pixels.data() + offset;
    return {srgb[rgba[0]], srgb[rgba[1]], srgb[rgba[2]], static_cast<float>(rgba[3]) / 255.0f};
}

ColorLinear MixColor(ColorLinear a, ColorLinear b, float t)
{
    return {std::lerp(a.r, b.r, t), std::lerp(a.g, b.g, t), std::lerp(a.b, b.b, t), std::lerp(a.a, b.a, t)};
}

ColorLinear SampleAlbedo(const ScenePreviewMaterial& material, const Vector2& uv)
{
    if (!material.Albedo)
        return {1, 1, 1, 1};
    const auto& image = *material.Albedo;
    const auto& sampling = material.Sampling;
    const auto& affine = sampling.Transform;
    const float u = affine[0] * uv.x + affine[1] * uv.y + affine[2];
    const float v = affine[4] * uv.x + affine[5] * uv.y + affine[6];
    const float texelX = NormalizeUv(u, sampling.WrapU) * static_cast<float>(image.Width) - 0.5f;
    const float texelY = NormalizeUv(v, sampling.WrapV) * static_cast<float>(image.Height) - 0.5f;
    const int x = static_cast<int>(std::floor(texelX));
    const int y = static_cast<int>(std::floor(texelY));
    const float dx = texelX - static_cast<float>(x);
    const float dy = texelY - static_cast<float>(y);
    const auto top = MixColor(ReadTexel(image, x, y, sampling), ReadTexel(image, x + 1, y, sampling), dx);
    const auto bottom = MixColor(ReadTexel(image, x, y + 1, sampling), ReadTexel(image, x + 1, y + 1, sampling), dx);
    return MixColor(top, bottom, dy);
}

std::uint8_t EncodeChannel(float srgb)
{
    return static_cast<std::uint8_t>(std::lround(srgb * 255.0f));
}
} // namespace

ScenePreviewRasterizer::ScenePreviewRasterizer(const ScenePreviewCamera& camera)
    : m_Camera(camera),
      m_Pixels(static_cast<std::size_t>(camera.Width) * camera.Height, Pixel{kBackground})
{
}

Vector3 ScenePreviewRasterizer::CameraSpace(const Vector3& offset) const
{
    return {Vector3::Dot(offset, m_Camera.Right), Vector3::Dot(offset, m_Camera.Up),
            Vector3::Dot(offset, m_Camera.Forward)};
}

std::size_t ScenePreviewRasterizer::ClipTriangle(const Triangle& input, Polygon& output) const
{
    std::copy(input.begin(), input.end(), output.begin());
    // An interior triangle survives every clipping plane with its attributes unchanged.
    const auto inside = [this](const Vertex& vertex) {
        const auto& position = vertex.Position;
        return position.z >= m_Camera.Near && position.z <= m_Camera.Far &&
               std::abs(position.x) <= position.z * m_Camera.HalfTanX &&
               std::abs(position.y) <= position.z * m_Camera.HalfTanY;
    };
    if (std::ranges::all_of(input, inside))
        return input.size();

    const Vector3 planes[] = {
        {0, 0, 1}, {0, 0, -1}, {1, 0, m_Camera.HalfTanX}, {-1, 0, m_Camera.HalfTanX},
        {0, 1, m_Camera.HalfTanY}, {0, -1, m_Camera.HalfTanY}
    };
    const float offsets[] = {-m_Camera.Near, m_Camera.Far, 0, 0, 0, 0};
    std::size_t count = input.size();
    Polygon clipped;
    for (std::size_t plane = 0; plane < std::size(planes) && count != 0; ++plane)
    {
        std::size_t nextCount = 0;
        Vertex previous = output[count - 1];
        float previousDistance = Vector3::Dot(previous.Position, planes[plane]) + offsets[plane];
        for (std::size_t index = 0; index < count; ++index)
        {
            const Vertex current = output[index];
            const float distance = Vector3::Dot(current.Position, planes[plane]) + offsets[plane];
            if ((distance > 0) != (previousDistance > 0) && distance != 0 && previousDistance != 0)
            {
                const float t = previousDistance / (previousDistance - distance);
                if (nextCount == clipped.size())
                    return 0;
                auto& crossing = clipped[nextCount++];
                crossing = {
                    previous.Position + (current.Position - previous.Position) * t,
                    previous.Tint + (current.Tint - previous.Tint) * t,
                    previous.Uv + (current.Uv - previous.Uv) * t,
                    previous.Opacity + (current.Opacity - previous.Opacity) * t
                };
                if (plane < 2)
                    crossing.Position.z = plane == 0 ? m_Camera.Near : m_Camera.Far;
            }
            if (distance >= 0)
            {
                if (nextCount == clipped.size())
                    return 0;
                clipped[nextCount++] = current;
            }
            previous = current;
            previousDistance = distance;
        }
        count = nextCount;
        std::copy_n(clipped.begin(), count, output.begin());
    }
    return count;
}

ScenePreviewRasterizer::ScreenVertex ScenePreviewRasterizer::Project(const Vertex& vertex) const
{
    const float inverseDepth = 1.0f / vertex.Position.z;
    const float normalizedX = vertex.Position.x * inverseDepth / m_Camera.HalfTanX;
    const float normalizedY = vertex.Position.y * inverseDepth / m_Camera.HalfTanY;
    return {{(1.0f + normalizedX) * static_cast<float>(m_Camera.Width) * 0.5f,
             (1.0f - normalizedY) * static_cast<float>(m_Camera.Height) * 0.5f, inverseDepth},
            vertex.Tint * inverseDepth, vertex.Uv * inverseDepth, vertex.Opacity * inverseDepth};
}

bool ScenePreviewRasterizer::RasterizeTriangle(const Triangle& vertices, const ScenePreviewMaterial& material,
                                               float shade, std::size_t owner)
{
    const auto a = Project(vertices[0]);
    const auto b = Project(vertices[1]);
    const auto c = Project(vertices[2]);
    if (!IsFinitePreviewVector(a.Position) || !IsFinitePreviewVector(b.Position) ||
        !IsFinitePreviewVector(c.Position))
        return false;
    const float area = Edge(a.Position, b.Position, c.Position.x, c.Position.y);
    if (std::abs(area) <= 1.0e-8f)
        return false;
    const auto lastX = static_cast<int>(m_Camera.Width) - 1;
    const auto lastY = static_cast<int>(m_Camera.Height) - 1;
    const int minX = static_cast<int>(std::clamp(std::floor(std::min({a.Position.x, b.Position.x, c.Position.x})),
        0.0f, static_cast<float>(lastX)));
    const int maxX = static_cast<int>(std::clamp(std::ceil(std::max({a.Position.x, b.Position.x, c.Position.x})),
        0.0f, static_cast<float>(lastX)));
    const int minY = static_cast<int>(std::clamp(std::floor(std::min({a.Position.y, b.Position.y, c.Position.y})),
        0.0f, static_cast<float>(lastY)));
    const int maxY = static_cast<int>(std::clamp(std::ceil(std::max({a.Position.y, b.Position.y, c.Position.y})),
        0.0f, static_cast<float>(lastY)));
    const auto checks = static_cast<std::size_t>(maxX - minX + 1) * static_cast<std::size_t>(maxY - minY + 1);
    m_PixelChecks += checks;
    if (material.Albedo)
        m_TexturePixelChecks += checks;
    if (m_PixelChecks > kMaxPixelChecks || m_TexturePixelChecks > kMaxTexturePixelChecks)
        throw std::runtime_error("Preview exceeded its raster work limit. Select fewer entities or lower the resolution.");

    const float inverseArea = 1.0f / area;
    bool visible = false;
    for (int y = minY; y <= maxY; ++y)
    {
        const float row = static_cast<float>(y) + 0.5f;
        for (int x = minX; x <= maxX; ++x)
        {
            const float column = static_cast<float>(x) + 0.5f;
            const float wa = Edge(b.Position, c.Position, column, row) * inverseArea;
            const float wb = Edge(c.Position, a.Position, column, row) * inverseArea;
            const float wc = Edge(a.Position, b.Position, column, row) * inverseArea;
            if (wa < 0 || wb < 0 || wc < 0)
                continue;
            const float inverseDepth = wa * a.Position.z + wb * b.Position.z + wc * c.Position.z;
            auto& pixel = m_Pixels[static_cast<std::size_t>(y) * m_Camera.Width + static_cast<std::size_t>(x)];
            if (inverseDepth <= pixel.InverseDepth)
                continue;
            const auto uv = (a.UvOverDepth * wa + b.UvOverDepth * wb + c.UvOverDepth * wc) * (1.0f / inverseDepth);
            const auto albedo = SampleAlbedo(material, uv);
            const float opacity = (a.OpacityOverDepth * wa + b.OpacityOverDepth * wb + c.OpacityOverDepth * wc) /
                inverseDepth * material.BaseColor.a * albedo.a;
            if (opacity < material.AlphaCutoff)
                continue;
            const auto tint = (a.TintOverDepth * wa + b.TintOverDepth * wb + c.TintOverDepth * wc) / inverseDepth;
            pixel.Color = {tint.x * material.BaseColor.r * albedo.r * shade + material.Emission.r,
                           tint.y * material.BaseColor.g * albedo.g * shade + material.Emission.g,
                           tint.z * material.BaseColor.b * albedo.b * shade + material.Emission.b};
            pixel.InverseDepth = inverseDepth;
            pixel.Owner = owner;
            visible = true;
        }
    }
    return visible;
}

ScenePreviewDrawStats ScenePreviewRasterizer::Draw(const Mesh& mesh, const Mathematics::Matrix3x3& basis,
                                                   const Vector3& relativePosition, const ScenePreviewMaterial& material,
                                                   std::size_t owner, std::span<const float> skinPalette,
                                                   std::span<const float> morphWeights)
{
    ScenePreviewDrawStats stats;
    const auto count = mesh.Indices.empty() ? mesh.Vertices.size() : mesh.Indices.size();
    stats.SourceTriangles = count / 3;
    if (stats.SourceTriangles > kMaxTriangles - m_Triangles || mesh.Vertices.size() > kMaxVertices)
        throw std::runtime_error("Preview exceeds its geometry limits. Select a smaller set of entities.");
    m_Triangles += stats.SourceTriangles;
    const bool colors = material.UseVertexColor && mesh.Color0.size() == mesh.Vertices.size() * 4;
    const int uvSet = material.Sampling.TexCoord;
    const auto* alternateUvs = uvSet == 1 ? &mesh.TexCoords1 :
        (uvSet > 1 && static_cast<std::size_t>(uvSet - 2) < mesh.ExtraTexCoords.size()
            ? &mesh.ExtraTexCoords[static_cast<std::size_t>(uvSet - 2)] : nullptr);
    std::vector<Vertex> vertices;
    vertices.reserve(mesh.Vertices.size());
    const bool skinned = !skinPalette.empty();
    const bool extraInfluences = skinned && mesh.HasSkinning1();
    Vector<GameEngine::Vertex> morphedVertices;
    if (!morphWeights.empty())
        ApplyMorphTargets(mesh, morphWeights.data(), morphWeights.size(), morphedVertices);
    const auto& meshVertices = morphedVertices.empty() ? mesh.Vertices : morphedVertices;
    const bool useVertexNormals = skinned || !morphedVertices.empty();
    std::vector<Vector3> normals;
    Mathematics::Matrix3x3 normalBasis;
    if (useVertexNormals)
    {
        normals.reserve(mesh.Vertices.size());
        normalBasis = Mathematics::Matrix3x3(glm::transpose(glm::inverse(basis.GetGLM())));
    }
    for (std::size_t index = 0; index < mesh.Vertices.size(); ++index)
    {
        const auto& vertexData = meshVertices[index];
        Vector3 position{vertexData.Position[0], vertexData.Position[1], vertexData.Position[2]};
        Vector3 normal{vertexData.Normal[0], vertexData.Normal[1], vertexData.Normal[2]};
        if (skinned)
        {
            constexpr std::size_t kInfluences = 4;
            const auto start = index * kInfluences;
            Mathematics::Matrix4x4 blend(glm::mat4(0.0f));
            AccumulateSkinInfluences(blend, skinPalette, {mesh.Joints0.data() + start, kInfluences},
                                     {mesh.Weights0.data() + start, kInfluences});
            if (extraInfluences)
                AccumulateSkinInfluences(blend, skinPalette, {mesh.Joints1.data() + start, kInfluences},
                                         {mesh.Weights1.data() + start, kInfluences});
            if (blend.GetGLM()[3][3] > 0.0f)
            {
                position = blend.TransformPoint(position);
                normal = Mathematics::Matrix3x3(glm::mat3(blend.GetGLM())).Transform(normal);
            }
        }
        if (useVertexNormals)
        {
            const auto cameraNormal = CameraSpace(normalBasis.Transform(normal));
            normals.push_back(IsFinitePreviewVector(cameraNormal) ? cameraNormal.NormalizeOrZero() : Vector3{});
        }
        const Vector3 offset = relativePosition + basis.Transform(position);
        Vertex vertex{CameraSpace(offset), {1, 1, 1}, {}, 1};
        if (material.Albedo)
        {
            const float* uv = alternateUvs && alternateUvs->size() == mesh.Vertices.size() * 2
                ? &(*alternateUvs)[index * 2] : mesh.Vertices[index].TexCoords;
            vertex.Uv = {uv[0], uv[1]};
        }
        if (colors)
        {
            const float* tint = &mesh.Color0[index * 4];
            const Vector3 rgb{tint[0], tint[1], tint[2]};
            if (IsFinitePreviewVector(rgb) && std::isfinite(tint[3]))
            {
                vertex.Tint = rgb;
                vertex.Opacity = tint[3];
            }
        }
        vertices.push_back(vertex);
    }

    const Vector3 light = Vector3(-0.45f, 0.7f, -0.55f).Normalize();
    for (std::size_t index = 0; index + 2 < count; index += 3)
    {
        const std::size_t ia = mesh.Indices.empty() ? index : mesh.Indices[index];
        const std::size_t ib = mesh.Indices.empty() ? index + 1 : mesh.Indices[index + 1];
        const std::size_t ic = mesh.Indices.empty() ? index + 2 : mesh.Indices[index + 2];
        if (ia >= vertices.size() || ib >= vertices.size() || ic >= vertices.size() ||
            !IsFinitePreviewVector(vertices[ia].Position) || !IsFinitePreviewVector(vertices[ib].Position) ||
            !IsFinitePreviewVector(vertices[ic].Position))
        {
            ++stats.InvalidTriangles;
            continue;
        }
        const Triangle triangle{vertices[ia], vertices[ib], vertices[ic]};
        const Vector3& a = triangle[0].Position;
        const Vector3 normal = Vector3::Cross(triangle[1].Position - a, triangle[2].Position - a).NormalizeOrZero();
        if (!IsFinitePreviewVector(normal) || normal.LengthSquared() == 0.0f)
        {
            ++stats.InvalidTriangles;
            continue;
        }
        Vector3 shadingNormal = normal;
        if (useVertexNormals)
        {
            const auto average = (normals[ia] + normals[ib] + normals[ic]).NormalizeOrZero();
            if (average.LengthSquared() > 0.0f)
                shadingNormal = average;
        }
        const Vector3 facing = Vector3::Dot(shadingNormal, a) <= 0.0f ? shadingNormal : shadingNormal * -1.0f;
        const float shade = material.Unlit ? 1.0f :
            0.25f + 0.75f * std::clamp(Vector3::Dot(facing, light), 0.0f, 1.0f);
        Polygon polygon;
        const auto clippedCount = ClipTriangle(triangle, polygon);
        if (clippedCount < 3)
            continue;
        ++stats.ClippedTriangles;
        bool written = false;
        for (std::size_t vertex = 1; vertex + 1 < clippedCount; ++vertex)
            written |= RasterizeTriangle({polygon[0], polygon[vertex], polygon[vertex + 1]}, material, shade, owner);
        stats.DrawnTriangles += written ? 1u : 0u;
    }
    return stats;
}

std::vector<std::size_t> ScenePreviewRasterizer::VisiblePixels(std::size_t ownerCount) const
{
    std::vector<std::size_t> counts(ownerCount);
    for (const auto& pixel : m_Pixels)
        if (pixel.Owner < counts.size())
            ++counts[pixel.Owner];
    return counts;
}

ScenePreviewImages ScenePreviewRasterizer::EncodeImages() const
{
    ScenePreviewImages result;
    result.Ppm = "P6\n" + std::to_string(m_Camera.Width) + " " + std::to_string(m_Camera.Height) + "\n255\n";
    result.Ppm.reserve(result.Ppm.size() + m_Pixels.size() * 3);
    std::vector<std::uint8_t> rgba;
    rgba.reserve(m_Pixels.size() * 4);
    for (const auto& pixel : m_Pixels)
    {
        const auto srgb = pixel.Color.ToSRGB();
        const std::uint8_t color[] = {EncodeChannel(srgb.r), EncodeChannel(srgb.g), EncodeChannel(srgb.b), 255};
        result.Ppm.append(reinterpret_cast<const char*>(color), 3);
        rgba.insert(rgba.end(), std::begin(color), std::end(color));
    }
    const auto png = Image::EncodePng(rgba, m_Camera.Width, m_Camera.Height);
    if (png.empty())
        throw std::runtime_error("Could not encode the headless render as PNG");
    result.Png.assign(reinterpret_cast<const char*>(png.data()), png.size());
    return result;
}

} // namespace GameEngine::Tools
