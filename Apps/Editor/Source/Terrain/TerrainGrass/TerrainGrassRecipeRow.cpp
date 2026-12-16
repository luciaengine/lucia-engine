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
#include "Platform/Shell.h"
#include "TerrainGrass/TerrainGrassRecipe.h"
#include "UI/Controls/Button.h"
#include "UI/UIElement.h"

#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <system_error>
#include <utility>

namespace GameEngine
{
namespace
{

constexpr const char* kRecipeTooltip =
    "Load or save reusable procedural .grass recipe files (JSON or key = value) in one undo step.";

std::filesystem::path DefaultGrassRecipeDirectory()
{
    std::error_code ec;
    auto firstExisting = [&ec](const std::filesystem::path& candidate) -> std::filesystem::path
    {
        if (!candidate.empty() && std::filesystem::is_directory(candidate, ec))
            return candidate;
        return {};
    };

    auto& engine = EngineCore::GetInstance();
    if (engine.IsInitialized())
    {
        const std::filesystem::path projectRoot = engine.GetResolvedAssetRoot();
        if (auto dir = firstExisting(projectRoot / "Foliage"); !dir.empty())
            return dir;
        if (auto dir = firstExisting(projectRoot / "Examples" / "Foliage"); !dir.empty())
            return dir;
        if (auto dir = firstExisting(projectRoot); !dir.empty())
            return dir;
    }

    const std::filesystem::path installAssets = ApplicationPaths::GetInstallAssetsRoot();
    if (auto dir = firstExisting(installAssets / "Examples" / "Foliage"); !dir.empty())
        return dir;
    return firstExisting(installAssets);
}

std::filesystem::path NormalizeGrassSavePath(std::filesystem::path path)
{
    if (!path.empty() && !path.has_extension())
        path.replace_extension(".grass");
    return path;
}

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

    auto container = std::make_unique<UIElement>();
    container->AddClass("inspector-row");

    const bool customSelect = static_cast<bool>(dialogs.SelectFile);
    auto loadButton = std::make_unique<Button>();
    loadButton->AddClass("small");
    loadButton->AddClass("secondary");
    loadButton->SetText("Load Recipe...");
    loadButton->SetTooltip("Load a procedural .grass recipe file and apply its look dials in one undo step.");
    loadButton->RegisterEventHandler(kEventButtonClick,
                                     [world, terrain, notifications, undo, requestRefresh,
                                      selectFn = std::move(dialogs.SelectFile), customSelect](UIEvent&)
                                     {
                                         if (!world || !terrain.IsValid() || !world->IsValid(terrain))
                                             return;
                                         const std::filesystem::path initialDir = DefaultGrassRecipeDirectory();
                                         const std::filesystem::path picked =
                                             selectFn
                                                 ? selectFn(initialDir)
                                                 : Platform::SelectFile(initialDir, "Grass Recipe", "*.grass");
                                         if (picked.empty())
                                             return;

                                         Components::TerrainGrass loaded{};
                                         if (const auto* existing = world->GetComponent<Components::TerrainGrass>(terrain))
                                             loaded = *existing;
                                         TerrainGrass::GrassRecipeMetadata meta{};
                                         std::string error;
                                         const bool ok =
                                             TerrainGrass::LoadTerrainGrassRecipeFile(picked, loaded, &meta, &error);
                                         if (!customSelect)
                                             Platform::ReleaseTransientFiles({picked});
                                         if (!ok)
                                         {
                                             Logger::Log::Error("TerrainGrass: failed to load recipe '{}': {}",
                                                                picked.string(), error);
                                             return;
                                         }

                                         const std::string label =
                                             meta.Name.empty() ? picked.stem().string() : meta.Name;
                                         InspectorDrag::CommitComponentWithUndo<Components::TerrainGrass>(
                                             world, terrain, notifications, undo, "Load grass recipe: " + label,
                                             [&loaded](Components::TerrainGrass& grass) { grass = loaded; });
                                         if (requestRefresh)
                                             requestRefresh();
                                     });
    container->AddChild(std::move(loadButton));

    auto saveButton = std::make_unique<Button>();
    saveButton->AddClass("small");
    saveButton->AddClass("secondary");
    saveButton->SetText("Save Recipe...");
    saveButton->SetTooltip("Save current grass dials as a reusable .grass recipe file.");
    saveButton->RegisterEventHandler(kEventButtonClick,
                                     [world, terrain, saveFn = std::move(dialogs.SaveFile)](UIEvent&)
                                     {
                                         if (!world || !terrain.IsValid() || !world->IsValid(terrain))
                                             return;
                                         const auto* grass = world->GetComponent<Components::TerrainGrass>(terrain);
                                         if (!grass)
                                             return;

                                         const std::filesystem::path initialDir = DefaultGrassRecipeDirectory();
                                         std::filesystem::path target =
                                             saveFn ? saveFn(initialDir)
                                                    : Platform::SaveFile(initialDir, "Grass Recipe", "*.grass");
                                         if (target.empty())
                                             return;

                                         target = NormalizeGrassSavePath(std::move(target));
                                         TerrainGrass::GrassRecipeMetadata meta{};
                                         meta.Name = target.stem().string();
                                         const std::string content =
                                             TerrainGrass::SerializeTerrainGrassRecipe(*grass, meta);

                                         std::error_code ec;
                                         if (target.has_parent_path())
                                             std::filesystem::create_directories(target.parent_path(), ec);
                                         std::ofstream out(target, std::ios::binary);
                                         if (!out)
                                         {
                                             Logger::Log::Error("TerrainGrass: failed to write recipe '{}'",
                                                                target.string());
                                             return;
                                         }
                                         out.write(content.data(), static_cast<std::streamsize>(content.size()));
                                     });
    container->AddChild(std::move(saveButton));

    InspectorUI::AddFieldRow(parent, "Recipe", std::move(container), kRecipeTooltip);
}

} // namespace GameEngine
