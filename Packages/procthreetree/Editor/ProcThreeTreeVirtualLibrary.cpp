#include "ProcThreeTreeVirtualLibrary.h"
#include "ECS/ECSTemplates.h"

#include "Assets/AssetManager.h"
#include "Core/Engine.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "EditorContext.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "Logger/Logger.h"
#include "ProcThreeTreeAssetExporter.h"
#include "ProcThreeTreeCommands.h"
#include "ProcThreeTreeComponent.h"
#include "ProcThreeTreeDragPayload.h"
#include "ProcThreeTreeEditorPlugin.h"
#include "ProcThreeTreeMatsynth.h"
#include "ProcThreeTreeRuntime.h"
#include "ProcThreeTreeStudioPanel.h"
#include "Stylized/VegetationPreset.h"
#include "Types/PathUtils.h"
#include "UndoRedo/UndoRedoService.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace GameEngine::ProcThreeTreeEditor
{
namespace
{

bool MatchesSearch(std::string_view hay, std::string_view needleLower)
{
    return needleLower.empty() || ContainsIgnoreCase(hay, needleLower);
}

bool FileExistsNonEmpty(const std::filesystem::path& p)
{
    std::error_code ec;
    return !p.empty() && std::filesystem::exists(p, ec) && !ec &&
           std::filesystem::file_size(p, ec) > 0 && !ec;
}

bool StartsWith(std::string_view s, std::string_view prefix)
{
    return s.size() >= prefix.size() && s.substr(0, prefix.size()) == prefix;
}

std::string StripScheme(std::string_view uri)
{
    const std::string_view scheme = ProcThreeTreeVirtualLibrary::kScheme;
    if (StartsWith(uri, scheme))
        return std::string(uri.substr(scheme.size()));
    return std::string(uri);
}

bool ParseMaterialUri(std::string_view uri, std::string& outName)
{
    const std::string rel = StripScheme(uri);
    constexpr std::string_view kPrefix = "materials/item/";
    if (!StartsWith(rel, kPrefix))
        return false;
    outName = rel.substr(kPrefix.size());
    return !outName.empty();
}

bool ParseSpeciesUri(std::string_view uri, std::string& outSpecies, int32_t& outCatalogId)
{
    const std::string rel = StripScheme(uri);
    constexpr std::string_view kPrefix = "species/item/";
    if (!StartsWith(rel, kPrefix))
        return false;
    const std::string tail = rel.substr(kPrefix.size());
    const size_t sep = tail.find(':');
    if (sep == std::string::npos)
    {
        outSpecies = tail;
        outCatalogId = ProcThreeTree::ProcThreeTreeRuntime::Get().FindCatalogIdBySpecies(tail);
    }
    else
    {
        outCatalogId = std::atoi(tail.substr(0, sep).c_str());
        outSpecies = tail.substr(sep + 1);
    }
    return !outSpecies.empty();
}

std::string KindFilterForFolder(std::string_view folder)
{
    if (folder == "objects/plants/tree") return "tree";
    if (folder == "objects/plants/shrub") return "shrub";
    if (folder == "objects/plants/fungi") return "fungus";
    return {};
}

bool MatchesObjectsFolder(const ProcThreeTree::CatalogEntry& item,
                          std::string_view folderPath,
                          const std::unordered_set<std::string>& mineralNames)
{
    if (folderPath == "objects" || folderPath == "objects/all" || folderPath == "all" || folderPath.empty())
        return true;

    const std::string& k = item.Kind;
    const bool isMineralItem = (mineralNames.find(item.Name) != mineralNames.end());
    const bool isLandformItem = (k == "rock" && item.Type == "Formation" && !isMineralItem);
    const bool isProduceItem = (k == "produce");
    const bool isTree = (k == "tree");
    const bool isShrub = (k == "shrub");
    const bool isFlower = (k == "flower" || k == "herb" || k == "crop" ||
                           k == "ornamental" || k == "berry" || k == "plantation");
    const bool isFern = (k == "fern" || k == "grass" || k == "bamboo" || k == "marsh");
    const bool isFungi = (k == "fungus");
    const bool isRock = (k == "rock" && !isMineralItem && !isLandformItem);
    const bool isPlant = isTree || isShrub || isFlower || isFern || isFungi;
    const bool isNature = !isPlant && !isRock && !isMineralItem && !isLandformItem && !isProduceItem;

    if (folderPath == "objects/plants" || folderPath == "objects/plants/all") return isPlant;
    if (folderPath == "objects/plants/tree") return isTree;
    if (folderPath == "objects/plants/shrub") return isShrub;
    if (folderPath == "objects/plants/flower") return isFlower;
    if (folderPath == "objects/plants/fern") return isFern;
    if (folderPath == "objects/plants/fungi") return isFungi;
    if (folderPath == "objects/rocks-nature" || folderPath == "objects/rocks-nature/all")
        return isRock || isLandformItem || isMineralItem || isProduceItem || isNature;
    if (folderPath == "objects/rocks-nature/rock") return isRock;
    if (folderPath == "objects/rocks-nature/landforms") return isLandformItem;
    if (folderPath == "objects/rocks-nature/minerals") return isMineralItem;
    if (folderPath == "objects/rocks-nature/produce") return isProduceItem;
    if (folderPath == "objects/rocks-nature/nature") return isNature;
    return false;
}

std::string BuildSpeciesSearchTags(const ProcThreeTree::CatalogEntry& item)
{
    std::string out;
    auto append = [&](std::string_view s) {
        if (s.empty()) return;
        if (!out.empty()) out.push_back(' ');
        out.append(s);
    };
    append(item.Kind);
    append(item.Type);
    for (const auto& s : item.Tags) append(s);
    for (const auto& s : item.Traits) append(s);
    for (const auto& s : item.Habitats) append(s);
    for (const auto& s : item.Regions) append(s);
    return out;
}

std::filesystem::path FindBakedProjectAsset(std::string_view slug, bool isMaterial)
{
    const std::filesystem::path assetsRoot = EngineCore::GetInstance().GetAssetManager().GetSourceRoot("assets");
    if (assetsRoot.empty())
        return {};
    std::error_code ec;
    const std::filesystem::path candidate = isMaterial
        ? (assetsRoot / "PresetLibrary" / "Materials" / slug / (std::string(slug) + ".material"))
        : (assetsRoot / "TreeGen" / slug / (std::string(slug) + ".recipe.json"));
    if (std::filesystem::exists(candidate, ec) && !ec)
        return candidate;
    return {};
}

std::optional<std::filesystem::file_time_type> TryGetFileMtime(const std::filesystem::path& path)
{
    if (path.empty())
        return std::nullopt;
    std::error_code ec;
    const auto wt = std::filesystem::last_write_time(path, ec);
    if (ec)
        return std::nullopt;
    return wt;
}

void SpawnSpeciesInActiveWorld(const std::string& species, const EditorContext* context)
{
    // A user can open a preset before any hierarchy or inspector interaction.
    // In the browser always use the current document, even if it has no world.
    const auto sel = context ? ActiveSelectionSnapshot{context->World, {}, context->UndoRedo}
                             : GetLastActiveSelection();
    if (!sel.World)
    {
        Logger::Log::Warning("Preset Library: no active world to spawn '{}'.", species);
        return;
    }
    std::string recipeJson;
    std::string err;
    if (!ProcThreeTree::ProcThreeTreeRuntime::Get().GetRecipeDefaults(species, "{}", recipeJson, err))
        recipeJson = "{\"species\":\"" + species + "\",\"seed\":334}";

    EntityMutationCallbacks callbacks{};
    callbacks.NotifyWorldStructureChanged = [world = sel.World]() {
        Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
    };
    callbacks.SelectEntity = [](ECS::EntityHandle entity) {
        Editor::EditorSceneCommands::Get().SelectEntity(entity);
    };
    auto cmd = std::make_unique<CreateProcThreeTreeCommand>(
        sel.World, ECS::EntityHandle{}, 0, species, recipeJson, std::move(callbacks));
    if (sel.Undo)
        sel.Undo->Execute(std::move(cmd));
    else
        cmd->Do();
}

void ApplyMaterialToSelectedTreeOrRock(const std::string& presetName, uint32_t size, uint64_t seed)
{
    ActiveSelectionSnapshot sel = GetLastActiveSelection();
    if (!sel.World || !sel.Entity.IsValid() || !sel.World->IsValid(sel.Entity))
    {
        Logger::Log::Warning("Preset Library: select a Preset Library entity first to apply '{}'.", presetName);
        return;
    }
    auto* comp = sel.World->GetComponent<Components::ProcThreeTree>(sel.Entity);
    if (!comp)
    {
        Logger::Log::Warning("Preset Library: selected entity is not a Preset Library entity.");
        return;
    }
    const std::string oldJson = ProcThreeTree::GetRecipeJson(*comp);
    nlohmann::json parsed = nlohmann::json::parse(oldJson, nullptr, false);
    if (!parsed.is_object())
        parsed = nlohmann::json::object();
    parsed["matsynthMaterial"] = presetName;
    parsed["matsynthSize"] = ProcThreeTree::ClampMatsynthSize(size);
    parsed["matsynthSeed"] = seed;
    const std::string newJson = parsed.dump();

    if (sel.Undo)
    {
        sel.Undo->Execute(std::make_unique<ModifyProcThreeTreeRecipeCommand>(
            sel.World, sel.Entity, oldJson, newJson,
            "Apply Matsynth Material " + presetName, sel.Notifications));
    }
    else
    {
        Components::ProcThreeTree updated = *comp;
        ProcThreeTree::SetRecipeJson(updated, newJson);
        sel.World->AddComponentImmediate(sel.Entity, updated);
        NotifyProcThreeTreeChanged(sel.Notifications, sel.World, sel.Entity);
    }
}

void OpenStudioTo(const std::string& tabId, const std::string& presetName)
{
    ProcThreeTreeStudioPanel::RequestFocusPreset(tabId, presetName);
    Editor::EditorPanelRegistry::Get().OpenPanel("ProcThreeTreeStudio");
}

Editor::VirtualLibraryItem PresetItem(const Editor::EditorPresetFolder& folder,
                                      const Editor::EditorPresetFolder::Item& item)
{
    const auto path = EngineCore::GetInstance().GetAssetManager().ResolveAssetPath(item.Thumbnail, folder.AssetSourceAlias);
    return {"presetlib://" + folder.Path + "/item/" + item.Key, item.Label, folder.Label, path, {},
            folder.Label + " " + item.Description, std::nullopt, false};
}

std::optional<Editor::EditorPresetFolder::Item> FindPreset(std::string_view uri,
                                                           Editor::VirtualLibraryItem* out = nullptr)
{
    if (!uri.starts_with("presetlib://") || uri.starts_with("presetlib://species/") ||
        uri.starts_with("presetlib://materials/"))
        return std::nullopt;
    for (const auto& folder : Editor::EditorAssetsVirtualLibraryRegistry::Get().GetPresetFolders())
    {
        const auto prefix = "presetlib://" + folder->Path + "/item/";
        if (!uri.starts_with(prefix))
            continue;
        for (const auto& item : folder->Items)
        {
            if (uri.substr(prefix.size()) != item.Key)
                continue;
            if (out)
                *out = PresetItem(*folder, item);
            return item;
        }
    }
    return std::nullopt;
}

} // namespace

ProcThreeTreeVirtualLibrary::ProcThreeTreeVirtualLibrary() = default;

ProcThreeTreeVirtualLibrary::~ProcThreeTreeVirtualLibrary()
{
    Shutdown();
}

void ProcThreeTreeVirtualLibrary::Shutdown()
{
    std::thread previewToJoin;
    std::vector<std::thread> thumbToJoin;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_Stop = true;
        m_ThumbQueue.clear();
        m_ThumbnailCallbacks.clear();
        m_PreviewQueue.clear();
        previewToJoin = std::move(m_PreviewWorker);
        thumbToJoin = std::move(m_ThumbWorkers);
    }
    m_Cv.notify_all();
    if (previewToJoin.joinable())
        previewToJoin.join();
    for (std::thread& t : thumbToJoin)
    {
        if (t.joinable())
            t.join();
    }
}

