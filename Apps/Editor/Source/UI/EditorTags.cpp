#include "UI/EditorTags.h"

#include "Core/Engine.h"
#include "Editor/Settings/BuildSettingsStore.h"
#include "Editor/Settings/SettingsStore.h"
#include "Logger/Logger.h"

#include <algorithm>
#include <mutex>
#include <unordered_map>

namespace GameEngine {
namespace {

struct VirtualTagCache
{
    std::mutex Mutex;
    std::filesystem::path WorkspaceRoot;
    bool Loaded = false;
    std::unordered_map<std::string, std::string> TagsByUri;
};

VirtualTagCache& GetVirtualTagCache()
{
    static VirtualTagCache cache;
    return cache;
}

std::string TrimTagPart(std::string_view part)
{
    const size_t start = part.find_first_not_of(" \t\r\n");
    if (start == std::string_view::npos)
        return {};
    const size_t end = part.find_last_not_of(" \t\r\n");
    return std::string(part.substr(start, end - start + 1));
}

std::vector<std::string> SplitTagsCsv(std::string_view csv)
{
    std::vector<std::string> parts;
    size_t i = 0;
    while (i < csv.size())
    {
        size_t j = csv.find(',', i);
        if (j == std::string_view::npos)
            j = csv.size();
        std::string part = TrimTagPart(csv.substr(i, j - i));
        if (!part.empty() && std::find(parts.begin(), parts.end(), part) == parts.end())
            parts.push_back(std::move(part));
        i = j + (j < csv.size() ? 1 : 0);
    }
    return parts;
}

std::string JoinTagsCsv(const std::vector<std::string>& parts)
{
    std::string combined;
    for (size_t i = 0; i < parts.size(); ++i)
        combined += (i ? "," : "") + parts[i];
    return combined;
}

void EnsureVirtualTagsLoadedLocked(VirtualTagCache& cache)
{
    if (!Editor::IsProjectOpen())
    {
        cache.WorkspaceRoot.clear();
        cache.TagsByUri.clear();
        cache.Loaded = true;
        return;
    }
    const std::filesystem::path workspaceRoot = EngineCore::GetInstance().GetWorkspaceRoot();
    if (cache.Loaded && cache.WorkspaceRoot == workspaceRoot)
        return;
    cache.WorkspaceRoot = workspaceRoot;
    cache.TagsByUri.clear();
    cache.Loaded = true;

    Editor::SettingsStore store = Editor::OpenProjectSettings(workspaceRoot);
    std::string err;
    if (!store.Load(&err))
        return;
    const nlohmann::json& root = store.Json();
    auto it = root.find("virtualAssetTags");
    if (it == root.end() || !it->is_object())
        return;
    for (auto entry = it->begin(); entry != it->end(); ++entry)
    {
        if (entry.value().is_string())
        {
            const std::string normalized = JoinTagsCsv(SplitTagsCsv(entry.value().get<std::string>()));
            if (!normalized.empty())
                cache.TagsByUri[entry.key()] = normalized;
        }
    }
}

bool AllHaveTag(const VirtualTagCache& cache, const std::vector<std::string>& uris, const std::string& tag)
{
    if (uris.empty() || tag.empty())
        return false;
    for (const auto& uri : uris)
    {
        const auto it = cache.TagsByUri.find(uri);
        if (it == cache.TagsByUri.end())
            return false;
        const auto parts = SplitTagsCsv(it->second);
        if (std::find(parts.begin(), parts.end(), tag) == parts.end())
            return false;
    }
    return true;
}

bool EditVirtualTags(const std::vector<std::string>& uris, const std::vector<std::string>& tags, bool toggle)
{
    if (uris.empty() || tags.empty())
        return false;
    VirtualTagCache& cache = GetVirtualTagCache();
    std::lock_guard<std::mutex> lock(cache.Mutex);
    EnsureVirtualTagsLoadedLocked(cache);
    if (!Editor::IsProjectOpen())
    {
        Logger::Log::Error("Open a project before assigning preset tags.");
        return false;
    }

    Editor::SettingsStore store = Editor::OpenProjectSettings(cache.WorkspaceRoot);
    std::string error;
    if (!store.Load(&error))
    {
        Logger::Log::Error("Could not read preset tags. Check the project settings file and retry. {}", error);
        return false;
    }

    const bool remove = toggle && AllHaveTag(cache, uris, tags.front());
    auto updated = cache.TagsByUri;
    for (const auto& uri : uris)
    {
        if (uri.empty())
            return false;
        auto parts = SplitTagsCsv(updated[uri]);
        for (const auto& tag : tags)
        {
            const auto found = std::find(parts.begin(), parts.end(), tag);
            if (remove && found != parts.end())
                parts.erase(found);
            else if (!remove && found == parts.end())
                parts.push_back(tag);
        }
        if (parts.empty())
            updated.erase(uri);
        else
            updated[uri] = JoinTagsCsv(parts);
    }
    store.SetJson("virtualAssetTags", updated);
    if (!store.Save(&error))
    {
        Logger::Log::Error("Preset tags were not changed. Check project settings write access and retry. {}", error);
        return false;
    }
    cache.TagsByUri.swap(updated);
    return true;
}

} // namespace

std::vector<EditorTagDefinition> EditorTags::GetDefaults()
{
    // Nine colors maximally separated in hue, brighter variants for visibility.
    return {
        {"Red", "#FF5252"},
        {"Orange", "#FF7043"},
        {"Yellow", "#FFEE58"},
        {"Green", "#66BB6A"},
        {"Teal", "#26A69A"},
        {"Blue", "#42A5F5"},
        {"Indigo", "#7986CB"},
        {"Purple", "#BA68C8"},
        {"Pink", "#F06292"},
    };
}

std::vector<EditorTagDefinition> EditorTags::Load()
{
    const std::filesystem::path& workspaceRoot = EngineCore::GetInstance().GetWorkspaceRoot();
    if (!Editor::IsProjectOpen())
        return GetDefaults();

    Editor::SettingsStore store = Editor::OpenProjectSettings(workspaceRoot);
    std::string err;
    if (!store.Load(&err))
        return GetDefaults();

    const nlohmann::json& root = store.Json();
    auto it = root.find("tags");
    if (it == root.end() || !it->is_array() || it->empty())
        return GetDefaults();

    std::vector<EditorTagDefinition> out;
    out.reserve(it->size());
    for (const auto& el : *it)
    {
        if (!el.is_object())
            continue;
        EditorTagDefinition def;
        if (el.contains("name") && el["name"].is_string())
            def.Name = el["name"].get<std::string>();
        else
            continue;
        if (el.contains("color") && el["color"].is_string())
            def.Color = el["color"].get<std::string>();
        out.push_back(std::move(def));
    }
    if (out.empty())
        return GetDefaults();
    return out;
}

bool EditorTags::Save(const std::vector<EditorTagDefinition>& tags, std::string* outError)
{
    const std::filesystem::path& workspaceRoot = EngineCore::GetInstance().GetWorkspaceRoot();
    if (!Editor::IsProjectOpen())
    {
        if (outError)
            *outError = "no project is open";
        return false;
    }

    Editor::SettingsStore store = Editor::OpenProjectSettings(workspaceRoot);
    std::string loadError;
    store.Load(&loadError);

    nlohmann::json arr = nlohmann::json::array();
    for (const auto& t : tags)
    {
        nlohmann::json obj;
        obj["name"] = t.Name;
        obj["color"] = t.Color;
        arr.push_back(std::move(obj));
    }
    store.SetJson("tags", arr);
    return store.Save(outError);
}

bool EditorTags::SaveOrLog(const std::vector<EditorTagDefinition>& tags, const std::string& action)
{
    std::string reason;
    if (Save(tags, &reason))
        return true;
    Logger::Log::Error("Could not {}: the project's tag list could not be saved: {}. Nothing was changed. Make sure "
                       "that the project's settings file can be written, then try again.",
                       action, reason);
    return false;
}

std::string EditorTags::GetVirtualItemTags(std::string_view virtualUri)
{
    if (virtualUri.empty())
        return {};
    VirtualTagCache& cache = GetVirtualTagCache();
    std::lock_guard<std::mutex> lock(cache.Mutex);
    EnsureVirtualTagsLoadedLocked(cache);
    auto it = cache.TagsByUri.find(std::string(virtualUri));
    return (it != cache.TagsByUri.end()) ? it->second : std::string{};
}

bool EditorTags::AllVirtualItemsHaveTag(const std::vector<std::string>& uris, std::string_view tagName)
{
    VirtualTagCache& cache = GetVirtualTagCache();
    std::lock_guard<std::mutex> lock(cache.Mutex);
    EnsureVirtualTagsLoadedLocked(cache);
    return AllHaveTag(cache, uris, TrimTagPart(tagName));
}

bool EditorTags::AddVirtualItemTags(const std::vector<std::string>& uris, const std::vector<std::string>& tags)
{
    return EditVirtualTags(uris, SplitTagsCsv(JoinTagsCsv(tags)), false);
}

bool EditorTags::ToggleVirtualItemTag(const std::vector<std::string>& uris, std::string_view tagName)
{
    const std::string tag = TrimTagPart(tagName);
    return !tag.empty() && EditVirtualTags(uris, {tag}, true);
}

std::vector<std::string> EditorTags::ListTaggedVirtualItems()
{
    VirtualTagCache& cache = GetVirtualTagCache();
    std::lock_guard<std::mutex> lock(cache.Mutex);
    EnsureVirtualTagsLoadedLocked(cache);
    std::vector<std::string> out;
    out.reserve(cache.TagsByUri.size());
    for (const auto& [uri, csv] : cache.TagsByUri)
    {
        if (!csv.empty())
            out.push_back(uri);
    }
    return out;
}

void EditorTags::InvalidateVirtualItemTagsCache()
{
    VirtualTagCache& cache = GetVirtualTagCache();
    std::lock_guard<std::mutex> lock(cache.Mutex);
    cache.Loaded = false;
    cache.WorkspaceRoot.clear();
    cache.TagsByUri.clear();
}

} // namespace GameEngine
