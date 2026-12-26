#include "AssetBakers.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace GameEngine::AssetBakers
{
namespace
{

bool ComputeBarycentricUv(const Mathematics::Vector2& p,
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

float ConvertDepthSampleToLinear(float sample, float nearPlane, float farPlane, bool isLinear)
{
    if (isLinear)
        return sample;
    const float clamped = std::clamp(sample, 0.0f, 1.0f);
    const float denom = farPlane - clamped * (farPlane - nearPlane);
    if (std::fabs(denom) < 1.0e-6f)
        return farPlane;
    return (nearPlane * farPlane) / denom;
}

struct WeightedLevel
{
    std::uint32_t Width = 0;
    std::uint32_t Height = 0;
    std::vector<ColorLinear> Color;
    std::vector<float> Weight;
};

} // namespace

bool CameraView::IsValid() const
{
    if (!Color.IsValid())
        return false;
    if (Depth.size() != static_cast<std::size_t>(Color.Width) * Color.Height)
        return false;
    if (FovYRadians <= 0.01f || FovYRadians >= 3.1f)
        return false;
    if (NearPlane <= 0.0f || FarPlane <= NearPlane)
        return false;
    return true;
}

void MultiviewBakeParams::Sanitize()
{
    AtlasWidth = std::clamp(AtlasWidth, 4u, 2048u);
    AtlasHeight = std::clamp(AtlasHeight, 4u, 2048u);
    AngleWeightPower = std::clamp(SanitizeFloat(AngleWeightPower, 2.0f), 0.25f, 16.0f);
    MinCosine = std::clamp(SanitizeFloat(MinCosine, 0.05f), 0.0f, 0.99f);
    DepthBias = std::clamp(SanitizeFloat(DepthBias, 0.03f), 0.0f, 2.0f);
    GutterPixels = std::clamp(GutterPixels, 0u, 32u);
}

std::uint32_t InpaintPullPush(ImageBuffer& image,
                              std::vector<std::uint8_t>& filledMask,
                              const std::vector<std::uint8_t>& validMask)
{
    if (!image.IsValid())
        return 0u;
    const std::size_t pixelCount = static_cast<std::size_t>(image.Width) * image.Height;
    if (filledMask.size() != pixelCount || validMask.size() != pixelCount)
        return 0u;

    // Build mip pyramid (pull phase).
    std::vector<WeightedLevel> pyramid;
    WeightedLevel base;
    base.Width = image.Width;
    base.Height = image.Height;
    base.Color.resize(pixelCount, {0.0f, 0.0f, 0.0f, 1.0f});
    base.Weight.resize(pixelCount, 0.0f);
    bool anyValid = false;
    for (std::size_t i = 0; i < pixelCount; ++i)
    {
        if (filledMask[i] != 0)
        {
            base.Color[i] = SanitizeColor(image.Pixels[i]);
            base.Weight[i] = 1.0f;
            anyValid = true;
        }
    }
    if (!anyValid)
        return 0u;
    pyramid.push_back(std::move(base));

    while (pyramid.back().Width > 1u || pyramid.back().Height > 1u)
    {
        const WeightedLevel& prev = pyramid.back();
        WeightedLevel next;
        next.Width = std::max(1u, (prev.Width + 1u) / 2u);
        next.Height = std::max(1u, (prev.Height + 1u) / 2u);
        const std::size_t nextCount = static_cast<std::size_t>(next.Width) * next.Height;
        next.Color.resize(nextCount, {0.0f, 0.0f, 0.0f, 1.0f});
        next.Weight.resize(nextCount, 0.0f);

        for (std::uint32_t y = 0; y < next.Height; ++y)
        {
            for (std::uint32_t x = 0; x < next.Width; ++x)
            {
                float sumR = 0.0f, sumG = 0.0f, sumB = 0.0f, sumA = 0.0f, sumW = 0.0f;
                for (std::uint32_t oy = 0; oy < 2u; ++oy)
                {
                    const std::uint32_t sy = y * 2u + oy;
                    if (sy >= prev.Height)
                        continue;
                    for (std::uint32_t ox = 0; ox < 2u; ++ox)
                    {
                        const std::uint32_t sx = x * 2u + ox;
                        if (sx >= prev.Width)
                            continue;
                        const std::size_t sIdx = static_cast<std::size_t>(sy) * prev.Width + sx;
                        const float w = prev.Weight[sIdx];
                        if (w <= 0.0f)
                            continue;
                        sumR += prev.Color[sIdx].r * w;
                        sumG += prev.Color[sIdx].g * w;
                        sumB += prev.Color[sIdx].b * w;
                        sumA += prev.Color[sIdx].a * w;
                        sumW += w;
                    }
                }
                const std::size_t dIdx = static_cast<std::size_t>(y) * next.Width + x;
                if (sumW > 0.0f)
                {
                    const float invW = 1.0f / sumW;
                    next.Color[dIdx] = ColorLinear(sumR * invW, sumG * invW, sumB * invW, sumA * invW);
                    next.Weight[dIdx] = 1.0f;
                }
            }
        }
        pyramid.push_back(std::move(next));
    }

    // Push phase: propagate coarse averages downward into unfilled texels.
    for (int level = static_cast<int>(pyramid.size()) - 2; level >= 0; --level)
    {
        WeightedLevel& fine = pyramid[static_cast<std::size_t>(level)];
        const WeightedLevel& coarse = pyramid[static_cast<std::size_t>(level + 1)];

        for (std::uint32_t y = 0; y < fine.Height; ++y)
        {
            for (std::uint32_t x = 0; x < fine.Width; ++x)
            {
                const std::size_t fIdx = static_cast<std::size_t>(y) * fine.Width + x;
                if (fine.Weight[fIdx] > 0.0f)
                    continue;

                const float fx = (static_cast<float>(x) + 0.5f) *
                                 (static_cast<float>(coarse.Width) / static_cast<float>(fine.Width)) - 0.5f;
                const float fy = (static_cast<float>(y) + 0.5f) *
                                 (static_cast<float>(coarse.Height) / static_cast<float>(fine.Height)) - 0.5f;
                const int cx0 = std::clamp(static_cast<int>(std::floor(fx)), 0, static_cast<int>(coarse.Width) - 1);
                const int cy0 = std::clamp(static_cast<int>(std::floor(fy)), 0, static_cast<int>(coarse.Height) - 1);
                const int cx1 = std::min(cx0 + 1, static_cast<int>(coarse.Width) - 1);
                const int cy1 = std::min(cy0 + 1, static_cast<int>(coarse.Height) - 1);
                const float tx = std::clamp(fx - static_cast<float>(cx0), 0.0f, 1.0f);
                const float ty = std::clamp(fy - static_cast<float>(cy0), 0.0f, 1.0f);

                const std::array<std::pair<std::size_t, float>, 4> taps = {{
                    {static_cast<std::size_t>(cy0) * coarse.Width + static_cast<std::size_t>(cx0), (1.0f - tx) * (1.0f - ty)},
                    {static_cast<std::size_t>(cy0) * coarse.Width + static_cast<std::size_t>(cx1), tx * (1.0f - ty)},
                    {static_cast<std::size_t>(cy1) * coarse.Width + static_cast<std::size_t>(cx0), (1.0f - tx) * ty},
                    {static_cast<std::size_t>(cy1) * coarse.Width + static_cast<std::size_t>(cx1), tx * ty},
                }};

                float sumR = 0.0f, sumG = 0.0f, sumB = 0.0f, sumA = 0.0f, sumW = 0.0f;
                for (const auto& [cIdx, w] : taps)
                {
                    if (coarse.Weight[cIdx] <= 0.0f || w <= 0.0f)
                        continue;
                    sumR += coarse.Color[cIdx].r * w;
                    sumG += coarse.Color[cIdx].g * w;
                    sumB += coarse.Color[cIdx].b * w;
                    sumA += coarse.Color[cIdx].a * w;
                    sumW += w;
                }
                if (sumW > 0.0f)
                {
                    const float invW = 1.0f / sumW;
                    fine.Color[fIdx] = ColorLinear(sumR * invW, sumG * invW, sumB * invW, sumA * invW);
                    fine.Weight[fIdx] = 1.0f;
                }
            }
        }
    }

    // Write back only into originally unobserved validMask texels.
    std::uint32_t filledCount = 0u;
    const WeightedLevel& resolved = pyramid.front();
    for (std::size_t i = 0; i < pixelCount; ++i)
    {
        if (validMask[i] != 0 && filledMask[i] == 0 && resolved.Weight[i] > 0.0f)
        {
            image.Pixels[i] = SanitizeColor(resolved.Color[i]);
            filledMask[i] = 1u;
            ++filledCount;
        }
    }
    return filledCount;
}

std::uint32_t InpaintNearestCovered(ImageBuffer& image,
                                    std::vector<std::uint8_t>& filledMask,
                                    const std::vector<std::uint8_t>& validMask)
{
    if (!image.IsValid())
        return 0u;
    const std::size_t pixelCount = static_cast<std::size_t>(image.Width) * image.Height;
    if (filledMask.size() != pixelCount || validMask.size() != pixelCount)
        return 0u;

    std::uint32_t totalFilled = 0u;
    std::vector<std::uint8_t> nextMask = filledMask;
    std::vector<ColorLinear> nextPixels = image.Pixels;
    static constexpr std::array<std::pair<int, int>, 8> kOffsets = {{
        {-1, 0}, {1, 0}, {0, -1}, {0, 1},
        {-1, -1}, {1, -1}, {-1, 1}, {1, 1}
    }};

    const int width = static_cast<int>(image.Width);
    const int height = static_cast<int>(image.Height);
    const std::uint32_t maxPasses = std::max(image.Width, image.Height);

    for (std::uint32_t pass = 0; pass < maxPasses; ++pass)
    {
        bool anyFilled = false;
        for (int y = 0; y < height; ++y)
        {
            for (int x = 0; x < width; ++x)
            {
                const std::size_t idx = static_cast<std::size_t>(y) * image.Width + static_cast<std::size_t>(x);
                if (validMask[idx] == 0 || filledMask[idx] != 0)
                    continue;

                float sumR = 0.0f, sumG = 0.0f, sumB = 0.0f, sumA = 0.0f, sumW = 0.0f;
                for (const auto& [ox, oy] : kOffsets)
                {
                    const int nx = x + ox;
                    const int ny = y + oy;
                    if (nx < 0 || nx >= width || ny < 0 || ny >= height)
                        continue;
                    const std::size_t nIdx = static_cast<std::size_t>(ny) * image.Width + static_cast<std::size_t>(nx);
                    if (filledMask[nIdx] == 0)
                        continue;
                    const float w = (ox == 0 || oy == 0) ? 1.0f : 0.70710678f;
                    sumR += image.Pixels[nIdx].r * w;
                    sumG += image.Pixels[nIdx].g * w;
                    sumB += image.Pixels[nIdx].b * w;
                    sumA += image.Pixels[nIdx].a * w;
                    sumW += w;
                }
                if (sumW > 0.0f)
                {
                    const float invW = 1.0f / sumW;
                    nextPixels[idx] = ColorLinear(sumR * invW, sumG * invW, sumB * invW, sumA * invW);
                    nextMask[idx] = 1u;
                    ++totalFilled;
                    anyFilled = true;
                }
            }
        }
        image.Pixels.swap(nextPixels);
        filledMask.swap(nextMask);
        nextPixels = image.Pixels;
        nextMask = filledMask;
        if (!anyFilled)
            break;
    }

    return totalFilled;
}

MultiviewBakeResult BakeMultiviewTextures(const MeshData& targetMesh,
                                          std::span<const CameraView> views,
                                          const MultiviewBakeParams& rawParams)
{
    MultiviewBakeParams params = rawParams;
    params.Sanitize();

    MultiviewBakeResult out;
    const std::size_t texelCount = static_cast<std::size_t>(params.AtlasWidth) * params.AtlasHeight;
    out.Albedo = ImageBuffer(params.AtlasWidth, params.AtlasHeight, {0.0f, 0.0f, 0.0f, 1.0f});
    out.RasterMask.assign(texelCount, 0u);
    out.DirectCoverageMask.assign(texelCount, 0u);

    if (!targetMesh.IsValid() || targetMesh.TexCoords.size() != targetMesh.Positions.size())
        return out;

    MeshData mesh = targetMesh;
    mesh.Sanitize();
    mesh.ComputeVertexNormalsIfMissing();

    // Step 1: Rasterize world positions and normals into UV space.
    std::vector<Mathematics::Vector3> worldPositions(texelCount, {0.0f, 0.0f, 0.0f});
    std::vector<Mathematics::Vector3> worldNormals(texelCount, {0.0f, 1.0f, 0.0f});

    const float wF = static_cast<float>(params.AtlasWidth);
    const float hF = static_cast<float>(params.AtlasHeight);
    const std::size_t triCount = mesh.TriangleCount();

    for (std::size_t t = 0; t < triCount; ++t)
    {
        const std::uint32_t i0 = mesh.Indices[t * 3u + 0u];
        const std::uint32_t i1 = mesh.Indices[t * 3u + 1u];
        const std::uint32_t i2 = mesh.Indices[t * 3u + 2u];
        if (i0 >= mesh.Positions.size() || i1 >= mesh.Positions.size() || i2 >= mesh.Positions.size())
            continue;

        const Mathematics::Vector2 uv0(mesh.TexCoords[i0].x * wF, mesh.TexCoords[i0].y * hF);
        const Mathematics::Vector2 uv1(mesh.TexCoords[i1].x * wF, mesh.TexCoords[i1].y * hF);
        const Mathematics::Vector2 uv2(mesh.TexCoords[i2].x * wF, mesh.TexCoords[i2].y * hF);

        const int minX = std::max(0, static_cast<int>(std::floor(std::min({uv0.x, uv1.x, uv2.x}) - 0.5f)));
        const int maxX = std::min(static_cast<int>(params.AtlasWidth) - 1,
                                  static_cast<int>(std::ceil(std::max({uv0.x, uv1.x, uv2.x}) + 0.5f)));
        const int minY = std::max(0, static_cast<int>(std::floor(std::min({uv0.y, uv1.y, uv2.y}) - 0.5f)));
        const int maxY = std::min(static_cast<int>(params.AtlasHeight) - 1,
                                  static_cast<int>(std::ceil(std::max({uv0.y, uv1.y, uv2.y}) + 0.5f)));

        for (int y = minY; y <= maxY; ++y)
        {
            for (int x = minX; x <= maxX; ++x)
            {
                const std::size_t idx = static_cast<std::size_t>(y) * params.AtlasWidth + static_cast<std::size_t>(x);
                if (out.RasterMask[idx] != 0)
                    continue;

                float w0 = 0.0f, w1 = 0.0f, w2 = 0.0f;
                const Mathematics::Vector2 center(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f);
                if (!ComputeBarycentricUv(center, uv0, uv1, uv2, w0, w1, w2))
                    continue;
                if (w0 < -0.01f || w1 < -0.01f || w2 < -0.01f)
                    continue;

                w0 = std::max(0.0f, w0);
                w1 = std::max(0.0f, w1);
                w2 = std::max(0.0f, w2);
                const float sum = w0 + w1 + w2;
                if (sum <= 1.0e-6f)
                    continue;
                w0 /= sum;
                w1 /= sum;
                w2 /= sum;

                out.RasterMask[idx] = 1u;
                ++out.TotalRasterizedTexels;
                worldPositions[idx] = mesh.Positions[i0] * w0 + mesh.Positions[i1] * w1 + mesh.Positions[i2] * w2;
                worldNormals[idx] = (mesh.Normals[i0] * w0 + mesh.Normals[i1] * w1 + mesh.Normals[i2] * w2)
                                        .NormalizeOr({0.0f, 1.0f, 0.0f});
            }
        }
    }

    // Step 2: Gather angle- and depth-visibility-weighted RGB observations from all valid camera views.
    struct PreparedCamera
    {
        const CameraView* View = nullptr;
        Mathematics::Vector3 Forward;
        Mathematics::Vector3 Right;
        Mathematics::Vector3 Up;
        float TanHalfFovY = 1.0f;
    };

    std::vector<PreparedCamera> cameras;
    cameras.reserve(views.size());
    for (const CameraView& v : views)
    {
        if (!v.IsValid())
            continue;
        PreparedCamera pc;
        pc.View = &v;
        pc.Forward = v.Forward.NormalizeOr({0.0f, 0.0f, -1.0f});
        pc.Right = Mathematics::Vector3::Cross(pc.Forward, v.Up).NormalizeOr({1.0f, 0.0f, 0.0f});
        pc.Up = Mathematics::Vector3::Cross(pc.Right, pc.Forward).NormalizeOr({0.0f, 1.0f, 0.0f});
        pc.TanHalfFovY = std::tan(0.5f * v.FovYRadians);
        cameras.push_back(pc);
    }

    std::uint64_t totalViewHits = 0u;
    for (std::size_t idx = 0; idx < texelCount; ++idx)
    {
        if (out.RasterMask[idx] == 0)
            continue;

        const Mathematics::Vector3& pos = worldPositions[idx];
        const Mathematics::Vector3& normal = worldNormals[idx];

        float sumR = 0.0f, sumG = 0.0f, sumB = 0.0f, sumW = 0.0f;
        std::uint32_t hitViews = 0u;

        for (const PreparedCamera& cam : cameras)
        {
            const CameraView& v = *cam.View;
            const Mathematics::Vector3 rel = pos - v.Position;
            const float viewZ = Mathematics::Vector3::Dot(rel, cam.Forward);
            if (viewZ <= v.NearPlane || viewZ >= v.FarPlane)
                continue;

            const float viewX = Mathematics::Vector3::Dot(rel, cam.Right);
            const float viewY = Mathematics::Vector3::Dot(rel, cam.Up);
            const float ndcX = viewX / (viewZ * cam.TanHalfFovY * v.AspectRatio);
            const float ndcY = viewY / (viewZ * cam.TanHalfFovY);
            if (ndcX < -1.0f || ndcX > 1.0f || ndcY < -1.0f || ndcY > 1.0f)
                continue;

            const float u = ndcX * 0.5f + 0.5f;
            const float vv = 0.5f - ndcY * 0.5f;
            const std::uint32_t px = std::min(
                v.Color.Width - 1u,
                static_cast<std::uint32_t>(std::clamp(u * static_cast<float>(v.Color.Width - 1u) + 0.5f,
                                                      0.0f,
                                                      static_cast<float>(v.Color.Width - 1u))));
            const std::uint32_t py = std::min(
                v.Color.Height - 1u,
                static_cast<std::uint32_t>(std::clamp(vv * static_cast<float>(v.Color.Height - 1u) + 0.5f,
                                                      0.0f,
                                                      static_cast<float>(v.Color.Height - 1u))));

            const std::size_t depthIdx = static_cast<std::size_t>(py) * v.Color.Width + px;
            const float sampleDepth = ConvertDepthSampleToLinear(v.Depth[depthIdx], v.NearPlane, v.FarPlane, v.DepthIsLinear);
            if (viewZ > sampleDepth + params.DepthBias)
                continue;

            const Mathematics::Vector3 toCamera = (v.Position - pos).NormalizeOr({0.0f, 1.0f, 0.0f});
            const float cosTheta = Mathematics::Vector3::Dot(normal, toCamera);
            if (cosTheta < params.MinCosine)
                continue;

            const ColorLinear sample = v.Color.SampleBilinear(u, vv);
            if (sample.a <= 0.01f)
                continue;

            const float weight = std::pow(cosTheta, params.AngleWeightPower) * sample.a;
            sumR += sample.r * weight;
            sumG += sample.g * weight;
            sumB += sample.b * weight;
            sumW += weight;
            ++hitViews;
        }

        if (sumW > 0.0f)
        {
            const float invW = 1.0f / sumW;
            out.Albedo.Pixels[idx] = SanitizeColor(ColorLinear(sumR * invW, sumG * invW, sumB * invW, 1.0f));
            out.DirectCoverageMask[idx] = 1u;
            ++out.DirectObservedTexels;
            totalViewHits += hitViews;
        }
    }

    if (out.DirectObservedTexels > 0)
        out.MeanViewCount = static_cast<float>(static_cast<double>(totalViewHits) /
                                               static_cast<double>(out.DirectObservedTexels));

    // Step 3: Fill unobserved holes inside UV charts using pull-push or nearest-covered dilation.
    std::vector<std::uint8_t> finalFilledMask = out.DirectCoverageMask;
    if (params.EnableHoleInpainting && out.DirectObservedTexels > 0)
    {
        if (params.UsePullPushInpainting)
            out.InpaintedTexels = InpaintPullPush(out.Albedo, finalFilledMask, out.RasterMask);
        else
            out.InpaintedTexels = InpaintNearestCovered(out.Albedo, finalFilledMask, out.RasterMask);
    }

    // Step 4: Gutter edge dilation outside UV charts.
    if (params.GutterPixels > 0 && out.DirectObservedTexels > 0)
        DilateGutters(out.Albedo, finalFilledMask, params.GutterPixels);

    return out;
}

} // namespace GameEngine::AssetBakers