void ProcThreeTreeVirtualLibrary::EnsureCatalogLoadedLocked() const
{
    if (m_CatalogLoaded)
        return;
    m_CatalogLoaded = true;
    m_CatalogItems.clear();
    m_MineralNames.clear();

    std::string err;
    ProcThreeTree::CatalogFilterQuery allQ{};
    allQ.Limit = 5000u;
    ProcThreeTree::CatalogFilterResult allRes{};
    if (ProcThreeTree::ProcThreeTreeRuntime::Get().FilterCatalog(allQ, allRes, err))
        m_CatalogItems = std::move(allRes.Items);

    ProcThreeTree::CatalogFilterQuery minQ{};
    minQ.Category = "minerals";
    minQ.Limit = 1000u;
    ProcThreeTree::CatalogFilterResult minRes{};
    if (ProcThreeTree::ProcThreeTreeRuntime::Get().FilterCatalog(minQ, minRes, err))
    {
        for (const auto& entry : minRes.Items)
            m_MineralNames.insert(entry.Name);
    }
}

void ProcThreeTreeVirtualLibrary::EnsurePreviewSourceRegistered() const
{
    AssetManager& assets = EngineCore::GetInstance().GetAssetManager();
    constexpr const char* kPreviewSourceAlias = "procthreetree_preview";
    if (assets.GetSourceRoot(kPreviewSourceAlias).empty())
    {
        AssetSourceDesc source{};
        source.Alias = kPreviewSourceAlias;
        source.Root = ProcThreeTreeAssetExporter::ResolvePreviewCacheDir();
        source.DerivedIdentity = true;
        source.RequiresScan = false;
        source.RegisterFileWatcher = false;
        source.TracksTombstones = false;
        source.CooksDerivedArtifactsOnMiss = false;
        source.AutoGenerateModelLods = false;
        (void)assets.RegisterSource(source);
    }
}

