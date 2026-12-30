#include "StandaloneHostDevWatcher.h"

#include "Types/PathUtils.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <unordered_set>

namespace GameEngine::ThreeJsRuntime
{
namespace
{

void RecordFile(const std::filesystem::path& filePath,
                std::unordered_map<std::string, std::filesystem::file_time_type>& outMap)
{
    std::error_code ec;
    if (!std::filesystem::is_regular_file(filePath, ec) || ec)
        return;
    const auto mtime = std::filesystem::last_write_time(filePath, ec);
    if (ec)
        return;
    outMap[PathToUtf8(filePath.lexically_normal())] = mtime;
}

} // namespace

StandaloneHostDevWatcher::StandaloneHostDevWatcher(uint64_t debounceMs)
    : m_DebounceMs(debounceMs)
{
}

void StandaloneHostDevWatcher::AddWatchRoot(const std::filesystem::path& path)
{
    if (path.empty())
        return;
    m_Roots.push_back(path);
}

void StandaloneHostDevWatcher::ClearWatchRoots()
{
    m_Roots.clear();
    m_Timestamps.clear();
    m_PendingChanges.clear();
    m_HasPendingChanges = false;
}

bool StandaloneHostDevWatcher::IsWatchedExtension(const std::filesystem::path& path)
{
    const std::string ext = PathToUtf8(path.extension());
    return EqualsIgnoreCase(ext, ".js") || EqualsIgnoreCase(ext, ".mjs") || EqualsIgnoreCase(ext, ".wgsl") ||
           EqualsIgnoreCase(ext, ".glsl") || EqualsIgnoreCase(ext, ".json");
}

bool StandaloneHostDevWatcher::ShouldSkipDirectory(const std::filesystem::path& dirName)
{
    const std::string name = PathToUtf8(dirName);
    if (name.empty())
        return false;
    return name[0] == '.' || name == "node_modules";
}

void StandaloneHostDevWatcher::CollectFiles(
    std::unordered_map<std::string, std::filesystem::file_time_type>& outMap) const
{
    outMap.clear();
    std::error_code ec;
    for (const std::filesystem::path& root : m_Roots)
    {
        if (std::filesystem::is_regular_file(root, ec) && !ec)
        {
            if (IsWatchedExtension(root))
                RecordFile(root, outMap);
            continue;
        }
        ec.clear();
        if (!std::filesystem::is_directory(root, ec) || ec)
        {
            ec.clear();
            continue;
        }
        std::filesystem::recursive_directory_iterator it(
            root, std::filesystem::directory_options::skip_permission_denied, ec);
        std::filesystem::recursive_directory_iterator end;
        for (; !ec && it != end; it.increment(ec))
        {
            const std::filesystem::path& current = it->path();
            std::error_code typeEc;
            if (it->is_directory(typeEc) && !typeEc)
            {
                if (ShouldSkipDirectory(current.filename()))
                    it.disable_recursion_pending();
                continue;
            }
            if (!it->is_regular_file(typeEc) || typeEc)
                continue;
            if (IsWatchedExtension(current))
                RecordFile(current, outMap);
        }
        ec.clear();
    }
}

void StandaloneHostDevWatcher::RefreshBaseline()
{
    CollectFiles(m_Timestamps);
    m_PendingChanges.clear();
    m_HasPendingChanges = false;
}

bool StandaloneHostDevWatcher::Poll(uint64_t nowMs, std::vector<std::filesystem::path>& outChangedPaths)
{
    outChangedPaths.clear();
    std::unordered_map<std::string, std::filesystem::file_time_type> current;
    CollectFiles(current);

    std::unordered_set<std::string> pendingKeys;
    for (const std::filesystem::path& p : m_PendingChanges)
        pendingKeys.insert(PathToUtf8(p.lexically_normal()));

    bool sawNewDelta = false;
    for (const auto& [key, mtime] : current)
    {
        const auto prev = m_Timestamps.find(key);
        if (prev == m_Timestamps.end() || prev->second != mtime)
        {
            sawNewDelta = true;
            if (pendingKeys.insert(key).second)
                m_PendingChanges.push_back(PathFromUtf8(key));
        }
    }
    for (const auto& [key, _] : m_Timestamps)
    {
        if (!current.contains(key))
        {
            sawNewDelta = true;
            if (pendingKeys.insert(key).second)
                m_PendingChanges.push_back(PathFromUtf8(key));
        }
    }

    m_Timestamps = std::move(current);
    if (sawNewDelta)
    {
        m_HasPendingChanges = true;
        m_LastChangeMs = nowMs;
    }

    if (!m_HasPendingChanges)
        return false;
    if (nowMs < m_LastChangeMs || (nowMs - m_LastChangeMs) < m_DebounceMs)
        return false;

    std::sort(m_PendingChanges.begin(), m_PendingChanges.end());
    outChangedPaths = std::move(m_PendingChanges);
    m_PendingChanges.clear();
    m_HasPendingChanges = false;
    return !outChangedPaths.empty();
}

} // namespace GameEngine::ThreeJsRuntime
