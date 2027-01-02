#include "AnimaJsThumbnailRaster.h"

#include "AnimaJsAssetCache.h"
#include "AnimaJsComponent.h"
#include "AnimaJsMeshBuilder.h"
#include "Assets/ModelAsset.h"
#include "Image/Encode.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace GameEngine::AnimaJs
{
namespace
{

constexpr uint32_t kThumbW = 144u;
constexpr uint32_t kThumbH = 96u;

struct Vec3
{
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

Vec3 Add(Vec3 a, Vec3 b) noexcept { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 Sub(Vec3 a, Vec3 b) noexcept { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 Mul(Vec3 a, float s) noexcept { return {a.x * s, a.y * s, a.z * s}; }
float Dot(Vec3 a, Vec3 b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 Cross(Vec3 a, Vec3 b) noexcept
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
Vec3 Normalize(Vec3 v, Vec3 fallback = {0.0f, 1.0f, 0.0f}) noexcept
{
    const float lenSq = Dot(v, v);
    if (!std::isfinite(lenSq) || lenSq < 1e-12f)
        return fallback;
    const float inv = 1.0f / std::sqrt(lenSq);
    return {v.x * inv, v.y * inv, v.z * inv};
}

float SrgbByteToLinear(uint8_t b) noexcept
{
    const float s = static_cast<float>(b) / 255.0f;
    return (s <= 0.04045f) ? (s / 12.92f) : std::pow((s + 0.055f) / 1.055f, 2.4f);
}

uint8_t LinearToSrgbByte(float v) noexcept
{
    v = std::clamp(v, 0.0f, 1.0f);
    const float s = (v <= 0.0031308f) ? (12.92f * v) : (1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f);
    return static_cast<uint8_t>(std::clamp(s * 255.0f + 0.5f, 0.0f, 255.0f));
}

Vec3 SampleTextureBilinearLinear(const AnimaDecodedTexture& tex, float u, float v) noexcept
{
    if (tex.Width == 0u || tex.Height == 0u || tex.Rgba8.size() < static_cast<size_t>(tex.Width) * tex.Height * 4u)
        return {1.0f, 1.0f, 1.0f};

    float wu = u - std::floor(u);
    float wv = v - std::floor(v);
    if (!std::isfinite(wu)) wu = 0.0f;
    if (!std::isfinite(wv)) wv = 0.0f;

    const float fx = wu * static_cast<float>(tex.Width - 1u);
    const float fy = wv * static_cast<float>(tex.Height - 1u);
    const uint32_t x0 = static_cast<uint32_t>(std::clamp(std::floor(fx), 0.0f, static_cast<float>(tex.Width - 1u)));
    const uint32_t y0 = static_cast<uint32_t>(std::clamp(std::floor(fy), 0.0f, static_cast<float>(tex.Height - 1u)));
    const uint32_t x1 = std::min(x0 + 1u, tex.Width - 1u);
    const uint32_t y1 = std::min(y0 + 1u, tex.Height - 1u);
    const float tx = fx - static_cast<float>(x0);
    const float ty = fy - static_cast<float>(y0);

    auto fetch = [&](uint32_t x, uint32_t y) -> Vec3 {
        const size_t off = (static_cast<size_t>(y) * tex.Width + x) * 4u;
        return {
            SrgbByteToLinear(tex.Rgba8[off + 0u]),
            SrgbByteToLinear(tex.Rgba8[off + 1u]),
            SrgbByteToLinear(tex.Rgba8[off + 2u]),
        };
    };

    const Vec3 c00 = fetch(x0, y0);
    const Vec3 c10 = fetch(x1, y0);
    const Vec3 c01 = fetch(x0, y1);
    const Vec3 c11 = fetch(x1, y1);

    const Vec3 top = Add(Mul(c00, 1.0f - tx), Mul(c10, tx));
    const Vec3 bot = Add(Mul(c01, 1.0f - tx), Mul(c11, tx));
    return Add(Mul(top, 1.0f - ty), Mul(bot, ty));
}

} // namespace

std::string SanitizeAnimaSpeciesKey(const char* key)
{
    std::string out;
    if (!key)
        return "species";
    for (const char* p = key; *p; ++p)
    {
        const unsigned char ch = static_cast<unsigned char>(*p);
        out.push_back((std::isalnum(ch) || ch == '-' || ch == '_') ? static_cast<char>(ch) : '_');
    }
    return out.empty() ? std::string("species") : out;
}

bool RenderAnimaSpeciesThumbnailPng(uint16_t speciesIndex,
                                    const std::filesystem::path& destPath,
                                    bool preferSculpted,
                                    bool allowNetworkDownload,
                                    bool* outUsedUpstreamGlb,
                                    bool* outIsSculpted)
{
    Components::AnimaCreature comp{};
    comp.SpeciesIndex = speciesIndex;
    comp.DetailLevel = static_cast<uint8_t>(AnimalDetailLevel::Low);
    comp.Playing = false;
    comp.Phase = 0.0f;
    comp.PreferSculpted = preferSculpted;

    const AnimaCreatureCpuMesh built = BuildAnimaCreature(comp, allowNetworkDownload);
    if (outUsedUpstreamGlb) *outUsedUpstreamGlb = built.UsedUpstreamGlb;
    if (outIsSculpted) *outIsSculpted = built.IsSculpted;

    std::vector<uint8_t> rgba(static_cast<std::size_t>(kThumbW) * kThumbH * 4u, 255u);
    std::vector<float> zbuf(static_cast<std::size_t>(kThumbW) * kThumbH, std::numeric_limits<float>::infinity());

    // Studio slate vertical gradient backdrop with soft contact shadow ellipse.
    for (uint32_t y = 0u; y < kThumbH; ++y)
    {
        const float ty = static_cast<float>(y) / static_cast<float>(kThumbH - 1u);
        const float br = 0.145f * (1.0f - ty) + 0.092f * ty;
        const float bg = 0.165f * (1.0f - ty) + 0.106f * ty;
        const float bb = 0.195f * (1.0f - ty) + 0.128f * ty;
        for (uint32_t x = 0u; x < kThumbW; ++x)
        {
            const float dx = (static_cast<float>(x) / static_cast<float>(kThumbW - 1u) - 0.5f) / 0.30f;
            const float dy = (ty - 0.78f) / 0.12f;
            const float r2 = dx * dx + dy * dy;
            const float shadow = (r2 < 1.0f) ? (1.0f - 0.28f * (1.0f - r2)) : 1.0f;
            const std::size_t off = (static_cast<std::size_t>(y) * kThumbW + x) * 4u;
            rgba[off + 0u] = static_cast<uint8_t>(std::clamp(br * shadow * 255.0f, 0.0f, 255.0f));
            rgba[off + 1u] = static_cast<uint8_t>(std::clamp(bg * shadow * 255.0f, 0.0f, 255.0f));
            rgba[off + 2u] = static_cast<uint8_t>(std::clamp(bb * shadow * 255.0f, 0.0f, 255.0f));
            rgba[off + 3u] = 255u;
        }
    }

    if (built.CpuMesh && !built.CpuMesh->Vertices.empty() && built.CpuMesh->Indices.size() >= 3u)
    {
        const auto& verts = built.CpuMesh->Vertices;
        const auto& indices = built.CpuMesh->Indices;
        const bool hasVertexColors = built.CpuMesh->Color0.size() == verts.size() * 4u;
        const bool hasAlbedoTex = (built.AlbedoTexture != nullptr &&
                                   built.AlbedoTexture->Width > 0u &&
                                   built.AlbedoTexture->Height > 0u &&
                                   !built.AlbedoTexture->Rgba8.empty());

        const Vec3 center{built.LocalBounds.center.x, built.LocalBounds.center.y, built.LocalBounds.center.z};
        const float radius = std::max(1e-4f, built.LocalBounds.Radius());

        // Classic 3/4 view framing the creature's side silhouette, legs, wings, and tail.
        const Vec3 viewDir = Normalize({0.78f, 0.40f, 0.88f});
        const Vec3 worldUp{0.0f, 1.0f, 0.0f};
        const Vec3 right = Normalize(Cross(worldUp, viewDir), {1.0f, 0.0f, 0.0f});
        const Vec3 up = Normalize(Cross(viewDir, right), worldUp);
        const float camDist = radius * 2.5f;
        const Vec3 eye = Add(center, Mul(viewDir, camDist));

        float minPx = std::numeric_limits<float>::infinity();
        float maxPx = -std::numeric_limits<float>::infinity();
        float minPy = std::numeric_limits<float>::infinity();
        float maxPy = -std::numeric_limits<float>::infinity();
        for (const auto& v : verts)
        {
            const Vec3 p{v.Position[0], v.Position[1], v.Position[2]};
            const Vec3 rel = Sub(p, eye);
            const float cz = -Dot(rel, viewDir);
            if (cz <= 1e-6f)
                continue;
            const float px = Dot(rel, right) / cz;
            const float py = Dot(rel, up) / cz;
            minPx = std::min(minPx, px);
            maxPx = std::max(maxPx, px);
            minPy = std::min(minPy, py);
            maxPy = std::max(maxPy, py);
        }
        const bool validBounds = std::isfinite(minPx) && std::isfinite(maxPx) &&
                                 std::isfinite(minPy) && std::isfinite(maxPy);
        const float midPx = validBounds ? 0.5f * (minPx + maxPx) : 0.0f;
        const float midPy = validBounds ? 0.5f * (minPy + maxPy) : 0.0f;
        const float spanPx = validBounds ? std::max(1e-5f, maxPx - minPx) : 1.0f;
        const float spanPy = validBounds ? std::max(1e-5f, maxPy - minPy) : 1.0f;
        const float scale = std::min((0.82f * static_cast<float>(kThumbW)) / spanPx,
                                     (0.82f * static_cast<float>(kThumbH)) / spanPy);

        const Vec3 keyDir = Normalize({0.58f, 0.72f, 0.48f});
        const Vec3 fillDir = Normalize({-0.65f, 0.25f, -0.30f});
        const Vec3 rimDir = Normalize({-0.20f, 0.55f, -0.85f});
        const Vec3 baseCol{built.BaseColor.x, built.BaseColor.y, built.BaseColor.z};

        auto project = [&](Vec3 p, float& sx, float& sy, float& sz) -> bool {
            const Vec3 rel = Sub(p, eye);
            const float cz = -Dot(rel, viewDir);
            if (cz <= 1e-6f)
                return false;
            const float px = Dot(rel, right) / cz;
            const float py = Dot(rel, up) / cz;
            sx = 0.5f * static_cast<float>(kThumbW) + (px - midPx) * scale;
            sy = 0.48f * static_cast<float>(kThumbH) - (py - midPy) * scale;
            sz = cz;
            return true;
        };

        for (std::size_t i = 0u; i + 2u < indices.size(); i += 3u)
        {
            const uint32_t i0 = indices[i + 0u];
            const uint32_t i1 = indices[i + 1u];
            const uint32_t i2 = indices[i + 2u];
            if (i0 >= verts.size() || i1 >= verts.size() || i2 >= verts.size())
                continue;

            const Vec3 p0{verts[i0].Position[0], verts[i0].Position[1], verts[i0].Position[2]};
            const Vec3 p1{verts[i1].Position[0], verts[i1].Position[1], verts[i1].Position[2]};
            const Vec3 p2{verts[i2].Position[0], verts[i2].Position[1], verts[i2].Position[2]};

            float x0 = 0, y0 = 0, z0 = 0, x1 = 0, y1 = 0, z1 = 0, x2 = 0, y2 = 0, z2 = 0;
            if (!project(p0, x0, y0, z0) || !project(p1, x1, y1, z1) || !project(p2, x2, y2, z2))
                continue;

            const float area = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
            if (std::fabs(area) < 1e-4f)
                continue;

            Vec3 fn = Cross(Sub(p1, p0), Sub(p2, p0));
            if (!built.DoubleSided && Dot(fn, viewDir) <= 0.0f)
                continue;
            Vec3 n0{verts[i0].Normal[0], verts[i0].Normal[1], verts[i0].Normal[2]};
            Vec3 n1{verts[i1].Normal[0], verts[i1].Normal[1], verts[i1].Normal[2]};
            Vec3 n2{verts[i2].Normal[0], verts[i2].Normal[1], verts[i2].Normal[2]};
            if (Dot(n0, n0) < 0.01f) n0 = fn;
            if (Dot(n1, n1) < 0.01f) n1 = fn;
            if (Dot(n2, n2) < 0.01f) n2 = fn;

            Vec3 c0{1.0f, 1.0f, 1.0f};
            Vec3 c1{1.0f, 1.0f, 1.0f};
            Vec3 c2{1.0f, 1.0f, 1.0f};
            if (hasVertexColors)
            {
                const auto& col = built.CpuMesh->Color0;
                c0 = {std::clamp(col[i0 * 4u + 0u], 0.0f, 1.0f),
                      std::clamp(col[i0 * 4u + 1u], 0.0f, 1.0f),
                      std::clamp(col[i0 * 4u + 2u], 0.0f, 1.0f)};
                c1 = {std::clamp(col[i1 * 4u + 0u], 0.0f, 1.0f),
                      std::clamp(col[i1 * 4u + 1u], 0.0f, 1.0f),
                      std::clamp(col[i1 * 4u + 2u], 0.0f, 1.0f)};
                c2 = {std::clamp(col[i2 * 4u + 0u], 0.0f, 1.0f),
                      std::clamp(col[i2 * 4u + 1u], 0.0f, 1.0f),
                      std::clamp(col[i2 * 4u + 2u], 0.0f, 1.0f)};
            }

            const float u0 = verts[i0].TexCoords[0], v0 = verts[i0].TexCoords[1];
            const float u1 = verts[i1].TexCoords[0], v1 = verts[i1].TexCoords[1];
            const float u2 = verts[i2].TexCoords[0], v2 = verts[i2].TexCoords[1];

            const int minX = std::max(0, static_cast<int>(std::floor(std::min({x0, x1, x2}))));
            const int maxX = std::min(static_cast<int>(kThumbW) - 1, static_cast<int>(std::ceil(std::max({x0, x1, x2}))));
            const int minY = std::max(0, static_cast<int>(std::floor(std::min({y0, y1, y2}))));
            const int maxY = std::min(static_cast<int>(kThumbH) - 1, static_cast<int>(std::ceil(std::max({y0, y1, y2}))));
            const float invArea = 1.0f / area;

            for (int py = minY; py <= maxY; ++py)
            {
                const float fy = static_cast<float>(py) + 0.5f;
                for (int px = minX; px <= maxX; ++px)
                {
                    const float fx = static_cast<float>(px) + 0.5f;
                    const float w0 = ((x1 - fx) * (y2 - fy) - (x2 - fx) * (y1 - fy)) * invArea;
                    const float w1 = ((x2 - fx) * (y0 - fy) - (x0 - fx) * (y2 - fy)) * invArea;
                    const float w2 = 1.0f - w0 - w1;
                    if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f)
                        continue;
                    const float z = w0 * z0 + w1 * z1 + w2 * z2;
                    const std::size_t idx = static_cast<std::size_t>(py) * kThumbW + static_cast<std::size_t>(px);
                    if (z >= zbuf[idx])
                        continue;
                    zbuf[idx] = z;

                    Vec3 interpN = Normalize(Add(Add(Mul(n0, w0), Mul(n1, w1)), Mul(n2, w2)), fn);
                    if (Dot(interpN, viewDir) < 0.0f)
                        interpN = Mul(interpN, -1.0f);

                    Vec3 albedo = baseCol;
                    if (hasVertexColors)
                    {
                        const Vec3 vc{
                            w0 * c0.x + w1 * c1.x + w2 * c2.x,
                            w0 * c0.y + w1 * c1.y + w2 * c2.y,
                            w0 * c0.z + w1 * c1.z + w2 * c2.z,
                        };
                        albedo = {albedo.x * vc.x, albedo.y * vc.y, albedo.z * vc.z};
                    }
                    if (hasAlbedoTex)
                    {
                        const float u = w0 * u0 + w1 * u1 + w2 * u2;
                        const float v = w0 * v0 + w1 * v1 + w2 * v2;
                        const Vec3 tc = SampleTextureBilinearLinear(*built.AlbedoTexture, u, v);
                        albedo = {albedo.x * tc.x, albedo.y * tc.y, albedo.z * tc.z};
                    }

                    const float diffKey = std::max(0.0f, Dot(interpN, keyDir));
                    const float diffFill = std::max(0.0f, Dot(interpN, fillDir));
                    const float rim = std::pow(1.0f - std::max(0.0f, Dot(interpN, viewDir)), 2.5f) *
                                      std::max(0.2f, Dot(interpN, rimDir) * 0.5f + 0.5f);
                    const float hemi = 0.28f + 0.16f * (interpN.y * 0.5f + 0.5f);

                    const float lr = albedo.x * (hemi + 1.05f * diffKey + 0.34f * diffFill) + 0.22f * rim;
                    const float lg = albedo.y * (hemi + 1.02f * diffKey + 0.36f * diffFill) + 0.25f * rim;
                    const float lb = albedo.z * (hemi + 0.98f * diffKey + 0.40f * diffFill) + 0.30f * rim;

                    const std::size_t off = idx * 4u;
                    rgba[off + 0u] = LinearToSrgbByte(lr);
                    rgba[off + 1u] = LinearToSrgbByte(lg);
                    rgba[off + 2u] = LinearToSrgbByte(lb);
                    rgba[off + 3u] = 255u;
                }
            }
        }
    }

    std::error_code ec;
    std::filesystem::create_directories(destPath.parent_path(), ec);
    const std::filesystem::path tmpPath = destPath.string() + ".tmp";
    if (!Image::WritePngFile(tmpPath, rgba, kThumbW, kThumbH))
        return false;

    std::filesystem::rename(tmpPath, destPath, ec);
    if (ec)
    {
        std::error_code rmEc;
        std::filesystem::remove(destPath, rmEc);
        ec.clear();
        std::filesystem::rename(tmpPath, destPath, ec);
        if (ec)
        {
            std::filesystem::remove(tmpPath, rmEc);
            return false;
        }
    }
    return true;
}

} // namespace GameEngine::AnimaJs