void ProcThreeTreeVirtualLibrary::EnsureWorkerStarted() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (m_Stop)
        return;

    if (!m_PreviewWorker.joinable())
    {
        m_PreviewWorker = std::thread([this]() {
            for (;;)
            {
                WorkItem item{};
                {
                    std::unique_lock<std::mutex> lk(m_Mutex);
                    m_Cv.wait(lk, [this]() { return m_Stop || !m_PreviewQueue.empty(); });
                    if (m_Stop)
                        return;
                    item = std::move(m_PreviewQueue.front());
                    m_PreviewQueue.pop_front();
                }

                if (item.PreviewSeq != m_PreviewSeq.load(std::memory_order_acquire))
                    continue;

                if (item.Type == WorkItem::Kind::PreviewMaterial)
                {
                    std::filesystem::path matPath;
                    if (ProcThreeTreeAssetExporter::EnsureMatsynthPreviewMaterial(
                            item.Name, item.Size, item.Seed, matPath))
                    {
                        if (item.PreviewSeq == m_PreviewSeq.load(std::memory_order_acquire) && item.OnReady)
                            item.OnReady(matPath);
                    }
                }
                else if (item.Type == WorkItem::Kind::PreviewSpecies)
                {
                    std::string recipeJson = std::move(item.Recipe);
                    const auto variant = recipeJson.empty() ? std::string{} :
                        ProcThreeTreeAssetExporter::VegetationPreviewVariant(recipeJson);
                    std::string err;
                    if (recipeJson.empty() && !ProcThreeTree::ProcThreeTreeRuntime::Get().GetRecipeDefaults(
                            item.Name, "{}", recipeJson, err))
                        continue;
                    std::filesystem::path glbPath;
                    if (ProcThreeTreeAssetExporter::EnsurePresetPreviewGlb(
                            item.Name, variant, recipeJson, glbPath))
                    {
                        if (item.PreviewSeq == m_PreviewSeq.load(std::memory_order_acquire) && item.OnReady)
                            item.OnReady(glbPath);
                    }
                }
            }
        });
    }

    if (m_ThumbWorkers.empty())
    {
        const unsigned int hw = std::thread::hardware_concurrency();
        const unsigned int workerCount = std::clamp(hw / 2u, 2u, 4u);
        m_ThumbWorkers.reserve(workerCount);
        for (unsigned int w = 0; w < workerCount; ++w)
        {
            m_ThumbWorkers.emplace_back([this]() {
                for (;;)
                {
                    WorkItem item{};
                    {
                        std::unique_lock<std::mutex> lk(m_Mutex);
                        m_Cv.wait(lk, [this]() { return m_Stop || !m_ThumbQueue.empty(); });
                        if (m_Stop)
                            return;
                        item = std::move(m_ThumbQueue.front());
                        m_ThumbQueue.pop_front();
                    }

                    std::filesystem::path thumbPath;
                    bool ok = false;
                    if (!item.Recipe.empty())
                        ok = VegetationPreset::EnsureThumbnail(item.Recipe, thumbPath);
                    else if (item.CatalogId >= 0)
                        ok = ProcThreeTreeAssetExporter::EnsureSpeciesThumbnail(item.CatalogId, thumbPath);
                    else if (!item.Name.empty())
                        ok = ProcThreeTreeAssetExporter::EnsureMatsynthThumbnail(item.Name, item.Seed, thumbPath);

                    std::vector<ThumbnailCallback> callbacks;
                    {
                        std::lock_guard<std::mutex> lk(m_Mutex);
                        if (m_Stop)
                            return;
                        callbacks = std::move(m_ThumbnailCallbacks.at(item.ThumbnailKey));
                        m_ThumbnailCallbacks.erase(item.ThumbnailKey);
                    }
                    if (ok)
                        for (const auto& callback : callbacks)
                            callback(thumbPath);
                }
            });
        }
    }
}

