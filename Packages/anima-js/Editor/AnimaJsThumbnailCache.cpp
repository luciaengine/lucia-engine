#include "AnimaJsThumbnailCache.h"

#include "AnimaJsCatalog.h"
#include "AnimaJsComponent.h"
#include "AnimaJsMeshBuilder.h"
#include "Assets/ModelAsset.h"
#include "Image/Encode.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <mutex>
#include <string>
#include <thread>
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

uint8_t LinearToSrgbByte(float v) noexcept
{
    v = std::clamp(v, 0.0f, 1.0f);
    const float s = (v <= 0.0031308f) ? (12.92f * v) : (1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f);
    return static_cast<uint8_t>(std::clamp(s * 255.0f + 0.5f, 0.0f, 255.0f));
}

std::string SanitizeKey(const char* key)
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

std::filesystem::path CacheDirectory()
{
    return std::filesystem::temp_directory_path() / "lucia-anima-species-thumbs-v2";
}

std::filesystem::path ThumbnailPathFor(const SpeciesInfo& sp)
{
    return CacheDirectory() / (std::to_string(sp.Index) + "_" + SanitizeKey(sp.Key) + ".png");
}

void RasterizeSpeciesThumbnail(uint16_t speciesIndex, const std::filesystem::path& destPath)
{
    Components::AnimaCreature comp{};
    comp.SpeciesIndex = speciesIndex;
    comp.DetailLevel = static_cast<uint8_t>(AnimalDetailLevel::Low);
    comp.Playing = false;
    comp.Phase = 0.2f;
    const AnimaCreatureCpuMesh built = BuildAnimaCreature(comp);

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
        const Vec3 center{built.LocalBounds.center.x, built.LocalBounds.center.y, built.LocalBounds.center.z};
        const float radius = std::max(1e-4f, built.LocalBounds.Radius());

        // Classic 3/4 view framing the creature's side silhouette, legs, wings, and tail.
        const Vec3 viewDir = Normalize({0.78f, 0.40f, 0.88f});
        const Vec3 worldUp{0.0f, 1.0f, 0.0f};
        const Vec3 right = Normalize(Cross(worldUp, viewDir), {1.0f, 0.0f, 0.0f});
        const Vec3 up = Normalize(Cross(viewDir, right), worldUp);
        const float camDist = radius * 2.5f;
        const Vec3 eye = Add(center, Mul(viewDir, camDist));

        const auto& verts = built.CpuMesh->Vertices;
        const auto& indices = built.CpuMesh->Indices;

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

            Vec3 n0{verts[i0].Normal[0], verts[i0].Normal[1], verts[i0].Normal[2]};
            Vec3 n1{verts[i1].Normal[0], verts[i1].Normal[1], verts[i1].Normal[2]};
            Vec3 n2{verts[i2].Normal[0], verts[i2].Normal[1], verts[i2].Normal[2]};
            Vec3 fn = Cross(Sub(p1, p0), Sub(p2, p0));
            if (Dot(n0, n0) < 0.01f)
                n0 = fn;
            if (Dot(n1, n1) < 0.01f)
                n1 = fn;
            if (Dot(n2, n2) < 0.01f)
                n2 = fn;
            const Vec3 avgN = Normalize(Add(Add(n0, n1), n2), fn);
            const Vec3 n = (Dot(avgN, viewDir) < 0.0f) ? Mul(avgN, -1.0f) : avgN;

            const float diffKey = std::max(0.0f, Dot(n, keyDir));
            const float diffFill = std::max(0.0f, Dot(n, fillDir));
            const float rim = std::pow(1.0f - std::max(0.0f, Dot(n, viewDir)), 2.5f) *
                              std::max(0.2f, Dot(n, rimDir) * 0.5f + 0.5f);
            const float hemi = 0.24f + 0.14f * (n.y * 0.5f + 0.5f);

            const float lr = baseCol.x * (hemi + 0.95f * diffKey + 0.28f * diffFill) + 0.26f * rim;
            const float lg = baseCol.y * (hemi + 0.92f * diffKey + 0.30f * diffFill) + 0.30f * rim;
            const float lb = baseCol.z * (hemi + 0.88f * diffKey + 0.36f * diffFill) + 0.36f * rim;
            const uint8_t cr = LinearToSrgbByte(lr);
            const uint8_t cg = LinearToSrgbByte(lg);
            const uint8_t cb = LinearToSrgbByte(lb);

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
                    if (z < zbuf[idx])
                    {
                        zbuf[idx] = z;
                        const std::size_t off = idx * 4u;
                        rgba[off + 0u] = cr;
                        rgba[off + 1u] = cg;
                        rgba[off + 2u] = cb;
                        rgba[off + 3u] = 255u;
                    }
                }
            }
        }
    }

    std::error_code ec;
    std::filesystem::create_directories(destPath.parent_path(), ec);
    const std::filesystem::path tmpPath = destPath.string() + ".tmp";
    if (Image::WritePngFile(tmpPath, rgba, kThumbW, kThumbH))
    {
        std::filesystem::rename(tmpPath, destPath, ec);
        if (ec)
        {
            std::filesystem::remove(destPath, ec);
            ec.clear();
            std::filesystem::rename(tmpPath, destPath, ec);
        }
    }
    if (ec)
        std::filesystem::remove(tmpPath, ec);
}

