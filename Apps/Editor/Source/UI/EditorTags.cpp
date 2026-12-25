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

bool PersistVirtualTagsLocked(const VirtualTagCache& cache, std::string* outError)
{
    if (!Editor::IsProjectOpen())
    {
        if (outError)
            *outError = "no project is open";
        return false;
    }
    Editor::SettingsStore store = Editor::OpenProjectSettings(cache.WorkspaceRoot);
    std::string loadError;
    store.Load(&loadError);

    nlohmann::json obj = nlohmann::json::object();
    for (const auto& [uri, csv] : cache.TagsByUri)
    {
        if (!csv.empty())
            obj[uri] = csv;
    }
    store.SetJson("virtualAssetTags", obj);
    return store.Save(outError);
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

bool EditorTags::SetVirtualItemTags(std::string_view virtualUri, std::string_view csvTags, std::string* outError)
{
    if (virtualUri.empty())
        return false;
    VirtualTagCache& cache = GetVirtualTagCache();
    std::lock_guard<std::mutex> lock(cache.Mutex);
    EnsureVirtualTagsLoadedLocked(cache);
    const std::string normalized = JoinTagsCsv(SplitTagsCsv(csvTags));
    const std::string key(virtualUri);
    if (normalized.empty())
        cache.TagsByUri.erase(key);
    else
        cache.TagsByUri[key] = normalized;
    return PersistVirtualTagsLocked(cache, outError);
}

bool EditorTags::AddVirtualItemTag(std::string_view virtualUri, std::string_view tagName, std::string* outError)
{
    const std::string trimmed = TrimTagPart(tagName);
    if (virtualUri.empty() || trimmed.empty())
        return false;
    VirtualTagCache& cache = GetVirtualTagCache();
    std::lock_guard<std::mutex> lock(cache.Mutex);
    EnsureVirtualTagsLoadedLocked(cache);
    const std::string key(virtualUri);
    std::vector<std::string> parts;
    if (auto it = cache.TagsByUri.find(key); it != cache.TagsByUri.end())
        parts = SplitTagsCsv(it->second);
    if (std::find(parts.begin(), parts.end(), trimmed) == parts.end())
        parts.push_back(trimmed);
    const std::string normalized = JoinTagsCsv(parts);
    if (normalized.empty())
        cache.TagsByUri.erase(key);
    else
        cache.TagsByUri[key] = normalized;
    return PersistVirtualTagsLocked(cache, outError);
}

bool EditorTags::ToggleVirtualItemTag(std::string_view virtualUri, std::string_view tagName, std::string* outError)
{
    const std::string trimmed = TrimTagPart(tagName);
    if (virtualUri.empty() || trimmed.empty())
        return false;
    VirtualTagCache& cache = GetVirtualTagCache();
    std::lock_guard<std::mutex> lock(cache.Mutex);
    EnsureVirtualTagsLoadedLocked(cache);
    const std::string key(virtualUri);
    std::vector<std::string> parts;
    if (auto it = cache.TagsByUri.find(key); it != cache.TagsByUri.end())
        parts = SplitTagsCsv(it->second);
    if (auto found = std::find(parts.begin(), parts.end(), trimmed); found != parts.end())
        parts.erase(found);
    else
        parts.push_back(trimmed);
    const std::string normalized = JoinTagsCsv(parts);
    if (normalized.empty())
        cache.TagsByUri.erase(key);
    else
        cache.TagsByUri[key] = normalized;
    return PersistVirtualTagsLocked(cache, outError);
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
