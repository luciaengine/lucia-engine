#include "IslandPresetStroke.h"

#include "Components/GameplayTags.h"
#include "Components/Hierarchy.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Editor/Registries/EditorAssetsVirtualLibraryRegistry.h"
#include "InspectorRegistry.h"
#include "ProcThreeTreeComponent.h"
#include "ProcThreeTreeDragPayload.h"
#include "ProcThreeTreeSceneSchema.h"
#include "Scene/SceneSchemaRegistry.h"
#include "SceneView/SceneViewport/SceneViewportDropRegistry.h"
#include "Stylized/Vegetation.h"
#include "UndoRedo/EntityHistoryFactory.h"
#include "UndoRedo/UndoRedoService.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace GameEngine::Shadeland
{
namespace
{
using Payload = ProcThreeTreeEditor::ProcThreeTreeLibraryDragPayload;
using Plant = Components::ProcThreeTree;

// Supply a saved item without mounting a project. The viewport acceptor,
// recipe store, scene schema and entity history are the editor's own.
class TestLibrary final : public Editor::IEditorAssetsVirtualLibrary
{
public:
    std::string Recipe;
    std::string GetId() const override { return "preset_library"; }
    std::string GetLabel() const override { return "Presets"; }
    std::string GetScheme() const override { return "presetlib://"; }
    std::vector<Editor::VirtualLibraryFolder> GetFolders() const override
    {
        return {{"stylized", "Stylized vegetation", {{"stylized/saved", "Saved", {}}}}};
    }
    std::vector<Editor::VirtualLibraryItem> ListItems(std::string_view folder, std::string_view) const override
    {
        if (folder != "stylized/saved")
            return {};
        return {{"presetlib://stylized/saved/example", "Blue rock", "Stylized rock", {}, {}, "rock saved Painted"}};
    }
    bool TryGetItem(std::string_view uri, Editor::VirtualLibraryItem& item) const override
    {
        item = ListItems("stylized/saved", {}).front();
        return item.VirtualUri == uri;
    }
    UI::Interaction::DragPayload BuildDragPayload(const std::vector<std::string>& uris) override
    {
        Editor::VirtualLibraryItem item;
        if (uris.size() != 1 || !TryGetItem(uris.front(), item))
            return {};
        Payload payload;
        payload.SpeciesList.push_back(item.Label);
        payload.Recipes.push_back(Recipe);
        return UI::Interaction::DragPayload::Create(std::move(payload));
    }
};

struct ResetRegistries
{
    ~ResetRegistries()
    {
        Editor::EditorSceneCommands::Get().SetEntityHistoryFactory({});
        Editor::EditorSceneCommands::Get().SetWorldStructureChangedHandler({});
        Editor::EditorAssetsVirtualLibraryRegistry::Get().UnregisterLibrary("preset_library");
        Editor::SceneViewportDropRegistry::Get().Unregister(UI::Interaction::GetPayloadTypeId<Payload>());
    }
};

TEST(ShadelandPresets, PaintAndEraseKeepTheSceneRecipeAndUndoEachDragAsOneStep)
{
    ResetRegistries reset;
    ProcThreeTree::RegisterProcThreeTreeSceneSchemas();
    auto library = std::make_shared<TestLibrary>();
    auto json = nlohmann::json::parse(ProcThreeTree::VegetationRecipe(ProcThreeTree::SpecimenIndex(7, 9)));
    json["style"] = {{"name", "sample.png"}, {"palette", {0x4abdef, 0x275989}}, {"contrast", 0.6}, {"detail", 0.4}};
    json["output"] = "painted";
    library->Recipe = json.dump();
    Editor::EditorAssetsVirtualLibraryRegistry::Get().RegisterLibrary(library);
    Editor::SceneViewportDropAcceptor acceptor;
    acceptor.PerformDrop = &ProcThreeTreeEditor::PerformDropLibrarySpecies;
    Editor::SceneViewportDropRegistry::Get().Register(UI::Interaction::GetPayloadTypeId<Payload>(), acceptor);
    Editor::EditorSceneCommands::Get().SetEntityHistoryFactory(Editor::MakeEntityHistory);
    Editor::EditorSceneCommands::Get().SetWorldStructureChangedHandler([](ECS::World*) {});
    ECS::World world;
    Editor::UndoRedoService undo;
    InspectorContext context{};
    context.World = &world;
    context.Entity = world.CreateEntity();
    context.Undo = &undo;
    world.AddComponentImmediate(context.Entity, Components::ShadelandIsland{});
    const auto presets = LibraryPresets();
    ASSERT_EQ(presets.size(), 1u);
    IslandPresetStroke stroke;
    stroke.Begin(context, presets.front().Uri);
    const auto saved = library->Recipe;
    library->Recipe.clear();
    stroke.Apply(context, {{2, 3, 5}, 1, 2, 1, false});
    stroke.Apply(context, {{7, 3, 5}, 1, 2, 1, false});
    stroke.Commit(context);
    ECS::EntityHandle first;
    world.Query<ECS::Read<Plant>, ECS::Read<Components::Transform>>().Each(
        [&](ECS::EntityHandle entity, const Plant& plant, const Components::Transform& transform) {
            EXPECT_EQ(ProcThreeTree::GetRecipeJson(plant), saved);
            EXPECT_DOUBLE_EQ(transform.Position.Y, 3);
            EXPECT_DOUBLE_EQ(transform.Position.Z, 5);
            EXPECT_FLOAT_EQ(transform.GetScale().x, 2);
            if (transform.Position.X == 2)
                first = entity;
        });
    ASSERT_TRUE(world.IsValid(first));
    ASSERT_NE(world.GetComponent<Components::Parent>(first), nullptr);
    EXPECT_EQ(world.GetComponent<Components::Parent>(first)->Entity, context.Entity);
    const auto count = [&] { return world.Query<ECS::Read<Plant>>().Count(); };
    EXPECT_EQ(count(), 2u);
    undo.Undo();
    EXPECT_EQ(count(), 0u);
    undo.Redo();
    EXPECT_EQ(count(), 2u);
    ASSERT_TRUE(world.IsValid(first));
    ASSERT_NE(world.GetComponent<Components::GameplayTags>(first), nullptr);
    EXPECT_TRUE(world.GetComponent<Components::GameplayTags>(first)->Contains("Shadeland.Preset", true));
    ASSERT_NE(world.GetComponent<Components::Parent>(first), nullptr);
    EXPECT_EQ(world.GetComponent<Components::Parent>(first)->Entity, context.Entity);

    stroke.Begin(context, {});
    stroke.Apply(context, {{2, 3, 5}, 1, 1, 0, true});
    ASSERT_TRUE(stroke.Changed());
    stroke.Commit(context);
    EXPECT_EQ(count(), 1u);
    EXPECT_FALSE(world.IsValid(first));
    undo.Undo();
    ASSERT_TRUE(world.IsValid(first));
    const auto* schema = Scene::SceneSchemaRegistry::Find("ProcThreeTree");
    ASSERT_NE(schema, nullptr);
    std::vector<std::string> lines;
    schema->Serialize(world, first, Scene::SceneWriteContext::WithoutWorld(), lines);
    constexpr std::string_view prefix = "ProcThreeTree.recipeJson = ";
    ASSERT_FALSE(lines.empty());
    ASSERT_TRUE(lines.front().starts_with(prefix));
    const auto restored = world.CreateEntity();
    std::string error;
    ASSERT_TRUE(schema->ApplyProperty(world, restored, {}, "recipeJson", lines.front().substr(prefix.size()), &error)) << error;
    ASSERT_NE(world.GetComponent<Plant>(restored), nullptr);
    EXPECT_EQ(ProcThreeTree::GetRecipeJson(*world.GetComponent<Plant>(restored)), saved);
    undo.Redo();
    EXPECT_FALSE(world.IsValid(first));
    EXPECT_TRUE(world.IsValid(restored));
}
} // namespace
} // namespace GameEngine::Shadeland