void ProcThreeTreeVirtualLibrary::InsertThumbLocked(WorkItem item) const
{
    // Queue order: Urgent (2) front -> Visible (1) middle -> Background (0) back.
    // Within Urgent/Visible, place the newest promoted request ahead so what the user
    // just clicked or scrolled to renders immediately.
    auto it = m_ThumbQueue.begin();
    if (item.Priority == static_cast<int>(Editor::VirtualThumbnailPriority::Urgent))
    {
        it = m_ThumbQueue.begin();
    }
    else if (item.Priority == static_cast<int>(Editor::VirtualThumbnailPriority::Visible))
    {
        while (it != m_ThumbQueue.end() &&
               it->Priority > static_cast<int>(Editor::VirtualThumbnailPriority::Visible))
        {
            ++it;
        }
    }
    else
    {
        it = m_ThumbQueue.end();
    }
    m_ThumbQueue.insert(it, std::move(item));
}

bool ProcThreeTreeVirtualLibrary::PromoteThumbLocked(int32_t catalogId, const std::string& name, int priority) const
{
    for (auto it = m_ThumbQueue.begin(); it != m_ThumbQueue.end(); ++it)
    {
        if (it->CatalogId == catalogId && it->Name == name)
        {
            if (it->Priority >= priority && priority < static_cast<int>(Editor::VirtualThumbnailPriority::Urgent))
                return true;
            WorkItem moved = std::move(*it);
            m_ThumbQueue.erase(it);
            moved.Priority = std::max(moved.Priority, priority);
            InsertThumbLocked(std::move(moved));
            return true;
        }
    }
    return false;
}

void ProcThreeTreeVirtualLibrary::EnqueueWork(WorkItem item) const
{
    EnsureWorkerStarted();
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (m_Stop)
            return;
        if (item.Type != WorkItem::Kind::Thumbnail)
        {
            // Keep only the latest preview request at the front.
            m_PreviewQueue.clear();
            m_PreviewQueue.push_front(std::move(item));
        }
        else
        {
            // Folder changes invalidate earlier callbacks. Share the work but answer each view.
            item.ThumbnailKey = item.Recipe.empty() ? std::to_string(item.CatalogId) + ":" + item.Name :
                ProcThreeTreeAssetExporter::VegetationPreviewVariant(item.Recipe);
            if (auto found = m_ThumbnailCallbacks.find(item.ThumbnailKey); found != m_ThumbnailCallbacks.end())
            {
                found->second.push_back(std::move(item.OnReady));
                PromoteThumbLocked(item.CatalogId, item.Name, item.Priority);
                return;
            }
            if (m_ThumbQueue.size() > 4096 &&
                item.Priority == static_cast<int>(Editor::VirtualThumbnailPriority::Background))
            {
                return;
            }
            m_ThumbnailCallbacks[item.ThumbnailKey].push_back(std::move(item.OnReady));
            InsertThumbLocked(std::move(item));
        }
    }
    // Both queues share the condition variable. Waking only the preview worker can strand a thumbnail.
    m_Cv.notify_all();
}

std::vector<Editor::VirtualLibraryFolder> ProcThreeTreeVirtualLibrary::GetFolders() const
{
    Editor::VirtualLibraryFolder all{"all", "All", {}};
    Editor::VirtualLibraryFolder materials{"materials", "Materials", {
        {"materials/all", "All", {}},
        {"materials/core", "Core", {}},
        {"materials/bark", "Bark", {}},
        {"materials/rock", "Rock & Cliff", {}},
        {"materials/ground", "Ground & Litter", {}},
        {"materials/masonry", "Masonry & Paving", {}},
        {"materials/snow", "Snow & Ice", {}},
    }};
    Editor::VirtualLibraryFolder plants{"objects/plants", "Trees & Plants", {
        {"objects/plants/all", "All", {}},
        {"objects/plants/tree", "Trees", {}},
        {"objects/plants/shrub", "Shrubs", {}},
        {"objects/plants/flower", "Flowers & Herbs", {}},
        {"objects/plants/fern", "Ferns & Grasses", {}},
        {"objects/plants/fungi", "Fungi", {}},
    }};
    Editor::VirtualLibraryFolder rocksNature{"objects/rocks-nature", "Rocks & Nature", {
        {"objects/rocks-nature/all", "All", {}},
        {"objects/rocks-nature/rock", "Rocks", {}},
        {"objects/rocks-nature/landforms", "Landforms", {}},
        {"objects/rocks-nature/minerals", "Minerals", {}},
        {"objects/rocks-nature/produce", "Fruit & Vegetables", {}},
        {"objects/rocks-nature/nature", "Nature", {}},
    }};
    Editor::VirtualLibraryFolder objects{"objects", "Procedural Objects", {
        {"objects/all", "All", {}},
        std::move(plants),
        std::move(rocksNature),
        VegetationPreset::Root(),
    }};
    std::vector<Editor::VirtualLibraryFolder> folders{std::move(all), std::move(materials), std::move(objects)};
    for (const auto& folder : Editor::EditorAssetsVirtualLibraryRegistry::Get().GetPresetFolders())
        folders.push_back({folder->Path, folder->Label, {}});
    return folders;
}

