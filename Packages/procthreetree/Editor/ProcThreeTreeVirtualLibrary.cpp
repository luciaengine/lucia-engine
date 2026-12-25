#include "ProcThreeTreeVirtualLibrary.h"

#include "Core/Engine.h"
#include "Editor/Registries/EditorPanelRegistry.h"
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
#include "UndoRedo/UndoRedoService.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace GameEngine::ProcThreeTreeEditor
{
namespace
{

std::string ToLowerCopy(std::string_view text)
{
    std::string out;
    out.reserve(text.size());
    for (char c : text)
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

bool MatchesSearch(std::string_view hay, std::string_view needleLower)
{
    if (needleLower.empty())
        return true;
    return ToLowerCopy(hay).find(needleLower) != std::string::npos;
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
    if (folder == "species/tree") return "tree";
    if (folder == "species/shrub") return "shrub";
    if (folder == "species/flower") return "flower";
    if (folder == "species/fern") return "fern";
    if (folder == "species/fungi") return "fungi";
    if (folder == "rocks/rock") return "rock";
    if (folder == "rocks/nature") return "nature";
    return {};
}

void SpawnSpeciesInActiveWorld(const std::string& species)
{
    ActiveSelectionSnapshot sel = GetLastActiveSelection();
    if (!sel.World)
    {
        Logger::Log::Warning("Preset Library: no active world to spawn '{}'.", species);
        return;
    }
    std::string recipeJson;
    std::string err;
    if (!ProcThreeTree::ProcThreeTreeRuntime::Get().GetRecipeDefaults(species, "{}", recipeJson, err))
        recipeJson = "{\"species\":\"" + species + "\",\"seed\":334}";

    auto cmd = std::make_unique<CreateProcThreeTreeCommand>(
        sel.World, ECS::EntityHandle{}, 0, species, recipeJson, EntityMutationCallbacks{});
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

} // namespace

ProcThreeTreeVirtualLibrary::ProcThreeTreeVirtualLibrary() = default;

ProcThreeTreeVirtualLibrary::~ProcThreeTreeVirtualLibrary()
{
    Shutdown();
}

void ProcThreeTreeVirtualLibrary::Shutdown()
{
    std::thread toJoin;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_Stop = true;
        m_Queue.clear();
        toJoin = std::move(m_Worker);
    }
    m_Cv.notify_all();
    if (toJoin.joinable())
        toJoin.join();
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
    if (m_Worker.joinable() || m_Stop)
        return;
    m_Worker = std::thread([this]() {
        for (;;)
        {
            WorkItem item{};
            {
                std::unique_lock<std::mutex> lk(m_Mutex);
                m_Cv.wait(lk, [this]() { return m_Stop || !m_Queue.empty(); });
                if (m_Stop)
                    return;
                item = std::move(m_Queue.front());
                m_Queue.pop_front();
            }

            if (item.Type == WorkItem::Kind::Thumbnail)
            {
                std::filesystem::path thumbPath;
                bool ok = false;
                if (item.CatalogId >= 0)
                    ok = ProcThreeTreeAssetExporter::EnsureSpeciesThumbnail(item.CatalogId, thumbPath);
                else if (!item.Name.empty())
                    ok = ProcThreeTreeAssetExporter::EnsureMatsynthThumbnail(item.Name, item.Seed, thumbPath);
                if (ok && item.OnReady)
                    item.OnReady(thumbPath);
            }
            else if (item.Type == WorkItem::Kind::PreviewMaterial)
            {
                if (item.PreviewSeq != m_PreviewSeq.load(std::memory_order_acquire))
                    continue;
                std::filesystem::path matPath;
                if (ProcThreeTreeAssetExporter::EnsureMatsynthPreviewMaterial(
                        item.Name, item.Size, item.Seed, matPath))
                {
                    if (item.PreviewSeq == m_PreviewSeq.load(std::memory_order_acquire))
                    {
                        EnsurePreviewSourceRegistered();
                        Editor::EditorSceneCommands::Get().RegisterImportedAssets({matPath});
                        if (item.OnReady)
                            item.OnReady(matPath);
                    }
                }
            }
            else if (item.Type == WorkItem::Kind::PreviewSpecies)
            {
                if (item.PreviewSeq != m_PreviewSeq.load(std::memory_order_acquire))
                    continue;
                std::string recipeJson;
                std::string err;
                if (!ProcThreeTree::ProcThreeTreeRuntime::Get().GetRecipeDefaults(
                        item.Name, "{}", recipeJson, err))
                    continue;
                std::filesystem::path glbPath;
                if (ProcThreeTreeAssetExporter::EnsurePresetPreviewGlb(
                        item.Name, {}, recipeJson, glbPath))
                {
                    if (item.PreviewSeq == m_PreviewSeq.load(std::memory_order_acquire))
                    {
                        EnsurePreviewSourceRegistered();
                        Editor::EditorSceneCommands::Get().RegisterImportedAssets({glbPath});
                        if (item.OnReady)
                            item.OnReady(glbPath);
                    }
                }
            }
        }
    });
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
            m_Queue.erase(
                std::remove_if(m_Queue.begin(), m_Queue.end(),
                               [](const WorkItem& w) { return w.Type != WorkItem::Kind::Thumbnail; }),
                m_Queue.end());
            m_Queue.push_front(std::move(item));
        }
        else
        {
            if (m_Queue.size() > 256)
                return;
            m_Queue.push_back(std::move(item));
        }
    }
    m_Cv.notify_one();
}