std::mutex g_CacheMutex;
std::vector<std::string> g_PathCache;
std::atomic<bool> g_Warmed{false};

void EnsureCacheSized()
{
    if (g_PathCache.size() != GetSpeciesCount())
        g_PathCache.assign(GetSpeciesCount(), std::string{});
}

} // namespace

void WarmSpeciesThumbnails()
{
    if (g_Warmed.load(std::memory_order_acquire))
        return;

    const auto catalog = GetSpeciesCatalog();
    if (catalog.empty())
        return;

    std::error_code ec;
    std::filesystem::create_directories(CacheDirectory(), ec);

    std::vector<uint16_t> missing;
    missing.reserve(catalog.size());
    {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        EnsureCacheSized();
        for (const SpeciesInfo& sp : catalog)
        {
            const std::filesystem::path path = ThumbnailPathFor(sp);
            if (std::filesystem::exists(path, ec))
                g_PathCache[sp.Index] = path.string();
            else
                missing.push_back(sp.Index);
        }
    }

    if (!missing.empty())
    {
        const unsigned hw = std::thread::hardware_concurrency();
        const unsigned workers = std::clamp(hw ? hw : 4u, 1u, std::min<unsigned>(8u, static_cast<unsigned>(missing.size())));
        std::atomic<std::size_t> nextIdx{0u};
        std::vector<std::thread> threads;
        threads.reserve(workers);
        for (unsigned t = 0u; t < workers; ++t)
        {
            threads.emplace_back([&]() {
                for (;;)
                {
                    const std::size_t k = nextIdx.fetch_add(1u, std::memory_order_relaxed);
                    if (k >= missing.size())
                        break;
                    const uint16_t spIdx = missing[k];
                    const SpeciesInfo& sp = GetSpeciesByIndex(spIdx);
                    const std::filesystem::path path = ThumbnailPathFor(sp);
                    RasterizeSpeciesThumbnail(spIdx, path);
                    std::lock_guard<std::mutex> lock(g_CacheMutex);
                    g_PathCache[spIdx] = path.string();
                }
            });
        }
        for (auto& th : threads)
            th.join();
    }

    g_Warmed.store(true, std::memory_order_release);
}

std::string GetOrRenderSpeciesThumbnailPath(uint16_t speciesIndex)
{
    if (GetSpeciesCount() == 0u)
        return {};
    const uint16_t clamped = static_cast<uint16_t>(std::min<std::size_t>(speciesIndex, GetSpeciesCount() - 1u));
    {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        EnsureCacheSized();
        if (!g_PathCache[clamped].empty())
            return g_PathCache[clamped];
    }

    const SpeciesInfo& sp = GetSpeciesByIndex(clamped);
    const std::filesystem::path path = ThumbnailPathFor(sp);
    std::error_code ec;
    if (!std::filesystem::exists(path, ec))
        RasterizeSpeciesThumbnail(clamped, path);

    std::lock_guard<std::mutex> lock(g_CacheMutex);
    EnsureCacheSized();
    g_PathCache[clamped] = path.string();
    return g_PathCache[clamped];
}

} // namespace GameEngine::AnimaJs