std::vector<Editor::VirtualLibraryItem> ProcThreeTreeVirtualLibrary::ListItems(
    std::string_view folderPath,
    std::string_view searchQuery) const
{
    EnsurePreviewSourceRegistered();
    const std::string needle = ToLowerAscii(searchQuery);
    std::vector<Editor::VirtualLibraryItem> out;
    VegetationPreset::List(folderPath, needle, out);
    if (folderPath == "stylized" || folderPath.starts_with("stylized/"))
        return out;

    const bool isRootAll = (folderPath == "all");
    for (const auto& folder : Editor::EditorAssetsVirtualLibraryRegistry::Get().GetPresetFolders())
    {
        if (folderPath.empty() && needle.empty())
            out.push_back({"presetlib://" + folder->Path, folder->Label, "Folder", {}, {}, {}, std::nullopt, true});
        else if (folderPath.empty() || isRootAll || folderPath == folder->Path)
        {
            for (const auto& item : folder->Items)
                if (MatchesSearch(item.Label, needle) || MatchesSearch(item.Description, needle) ||
                    MatchesSearch(folder->Label, needle))
                    out.push_back(PresetItem(*folder, item));
        }
    }

    if (needle.empty())
    {
        if (folderPath.empty())
        {
            out.push_back({"presetlib://all", "All", "Folder", {}, {}, {}, std::nullopt, true});
            out.push_back({"presetlib://materials", "Materials", "Folder", {}, {}, {}, std::nullopt, true});
            out.push_back({"presetlib://objects", "Procedural Objects", "Folder", {}, {}, {}, std::nullopt, true});
            return out;
        }
        if (folderPath == "materials")
        {
            out.push_back({"presetlib://materials/all", "All", "Folder", {}, {}, {}, std::nullopt, true});
            out.push_back({"presetlib://materials/core", "Core", "Folder", {}, {}, {}, std::nullopt, true});
            out.push_back({"presetlib://materials/bark", "Bark", "Folder", {}, {}, {}, std::nullopt, true});
            out.push_back({"presetlib://materials/rock", "Rock & Cliff", "Folder", {}, {}, {}, std::nullopt, true});
            out.push_back({"presetlib://materials/ground", "Ground & Litter", "Folder", {}, {}, {}, std::nullopt, true});
            out.push_back({"presetlib://materials/masonry", "Masonry & Paving", "Folder", {}, {}, {}, std::nullopt, true});
            out.push_back({"presetlib://materials/snow", "Snow & Ice", "Folder", {}, {}, {}, std::nullopt, true});
            return out;
        }
        if (folderPath == "objects")
        {
            out.push_back({"presetlib://objects/all", "All", "Folder", {}, {}, {}, std::nullopt, true});
            out.push_back({"presetlib://objects/plants", "Trees & Plants", "Folder", {}, {}, {}, std::nullopt, true});
            out.push_back({"presetlib://objects/rocks-nature", "Rocks & Nature", "Folder", {}, {}, {}, std::nullopt, true});
            out.push_back({"presetlib://stylized", "Stylized", "Folder", {}, {}, {}, std::nullopt, true});
            return out;
        }
        if (folderPath == "objects/plants")
        {
            out.push_back({"presetlib://objects/plants/all", "All", "Folder", {}, {}, {}, std::nullopt, true});
            out.push_back({"presetlib://objects/plants/tree", "Trees", "Folder", {}, {}, {}, std::nullopt, true});
            out.push_back({"presetlib://objects/plants/shrub", "Shrubs", "Folder", {}, {}, {}, std::nullopt, true});
            out.push_back({"presetlib://objects/plants/flower", "Flowers & Herbs", "Folder", {}, {}, {}, std::nullopt, true});
            out.push_back({"presetlib://objects/plants/fern", "Ferns & Grasses", "Folder", {}, {}, {}, std::nullopt, true});
            out.push_back({"presetlib://objects/plants/fungi", "Fungi", "Folder", {}, {}, {}, std::nullopt, true});
            return out;
        }
        if (folderPath == "objects/rocks-nature")
        {
            out.push_back({"presetlib://objects/rocks-nature/all", "All", "Folder", {}, {}, {}, std::nullopt, true});
            out.push_back({"presetlib://objects/rocks-nature/rock", "Rocks", "Folder", {}, {}, {}, std::nullopt, true});
            out.push_back({"presetlib://objects/rocks-nature/landforms", "Landforms", "Folder", {}, {}, {}, std::nullopt, true});
            out.push_back({"presetlib://objects/rocks-nature/minerals", "Minerals", "Folder", {}, {}, {}, std::nullopt, true});
            out.push_back({"presetlib://objects/rocks-nature/produce", "Fruit & Vegetables", "Folder", {}, {}, {}, std::nullopt, true});
            out.push_back({"presetlib://objects/rocks-nature/nature", "Nature", "Folder", {}, {}, {}, std::nullopt, true});
            return out;
        }
    }

    const bool wantMaterials = folderPath.empty() || isRootAll || StartsWith(folderPath, "materials");
    const bool wantObjects = folderPath.empty() || isRootAll || StartsWith(folderPath, "objects");

    if (wantMaterials)
    {
        std::string catFilter;
        if (StartsWith(folderPath, "materials/"))
            catFilter = std::string(folderPath.substr(std::string_view("materials/").size()));
        if (catFilter == "all")
            catFilter.clear();
        for (const auto& preset : ProcThreeTree::ListMatsynthPresets())
        {
            if (!catFilter.empty() && preset.Category != catFilter)
                continue;
            if (!MatchesSearch(preset.DisplayName, needle) &&
                !MatchesSearch(preset.Name, needle) &&
                !MatchesSearch(preset.Category, needle))
                continue;
            std::filesystem::path cached = ProcThreeTreeAssetExporter::ResolveMatsynthThumbPath(preset.Name, 1u);
            if (!FileExistsNonEmpty(cached))
                cached.clear();
            const std::filesystem::path bakedPath =
                FindBakedProjectAsset(ProcThreeTreeAssetExporter::SlugifyName(preset.Name), true);
            out.push_back({
                "presetlib://materials/item/" + preset.Name,
                preset.DisplayName,
                "PBR Material",
                std::move(cached),
                bakedPath,
                preset.Category + " " + preset.Name,
                TryGetFileMtime(bakedPath),
                false,
            });
        }
    }

    if (wantObjects)
    {
        std::lock_guard<std::mutex> lock(m_CatalogMutex);
        EnsureCatalogLoadedLocked();
        for (const auto& item : m_CatalogItems)
        {
            if (!MatchesObjectsFolder(item, folderPath, m_MineralNames))
                continue;
            const std::string searchTags = BuildSpeciesSearchTags(item);
            if (!needle.empty() &&
                !MatchesSearch(item.Name, needle) &&
                !MatchesSearch(item.BotanicalName, needle) &&
                !MatchesSearch(item.Kind, needle) &&
                !MatchesSearch(searchTags, needle))
                continue;
            std::filesystem::path cached = ProcThreeTreeAssetExporter::ResolveSpeciesThumbPath(item.Id);
            if (!FileExistsNonEmpty(cached))
                cached.clear();
            const std::filesystem::path bakedPath =
                FindBakedProjectAsset(ProcThreeTreeAssetExporter::SlugifyName(item.Name), false);
            const bool isMineralItem = (m_MineralNames.find(item.Name) != m_MineralNames.end());
            out.push_back({
                "presetlib://species/item/" + std::to_string(item.Id) + ":" + item.Name,
                item.Name,
                isMineralItem ? "mineral" : (item.Kind.empty() ? "Preset" : item.Kind),
                std::move(cached),
                bakedPath,
                searchTags,
                TryGetFileMtime(bakedPath),
                false,
            });
        }
    }

    if (isRootAll || (folderPath.empty() && !needle.empty()))
    {
        for (const auto& child : Editor::EditorAssetsVirtualLibraryRegistry::Get().GetLibraries())
        {
            if (child && child->GetParentLibraryId() == kLibraryId)
            {
                auto childItems = child->ListItems("all", searchQuery);
                out.insert(out.end(), std::make_move_iterator(childItems.begin()),
                           std::make_move_iterator(childItems.end()));
            }
        }
    }

    return out;
}