std::vector<Editor::VirtualLibraryFolder> ProcThreeTreeVirtualLibrary::GetFolders() const
{
    Editor::VirtualLibraryFolder materials{"materials", "Materials", {
        {"materials/core", "Core", {}},
        {"materials/bark", "Bark", {}},
        {"materials/rock", "Rock & Cliff", {}},
        {"materials/ground", "Ground & Litter", {}},
        {"materials/masonry", "Masonry & Paving", {}},
    }};
    Editor::VirtualLibraryFolder species{"species", "Trees & Plants", {
        {"species/tree", "Trees", {}},
        {"species/shrub", "Shrubs", {}},
        {"species/flower", "Flowers & Herbs", {}},
        {"species/fern", "Ferns & Grasses", {}},
        {"species/fungi", "Fungi", {}},
    }};
    Editor::VirtualLibraryFolder rocks{"rocks", "Rocks & Nature", {
        {"rocks/rock", "Rocks", {}},
        {"rocks/nature", "Nature & Minerals", {}},
    }};
    return {std::move(materials), std::move(species), std::move(rocks)};
}

std::vector<Editor::VirtualLibraryItem> ProcThreeTreeVirtualLibrary::ListItems(
    std::string_view folderPath,
    std::string_view searchQuery) const
{
    const std::string needle = ToLowerCopy(searchQuery);
    std::vector<Editor::VirtualLibraryItem> out;

    if (folderPath.empty())
    {
        if (needle.empty())
        {
            out.push_back({"presetlib://materials", "Materials", "Folder", {}, true});
            out.push_back({"presetlib://species", "Trees & Plants", "Folder", {}, true});
            out.push_back({"presetlib://rocks", "Rocks & Nature", "Folder", {}, true});
            return out;
        }
        // Global search across materials and species when typing at root.
    }
    else if (folderPath == "materials" && needle.empty())
    {
        out.push_back({"presetlib://materials/core", "Core", "Folder", {}, true});
        out.push_back({"presetlib://materials/bark", "Bark", "Folder", {}, true});
        out.push_back({"presetlib://materials/rock", "Rock & Cliff", "Folder", {}, true});
        out.push_back({"presetlib://materials/ground", "Ground & Litter", "Folder", {}, true});
        out.push_back({"presetlib://materials/masonry", "Masonry & Paving", "Folder", {}, true});
        return out;
    }
    else if (folderPath == "species" && needle.empty())
    {
        out.push_back({"presetlib://species/tree", "Trees", "Folder", {}, true});
        out.push_back({"presetlib://species/shrub", "Shrubs", "Folder", {}, true});
        out.push_back({"presetlib://species/flower", "Flowers & Herbs", "Folder", {}, true});
        out.push_back({"presetlib://species/fern", "Ferns & Grasses", "Folder", {}, true});
        out.push_back({"presetlib://species/fungi", "Fungi", "Folder", {}, true});
        return out;
    }
    else if (folderPath == "rocks" && needle.empty())
    {
        out.push_back({"presetlib://rocks/rock", "Rocks", "Folder", {}, true});
        out.push_back({"presetlib://rocks/nature", "Nature & Minerals", "Folder", {}, true});
        return out;
    }

    const bool wantMaterials = folderPath.empty() || StartsWith(folderPath, "materials");
    const bool wantSpecies = folderPath.empty() || StartsWith(folderPath, "species") || StartsWith(folderPath, "rocks");

    if (wantMaterials)
    {
        std::string catFilter;
        if (StartsWith(folderPath, "materials/"))
            catFilter = std::string(folderPath.substr(std::string_view("materials/").size()));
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
            out.push_back({
                "presetlib://materials/item/" + preset.Name,
                preset.DisplayName,
                "PBR Material",
                std::move(cached),
                false,
            });
        }
    }

    if (wantSpecies)
    {
        ProcThreeTree::CatalogFilterQuery q{};
        q.Kind = KindFilterForFolder(folderPath);
        q.Search = std::string(searchQuery);
        q.Limit = 250u;
        ProcThreeTree::CatalogFilterResult res{};
        std::string err;
        if (ProcThreeTree::ProcThreeTreeRuntime::Get().FilterCatalog(q, res, err))
        {
            for (const auto& item : res.Items)
            {
                std::filesystem::path cached = ProcThreeTreeAssetExporter::ResolveSpeciesThumbPath(item.Id);
                if (!FileExistsNonEmpty(cached))
                    cached.clear();
                out.push_back({
                    "presetlib://species/item/" + std::to_string(item.Id) + ":" + item.Name,
                    item.Name,
                    item.Kind.empty() ? "Preset" : item.Kind,
                    std::move(cached),
                    false,
                });
            }
        }
    }

    return out;
}

