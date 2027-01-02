#include "AnimaJsThumbnailCache.h"

#include "AnimaJsCatalog.h"
#include "AnimaJsThumbnailRaster.h"
#include "Assets/AssetManager.h"
#include "Core/Engine.h"

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace GameEngine::AnimaJs
{
namespace
{

std::filesystem::path FallbackCacheDirectory()
{
    return std::filesystem::temp_directory_path() / "lucia-anima-species-thumbs-v3";
}

std::filesystem::path FallbackThumbnailPathFor(const SpeciesInfo& sp)
{
    return FallbackCacheDirectory() / (std::to_string(sp.Index) + "_" + SanitizeAnimaSpeciesKey(sp.Key) + ".png");
}

std::string FindBundledSpeciesThumbnail(const SpeciesInfo& sp)
{
    const std::string fileName = SanitizeAnimaSpeciesKey(sp.Key) + ".png";
    auto& assets = EngineCore::GetInstance().GetAssetManager();
    std::error_code ec;

    const std::filesystem::path resolved = assets.ResolveAssetPath("anima-js:Thumbnails/" + fileName);
    if (!resolved.empty() && std::filesystem::is_regular_file(resolved, ec) && !ec)
        return resolved.string();

    const std::filesystem::path root = assets.GetSourceRoot("anima-js");
    if (!root.empty())
    {
        const std::filesystem::path direct = root / "Thumbnails" / fileName;
        if (std::filesystem::is_regular_file(direct, ec) && !ec)
            return direct.string();
        const std::filesystem::path nested = root / "Assets" / "Thumbnails" / fileName;
        if (std::filesystem::is_regular_file(nested, ec) && !ec)
            return nested.string();
    }
    return {};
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
    std::vector<uint16_t> missing;
    missing.reserve(catalog.size());
    {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        EnsureCacheSized();
        for (const SpeciesInfo& sp : catalog)
        {
            const std::string bundled = FindBundledSpeciesThumbnail(sp);
            if (!bundled.empty())
            {
                g_PathCache[sp.Index] = bundled;
                continue;
            }
            const std::filesystem::path path = FallbackThumbnailPathFor(sp);
            if (std::filesystem::is_regular_file(path, ec) && !ec)
                g_PathCache[sp.Index] = path.string();
            else
                missing.push_back(sp.Index);
        }
    }

    if (!missing.empty())
    {
        std::filesystem::create_directories(FallbackCacheDirectory(), ec);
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
                    const std::filesystem::path path = FallbackThumbnailPathFor(sp);
                    RenderAnimaSpeciesThumbnailPng(spIdx, path, /*preferSculpted=*/true, /*allowNetworkDownload=*/false);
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
    std::string chosen = FindBundledSpeciesThumbnail(sp);
    if (chosen.empty())
    {
        const std::filesystem::path path = FallbackThumbnailPathFor(sp);
        std::error_code ec;
        if (!std::filesystem::is_regular_file(path, ec) || ec)
            RenderAnimaSpeciesThumbnailPng(clamped, path, /*preferSculpted=*/true, /*allowNetworkDownload=*/false);
        chosen = path.string();
    }

    std::lock_guard<std::mutex> lock(g_CacheMutex);
    EnsureCacheSized();
    g_PathCache[clamped] = chosen;
    return chosen;
}

} // namespace GameEngine::AnimaJs