bool ProcThreeTreeVirtualLibrary::TryGetItem(std::string_view virtualUri,
                                             Editor::VirtualLibraryItem& outItem) const
{
    if (auto plant = VegetationPreset::Find(virtualUri))
    {
        outItem = std::move(plant->Item);
        return true;
    }
    if (FindPreset(virtualUri, &outItem))
        return true;
    std::string matName;
    if (ParseMaterialUri(virtualUri, matName))
    {
        const auto info = ProcThreeTree::FindMatsynthPreset(matName);
        if (!info.has_value())
            return false;
        std::filesystem::path cached = ProcThreeTreeAssetExporter::ResolveMatsynthThumbPath(info->Name, 1u);
        if (!FileExistsNonEmpty(cached))
            cached.clear();
        const std::filesystem::path bakedPath =
            FindBakedProjectAsset(ProcThreeTreeAssetExporter::SlugifyName(info->Name), true);
        outItem = {
            std::string(virtualUri),
            info->DisplayName,
            "PBR Material",
            std::move(cached),
            bakedPath,
            info->Category + " " + info->Name,
            TryGetFileMtime(bakedPath),
            false,
        };
        return true;
    }

    std::string species;
    int32_t catalogId = -1;
    if (ParseSpeciesUri(virtualUri, species, catalogId))
    {
        std::lock_guard<std::mutex> lock(m_CatalogMutex);
        EnsureCatalogLoadedLocked();
        for (const auto& item : m_CatalogItems)
        {
            if ((catalogId >= 0 && item.Id == catalogId) || item.Name == species)
            {
                std::filesystem::path cached = ProcThreeTreeAssetExporter::ResolveSpeciesThumbPath(item.Id);
                if (!FileExistsNonEmpty(cached))
                    cached.clear();
                const std::filesystem::path bakedPath =
                    FindBakedProjectAsset(ProcThreeTreeAssetExporter::SlugifyName(item.Name), false);
                const bool isMineralItem = (m_MineralNames.find(item.Name) != m_MineralNames.end());
                outItem = {
                    std::string(virtualUri),
                    item.Name,
                    isMineralItem ? "mineral" : (item.Kind.empty() ? "Preset" : item.Kind),
                    std::move(cached),
                    bakedPath,
                    BuildSpeciesSearchTags(item),
                    TryGetFileMtime(bakedPath),
                    false,
                };
                return true;
            }
        }
    }
    return false;
}

void ProcThreeTreeVirtualLibrary::RequestThumbnailAsync(
    std::string_view virtualUri,
    std::function<void(const std::filesystem::path& thumbPath)> onReady) const
{
    if (onReady && virtualUri.starts_with(VegetationPreset::kUri))
    {
        auto plant = VegetationPreset::Find(virtualUri);
        if (!plant)
            return;
        if (!plant->Item.ThumbnailPath.empty())
        {
            onReady(plant->Item.ThumbnailPath);
            return;
        }
        WorkItem work;
        work.Name = virtualUri;
        work.Recipe = std::move(plant->Recipe);
        work.OnReady = std::move(onReady);
        EnqueueWork(std::move(work));
        return;
    }
    Editor::VirtualLibraryItem preset;
    if (onReady && FindPreset(virtualUri, &preset))
    {
        onReady(preset.ThumbnailPath);
        return;
    }
    if (!onReady)
        return;
    std::string matName;
    if (ParseMaterialUri(virtualUri, matName))
    {
        WorkItem w{};
        w.Type = WorkItem::Kind::Thumbnail;
        w.Name = std::move(matName);
        w.Seed = 1u;
        w.OnReady = std::move(onReady);
        EnqueueWork(std::move(w));
        return;
    }
    std::string species;
    int32_t catalogId = -1;
    if (ParseSpeciesUri(virtualUri, species, catalogId) && catalogId >= 0)
    {
        WorkItem w{};
        w.Type = WorkItem::Kind::Thumbnail;
        w.CatalogId = catalogId;
        w.OnReady = std::move(onReady);
        EnqueueWork(std::move(w));
    }
}