void ProcThreeTreeVirtualLibrary::RequestThumbnailAsync(
    std::string_view virtualUri,
    std::function<void(const std::filesystem::path& thumbPath)> onReady) const
{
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

void ProcThreeTreeVirtualLibrary::OnSelectItem(
    std::string_view virtualUri,
    std::function<void(const std::filesystem::path& previewPath)> onPreviewReady)
{
    std::string matName;
    if (ParseMaterialUri(virtualUri, matName))
    {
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
        SpawnSpeciesInActiveWorld(species);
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
        const std::filesystem::path thumb = ProcThreeTreeAssetExporter::ResolveMatsynthThumbPath(matName, 1u);
        if (FileExistsNonEmpty(thumb))
            out.GhostThumbnailEngineName = "file:" + thumb.string();
        return out;
    }

    ProcThreeTreeLibraryDragPayload payload{};
    for (const auto& uri : virtualUris)
    {
        std::string species;
        int32_t catalogId = -1;
        if (ParseSpeciesUri(uri, species, catalogId))
        {
            if (payload.Species.empty())
            {
                payload.Species = species;
                payload.CatalogId = catalogId;
            }
            payload.SpeciesList.push_back(std::move(species));
        }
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
    if (firstCatalogId >= 0)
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
    std::vector<Editor::VirtualLibraryContextAction> actions;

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
        actions.push_back({"Bake Material (512px)", false, makeBake(512u)});
        actions.push_back({"Bake Material (1024px)", false, makeBake(1024u)});
        actions.push_back({"Bake Material (2048px)", false, makeBake(2048u)});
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
        actions.push_back({"Spawn in Scene", false, [species]() {
            SpawnSpeciesInActiveWorld(species);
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
