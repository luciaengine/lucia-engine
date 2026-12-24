#include "Terrain/TerrainGrass/TerrainGrassRecipeRow.h"

#include "Assets/AssetManager.h"
#include "Components/Terrain/TerrainGrass.h"
#include "Core/ApplicationPaths.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "EditorChangeNotifications.h"
#include "Inspectors/InspectorComponent/InspectorComponentRowHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Logger/Logger.h"
#include "Platform/Clipboard.h"
#include "Platform/Shell.h"
#include "TerrainGrass/TerrainGrassRecipe.h"
#include "Types/FlatMap.h"
#include "Types/FlatSet.h"
#include "Types/Fnv1a.h"
#include "UI/Controls/Dropdown.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace GameEngine
{
namespace
{

struct CompareSnapshot
{
    Components::TerrainGrass Before{};
    Components::TerrainGrass After{};
    bool ShowingBefore = false;
};

FlatMap<uint64_t, CompareSnapshot>& CompareSnapshots()
{
    static FlatMap<uint64_t, CompareSnapshot> s_Snapshots;
    return s_Snapshots;
}

uint64_t MakeCompareKey(const ECS::World* world, ECS::EntityHandle entity)
{
    const uint64_t wId = world ? world->GetWorldId() : 0u;
    return Hashing::HashCombine(Hashing::SplitMix64(wId), Hashing::SplitMix64(entity.Bits()));
}

constexpr const char* kRecipeTooltip =
    "Load, save, copy, paste, or A/B compare reusable procedural .grass recipes in one undo step.";
constexpr const char* kQuickPickTooltip =
    "Quick-pick a discovered .grass procedural recipe from Foliage/ or Examples/Foliage/ in one undo step.";

std::vector<std::filesystem::path> DefaultGrassRecipeSearchDirs()
{
    std::vector<std::filesystem::path> dirs;
    std::error_code ec;
    auto appendIfDir = [&dirs, &ec](const std::filesystem::path& candidate)
    {
        if (!candidate.empty() && std::filesystem::is_directory(candidate, ec))
            dirs.push_back(candidate);
    };

    auto& engine = EngineCore::GetInstance();
    if (engine.IsInitialized())
    {
        const std::filesystem::path projectRoot = engine.GetResolvedAssetRoot();
        appendIfDir(projectRoot / "Foliage");
        appendIfDir(projectRoot / "Examples" / "Foliage");
    }

    const std::filesystem::path installAssets = ApplicationPaths::GetInstallAssetsRoot();
    appendIfDir(installAssets / "Examples" / "Foliage");
    return dirs;
}

std::filesystem::path DefaultGrassRecipeDirectory()
{
    const auto dirs = DefaultGrassRecipeSearchDirs();
    if (!dirs.empty())
        return dirs.front();

    std::error_code ec;
    auto& engine = EngineCore::GetInstance();
    if (engine.IsInitialized())
    {
        const std::filesystem::path projectRoot = engine.GetResolvedAssetRoot();
        if (!projectRoot.empty() && std::filesystem::is_directory(projectRoot, ec))
            return projectRoot;
    }

    const std::filesystem::path installAssets = ApplicationPaths::GetInstallAssetsRoot();
    if (!installAssets.empty() && std::filesystem::is_directory(installAssets, ec))
        return installAssets;
    return {};
}

std::vector<TerrainGrass::GrassRecipeInfo> DiscoverGrassRecipes(const std::vector<std::filesystem::path>& customDirs)
{
    const std::vector<std::filesystem::path> dirs =
        customDirs.empty() ? DefaultGrassRecipeSearchDirs() : customDirs;
    std::vector<TerrainGrass::GrassRecipeInfo> discovered;
    FlatSet<std::string> seenPaths;
    std::error_code ec;
    for (const std::filesystem::path& dir : dirs)
    {
        for (auto& info : TerrainGrass::ListTerrainGrassRecipes(dir))
        {
            std::filesystem::path canonical = std::filesystem::weakly_canonical(info.Path, ec);
            if (ec || canonical.empty())
                canonical = info.Path.lexically_normal();
            if (seenPaths.Insert(canonical.generic_string()))
            {
                info.Path = canonical;
                discovered.push_back(std::move(info));
            }
        }
    }
    std::sort(discovered.begin(), discovered.end(),
              [](const TerrainGrass::GrassRecipeInfo& a, const TerrainGrass::GrassRecipeInfo& b)
              { return a.Name < b.Name; });
    return discovered;
}

bool ApplyGrassRecipeFromPath(const std::filesystem::path& path,
                              ECS::World* world,
                              ECS::EntityHandle terrain,
                              Editor::EditorChangeNotifications* notifications,
                              Editor::UndoRedoService* undo,
                              const std::function<void()>& requestRefresh)
{
    if (!world || !terrain.IsValid() || !world->IsValid(terrain) || path.empty())
        return false;

    Components::TerrainGrass loaded{};
    if (const auto* existing = world->GetComponent<Components::TerrainGrass>(terrain))
        loaded = *existing;

    TerrainGrass::GrassRecipeMetadata meta{};
    std::string error;
    if (!TerrainGrass::LoadTerrainGrassRecipeFile(path, loaded, &meta, &error))
    {
        Logger::Log::Error("TerrainGrass: failed to load recipe '{}': {}", path.string(), error);
        return false;
    }

    const std::string label = meta.Name.empty() ? path.stem().string() : meta.Name;
    InspectorDrag::CommitComponentWithUndo<Components::TerrainGrass>(
        world, terrain, notifications, undo, "Load grass recipe: " + label,
        [&loaded](Components::TerrainGrass& grass) { grass = loaded; });
    if (requestRefresh)
        requestRefresh();
    return true;
}

std::filesystem::path NormalizeGrassSavePath(std::filesystem::path path)
{
    if (!path.empty() && !path.has_extension())
        path.replace_extension(".grass");
    return path;
}

struct ShippedGrassRecipeOption
{
    const char* Name;
    const char* PictureClass;
    const char* FallbackDescription;
};

constexpr ShippedGrassRecipeOption kShippedGrassRecipeOptions[] = {
    {"AlpineMeadow", "option-picture--grass-recipe-alpine-meadow",
     "Dense sunlit sub-alpine meadow grass with strong blade-to-blade hue variety."},
    {"CoastalStormGrass", "option-picture--grass-recipe-coastal-storm",
     "Tall wind-swept coastal grass with deep olive tones and strong flutter."},
    {"FrostveilTundra", "option-picture--grass-recipe-frostveil-tundra",
     "Low, wind-pressed pale silver-sage tundra tufts suited to cold alpine plateaus."},
    {"HighlandReed", "option-picture--grass-recipe-highland-reed",
     "Tall, wiry upland reeds with softly blunted ribbon tips and golden-olive highlights."},
    {"HillsideTufts", "option-picture--grass-recipe-hillside-tufts",
     "Tightly gathered tussocks with wide fanning arcs and deep valleys between clumps."},
    {"WornTrailside", "option-picture--grass-recipe-worn-trailside",
     "Thin, sparse, sun-baked dry grass gathered along worn dirt edges."},
};

const ShippedGrassRecipeOption* FindShippedRecipeOption(std::string_view recipeName)
{
    for (const ShippedGrassRecipeOption& entry : kShippedGrassRecipeOptions)
    {
        if (recipeName == entry.Name)
            return &entry;
    }
    return nullptr;
}

const char* RecipePictureClass(std::string_view recipeName, std::string_view basePreset)
{
    if (const ShippedGrassRecipeOption* shipped = FindShippedRecipeOption(recipeName))
        return shipped->PictureClass;
    if (basePreset == "Lawn")
        return "option-picture--grass-lawn";
    if (basePreset == "Steppe")
        return "option-picture--grass-steppe";
    if (basePreset == "Stylized")
        return "option-picture--grass-stylized";
    return "option-picture--grass-meadow";
}

class GrassRecipeDropdown final : public Dropdown
{
  public:
    GrassRecipeDropdown(const std::vector<TerrainGrass::GrassRecipeInfo>& recipes,
                        ECS::World* world,
                        ECS::EntityHandle terrain,
                        Editor::EditorChangeNotifications* notifications,
                        Editor::UndoRedoService* undo,
                        std::function<void()> requestRefresh)
    {
        std::vector<Option> options;
        options.reserve(recipes.size());
        for (const auto& info : recipes)
        {
            Components::TerrainGrass scratch{};
            TerrainGrass::GrassRecipeMetadata meta{};
            (void)TerrainGrass::LoadTerrainGrassRecipeFile(info.Path, scratch, &meta);
            const ShippedGrassRecipeOption* shipped = FindShippedRecipeOption(info.Name);
            const char* pictureClass = RecipePictureClass(info.Name, meta.BasePreset);
            std::string description = !meta.Description.empty()
                                          ? meta.Description
                                          : (shipped ? shipped->FallbackDescription : "Custom procedural grass recipe.");
            options.push_back(Option{info.Path.string(), info.Name, {}, {}, pictureClass, std::move(description)});
        }

        AddClass("inspector-dropdown");
        SetNoSelectionText("Choose recipe...");
        SetOptions(options);
        SetSelectedIndexWithoutNotify(-1);
        SetOnValueChanged(
            [this, world, terrain, notifications, undo, refresh = std::move(requestRefresh)](const std::string& pathStr)
            {
                if (pathStr.empty())
                    return;
                ApplyGrassRecipeFromPath(std::filesystem::path(pathStr), world, terrain, notifications, undo, refresh);
                SetSelectedIndexWithoutNotify(-1);
            });
    }
};

} // namespace

void AddTerrainGrassRecipeRow(UIElement* parent,
                              ECS::World* world,
                              ECS::EntityHandle terrain,
                              Editor::EditorChangeNotifications* notifications,
                              Editor::UndoRedoService* undo,
                              std::function<void()> requestRefresh,
                              GrassRecipeDialogs dialogs)
{
    if (!parent)
        return;

    const std::vector<TerrainGrass::GrassRecipeInfo> recipes = DiscoverGrassRecipes(dialogs.SearchDirs);
    if (!recipes.empty())
    {
        InspectorUI::AddFieldRow(
            parent, "Grass Recipe",
            std::make_unique<GrassRecipeDropdown>(recipes, world, terrain, notifications, undo, requestRefresh),
            kQuickPickTooltip);
    }

    const bool customSelect = static_cast<bool>(dialogs.SelectFile);
    std::vector<InspectorUI::ActionButtonSpec> buttons;
    buttons.push_back(InspectorUI::ActionButtonSpec{
        "Load Recipe...",
        "Load a procedural .grass recipe file and apply its look dials in one undo step.",
        [world, terrain, notifications, undo, requestRefresh, selectFn = std::move(dialogs.SelectFile), customSelect]()
        {
            if (!world || !terrain.IsValid() || !world->IsValid(terrain))
                return;
            const std::filesystem::path initialDir = DefaultGrassRecipeDirectory();
            const std::filesystem::path picked =
                selectFn ? selectFn(initialDir) : Platform::SelectFile(initialDir, "Grass Recipe", "*.grass");
            if (picked.empty())
                return;

            ApplyGrassRecipeFromPath(picked, world, terrain, notifications, undo, requestRefresh);
            if (!customSelect)
                Platform::ReleaseTransientFiles({picked});
        }});
    buttons.push_back(InspectorUI::ActionButtonSpec{
        "Save Recipe...",
        "Save current grass dials as a reusable .grass recipe file.",
        [world, terrain, saveFn = std::move(dialogs.SaveFile)]()
        {
            if (!world || !terrain.IsValid() || !world->IsValid(terrain))
                return;
            const auto* grass = world->GetComponent<Components::TerrainGrass>(terrain);
            if (!grass)
                return;

            const std::filesystem::path initialDir = DefaultGrassRecipeDirectory();
            std::filesystem::path target =
                saveFn ? saveFn(initialDir) : Platform::SaveFile(initialDir, "Grass Recipe", "*.grass");
            if (target.empty())
                return;

            target = NormalizeGrassSavePath(std::move(target));
            TerrainGrass::GrassRecipeMetadata meta{};
            meta.Name = target.stem().string();
            const std::string content = TerrainGrass::SerializeTerrainGrassRecipe(*grass, meta);

            std::error_code ec;
            if (target.has_parent_path())
                std::filesystem::create_directories(target.parent_path(), ec);
            std::ofstream out(target, std::ios::binary);
            if (!out)
            {
                Logger::Log::Error("TerrainGrass: failed to write recipe '{}'", target.string());
                return;
            }
            out.write(content.data(), static_cast<std::streamsize>(content.size()));
        }});

    InspectorUI::AddActionButtonRow(parent, "Recipe", std::move(buttons), kRecipeTooltip);

    const uint64_t compareKey = MakeCompareKey(world, terrain);
    if (world && terrain.IsValid() && world->IsValid(terrain))
    {
        if (const auto* current = world->GetComponent<Components::TerrainGrass>(terrain))
        {
            auto& snapshots = CompareSnapshots();
            if (!snapshots.Find(compareKey))
            {
                CompareSnapshot snap{};
                snap.Before = *current;
                snap.After = *current;
                snap.ShowingBefore = false;
                snapshots.InsertOrAssign(compareKey, snap);
            }
        }
    }

    const CompareSnapshot* initialSnap = CompareSnapshots().Find(compareKey);
    const bool showingBefore = initialSnap && initialSnap->ShowingBefore;

    std::vector<InspectorUI::ActionButtonSpec> utilButtons;
    utilButtons.push_back(InspectorUI::ActionButtonSpec{
        "Copy Recipe",
        "Copy current grass dials as JSON .grass recipe text to the clipboard.",
        [world, terrain, setClipboard = dialogs.SetClipboard]()
        {
            if (!world || !terrain.IsValid() || !world->IsValid(terrain))
                return;
            const auto* grass = world->GetComponent<Components::TerrainGrass>(terrain);
            if (!grass)
                return;
            const std::string text = TerrainGrass::SerializeTerrainGrassRecipe(*grass);
            if (setClipboard)
                setClipboard(text);
            else
                Platform::SetClipboardText(text.c_str());
        }});
    utilButtons.push_back(InspectorUI::ActionButtonSpec{
        "Paste Recipe",
        "Parse a .grass recipe (JSON or key = value) from the clipboard and apply it in one undo step.",
        [world, terrain, notifications, undo, requestRefresh, getClipboard = dialogs.GetClipboard]()
        {
            if (!world || !terrain.IsValid() || !world->IsValid(terrain))
                return;
            const std::string text = getClipboard ? getClipboard() : Platform::GetClipboardText();
            if (text.empty())
                return;
            Components::TerrainGrass loaded{};
            if (const auto* existing = world->GetComponent<Components::TerrainGrass>(terrain))
                loaded = *existing;
            std::string error;
            if (!TerrainGrass::ParseTerrainGrassRecipe(text, loaded, nullptr, &error))
            {
                Logger::Log::Error("TerrainGrass: failed to paste recipe from clipboard: {}", error);
                return;
            }
            InspectorDrag::CommitComponentWithUndo<Components::TerrainGrass>(
                world, terrain, notifications, undo, "Paste grass recipe",
                [&loaded](Components::TerrainGrass& grass) { grass = loaded; });
            if (requestRefresh)
                requestRefresh();
        }});
    utilButtons.push_back(InspectorUI::ActionButtonSpec{
        showingBefore ? "Show After" : "Show Before",
        "Toggle between the starting grass look and your edited dials for quick A/B comparison.",
        [world, terrain, notifications, undo, requestRefresh, compareKey]()
        {
            if (!world || !terrain.IsValid() || !world->IsValid(terrain))
                return;
            const auto* current = world->GetComponent<Components::TerrainGrass>(terrain);
            if (!current)
                return;
            auto& snapshots = CompareSnapshots();
            CompareSnapshot* snap = snapshots.Find(compareKey);
            if (!snap)
                return;
            Components::TerrainGrass target{};
            if (!snap->ShowingBefore)
            {
                snap->After = *current;
                snap->ShowingBefore = true;
                target = snap->Before;
            }
            else
            {
                snap->ShowingBefore = false;
                target = snap->After;
            }
            InspectorDrag::CommitComponentWithUndo<Components::TerrainGrass>(
                world, terrain, notifications, undo, snap->ShowingBefore ? "Compare grass: before" : "Compare grass: after",
                [&target](Components::TerrainGrass& grass) { grass = target; });
            if (requestRefresh)
                requestRefresh();
        }});

    InspectorUI::AddActionButtonRow(parent, "Share", std::move(utilButtons), kRecipeTooltip);
}

} // namespace GameEngine