void ProcThreeTreeVirtualLibrary::PrioritizeThumbnail(
    std::string_view virtualUri,
    Editor::VirtualThumbnailPriority priority) const
{
    int32_t catalogId = -1;
    std::string name;
    std::string matName;
    if (virtualUri.starts_with(VegetationPreset::kUri))
        name = virtualUri;
    else if (ParseMaterialUri(virtualUri, matName))
    {
        name = std::move(matName);
    }
    else
    {
        std::string species;
        if (!ParseSpeciesUri(virtualUri, species, catalogId) || catalogId < 0)
            return;
    }

    const int prio = static_cast<int>(priority);
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (PromoteThumbLocked(catalogId, name, prio))
        m_Cv.notify_all();
}

void ProcThreeTreeVirtualLibrary::OnSelectItem(
    std::string_view virtualUri,
    std::function<void(const std::filesystem::path& previewPath)> onPreviewReady)
{
    Editor::VirtualLibraryItem preset;
    if (onPreviewReady && FindPreset(virtualUri, &preset))
    {
        onPreviewReady(preset.ThumbnailPath);
        return;
    }
    PrioritizeThumbnail(virtualUri, Editor::VirtualThumbnailPriority::Urgent);
    if (auto plant = VegetationPreset::Find(virtualUri))
    {
        EnsurePreviewSourceRegistered();
        WorkItem work;
        work.Type = WorkItem::Kind::PreviewSpecies;
        work.Name = std::move(plant->Species);
        work.Recipe = std::move(plant->Recipe);
        work.PreviewSeq = ++m_PreviewSeq;
        work.OnReady = std::move(onPreviewReady);
        EnqueueWork(std::move(work));
        return;
    }
    std::string matName;
    if (ParseMaterialUri(virtualUri, matName))
    {
        EnsurePreviewSourceRegistered();
        WorkItem w{};
        w.Type = WorkItem::Kind::PreviewMaterial;
        w.Name = std::move(matName);
        w.Size = 256u;
        w.Seed = 1u;
        w.PreviewSeq = ++m_PreviewSeq;
        w.OnReady = std::move(onPreviewReady);
        EnqueueWork(std::move(w));
        return;
    }
    std::string species;
    int32_t catalogId = -1;
    if (ParseSpeciesUri(virtualUri, species, catalogId))
    {
        EnsurePreviewSourceRegistered();
        WorkItem w{};
        w.Type = WorkItem::Kind::PreviewSpecies;
        w.Name = std::move(species);
        w.CatalogId = catalogId;
        w.PreviewSeq = ++m_PreviewSeq;
        w.OnReady = std::move(onPreviewReady);
        EnqueueWork(std::move(w));
    }
}

void ProcThreeTreeVirtualLibrary::OnActivateItem(std::string_view virtualUri,
                                                 const std::filesystem::path& projectAssetsRoot)
{
    return ActivateInEditor(virtualUri, projectAssetsRoot, nullptr);
}

void ProcThreeTreeVirtualLibrary::ActivateInEditor(
    std::string_view virtualUri, const std::filesystem::path& projectAssetsRoot, const EditorContext* context)
{
    if (auto plant = VegetationPreset::Find(virtualUri))
    {
        OpenStudioTo("stylized", plant->Recipe);
        return;
    }
    if (auto preset = FindPreset(virtualUri); preset && preset->Open)
    {
        preset->Open();
        return;
    }
    std::string matName;
    if (ParseMaterialUri(virtualUri, matName))
    {
        if (!projectAssetsRoot.empty())
        {
            const ExportOutputSummary summary =
                ProcThreeTreeAssetExporter::BakeMatsynthMaterial(projectAssetsRoot, matName, 512u, 1u);
            if (!summary.Success)
                Logger::Log::Warning("Preset Library: {}", summary.Message);
            else
                Logger::Log::Info("Preset Library: {}", summary.Message);
        }
        return;
    }
    std::string species;
    int32_t catalogId = -1;
    if (ParseSpeciesUri(virtualUri, species, catalogId))
        SpawnSpeciesInActiveWorld(species, context);
}

