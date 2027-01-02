#pragma once

#include "Types/ScopedSubscription.h"
#include "UI/Interaction/Payload.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine
{
struct EditorContext;
}

namespace GameEngine::Editor
{

struct VirtualLibraryFolder
{
    /// Relative folder path within the library (e.g. "materials", "materials/bark").
    /// Empty string is the library root.
    std::string Path;
    std::string Label;
    std::vector<VirtualLibraryFolder> Children;
};

struct VirtualLibraryItem
{
    /// Stable virtual URI (e.g. "presetlib://materials/bark_willow").
    std::string VirtualUri;
    std::string Label;
    std::string TypeKey;
    /// Local cached thumbnail path when available (used by GridView/ListView ThumbnailService).
    std::filesystem::path ThumbnailPath;
    /// Baked/materialized project asset path when this virtual preset exists in the project.
    std::filesystem::path ProjectAssetPath;
    /// Space-separated catalog metadata tags indexed for Assets search.
    std::string SearchTags;
    /// Optional modification timestamp (populated when baked or backed by a file).
    std::optional<std::filesystem::file_time_type> LastModified;
    bool IsFolder = false;
};

struct VirtualLibraryContextAction
{
    std::string Label;
    bool SeparatorBefore = false;
    std::function<void()> Action;
};

enum class VirtualThumbnailPriority
{
    Background = 0,
    Visible = 1,
    Urgent = 2,
};

/// Interface implemented by packages that expose offline or procedural preset collections
/// as browsable virtual folders inside the Editor's Assets panel.
class IEditorAssetsVirtualLibrary
{
public:
    virtual ~IEditorAssetsVirtualLibrary() = default;

    /// Unique identifier for this virtual library (e.g. "preset_library").
    virtual std::string GetId() const = 0;

    /// Display label shown in the Assets folder tree (e.g. "Preset Library").
    virtual std::string GetLabel() const = 0;

    /// Optional parent virtual library id to nest this library under (e.g. "preset_library").
    virtual std::string GetParentLibraryId() const { return {}; }

    /// URI scheme prefix including "://" (e.g. "presetlib://").
    virtual std::string GetScheme() const = 0;

    /// Hierarchical subfolder tree under the virtual library root.
    virtual std::vector<VirtualLibraryFolder> GetFolders() const = 0;

    /// Lists items directly inside `folderPath` (empty = root), optionally filtered by `searchQuery`.
    virtual std::vector<VirtualLibraryItem> ListItems(std::string_view folderPath,
                                                      std::string_view searchQuery) const = 0;

    /// Optional fast lookup for a single leaf virtual item URI (used by Smart Folders and search).
    virtual bool TryGetItem(std::string_view /*virtualUri*/, VirtualLibraryItem& /*outItem*/) const
    {
        return false;
    }

    /// Optional asynchronous thumbnail generation/lookup for a virtual item URI.
    virtual void RequestThumbnailAsync(std::string_view /*virtualUri*/,
                                       std::function<void(const std::filesystem::path& /*thumbPath*/)> /*onReady*/) const
    {
    }

    /// Optional hint to promote a queued (or missing) virtual item thumbnail ahead of lower-priority work.
    virtual void PrioritizeThumbnail(std::string_view /*virtualUri*/,
                                     VirtualThumbnailPriority /*priority*/) const
    {
    }

    /// Called when the user selects a leaf virtual item (e.g. to trigger Asset View preview).
    /// Implementations that generate previews asynchronously must invoke `onPreviewReady`
    /// with the generated preview asset path so the caller calls SetAssetPreview on the UI thread.
    virtual void OnSelectItem(std::string_view /*virtualUri*/,
                              std::function<void(const std::filesystem::path& /*previewPath*/)> /*onPreviewReady*/ = {}) {}

    /// Called when the user activates (double-clicks) a leaf virtual item.
    virtual void OnActivateItem(std::string_view /*virtualUri*/,
                                const std::filesystem::path& /*projectAssetsRoot*/) {}

    /// Builds a drag payload when dragging one or more selected virtual items.
    virtual UI::Interaction::DragPayload BuildDragPayload(const std::vector<std::string>& /*virtualUris*/)
    {
        return {};
    }

    /// Context menu actions for a virtual item URI (empty URI = folder background menu).
    virtual std::vector<VirtualLibraryContextAction> GetContextActions(
        std::string_view /*virtualUri*/,
        const std::filesystem::path& /*projectAssetsRoot*/)
    {
        return {};
    }

    /// The browser supplies its live scene and undo stack. Keep the two-argument
    /// hooks for libraries that only need paths.
    virtual void ActivateInEditor(std::string_view uri, const std::filesystem::path& root,
                                  const EditorContext* /*context*/)
    {
        OnActivateItem(uri, root);
    }

    virtual std::vector<VirtualLibraryContextAction> ContextActionsInEditor(
        std::string_view uri, const std::filesystem::path& root, const EditorContext* /*context*/)
    {
        return GetContextActions(uri, root);
    }
};

// Packages can contribute plans to the shared Preset Library without depending on its editor module.
struct EditorPresetFolder
{
    struct Item
    {
        std::string Key;
        std::string Label;
        std::string Description;
        std::string PictureClass;
        std::filesystem::path Thumbnail;
        std::function<void()> Open;
    };
    std::string Path;
    std::string Label;
    std::string AssetSourceAlias;
    std::vector<Item> Items;
};

/// Process-wide thread-safe registry of Assets panel virtual libraries.
class EditorAssetsVirtualLibraryRegistry
{
public:
    static EditorAssetsVirtualLibraryRegistry& Get();

    void RegisterLibrary(std::shared_ptr<IEditorAssetsVirtualLibrary> library);
    void UnregisterLibrary(std::string_view id);

    std::vector<std::shared_ptr<IEditorAssetsVirtualLibrary>> GetLibraries() const;
    std::shared_ptr<IEditorAssetsVirtualLibrary> FindById(std::string_view id) const;
    std::shared_ptr<IEditorAssetsVirtualLibrary> FindByUri(std::string_view uri) const;
    bool IsVirtualUri(std::string_view uri) const;

    using PresetFolder = std::shared_ptr<const EditorPresetFolder>;
    ScopedSubscription RegisterPresetFolder(EditorPresetFolder folder);
    std::vector<PresetFolder> GetPresetFolders() const;

    /// Subscribes to library registration/unregistration changes.
    ScopedSubscription SubscribeChanged(std::function<void()> callback);

private:
    EditorAssetsVirtualLibraryRegistry() = default;
    void NotifyChanged();

    mutable std::mutex m_Mutex;
    std::shared_ptr<int> m_Keepalive = std::make_shared<int>(0);
    std::vector<std::shared_ptr<IEditorAssetsVirtualLibrary>> m_Libraries;
    std::vector<PresetFolder> m_PresetFolders;
    uint64_t m_NextSubId = 1;
    std::vector<std::pair<uint64_t, std::function<void()>>> m_Subscribers;
};

} // namespace GameEngine::Editor
