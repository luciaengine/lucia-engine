#include "Editor/Registries/EditorAssetsVirtualLibraryRegistry.h"

#include <algorithm>
#include <utility>

namespace GameEngine::Editor
{

EditorAssetsVirtualLibraryRegistry& EditorAssetsVirtualLibraryRegistry::Get()
{
    static EditorAssetsVirtualLibraryRegistry s_Instance;
    return s_Instance;
}

void EditorAssetsVirtualLibraryRegistry::RegisterLibrary(std::shared_ptr<IEditorAssetsVirtualLibrary> library)
{
    if (!library)
        return;
    const std::string id = library->GetId();
    if (id.empty())
        return;

    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        auto it = std::find_if(m_Libraries.begin(), m_Libraries.end(),
                               [&id](const auto& entry) { return entry && entry->GetId() == id; });
        if (it != m_Libraries.end())
            *it = std::move(library);
        else
            m_Libraries.push_back(std::move(library));
    }
    NotifyChanged();
}

void EditorAssetsVirtualLibraryRegistry::UnregisterLibrary(std::string_view id)
{
    bool removed = false;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        const size_t before = m_Libraries.size();
        m_Libraries.erase(
            std::remove_if(m_Libraries.begin(), m_Libraries.end(),
                           [id](const auto& entry) { return !entry || entry->GetId() == id; }),
            m_Libraries.end());
        removed = (m_Libraries.size() != before);
    }
    if (removed)
        NotifyChanged();
}

std::vector<std::shared_ptr<IEditorAssetsVirtualLibrary>> EditorAssetsVirtualLibraryRegistry::GetLibraries() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_Libraries;
}

std::shared_ptr<IEditorAssetsVirtualLibrary> EditorAssetsVirtualLibraryRegistry::FindById(std::string_view id) const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    for (const auto& lib : m_Libraries)
    {
        if (lib && lib->GetId() == id)
            return lib;
    }
    return nullptr;
}

std::shared_ptr<IEditorAssetsVirtualLibrary> EditorAssetsVirtualLibraryRegistry::FindByUri(std::string_view uri) const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    for (const auto& lib : m_Libraries)
    {
        if (!lib)
            continue;
        const std::string scheme = lib->GetScheme();
        if (!scheme.empty() && uri.rfind(scheme, 0) == 0)
            return lib;
    }
    return nullptr;
}

bool EditorAssetsVirtualLibraryRegistry::IsVirtualUri(std::string_view uri) const
{
    return FindByUri(uri) != nullptr;
}

ScopedSubscription EditorAssetsVirtualLibraryRegistry::RegisterPresetFolder(EditorPresetFolder folder)
{
    if (folder.Path.empty() || folder.Items.empty())
        return {};
    auto entry = std::make_shared<const EditorPresetFolder>(std::move(folder));
    {
        std::lock_guard lock(m_Mutex);
        for (const auto& existing : m_PresetFolders)
            if (existing->Path == entry->Path)
                return {};
        m_PresetFolders.push_back(entry);
    }
    NotifyChanged();
    return ScopedSubscription(m_Keepalive, [this, entry] {
        {
            std::lock_guard lock(m_Mutex);
            std::erase(m_PresetFolders, entry);
        }
        NotifyChanged();
    });
}

std::vector<EditorAssetsVirtualLibraryRegistry::PresetFolder> EditorAssetsVirtualLibraryRegistry::GetPresetFolders() const
{
    std::lock_guard lock(m_Mutex);
    return m_PresetFolders;
}

ScopedSubscription EditorAssetsVirtualLibraryRegistry::SubscribeChanged(std::function<void()> callback)
{
    if (!callback)
        return {};
    uint64_t subId = 0;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        subId = m_NextSubId++;
        m_Subscribers.emplace_back(subId, std::move(callback));
    }
    return ScopedSubscription(m_Keepalive, [this, subId]() {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_Subscribers.erase(
            std::remove_if(m_Subscribers.begin(), m_Subscribers.end(),
                           [subId](const auto& pair) { return pair.first == subId; }),
            m_Subscribers.end());
    });
}

void EditorAssetsVirtualLibraryRegistry::NotifyChanged()
{
    std::vector<std::function<void()>> copy;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        copy.reserve(m_Subscribers.size());
        for (const auto& pair : m_Subscribers)
            copy.push_back(pair.second);
    }
    for (const auto& cb : copy)
    {
        if (cb)
            cb();
    }
}

} // namespace GameEngine::Editor