UI::Interaction::DragPayload ProcThreeTreeVirtualLibrary::BuildDragPayload(
    const std::vector<std::string>& virtualUris)
{
    if (virtualUris.empty())
        return {};

    std::string matName;
    if (ParseMaterialUri(virtualUris.front(), matName))
    {
        std::string displayLabel = matName;
        if (const auto preset = ProcThreeTree::FindMatsynthPreset(matName);
            preset.has_value() && !preset->DisplayName.empty())
        {
            displayLabel = preset->DisplayName;
        }
        if (virtualUris.size() > 1)
            displayLabel += " + " + std::to_string(virtualUris.size() - 1);

        ProcThreeTreeMatsynthDragPayload payload{};
        payload.PresetName = matName;
        payload.Size = 512u;
        payload.Seed = 1u;
        auto out = UI::Interaction::DragPayload::Create(std::move(payload));
        out.DisplayLabel = std::move(displayLabel);
        out.GhostIconKind = UI::Interaction::DragGhostIconKind::AssetFile;
        out.VirtualUris = virtualUris;
        const std::filesystem::path thumb = ProcThreeTreeAssetExporter::ResolveMatsynthThumbPath(matName, 1u);
        if (FileExistsNonEmpty(thumb))
            out.GhostThumbnailEngineName = "file:" + thumb.string();
        return out;
    }

    ProcThreeTreeLibraryDragPayload payload{};
    std::filesystem::path firstThumb;
    for (const auto& uri : virtualUris)
    {
        std::string species;
        std::string recipe;
        int32_t catalogId = -1;
        if (auto plant = VegetationPreset::Find(uri))
        {
            species = std::move(plant->Species);
            recipe = std::move(plant->Recipe);
            if (payload.Species.empty())
                firstThumb = std::move(plant->Item.ThumbnailPath);
        }
        else if (!ParseSpeciesUri(uri, species, catalogId))
            continue;
        if (payload.Species.empty())
        {
            payload.Species = species;
            payload.CatalogId = catalogId;
        }
        payload.SpeciesList.push_back(std::move(species));
        payload.Recipes.push_back(std::move(recipe));
    }
    if (payload.Species.empty())
        return {};
    // Capture label and catalog id before moving payload into DragPayload.
    const std::string displayLabel = payload.SpeciesList.size() > 1
                                         ? (payload.Species + " + " + std::to_string(payload.SpeciesList.size() - 1))
                                         : payload.Species;
    const int32_t firstCatalogId = payload.CatalogId;
    auto out = UI::Interaction::DragPayload::Create(std::move(payload));
    out.DisplayLabel = displayLabel;
    out.GhostIconKind = UI::Interaction::DragGhostIconKind::AssetFile;
    out.VirtualUris = virtualUris;
    if (!firstThumb.empty())
        out.GhostThumbnailEngineName = "file:" + PathToUtf8(firstThumb);
    else if (firstCatalogId >= 0)
    {
        std::filesystem::path thumb = ProcThreeTreeAssetExporter::ResolveSpeciesThumbPath(firstCatalogId);
        if (!FileExistsNonEmpty(thumb))
            (void)ProcThreeTreeAssetExporter::EnsureSpeciesThumbnail(firstCatalogId, thumb);
        if (FileExistsNonEmpty(thumb))
            out.GhostThumbnailEngineName = "file:" + thumb.string();
    }
    return out;
}

std::vector<Editor::VirtualLibraryContextAction> ProcThreeTreeVirtualLibrary::GetContextActions(
    std::string_view virtualUri,
    const std::filesystem::path& projectAssetsRoot)
{
    return ContextActionsInEditor(virtualUri, projectAssetsRoot, nullptr);
}

std::vector<Editor::VirtualLibraryContextAction> ProcThreeTreeVirtualLibrary::ContextActionsInEditor(
    std::string_view virtualUri, const std::filesystem::path& projectAssetsRoot, const EditorContext* context)
{
    if (auto preset = FindPreset(virtualUri); preset && preset->Open)
        return {{"Open preset", false, std::move(preset->Open)}};
    std::vector<Editor::VirtualLibraryContextAction> actions;

    if (auto plant = VegetationPreset::Find(virtualUri))
    {
        actions.push_back({"Open in Preset Library Studio...", false, [recipe = plant->Recipe]() {
            OpenStudioTo("stylized", recipe);
        }});
        if (!projectAssetsRoot.empty())
        {
            actions.push_back({"Bake to Project Assets", false, [projectAssetsRoot, plant = std::move(*plant)]() {
                const auto variant = ProcThreeTreeAssetExporter::VegetationRecipeVariant(plant.Recipe);
                const auto result = ProcThreeTreeAssetExporter::BakeToProjectAssets(
                    projectAssetsRoot, plant.Species + "_" + variant, plant.Recipe);
                if (!result.Success)
                    Logger::Log::Warning("Preset Library: {}", result.Message);
            }});
        }
        return actions;
    }

    std::string matName;
    if (ParseMaterialUri(virtualUri, matName))
    {
        auto makeBake = [projectAssetsRoot, matName](uint32_t sz) {
            return [projectAssetsRoot, matName, sz]() {
                const ExportOutputSummary summary =
                    ProcThreeTreeAssetExporter::BakeMatsynthMaterial(projectAssetsRoot, matName, sz, 1u);
                if (summary.Success)
                    Logger::Log::Info("Preset Library: {}", summary.Message);
                else
                    Logger::Log::Warning("Preset Library: {}", summary.Message);
            };
        };
        actions.push_back({"Save PBR Material to Project Assets (512px)", false, makeBake(512u)});
        actions.push_back({"Save PBR Material to Project Assets (1024px)", false, makeBake(1024u)});
        actions.push_back({"Save PBR Material to Project Assets (2048px)", false, makeBake(2048u)});
        actions.push_back({"Apply to Selected Tree/Rock", true, [matName]() {
            ApplyMaterialToSelectedTreeOrRock(matName, 512u, 1u);
        }});
        actions.push_back({"Open in Preset Library Studio...", true, [matName]() {
            OpenStudioTo("materials", matName);
        }});
        return actions;
    }

    std::string species;
    int32_t catalogId = -1;
    if (ParseSpeciesUri(virtualUri, species, catalogId))
    {
        actions.push_back({"Spawn in Scene", false, [species, context]() {
            SpawnSpeciesInActiveWorld(species, context);
        }});
        actions.push_back({"Bake to Project Assets", false, [projectAssetsRoot, species]() {
            std::string recipeJson;
            std::string err;
            if (!ProcThreeTree::ProcThreeTreeRuntime::Get().GetRecipeDefaults(species, "{}", recipeJson, err))
                return;
            const ExportOutputSummary summary =
                ProcThreeTreeAssetExporter::BakeToProjectAssets(projectAssetsRoot, species, recipeJson);
            if (summary.Success)
                Logger::Log::Info("Preset Library: {}", summary.Message);
            else
                Logger::Log::Warning("Preset Library: {}", summary.Message);
        }});
        actions.push_back({"Open in Preset Library Studio...", true, [species]() {
            OpenStudioTo("library", species);
        }});
        return actions;
    }

    actions.push_back({"Open Preset Library Studio...", false, []() {
        OpenStudioTo("library", {});
    }});
    return actions;
}

} // namespace GameEngine::ProcThreeTreeEditor
