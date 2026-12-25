#include "AssetBakers.h"

#include "Types/FormatNumber.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace GameEngine::AssetBakers
{
namespace
{

constexpr float kRayEpsilon = 1.0e-6f;
constexpr float kPi = std::numbers::pi_v<float>;
constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;

bool ComputeBarycentric2D(const Mathematics::Vector2& p,
                          const Mathematics::Vector2& a,
                          const Mathematics::Vector2& b,
                          const Mathematics::Vector2& c,
                          float& outW0,
                          float& outW1,
                          float& outW2)
{
    const float v0x = b.x - a.x;
    const float v0y = b.y - a.y;
    const float v1x = c.x - a.x;
    const float v1y = c.y - a.y;
    const float denom = v0x * v1y - v1x * v0y;
    if (std::fabs(denom) < 1.0e-8f)
        return false;
    const float invDenom = 1.0f / denom;
    const float v2x = p.x - a.x;
    const float v2y = p.y - a.y;
    outW1 = (v2x * v1y - v1x * v2y) * invDenom;
    outW2 = (v0x * v2y - v2x * v0y) * invDenom;
    outW0 = 1.0f - outW1 - outW2;
    return true;
}

void PaintOpaqueRect(ArtLayer& layer,
                     std::uint32_t x0,
                     std::uint32_t y0,
                     std::uint32_t x1,
                     std::uint32_t y1,
                     std::uint8_t r,
                     std::uint8_t g,
                     std::uint8_t b,
                     std::uint8_t a = 255)
{
    const std::uint32_t clampedX1 = std::min(x1, layer.Width);
    const std::uint32_t clampedY1 = std::min(y1, layer.Height);
    for (std::uint32_t y = y0; y < clampedY1; ++y)
    {
        for (std::uint32_t x = x0; x < clampedX1; ++x)
        {
            const std::size_t idx = (static_cast<std::size_t>(y) * layer.Width + x) * 4u;
            layer.Rgba[idx + 0] = r;
            layer.Rgba[idx + 1] = g;
            layer.Rgba[idx + 2] = b;
            layer.Rgba[idx + 3] = a;
        }
    }
}

ArtLayer MakeBlankLayer(const std::string& name,
                        std::uint32_t width,
                        std::uint32_t height,
                        float offsetX,
                        float offsetY,
                        std::int32_t order)
{
    ArtLayer layer;
    layer.Name = name;
    layer.Width = width;
    layer.Height = height;
    layer.Rgba.assign(static_cast<std::size_t>(width) * height * 4u, 0u);
    layer.CanvasOffsetX = offsetX;
    layer.CanvasOffsetY = offsetY;
    layer.OriginalOrder = order;
    return layer;
}

} // namespace

float SanitizeFloat(float value, float fallback)
{
    return std::isfinite(value) ? value : fallback;
}

ColorLinear SanitizeColor(const ColorLinear& color)
{
    return ColorLinear(
        SanitizeFloat(color.r, 0.0f),
        SanitizeFloat(color.g, 0.0f),
        SanitizeFloat(color.b, 0.0f),
        std::clamp(SanitizeFloat(color.a, 1.0f), 0.0f, 1.0f));
}

ImageBuffer::ImageBuffer(std::uint32_t width, std::uint32_t height, ColorLinear fill)
    : Width(width),
      Height(height),
      Pixels(static_cast<std::size_t>(width) * height, SanitizeColor(fill))
{
}

bool ImageBuffer::IsValid() const
{
    return Width > 0 && Height > 0 &&
           Pixels.size() == static_cast<std::size_t>(Width) * Height;
}

ColorLinear& ImageBuffer::At(std::uint32_t x, std::uint32_t y)
{
    return Pixels[static_cast<std::size_t>(y) * Width + x];
}

const ColorLinear& ImageBuffer::At(std::uint32_t x, std::uint32_t y) const
{
    return Pixels[static_cast<std::size_t>(y) * Width + x];
}

ColorLinear ImageBuffer::SampleClamped(int x, int y) const
{
    if (!IsValid())
        return ColorLinear(0.0f, 0.0f, 0.0f, 1.0f);
    const int maxX = static_cast<int>(Width) - 1;
    const int maxY = static_cast<int>(Height) - 1;
    const std::uint32_t cx = static_cast<std::uint32_t>(std::clamp(x, 0, maxX));
    const std::uint32_t cy = static_cast<std::uint32_t>(std::clamp(y, 0, maxY));
    return At(cx, cy);
}

ColorLinear ImageBuffer::SampleBilinear(float u, float v) const
{
    if (!IsValid())
        return ColorLinear(0.0f, 0.0f, 0.0f, 1.0f);
    const float fu = std::clamp(SanitizeFloat(u, 0.0f), 0.0f, 1.0f) *
                     static_cast<float>(Width - 1);
    const float fv = std::clamp(SanitizeFloat(v, 0.0f), 0.0f, 1.0f) *
                     static_cast<float>(Height - 1);
    const int x0 = static_cast<int>(std::floor(fu));
    const int y0 = static_cast<int>(std::floor(fv));
    const float tx = fu - static_cast<float>(x0);
    const float ty = fv - static_cast<float>(y0);

    const ColorLinear c00 = SampleClamped(x0, y0);
    const ColorLinear c10 = SampleClamped(x0 + 1, y0);
    const ColorLinear c01 = SampleClamped(x0, y0 + 1);
    const ColorLinear c11 = SampleClamped(x0 + 1, y0 + 1);

    const auto lerp = [](float a, float b, float t) { return a + (b - a) * t; };
    const auto lerpColor = [&](const ColorLinear& a, const ColorLinear& b, float t) {
        return ColorLinear(lerp(a.r, b.r, t), lerp(a.g, b.g, t), lerp(a.b, b.b, t), lerp(a.a, b.a, t));
    };
    return lerpColor(lerpColor(c00, c10, tx), lerpColor(c01, c11, tx), ty);
}

void ImageBuffer::Sanitize()
{
    for (ColorLinear& pixel : Pixels)
        pixel = SanitizeColor(pixel);
}

bool MeshData::IsValid() const
{
    return !Positions.empty() && Indices.size() >= 3 && (Indices.size() % 3 == 0);
}

std::size_t MeshData::TriangleCount() const
{
    return Indices.size() / 3u;
}

void MeshData::ComputeVertexNormalsIfMissing()
{
    if (Normals.size() == Positions.size())
        return;

    Normals.assign(Positions.size(), Mathematics::Vector3(0.0f, 0.0f, 0.0f));
    const std::size_t triCount = TriangleCount();
    for (std::size_t t = 0; t < triCount; ++t)
    {
        const std::uint32_t i0 = Indices[t * 3u + 0u];
        const std::uint32_t i1 = Indices[t * 3u + 1u];
        const std::uint32_t i2 = Indices[t * 3u + 2u];
        if (i0 >= Positions.size() || i1 >= Positions.size() || i2 >= Positions.size())
            continue;
        const Mathematics::Vector3 e1 = Positions[i1] - Positions[i0];
        const Mathematics::Vector3 e2 = Positions[i2] - Positions[i0];
        const Mathematics::Vector3 faceNormal = Mathematics::Vector3::Cross(e1, e2);
        Normals[i0] = Normals[i0] + faceNormal;
        Normals[i1] = Normals[i1] + faceNormal;
        Normals[i2] = Normals[i2] + faceNormal;
    }
    for (Mathematics::Vector3& n : Normals)
        n = n.NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
}

void MeshData::Sanitize()
{
    for (Mathematics::Vector3& p : Positions)
    {
        p.x = SanitizeFloat(p.x, 0.0f);
        p.y = SanitizeFloat(p.y, 0.0f);
        p.z = SanitizeFloat(p.z, 0.0f);
    }
    for (Mathematics::Vector3& n : Normals)
    {
        n.x = SanitizeFloat(n.x, 0.0f);
        n.y = SanitizeFloat(n.y, 1.0f);
        n.z = SanitizeFloat(n.z, 0.0f);
        n = n.NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    }
    for (Mathematics::Vector2& uv : TexCoords)
    {
        uv.x = SanitizeFloat(uv.x, 0.0f);
        uv.y = SanitizeFloat(uv.y, 0.0f);
    }
    for (ColorLinear& c : VertexColors)
        c = SanitizeColor(c);
    for (ColorLinear& e : VertexEmissions)
        e = SanitizeColor(e);
}

bool IntersectRayTriangle(const Mathematics::Vector3& origin,
                          const Mathematics::Vector3& direction,
                          const Mathematics::Vector3& v0,
                          const Mathematics::Vector3& v1,
                          const Mathematics::Vector3& v2,
                          float maxDistance,
                          float& outDistance)
{
    const Mathematics::Vector3 edge1 = v1 - v0;
    const Mathematics::Vector3 edge2 = v2 - v0;
    const Mathematics::Vector3 h = Mathematics::Vector3::Cross(direction, edge2);
    const float det = Mathematics::Vector3::Dot(edge1, h);
    if (std::fabs(det) < kRayEpsilon)
        return false;

    const float invDet = 1.0f / det;
    const Mathematics::Vector3 s = origin - v0;
    const float u = invDet * Mathematics::Vector3::Dot(s, h);
    if (u < -1.0e-5f || u > 1.0f + 1.0e-5f)
        return false;

    const Mathematics::Vector3 q = Mathematics::Vector3::Cross(s, edge1);
    const float v = invDet * Mathematics::Vector3::Dot(direction, q);
    if (v < -1.0e-5f || u + v > 1.0f + 1.0e-5f)
        return false;

    const float t = invDet * Mathematics::Vector3::Dot(edge2, q);
    if (t > kRayEpsilon && t < maxDistance)
    {
        outDistance = t;
        return true;
    }
    return false;
}

void DilateGutters(ImageBuffer& image,
                   const std::vector<std::uint8_t>& coverageMask,
                   std::uint32_t iterations)
{
    if (!image.IsValid() || iterations == 0)
        return;
    const std::size_t count = static_cast<std::size_t>(image.Width) * image.Height;
    if (coverageMask.size() != count)
        return;

    std::vector<std::uint8_t> currentMask = coverageMask;
    std::vector<std::uint8_t> nextMask = coverageMask;
    std::vector<ColorLinear> nextPixels = image.Pixels;

    static constexpr std::array<std::pair<int, int>, 8> kOffsets = {{
        {-1, 0}, {1, 0}, {0, -1}, {0, 1},
        {-1, -1}, {1, -1}, {-1, 1}, {1, 1}
    }};

    const int width = static_cast<int>(image.Width);
    const int height = static_cast<int>(image.Height);

    for (std::uint32_t pass = 0; pass < iterations; ++pass)
    {
        bool anyFilled = false;
        for (int y = 0; y < height; ++y)
        {
            for (int x = 0; x < width; ++x)
            {
                const std::size_t idx = static_cast<std::size_t>(y) * image.Width + static_cast<std::size_t>(x);
                if (currentMask[idx] != 0)
                    continue;

                float sumR = 0.0f;
                float sumG = 0.0f;
                float sumB = 0.0f;
                float sumA = 0.0f;
                float sumW = 0.0f;
                for (const auto& [ox, oy] : kOffsets)
                {
                    const int nx = x + ox;
                    const int ny = y + oy;
                    if (nx < 0 || nx >= width || ny < 0 || ny >= height)
                        continue;
                    const std::size_t nIdx = static_cast<std::size_t>(ny) * image.Width + static_cast<std::size_t>(nx);
                    if (currentMask[nIdx] == 0)
                        continue;
                    const float w = (ox == 0 || oy == 0) ? 1.0f : 0.70710678f;
                    const ColorLinear& c = image.Pixels[nIdx];
                    sumR += c.r * w;
                    sumG += c.g * w;
                    sumB += c.b * w;
                    sumA += c.a * w;
                    sumW += w;
                }
                if (sumW > 0.0f)
                {
                    const float invW = 1.0f / sumW;
                    nextPixels[idx] = ColorLinear(sumR * invW, sumG * invW, sumB * invW, sumA * invW);
                    nextMask[idx] = 1;
                    anyFilled = true;
                }
            }
        }
        image.Pixels.swap(nextPixels);
        currentMask.swap(nextMask);
        nextPixels = image.Pixels;
        nextMask = currentMask;
        if (!anyFilled)
            break;
    }
}

void AssetBakersSettings::Sanitize()
{
    const std::uint8_t rawMode = static_cast<std::uint8_t>(Mode);
    if (rawMode > static_cast<std::uint8_t>(BakerMode::CadPrimitiveFitting))
        Mode = BakerMode::MeshTextureBaking;
    MeshBake.Sanitize();
    MultiviewBake.Sanitize();
    AutoRig.Sanitize();
    CadFit.Sanitize();
}

std::string_view BakerModeLabel(BakerMode mode)
{
    switch (mode)
    {
    case BakerMode::MeshTextureBaking:
        return "Mesh Texture Baking";
    case BakerMode::MultiviewTextureBaking:
        return "Multiview Texture Baking";
    case BakerMode::LayeredArtAutoRigging:
        return "Layered Art Auto-Rigging";
    case BakerMode::CadPrimitiveFitting:
        return "CAD-to-Primitive Fitting";
    }
    return "Mesh Texture Baking";
}

BakerDiagnostics EvaluatePreviewDiagnostics(const AssetBakersSettings& settings)
{
    BakerDiagnostics out;
    out.Mode = settings.Mode;
    out.SummaryLine = "Pipeline: " + std::string(BakerModeLabel(settings.Mode));

    switch (settings.Mode)
    {
    case BakerMode::MeshTextureBaking:
    {
        const MeshData previewMesh = MakeCreaseCornerMesh();
        const MeshBakeResult result = BakeMeshTextures(previewMesh, settings.MeshBake);
        out.PrimaryLine = "Atlas: " + std::to_string(settings.MeshBake.AtlasWidth) + "x" +
                          std::to_string(settings.MeshBake.AtlasHeight) + " (" +
                          std::to_string(result.CoveredTexels) + "/" +
                          std::to_string(result.TotalTexels) + " covered)";
        out.SecondaryLine = "Mean AO: " + FormatFixed(result.MeanAo, 3) +
                            "  Mean Curvature: " + FormatFixed(result.MeanCurvature, 3);
        break;
    }
    case BakerMode::MultiviewTextureBaking:
    {
        const MeshData sphere = MakeSphereMesh(1.0f, 12, 18);
        const std::array<CameraView, 3> views = {
            RenderSyntheticCameraView(sphere, {0.0f, 0.0f, 3.2f}, {0.0f, 0.0f, 0.0f}, 32, 32, {0.85f, 0.55f, 0.35f, 1.0f}),
            RenderSyntheticCameraView(sphere, {3.2f, 0.4f, 0.0f}, {0.0f, 0.0f, 0.0f}, 32, 32, {0.35f, 0.72f, 0.90f, 1.0f}),
            RenderSyntheticCameraView(sphere, {0.0f, 2.8f, 1.2f}, {0.0f, 0.0f, 0.0f}, 32, 32, {0.55f, 0.85f, 0.55f, 1.0f})
        };
        const MultiviewBakeResult result = BakeMultiviewTextures(sphere, views, settings.MultiviewBake);
        out.PrimaryLine = "Observed: " + std::to_string(result.DirectObservedTexels) +
                          "  Inpainted: " + std::to_string(result.InpaintedTexels);
        out.SecondaryLine = "Atlas: " + std::to_string(settings.MultiviewBake.AtlasWidth) + "x" +
                            std::to_string(settings.MultiviewBake.AtlasHeight) +
                            "  Mean Views: " + FormatFixed(result.MeanViewCount, 2);
        break;
    }
    case BakerMode::LayeredArtAutoRigging:
    {
        const std::vector<ArtLayer> layers = MakeSampleLayeredCharacter();
        const RigPlan plan = BuildLayeredArtRigPlan(layers, settings.AutoRig);
        out.PrimaryLine = "Bones: " + std::to_string(plan.Bones.size()) +
                          "  Matched Layers: " + std::to_string(plan.MatchedLayerCount) +
                          "/" + std::to_string(plan.TotalLayerCount);
        out.SecondaryLine = "Bindings: " + std::to_string(plan.LayerBindings.size()) +
                            "  Draw Order Entries: " + std::to_string(plan.DrawOrder.size());
        break;
    }
    case BakerMode::CadPrimitiveFitting:
    {
        const MeshData cylinder = MakeCylinderMesh(0.75f, 1.8f, 24, true);
        const CadFitResult fit = FitCadPrimitives(cylinder, settings.CadFit);
        out.PrimaryLine = "Best Fit: " + std::string(PrimitiveTypeLabel(fit.BestPrimitive.Type)) +
                          "  Segments: " + std::to_string(fit.Primitives.size());
        out.SecondaryLine = "RMS Error: " + FormatFixed(fit.TotalRmsError, 4) +
                            "  Coverage: " + FormatFixed(fit.TotalCoveragePercent, 1) + "%";
        break;
    }
    }

    return out;
}

MeshData MakeUnitPlaneMesh(std::uint32_t subdivisions)
{
    const std::uint32_t divs = std::max(1u, subdivisions);
    MeshData mesh;
    const std::uint32_t stride = divs + 1u;
    mesh.Positions.reserve(static_cast<std::size_t>(stride) * stride);
    mesh.Normals.reserve(static_cast<std::size_t>(stride) * stride);
    mesh.TexCoords.reserve(static_cast<std::size_t>(stride) * stride);
    mesh.VertexColors.reserve(static_cast<std::size_t>(stride) * stride);
    mesh.VertexEmissions.reserve(static_cast<std::size_t>(stride) * stride);

    for (std::uint32_t z = 0; z <= divs; ++z)
    {
        const float v = static_cast<float>(z) / static_cast<float>(divs);
        for (std::uint32_t x = 0; x <= divs; ++x)
        {
            const float u = static_cast<float>(x) / static_cast<float>(divs);
            mesh.Positions.emplace_back(u * 2.0f - 1.0f, 0.0f, v * 2.0f - 1.0f);
            mesh.Normals.emplace_back(0.0f, 1.0f, 0.0f);
            mesh.TexCoords.emplace_back(0.08f + u * 0.84f, 0.08f + v * 0.84f);
            mesh.VertexColors.emplace_back(u, 0.5f, v, 1.0f);
            mesh.VertexEmissions.emplace_back(u * 0.8f, v * 0.6f, 0.25f, 1.0f);
        }
    }

    for (std::uint32_t z = 0; z < divs; ++z)
    {
        for (std::uint32_t x = 0; x < divs; ++x)
        {
            const std::uint32_t i0 = z * stride + x;
            const std::uint32_t i1 = i0 + 1u;
            const std::uint32_t i2 = i0 + stride;
            const std::uint32_t i3 = i2 + 1u;
            mesh.Indices.insert(mesh.Indices.end(), {i0, i2, i1, i1, i2, i3});
        }
    }
    return mesh;
}

MeshData MakeBoxMesh(float sizeX, float sizeY, float sizeZ)
{
    MeshData mesh;
    const float hx = 0.5f * sizeX;
    const float hy = 0.5f * sizeY;
    const float hz = 0.5f * sizeZ;

    struct FaceDef
    {
        Mathematics::Vector3 Normal;
        Mathematics::Vector3 Corners[4];
        ColorLinear Color;
    };

    const std::array<FaceDef, 6> faces = {{
        {{ 0,  0,  1}, {{-hx, -hy,  hz}, { hx, -hy,  hz}, { hx,  hy,  hz}, {-hx,  hy,  hz}}, {0.85f, 0.35f, 0.30f, 1.0f}},
        {{ 0,  0, -1}, {{ hx, -hy, -hz}, {-hx, -hy, -hz}, {-hx,  hy, -hz}, { hx,  hy, -hz}}, {0.30f, 0.65f, 0.85f, 1.0f}},
        {{ 1,  0,  0}, {{ hx, -hy,  hz}, { hx, -hy, -hz}, { hx,  hy, -hz}, { hx,  hy,  hz}}, {0.35f, 0.80f, 0.45f, 1.0f}},
        {{-1,  0,  0}, {{-hx, -hy, -hz}, {-hx, -hy,  hz}, {-hx,  hy,  hz}, {-hx,  hy, -hz}}, {0.85f, 0.72f, 0.30f, 1.0f}},
        {{ 0,  1,  0}, {{-hx,  hy,  hz}, { hx,  hy,  hz}, { hx,  hy, -hz}, {-hx,  hy, -hz}}, {0.72f, 0.45f, 0.85f, 1.0f}},
        {{ 0, -1,  0}, {{-hx, -hy, -hz}, { hx, -hy, -hz}, { hx, -hy,  hz}, {-hx, -hy,  hz}}, {0.45f, 0.50f, 0.55f, 1.0f}},
    }};

    for (std::size_t f = 0; f < faces.size(); ++f)
    {
        const auto& face = faces[f];
        const float col = static_cast<float>(f % 3u) / 3.0f;
        const float row = static_cast<float>(f / 3u) / 2.0f;
        const float pad = 0.03f;
        const float u0 = col + pad;
        const float v0 = row + pad;
        const float u1 = col + (1.0f / 3.0f) - pad;
        const float v1 = row + 0.5f - pad;

        const std::uint32_t base = static_cast<std::uint32_t>(mesh.Positions.size());
        const std::array<Mathematics::Vector2, 4> uvs = {{{u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}}};
        for (std::size_t c = 0; c < 4u; ++c)
        {
            mesh.Positions.push_back(face.Corners[c]);
            mesh.Normals.push_back(face.Normal);
            mesh.TexCoords.push_back(uvs[c]);
            mesh.VertexColors.push_back(face.Color);
            mesh.VertexEmissions.push_back(ColorLinear(face.Color.r * 0.25f, face.Color.g * 0.25f, face.Color.b * 0.25f, 1.0f));
        }
        mesh.Indices.insert(mesh.Indices.end(), {base, base + 1u, base + 2u, base, base + 2u, base + 3u});
    }
    return mesh;
}

MeshData MakeSphereMesh(float radius, std::uint32_t stacks, std::uint32_t slices)
{
    const std::uint32_t st = std::max(4u, stacks);
    const std::uint32_t sl = std::max(6u, slices);
    MeshData mesh;

    for (std::uint32_t i = 0; i <= st; ++i)
    {
        const float v = static_cast<float>(i) / static_cast<float>(st);
        const float phi = v * kPi;
        const float sinPhi = std::sin(phi);
        const float cosPhi = std::cos(phi);
        for (std::uint32_t j = 0; j <= sl; ++j)
        {
            const float u = static_cast<float>(j) / static_cast<float>(sl);
            const float theta = u * kTwoPi;
            const Mathematics::Vector3 n(
                sinPhi * std::cos(theta),
                cosPhi,
                sinPhi * std::sin(theta));
            mesh.Positions.push_back(n * radius);
            mesh.Normals.push_back(n);
            mesh.TexCoords.emplace_back(0.04f + u * 0.92f, 0.04f + v * 0.92f);
            mesh.VertexColors.emplace_back(0.5f + 0.5f * n.x, 0.5f + 0.5f * n.y, 0.5f + 0.5f * n.z, 1.0f);
            mesh.VertexEmissions.emplace_back(0.2f * std::max(0.0f, n.y), 0.1f, 0.3f * std::max(0.0f, -n.y), 1.0f);
        }
    }

    const std::uint32_t stride = sl + 1u;
    for (std::uint32_t i = 0; i < st; ++i)
    {
        for (std::uint32_t j = 0; j < sl; ++j)
        {
            const std::uint32_t a = i * stride + j;
            const std::uint32_t b = a + 1u;
            const std::uint32_t c = a + stride;
            const std::uint32_t d = c + 1u;
            if (i > 0)
                mesh.Indices.insert(mesh.Indices.end(), {a, b, c});
            if (i + 1u < st)
                mesh.Indices.insert(mesh.Indices.end(), {b, d, c});
        }
    }
    return mesh;
}

MeshData MakeCylinderMesh(float radius, float height, std::uint32_t slices, bool includeCaps)
{
    const std::uint32_t sl = std::max(8u, slices);
    const float halfH = 0.5f * height;
    MeshData mesh;

    // Side barrel
    const std::uint32_t sideBase = static_cast<std::uint32_t>(mesh.Positions.size());
    for (std::uint32_t j = 0; j <= sl; ++j)
    {
        const float u = static_cast<float>(j) / static_cast<float>(sl);
        const float theta = u * kTwoPi;
        const float cx = std::cos(theta);
        const float cz = std::sin(theta);
        const Mathematics::Vector3 n(cx, 0.0f, cz);
        mesh.Positions.emplace_back(cx * radius, -halfH, cz * radius);
        mesh.Normals.push_back(n);
        mesh.TexCoords.emplace_back(0.04f + u * 0.92f, 0.08f);
        mesh.VertexColors.emplace_back(0.65f, 0.65f, 0.72f, 1.0f);
        mesh.VertexEmissions.emplace_back(0.1f, 0.1f, 0.15f, 1.0f);

        mesh.Positions.emplace_back(cx * radius, halfH, cz * radius);
        mesh.Normals.push_back(n);
        mesh.TexCoords.emplace_back(0.04f + u * 0.92f, 0.62f);
        mesh.VertexColors.emplace_back(0.75f, 0.75f, 0.82f, 1.0f);
        mesh.VertexEmissions.emplace_back(0.1f, 0.1f, 0.15f, 1.0f);
    }
    for (std::uint32_t j = 0; j < sl; ++j)
    {
        const std::uint32_t a = sideBase + j * 2u;
        const std::uint32_t b = a + 1u;
        const std::uint32_t c = a + 2u;
        const std::uint32_t d = a + 3u;
        mesh.Indices.insert(mesh.Indices.end(), {a, b, c, c, b, d});
    }

    if (includeCaps)
    {
        // Top cap
        const std::uint32_t topCenter = static_cast<std::uint32_t>(mesh.Positions.size());
        mesh.Positions.emplace_back(0.0f, halfH, 0.0f);
        mesh.Normals.emplace_back(0.0f, 1.0f, 0.0f);
        mesh.TexCoords.emplace_back(0.25f, 0.82f);
        mesh.VertexColors.emplace_back(0.8f, 0.8f, 0.85f, 1.0f);
        mesh.VertexEmissions.emplace_back(0.05f, 0.05f, 0.05f, 1.0f);
        for (std::uint32_t j = 0; j <= sl; ++j)
        {
            const float theta = (static_cast<float>(j) / static_cast<float>(sl)) * kTwoPi;
            const float cx = std::cos(theta);
            const float cz = std::sin(theta);
            mesh.Positions.emplace_back(cx * radius, halfH, cz * radius);
            mesh.Normals.emplace_back(0.0f, 1.0f, 0.0f);
            mesh.TexCoords.emplace_back(0.25f + cx * 0.15f, 0.82f + cz * 0.15f);
            mesh.VertexColors.emplace_back(0.8f, 0.8f, 0.85f, 1.0f);
            mesh.VertexEmissions.emplace_back(0.05f, 0.05f, 0.05f, 1.0f);
        }
        for (std::uint32_t j = 0; j < sl; ++j)
            mesh.Indices.insert(mesh.Indices.end(), {topCenter, topCenter + 1u + j + 1u, topCenter + 1u + j});

        // Bottom cap
        const std::uint32_t botCenter = static_cast<std::uint32_t>(mesh.Positions.size());
        mesh.Positions.emplace_back(0.0f, -halfH, 0.0f);
        mesh.Normals.emplace_back(0.0f, -1.0f, 0.0f);
        mesh.TexCoords.emplace_back(0.75f, 0.82f);
        mesh.VertexColors.emplace_back(0.6f, 0.6f, 0.65f, 1.0f);
        mesh.VertexEmissions.emplace_back(0.02f, 0.02f, 0.02f, 1.0f);
        for (std::uint32_t j = 0; j <= sl; ++j)
        {
            const float theta = (static_cast<float>(j) / static_cast<float>(sl)) * kTwoPi;
            const float cx = std::cos(theta);
            const float cz = std::sin(theta);
            mesh.Positions.emplace_back(cx * radius, -halfH, cz * radius);
            mesh.Normals.emplace_back(0.0f, -1.0f, 0.0f);
            mesh.TexCoords.emplace_back(0.75f + cx * 0.15f, 0.82f + cz * 0.15f);
            mesh.VertexColors.emplace_back(0.6f, 0.6f, 0.65f, 1.0f);
            mesh.VertexEmissions.emplace_back(0.02f, 0.02f, 0.02f, 1.0f);
        }
        for (std::uint32_t j = 0; j < sl; ++j)
            mesh.Indices.insert(mesh.Indices.end(), {botCenter, botCenter + 1u + j, botCenter + 1u + j + 1u});
    }
    return mesh;
}

MeshData MakeConeMesh(float radius, float height, std::uint32_t slices, bool includeBase)
{
    const std::uint32_t sl = std::max(8u, slices);
    const float slopeLen = std::sqrt(radius * radius + height * height);
    const float ny = radius / slopeLen;
    const float nr = height / slopeLen;
    MeshData mesh;

    // Lateral surface (two rings for clean non-degenerate triangles).
    const std::uint32_t rings = 4u;
    const std::uint32_t sideBase = static_cast<std::uint32_t>(mesh.Positions.size());
    for (std::uint32_t i = 0; i <= rings; ++i)
    {
        const float t = static_cast<float>(i) / static_cast<float>(rings);
        const float r = radius * (1.0f - t * 0.92f);
        const float y = t * height * 0.92f;
        for (std::uint32_t j = 0; j <= sl; ++j)
        {
            const float u = static_cast<float>(j) / static_cast<float>(sl);
            const float theta = u * kTwoPi;
            const float cx = std::cos(theta);
            const float cz = std::sin(theta);
            const Mathematics::Vector3 n = Mathematics::Vector3(cx * nr, ny, cz * nr).NormalizeOr({0.0f, 1.0f, 0.0f});
            mesh.Positions.emplace_back(cx * r, y, cz * r);
            mesh.Normals.push_back(n);
            mesh.TexCoords.emplace_back(0.04f + u * 0.92f, 0.08f + t * 0.6f);
            mesh.VertexColors.emplace_back(0.75f, 0.6f, 0.55f, 1.0f);
            mesh.VertexEmissions.emplace_back(0.05f, 0.05f, 0.05f, 1.0f);
        }
    }
    const std::uint32_t stride = sl + 1u;
    for (std::uint32_t i = 0; i < rings; ++i)
    {
        for (std::uint32_t j = 0; j < sl; ++j)
        {
            const std::uint32_t a = sideBase + i * stride + j;
            const std::uint32_t b = a + 1u;
            const std::uint32_t c = a + stride;
            const std::uint32_t d = c + 1u;
            mesh.Indices.insert(mesh.Indices.end(), {a, c, b, b, c, d});
        }
    }

    if (includeBase)
    {
        const std::uint32_t center = static_cast<std::uint32_t>(mesh.Positions.size());
        mesh.Positions.emplace_back(0.0f, 0.0f, 0.0f);
        mesh.Normals.emplace_back(0.0f, -1.0f, 0.0f);
        mesh.TexCoords.emplace_back(0.5f, 0.85f);
        mesh.VertexColors.emplace_back(0.5f, 0.5f, 0.55f, 1.0f);
        mesh.VertexEmissions.emplace_back(0.02f, 0.02f, 0.02f, 1.0f);
        for (std::uint32_t j = 0; j <= sl; ++j)
        {
            const float theta = (static_cast<float>(j) / static_cast<float>(sl)) * kTwoPi;
            const float cx = std::cos(theta);
            const float cz = std::sin(theta);
            mesh.Positions.emplace_back(cx * radius, 0.0f, cz * radius);
            mesh.Normals.emplace_back(0.0f, -1.0f, 0.0f);
            mesh.TexCoords.emplace_back(0.5f + cx * 0.14f, 0.85f + cz * 0.14f);
            mesh.VertexColors.emplace_back(0.5f, 0.5f, 0.55f, 1.0f);
            mesh.VertexEmissions.emplace_back(0.02f, 0.02f, 0.02f, 1.0f);
        }
        for (std::uint32_t j = 0; j < sl; ++j)
            mesh.Indices.insert(mesh.Indices.end(), {center, center + 1u + j, center + 1u + j + 1u});
    }
    return mesh;
}

MeshData MakeTorusMesh(float majorRadius,
                       float minorRadius,
                       std::uint32_t majorSegments,
                       std::uint32_t minorSegments)
{
    const std::uint32_t maj = std::max(8u, majorSegments);
    const std::uint32_t minS = std::max(8u, minorSegments);
    MeshData mesh;

    for (std::uint32_t i = 0; i <= maj; ++i)
    {
        const float u = static_cast<float>(i) / static_cast<float>(maj);
        const float theta = u * kTwoPi;
        const float ct = std::cos(theta);
        const float st = std::sin(theta);

        for (std::uint32_t j = 0; j <= minS; ++j)
        {
            const float v = static_cast<float>(j) / static_cast<float>(minS);
            const float phi = v * kTwoPi;
            const float cp = std::cos(phi);
            const float sp = std::sin(phi);

            const float ringR = majorRadius + minorRadius * cp;
            mesh.Positions.emplace_back(ringR * ct, minorRadius * sp, ringR * st);
            mesh.Normals.push_back(Mathematics::Vector3(cp * ct, sp, cp * st).NormalizeOr({0.0f, 1.0f, 0.0f}));
            mesh.TexCoords.emplace_back(0.04f + u * 0.92f, 0.04f + v * 0.92f);
            mesh.VertexColors.emplace_back(0.5f + 0.4f * ct, 0.5f + 0.4f * sp, 0.5f + 0.4f * st, 1.0f);
            mesh.VertexEmissions.emplace_back(0.05f, 0.08f, 0.12f, 1.0f);
        }
    }

    const std::uint32_t stride = minS + 1u;
    for (std::uint32_t i = 0; i < maj; ++i)
    {
        for (std::uint32_t j = 0; j < minS; ++j)
        {
            const std::uint32_t a = i * stride + j;
            const std::uint32_t b = a + 1u;
            const std::uint32_t c = a + stride;
            const std::uint32_t d = c + 1u;
            mesh.Indices.insert(mesh.Indices.end(), {a, b, c, b, d, c});
        }
    }
    return mesh;
}

MeshData MakeCreaseCornerMesh()
{
    // L-shaped concave crease corner (floor + vertical back wall) with clean non-overlapping UVs.
    MeshData mesh;
    const std::uint32_t divs = 4u;
    const float pad = 0.06f;

    // Floor: y = 0, x in [-1, 1], z in [0, 1.4], UV in [pad, 1-pad] x [pad, 0.46]
    const std::uint32_t floorBase = static_cast<std::uint32_t>(mesh.Positions.size());
    const std::uint32_t stride = divs + 1u;
    for (std::uint32_t z = 0; z <= divs; ++z)
    {
        const float tz = static_cast<float>(z) / static_cast<float>(divs);
        for (std::uint32_t x = 0; x <= divs; ++x)
        {
            const float tx = static_cast<float>(x) / static_cast<float>(divs);
            mesh.Positions.emplace_back(tx * 2.0f - 1.0f, 0.0f, tz * 1.4f);
            mesh.Normals.emplace_back(0.0f, 1.0f, 0.0f);
            mesh.TexCoords.emplace_back(pad + tx * (1.0f - 2.0f * pad), pad + tz * 0.40f);
            mesh.VertexColors.emplace_back(0.75f, 0.72f, 0.68f, 1.0f);
            mesh.VertexEmissions.emplace_back(0.05f, 0.08f, 0.12f, 1.0f);
        }
    }
    for (std::uint32_t z = 0; z < divs; ++z)
    {
        for (std::uint32_t x = 0; x < divs; ++x)
        {
            const std::uint32_t a = floorBase + z * stride + x;
            mesh.Indices.insert(mesh.Indices.end(), {a, a + stride, a + 1u, a + 1u, a + stride, a + stride + 1u});
        }
    }

    // Wall: z = 0, x in [-1, 1], y in [0, 1.4], UV in [pad, 1-pad] x [0.54, 1-pad]
    const std::uint32_t wallBase = static_cast<std::uint32_t>(mesh.Positions.size());
    for (std::uint32_t y = 0; y <= divs; ++y)
    {
        const float ty = static_cast<float>(y) / static_cast<float>(divs);
        for (std::uint32_t x = 0; x <= divs; ++x)
        {
            const float tx = static_cast<float>(x) / static_cast<float>(divs);
            mesh.Positions.emplace_back(tx * 2.0f - 1.0f, ty * 1.4f, 0.0f);
            mesh.Normals.emplace_back(0.0f, 0.0f, 1.0f);
            mesh.TexCoords.emplace_back(pad + tx * (1.0f - 2.0f * pad), 0.54f + ty * 0.40f);
            mesh.VertexColors.emplace_back(0.68f, 0.74f, 0.80f, 1.0f);
            mesh.VertexEmissions.emplace_back(0.10f + tx * 0.4f, 0.25f, 0.55f * (1.0f - ty), 1.0f);
        }
    }
    for (std::uint32_t y = 0; y < divs; ++y)
    {
        for (std::uint32_t x = 0; x < divs; ++x)
        {
            const std::uint32_t a = wallBase + y * stride + x;
            mesh.Indices.insert(mesh.Indices.end(), {a, a + 1u, a + stride, a + 1u, a + stride + 1u, a + stride});
        }
    }
    return mesh;
}

std::vector<ArtLayer> MakeSampleLayeredCharacter()
{
    std::vector<ArtLayer> layers;
    layers.reserve(9);

    auto addPart = [&](const std::string& name,
                       std::uint32_t w,
                       std::uint32_t h,
                       float ox,
                       float oy,
                       std::int32_t order,
                       std::uint8_t r,
                       std::uint8_t g,
                       std::uint8_t b) {
        ArtLayer layer = MakeBlankLayer(name, w, h, ox, oy, order);
        PaintOpaqueRect(layer, 2, 2, w - 2, h - 2, r, g, b);
        layers.push_back(std::move(layer));
    };

    addPart("wing_left",      40, 56,  52,  66, 0, 140, 175, 220);
    addPart("wing_right",     40, 56, 164,  66, 1, 140, 175, 220);
    addPart("tail",           28, 44, 114, 140, 2, 110, 120, 145);
    addPart("leg_left",       22, 64, 100, 144, 3,  80,  95, 130);
    addPart("leg_right",      22, 64, 134, 144, 4,  80,  95, 130);
    addPart("foot_left",      28, 16,  92, 204, 5,  60,  65,  80);
    addPart("torso",          56, 72, 100,  76, 6, 195, 125,  90);
    addPart("head",           44, 44, 106,  34, 7, 235, 205, 175);
    addPart("arm_right_hand", 24, 50, 154,  84, 8, 215, 170, 140);

    return layers;
}

CameraView RenderSyntheticCameraView(const MeshData& mesh,
                                     const Mathematics::Vector3& position,
                                     const Mathematics::Vector3& target,
                                     std::uint32_t width,
                                     std::uint32_t height,
                                     ColorLinear tint)
{
    CameraView view;
    view.Position = position;
    view.Forward = (target - position).NormalizeOr({0.0f, 0.0f, -1.0f});
    const Mathematics::Vector3 worldUp = std::fabs(Mathematics::Vector3::Dot(view.Forward, {0.0f, 1.0f, 0.0f})) > 0.95f
        ? Mathematics::Vector3(0.0f, 0.0f, 1.0f)
        : Mathematics::Vector3(0.0f, 1.0f, 0.0f);
    const Mathematics::Vector3 right = Mathematics::Vector3::Cross(view.Forward, worldUp).NormalizeOr({1.0f, 0.0f, 0.0f});
    view.Up = Mathematics::Vector3::Cross(right, view.Forward).NormalizeOr({0.0f, 1.0f, 0.0f});
    view.FovYRadians = 0.85f;
    view.AspectRatio = (height > 0) ? (static_cast<float>(width) / static_cast<float>(height)) : 1.0f;
    view.NearPlane = 0.05f;
    view.FarPlane = 50.0f;
    view.DepthIsLinear = true;
    view.Color = ImageBuffer(width, height, ColorLinear(0.0f, 0.0f, 0.0f, 0.0f));
    view.Depth.assign(static_cast<std::size_t>(width) * height, view.FarPlane);

    if (!mesh.IsValid() || width == 0 || height == 0)
        return view;

    const float tanHalfFov = std::tan(0.5f * view.FovYRadians);
    const float wF = static_cast<float>(width);
    const float hF = static_cast<float>(height);

    const auto project = [&](const Mathematics::Vector3& world, Mathematics::Vector2& outPx, float& outZ) -> bool {
        const Mathematics::Vector3 rel = world - view.Position;
        const float z = Mathematics::Vector3::Dot(rel, view.Forward);
        if (z <= view.NearPlane || z >= view.FarPlane)
            return false;
        const float x = Mathematics::Vector3::Dot(rel, right);
        const float y = Mathematics::Vector3::Dot(rel, view.Up);
        const float ndcX = x / (z * tanHalfFov * view.AspectRatio);
        const float ndcY = y / (z * tanHalfFov);
        outPx.x = (ndcX * 0.5f + 0.5f) * (wF - 1.0f);
        outPx.y = (0.5f - ndcY * 0.5f) * (hF - 1.0f);
        outZ = z;
        return true;
    };

    const bool hasColors = mesh.VertexColors.size() == mesh.Positions.size();
    const std::size_t triCount = mesh.TriangleCount();
    for (std::size_t t = 0; t < triCount; ++t)
    {
        const std::uint32_t i0 = mesh.Indices[t * 3u + 0u];
        const std::uint32_t i1 = mesh.Indices[t * 3u + 1u];
        const std::uint32_t i2 = mesh.Indices[t * 3u + 2u];
        if (i0 >= mesh.Positions.size() || i1 >= mesh.Positions.size() || i2 >= mesh.Positions.size())
            continue;

        Mathematics::Vector2 p0, p1, p2;
        float z0 = 0.0f, z1 = 0.0f, z2 = 0.0f;
        if (!project(mesh.Positions[i0], p0, z0) ||
            !project(mesh.Positions[i1], p1, z1) ||
            !project(mesh.Positions[i2], p2, z2))
            continue;

        const float minXf = std::min({p0.x, p1.x, p2.x});
        const float maxXf = std::max({p0.x, p1.x, p2.x});
        const float minYf = std::min({p0.y, p1.y, p2.y});
        const float maxYf = std::max({p0.y, p1.y, p2.y});
        const int minX = std::max(0, static_cast<int>(std::floor(minXf)));
        const int maxX = std::min(static_cast<int>(width) - 1, static_cast<int>(std::ceil(maxXf)));
        const int minY = std::max(0, static_cast<int>(std::floor(minYf)));
        const int maxY = std::min(static_cast<int>(height) - 1, static_cast<int>(std::ceil(maxYf)));

        const ColorLinear c0 = hasColors ? mesh.VertexColors[i0] : tint;
        const ColorLinear c1 = hasColors ? mesh.VertexColors[i1] : tint;
        const ColorLinear c2 = hasColors ? mesh.VertexColors[i2] : tint;

        for (int y = minY; y <= maxY; ++y)
        {
            for (int x = minX; x <= maxX; ++x)
            {
                float w0 = 0.0f, w1 = 0.0f, w2 = 0.0f;
                const Mathematics::Vector2 px(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f);
                if (!ComputeBarycentric2D(px, p0, p1, p2, w0, w1, w2))
                    continue;
                if (w0 < -0.02f || w1 < -0.02f || w2 < -0.02f)
                    continue;

                const float invZ = w0 / z0 + w1 / z1 + w2 / z2;
                if (invZ <= 1.0e-6f)
                    continue;
                const float z = 1.0f / invZ;
                const std::size_t idx = static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x);
                if (z < view.Depth[idx])
                {
                    view.Depth[idx] = z;
                    const float r = (c0.r * w0 + c1.r * w1 + c2.r * w2) * tint.r;
                    const float g = (c0.g * w0 + c1.g * w1 + c2.g * w2) * tint.g;
                    const float b = (c0.b * w0 + c1.b * w1 + c2.b * w2) * tint.b;
                    view.Color.Pixels[idx] = SanitizeColor(ColorLinear(r, g, b, 1.0f));
                }
            }
        }
    }

    return view;
}

} // namespace GameEngine::AssetBakers
