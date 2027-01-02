#pragma once

#include "AjianExport.h"

#include "Assets/AssetManager.h"
#include "Core/Engine.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "FileSystem/FileSystem.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "Platform/HttpClient.h"
#include "Types/StringUtils.h"
#include "UI/Controls/Dropdown.h"

#include <algorithm>
#include <filesystem>
#include <functional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace GameEngine::AjianMotion
{

inline const std::vector<AjianCatalogMotion>& GetAjianCatalogMotions()
{
    static std::vector<AjianCatalogMotion> s_Catalog;
    static bool s_Loaded = false;
    if (s_Loaded && !s_Catalog.empty())
        return s_Catalog;

    auto& assets = EngineCore::GetInstance().GetAssetManager();
    std::vector<std::filesystem::path> candidates;
    const std::filesystem::path resolved = assets.ResolveAssetPath("ajian-motion:Motions/index.csv");
    if (!resolved.empty())
        candidates.push_back(resolved);
    const std::filesystem::path pkgRoot = assets.GetSourceRoot("ajian-motion");
    if (!pkgRoot.empty())
        candidates.push_back(pkgRoot / "Motions" / "index.csv");

    for (const auto& candidate : candidates)
    {
        std::error_code ec;
        if (!candidate.empty() && std::filesystem::is_regular_file(candidate, ec) && !ec)
        {
            s_Catalog = LoadAjianCatalogFromFile(candidate);
            if (!s_Catalog.empty())
            {
                s_Loaded = true;
                break;
            }
        }
    }
    return s_Catalog;
}

inline std::vector<Dropdown::Option> BuildAjianCatalogCategoryOptions()
{
    std::vector<Dropdown::Option> opts;
    opts.push_back({"all", "All Categories"});
    opts.push_back({"featured", "Featured (30)"});

    std::set<std::string> cats;
    for (const AjianCatalogMotion& item : GetAjianCatalogMotions())
    {
        if (!item.Category.empty())
            cats.insert(item.Category);
    }
    for (const std::string& cat : cats)
    {
        std::string label = cat;
        if (!label.empty() && label[0] >= 'a' && label[0] <= 'z')
            label[0] = static_cast<char>(label[0] - 'a' + 'A');
        opts.push_back({cat, std::move(label)});
    }
    return opts;
}

inline bool MatchesAjianCatalogFilter(const AjianCatalogMotion& item,
                                      std::string_view query,
                                      std::string_view categoryFilter)
{
    if (!categoryFilter.empty() && categoryFilter != "all")
    {
        if (categoryFilter == "featured")
        {
            if (item.FeaturedRank <= 0)
                return false;
        }
        else if (item.Category != categoryFilter)
        {
            return false;
        }
    }
    const std::string_view trimmed = TrimWhitespaceView(query);
    if (trimmed.empty())
        return true;
    return ContainsIgnoreCase(item.Id, trimmed) ||
           ContainsIgnoreCase(item.Title, trimmed) ||
           ContainsIgnoreCase(item.Category, trimmed) ||
           ContainsIgnoreCase(item.Description, trimmed);
}

inline std::filesystem::path GetAjianLibraryCachePath(const AjianCatalogMotion& item)
{
    if (item.BvhRelPath.empty() || item.BvhRelPath.find("..") != std::string::npos)
        return {};
    const std::filesystem::path root = EngineCore::GetInstance().GetAssetManager().GetAssetRoot();
    if (root.empty())
        return {};
    return root / "Exports" / "AjianMotion" / "Library" / item.BvhRelPath;
}

inline bool IsAjianLibraryMotionCached(const AjianCatalogMotion& item)
{
    const std::filesystem::path dest = GetAjianLibraryCachePath(item);
    std::error_code ec;
    return !dest.empty() && std::filesystem::is_regular_file(dest, ec) && !ec &&
           std::filesystem::file_size(dest, ec) > 0u;
}

inline void FetchAjianLibraryMotionAsync(
    const AjianCatalogMotion& item,
    std::function<void(bool ok, const std::filesystem::path& localPath, const std::string& error)> onDone)
{
    const std::filesystem::path dest = GetAjianLibraryCachePath(item);
    const std::string url = BuildAjianUpstreamRawUrl(item.BvhRelPath);
    if (dest.empty() || url.empty())
    {
        if (onDone)
            onDone(false, {}, "Invalid upstream motion path.");
        return;
    }

    std::error_code ec;
    if (std::filesystem::is_regular_file(dest, ec) && !ec && std::filesystem::file_size(dest, ec) > 0u)
    {
        if (onDone)
            onDone(true, dest, {});
        return;
    }

    EngineCore::GetInstance().GetJobSystem().EnqueueWork(
        [url, dest, onDone = std::move(onDone)]() mutable {
            auto resp = HttpClient::Get(url, {}, {});
            if (!resp.success || resp.body.empty())
            {
                if (onDone)
                    onDone(false, {}, resp.error.empty() ? "Download returned empty response." : resp.error);
                return;
            }
            std::error_code dirEc;
            std::filesystem::create_directories(dest.parent_path(), dirEc);
            const std::filesystem::path temp = dest.string() + ".tmp";
            if (!FileSystem::ReplaceFileContents(temp, resp.body) || !FileSystem::PublishFile(temp, dest))
            {
                std::filesystem::remove(temp, dirEc);
                if (onDone)
                    onDone(false, {}, "Failed to save downloaded BVH clip.");
                return;
            }
            if (onDone)
                onDone(true, dest, {});
        });
}

} // namespace GameEngine::AjianMotion
