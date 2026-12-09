#include "Editor/Hierarchy/HierarchyGameplayTags.h"
#include "Editor/Settings/ComponentTag/ComponentTagRename.h"
#include "Components/GameplayTags.h"
#include "UI/Controls/Label.h"
#include <gtest/gtest.h>
#include <fstream>

#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/RenderSorting.h"
#include "Components/Rendering/SkinnedMeshRenderer.h"
#include "Components/Transform.h"
#include "Components/Hierarchy.h"
#include "Editor/Hierarchy/HierarchyLayerControls.h"
#include "InspectorRegistry.h"
#include "Input/KeyCodes.h"
#include "Panels/HierarchyCommandIds.h"
#include "ECS/World.h"
#include "ECS/ECSTemplates.h"
#include "Engine/Rendering/RenderLayerNames.h"
#include "Engine/Rendering/SortingLayers.h"
#include "Inspectors/RenderLayers/RenderLayerField.h"
#include "Rendering/RenderLayerMask.h"
#include "Rendering/Sorting/RenderSortingEditor.h"
#include "Rendering/Sorting/SortingLayerSettings.h"
#include "Editor/Settings/SettingsStore.h"
#include "TestTempDir.h"
#include "Core/Engine.h"
#include "UI/GameplayTagAppearance.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/CollapsibleInfoCard.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/IntField.h"
#include "UI/Controls/SearchDialog.h"
#include "UI/Controls/TextField.h"
#include "UI/UIElement.h"
#include "UI/UIManager.h"
#include "UI/StyleProperties.h"
#include "UndoRedo/UndoRedoService.h"

namespace GameEngine::Editor
{
namespace
{
using Sorting = Components::RenderSorting;

class RenderSortingEditorTests : public ::testing::Test
{
protected:
    ECS::World World;
    UndoRedoService Undo;
    std::filesystem::path ProjectRoot;

    void SetUp() override
    {
        ProjectRoot = TestUtils::MakeUniqueTempDirectory("RenderSortingEditorTests");
        std::filesystem::create_directories(ProjectRoot);
        RegisterRenderSortingComponent(ECS::GetComponentTypeId<Components::MeshRenderer>());
        RegisterRenderSortingComponent(ECS::GetComponentTypeId<Components::SkinnedMeshRenderer>());
        std::string error;
        ASSERT_TRUE(Rendering::SortingLayers::SetCurrent(Rendering::SortingLayers::Defaults(), error));
    }

    void TearDown() override
    {
        std::error_code error;
        std::filesystem::remove_all(ProjectRoot, error);
    }

    ECS::EntityHandle Mesh()
    {
        const auto entity = World.CreateEntity();
        World.AddComponentImmediate(entity, Components::Transform{});
        World.AddComponentImmediate(entity, Components::MeshRenderer{});
        return entity;
    }
};

TEST_F(RenderSortingEditorTests, EmptyTagPickerCreatesAProjectTagAndAssignsItWithUndo)
{
    auto& engine = EngineCore::GetInstance();
    const auto previousProject = engine.GetWorkspaceRoot();
    engine.SetWorkspaceRoot(ProjectRoot);
    const auto entity = Mesh();

    UIManager manager(nullptr);
    manager.SetRoot(std::make_unique<UIElement>());
    auto* root = manager.GetRootElement();
    auto anchor = std::make_unique<UIElement>();
    auto* source = anchor.get();
    root->AddChild(std::move(anchor));

    const auto open = [this, source, root, entity] {
        OpenHierarchyTagPicker(*source, World, {entity}, &Undo, nullptr, [this] { return &World; });
        return dynamic_cast<SearchDialog*>(root->GetChildren().back().get());
    };
    const auto field = [&manager, root] {
        return dynamic_cast<TextField*>(root->FindById(HashStringId(manager.GetFocusedElementId())));
    };
    const auto submit = [&manager](SearchDialog& popup) {
        manager.DrainDeferredActionsOnce();
        UIEvent enter{};
        enter.Id = kEventKeyDown;
        enter.Key = Input::kKeyCode_Enter;
        enter.Target = &popup;
        enter.CurrentTarget = &popup;
        popup.OnEvent(enter);
        manager.DrainDeferredActionsOnce();
    };

    auto* popup = open();
    ASSERT_NE(popup, nullptr);
    auto* input = field();
    ASSERT_NE(input, nullptr);

    ASSERT_TRUE(input->OnChar('.'));
    submit(*popup);
    ASSERT_EQ(root->GetChildren().size(), 2u);
    ASSERT_TRUE(popup->IsOpen());
    EXPECT_FALSE(World.HasComponent<Components::GameplayTags>(entity));
    input->SetValue("");

    const std::string name = "State.Ready";
    const auto typeName = [&name](TextField& input) {
        for (const unsigned char character : name)
            EXPECT_TRUE(input.OnChar(character));
    };
    typeName(*input);
    ASSERT_TRUE(GameplayTagStyles::Save("State.Idle", {.Color = {}, .Icon = {}, .IsDefined = true}));
    submit(*popup);
    ASSERT_EQ(root->GetChildren().size(), 1u);
    EXPECT_FALSE(World.HasComponent<Components::GameplayTags>(entity));
    EXPECT_FALSE(GameplayTagStyles::All().Contains(name));
    ASSERT_TRUE(GameplayTagStyles::ChangeName("State.Idle", {}));

    popup = open();
    ASSERT_NE(popup, nullptr);
    ASSERT_NE(field(), nullptr);
    typeName(*field());
    const auto settingsPath = OpenProjectSettings(ProjectRoot).GetFilePath();
    std::ofstream(settingsPath) << "{ malformed settings";
    submit(*popup);
    ASSERT_EQ(root->GetChildren().size(), 1u);
    EXPECT_FALSE(World.HasComponent<Components::GameplayTags>(entity));
    EXPECT_FALSE(GameplayTagStyles::All().Contains(name));
    ASSERT_TRUE(std::filesystem::remove(settingsPath));

    popup = open();
    ASSERT_NE(popup, nullptr);
    ASSERT_NE(field(), nullptr);
    typeName(*field());
    submit(*popup);

    ASSERT_EQ(root->GetChildren().size(), 1u);
    const auto* tags = World.GetComponent<Components::GameplayTags>(entity);
    ASSERT_NE(tags, nullptr);
    EXPECT_TRUE(tags->Contains(name, true));
    ASSERT_NE(GameplayTagStyles::All().Find(name), nullptr);
    EXPECT_TRUE(GameplayTagStyles::All().Find(name)->IsDefined);
    Undo.Undo();
    EXPECT_FALSE(World.HasComponent<Components::GameplayTags>(entity));
    EXPECT_TRUE(GameplayTagStyles::All().Contains(name));
    engine.SetWorkspaceRoot(previousProject);
}

TEST_F(RenderSortingEditorTests, TagAppearancePersistsByProjectAndResetPreservesAssetTags)
{
    auto& engine = EngineCore::GetInstance();
    const auto first = ProjectRoot / "first";
    const auto second = ProjectRoot / "second";
    std::filesystem::create_directories(first / "Assets");
    std::filesystem::create_directories(second / "Assets");
    engine.SetWorkspaceRoot(first);
    auto settings = OpenProjectSettings(first);
    settings.SetString("unrelated", "keep");
    settings.SetJson("tags", nlohmann::json::array({{{"name", "Team.Blue"}, {"color", "#0000FF"}}}));
    ASSERT_TRUE(settings.Save());

    const GameplayTagAppearance style{0xFF4688BBu, GUID::Generate()};
    const auto revision = GameplayTagStyles::Revision();
    auto otherEditor = OpenProjectSettings(first);
    ASSERT_TRUE(otherEditor.Load());
    otherEditor.SetJson("componentTagAppearance.Unit.Scout", {{"color", 0xFFAABBCCu}});
    ASSERT_TRUE(GameplayTagStyles::Save("Team.Blue", style));
    EXPECT_GT(GameplayTagStyles::Revision(), revision);
    ASSERT_TRUE(otherEditor.Save());
    engine.SetWorkspaceRoot(second);
    EXPECT_FALSE(GameplayTagStyles::All().Contains("Team.Blue"));
    engine.SetWorkspaceRoot(first);
    ASSERT_NE(GameplayTagStyles::All().Find("Team.Blue"), nullptr);
    const auto& restored = *GameplayTagStyles::All().Find("Team.Blue");
    EXPECT_EQ(restored.Color, style.Color);
    EXPECT_EQ(restored.Icon, style.Icon);
    const auto previewRevision = GameplayTagStyles::Revision();
    GameplayTagStyles::PreviewColor("Team.Blue", 0xFF112233u);
    EXPECT_GT(GameplayTagStyles::Revision(), previewRevision);
    ASSERT_TRUE(GameplayTagStyles::Find("Team.Blue"));
    EXPECT_EQ(GameplayTagStyles::Find("Team.Blue")->Color, 0xFF112233u);
    EXPECT_EQ(GameplayTagStyles::Find("Team.Blue")->Icon, style.Icon);
    ASSERT_NE(GameplayTagStyles::All().Find("Team.Blue"), nullptr);
    EXPECT_EQ(GameplayTagStyles::All().Find("Team.Blue")->Color, style.Color);
    GameplayTagStyles::PreviewColor("Team.Blue", std::nullopt);
    EXPECT_EQ(GameplayTagStyles::Find("Team.Blue")->Color, style.Color);

    ASSERT_NE(GameplayTagStyles::All().Find("Unit.Scout"), nullptr);
    EXPECT_EQ(GameplayTagStyles::All().Find("Unit.Scout")->Color, 0xFFAABBCCu);
    EXPECT_FALSE(GameplayTagStyles::Save("invalid name", style));
    ASSERT_TRUE(GameplayTagStyles::Save("Team.Blue", {}));
    EXPECT_FALSE(GameplayTagStyles::All().Contains("Team.Blue"));
    ASSERT_TRUE(settings.Load());
    EXPECT_EQ(settings.Json()["tags"][0]["color"], "#0000FF");
    EXPECT_EQ(settings.Json()["unrelated"], "keep");
    ASSERT_TRUE(GameplayTagStyles::Save("Test.New", {.Color = {}, .Icon = {}, .IsDefined = true}));
    engine.SetWorkspaceRoot(second);
    EXPECT_FALSE(GameplayTagStyles::All().Contains("Test.New"));
    engine.SetWorkspaceRoot(first);
    ASSERT_TRUE(GameplayTagStyles::All().Contains("Test.New"));
    ASSERT_NE(GameplayTagStyles::All().Find("Test.New"), nullptr);
    EXPECT_TRUE(GameplayTagStyles::All().Find("Test.New")->IsDefined);
    ASSERT_TRUE(GameplayTagStyles::ChangeName("Test.New", {}));
    EXPECT_FALSE(GameplayTagStyles::All().Contains("Test.New"));

}

TEST_F(RenderSortingEditorTests, ProjectTagRenameUpdatesExactTagsAndPrefabOverrides)
{
    const auto scene = ProjectRoot / "first.scene";
    const auto prefab = ProjectRoot / "second.prefab";
    std::ofstream(scene, std::ios::binary)
        << "[scene version=1]\r\n[entity id=\"root\"]\r\n"
           "GameplayTags.Names = \"State.Idle Team.Blue State.Idle.Child\"\r\n"
           "Name.value = \"State.Idle\"\r\n";
    std::ofstream(prefab) << "[prefab version=1]\n[prefab id=\"root\" source=\"asset\"]\n"
                            "child/GameplayTags.Names = \"State.Idle\"\n";
    std::vector<ComponentTagFileEdit> edits;
    std::string error;
    ASSERT_TRUE(PlanComponentTagFileEdits(ProjectRoot, "State.Idle", "State.Ready", edits, error)) << error;
    ASSERT_EQ(edits.size(), 2u);
    EXPECT_NE(edits[0].After.find("State.Ready Team.Blue State.Idle.Child\"\r\n"), std::string::npos);
    EXPECT_NE(edits[0].After.find("Name.value = \"State.Idle\""), std::string::npos);
    EXPECT_NE(edits[1].After.find("child/GameplayTags.Names = \"State.Ready\""), std::string::npos);
    ASSERT_TRUE(ApplyComponentTagFileEdits(edits, false, error)) << error;
    EXPECT_FALSE(ApplyComponentTagFileEdits(edits, false, error));
    ASSERT_TRUE(ApplyComponentTagFileEdits(edits, true, error)) << error;
    ASSERT_TRUE(ApplyComponentTagFileEdits(edits, false, error)) << error;

    edits.clear();
    ASSERT_TRUE(PlanComponentTagFileEdits(ProjectRoot, "State.Ready", {}, edits, error)) << error;
    ASSERT_EQ(edits.size(), 2u);
    EXPECT_NE(edits[0].After.find("Team.Blue State.Idle.Child"), std::string::npos);
    EXPECT_NE(edits[1].After.find("child/GameplayTags.Names = \"\""), std::string::npos);
    ASSERT_TRUE(ApplyComponentTagFileEdits(edits, false, error)) << error;

}

TEST_F(RenderSortingEditorTests, MultiSelectionUndoRestoresMissingComponentAndExistingOrder)
{
    const auto first = Mesh();
    const auto second = Mesh();
    Sorting initial{};
    initial.Layer = 10;
    initial.OrderInLayer = 17;
    initial.GroupChildren = true;
    World.AddComponentImmediate(second, initial);
    ApplyRenderSortingLayer(World, {first, second}, 30, &Undo, nullptr);
    ASSERT_TRUE(World.HasComponent<Sorting>(first));
    ASSERT_TRUE(World.HasComponent<Sorting>(second));
    EXPECT_EQ(World.GetComponent<Sorting>(first)->Layer, 30);
    EXPECT_EQ(World.GetComponent<Sorting>(second)->Layer, 30);
    EXPECT_EQ(World.GetComponent<Sorting>(second)->OrderInLayer, 17);
    Undo.Undo();
    EXPECT_FALSE(World.HasComponent<Sorting>(first));
    ASSERT_TRUE(World.HasComponent<Sorting>(second));
    EXPECT_EQ(World.GetComponent<Sorting>(second)->Layer, 10);
    EXPECT_TRUE(World.GetComponent<Sorting>(second)->GroupChildren);
    EXPECT_FALSE(Undo.CanUndo());
    Undo.Redo();
    EXPECT_EQ(World.GetComponent<Sorting>(first)->Layer, 30);
    EXPECT_EQ(World.GetComponent<Sorting>(second)->Layer, 30);
}

TEST_F(RenderSortingEditorTests, DefaultAssignmentAndUnsupportedEntitiesDoNotCreateUndo)
{
    const auto mesh = Mesh();
    const auto empty = World.CreateEntity();
    World.AddComponentImmediate(empty, Components::Transform{});
    ApplyRenderSortingLayer(World, {mesh, empty}, 0, &Undo, nullptr);
    EXPECT_FALSE(World.HasComponent<Sorting>(mesh));
    EXPECT_FALSE(World.HasComponent<Sorting>(empty));
    EXPECT_FALSE(Undo.CanUndo());
    ApplyRenderSortingLayer(World, {empty}, 10, &Undo, nullptr);
    EXPECT_FALSE(Undo.CanUndo());
}

TEST_F(RenderSortingEditorTests, SkinnedMeshAndSortingOnlyParentAreEligible)
{
    const auto skinned = World.CreateEntity();
    World.AddComponentImmediate(skinned, Components::SkinnedMeshRenderer{});
    const auto parent = World.CreateEntity();
    Sorting group{};
    group.GroupChildren = true;
    World.AddComponentImmediate(parent, group);
    ApplyRenderSortingLayer(World, {skinned, parent}, 20, &Undo, nullptr);
    ASSERT_TRUE(World.HasComponent<Sorting>(skinned));
    ASSERT_TRUE(World.HasComponent<Sorting>(parent));
    EXPECT_EQ(World.GetComponent<Sorting>(skinned)->Layer, 20);
    EXPECT_EQ(World.GetComponent<Sorting>(parent)->Layer, 20);
    EXPECT_TRUE(World.GetComponent<Sorting>(parent)->GroupChildren);
}

template <typename Picker>
Picker* FindChildWithClass(UIElement& row, const char* className)
{
    for (const auto& child : row.GetChildren())
        if (child->HasClass(className))
            return dynamic_cast<Picker*>(child.get());
    return nullptr;
}

TEST_F(RenderSortingEditorTests, IconOnlyTagModeUsesOrdinalsAndPersistsByProject)
{
    auto& engine = EngineCore::GetInstance();
    const auto first = ProjectRoot / "first";
    const auto second = ProjectRoot / "second";
    std::filesystem::create_directories(first / "Assets");
    std::filesystem::create_directories(second / "Assets");
    engine.SetWorkspaceRoot(first);
    EXPECT_FALSE(GameplayTagStyles::IconsOnly());
    ASSERT_TRUE(GameplayTagStyles::SaveIconsOnly(true));

    const auto entity = Mesh();
    World.AddComponentImmediate(entity, Components::GameplayTags{"State.Stunned Damage.Ice"});
    UIElement row;
    HierarchyLayerControls controls;
    ASSERT_TRUE(controls.HandleCommand(HierarchyCommandIds::kCmdShowTags));
    controls.Present(World, entity, row, 500.0f, {}, &Undo, nullptr);
    auto* group = FindChildWithClass<UIElement>(row, "hierarchy-gameplay-tags");
    ASSERT_NE(group, nullptr);
    ASSERT_EQ(group->GetChildren().size(), 2u);
    EXPECT_EQ(group->GetChildren()[0]->GetTooltip(), "State.Stunned");
    EXPECT_EQ(group->GetChildren()[1]->GetTooltip(), "Damage.Ice");
    EXPECT_EQ(group->GetChildren()[0]->GetTextContent(), "1");
    EXPECT_EQ(group->GetChildren()[1]->GetTextContent(), "2");

    engine.SetWorkspaceRoot(second);
    EXPECT_FALSE(GameplayTagStyles::IconsOnly());
    engine.SetWorkspaceRoot(first);
    EXPECT_TRUE(GameplayTagStyles::IconsOnly());
    ASSERT_TRUE(GameplayTagStyles::SaveIconsOnly(false));
}

TEST_F(RenderSortingEditorTests, TagEditPreservesMixedSelectionAcrossUndoAndRejectsOverflow)
{
    using Tags = Components::GameplayTags;
    const auto first = Mesh();
    const auto second = Mesh();
    World.AddComponentImmediate(second, Tags{"State.Stunned"});

    ApplyHierarchyTagEdit(World, {first, second}, &Undo, nullptr, "Damage.Fire", false);
    ASSERT_TRUE(World.GetComponent<Tags>(first));
    EXPECT_STREQ(World.GetComponent<Tags>(first)->Names, "Damage.Fire");
    EXPECT_STREQ(World.GetComponent<Tags>(second)->Names, "State.Stunned Damage.Fire");
    Undo.Undo();
    EXPECT_FALSE(World.HasComponent<Tags>(first));
    EXPECT_STREQ(World.GetComponent<Tags>(second)->Names, "State.Stunned");
    Undo.Redo();
    ApplyHierarchyTagEdit(World, {first, second}, &Undo, nullptr, "Damage.Fire", true);
    EXPECT_FALSE(World.HasComponent<Tags>(first));
    EXPECT_STREQ(World.GetComponent<Tags>(second)->Names, "State.Stunned");

    Tags full{};
    ASSERT_TRUE(full.TryAdd(std::string(255, 'A')));
    World.AddComponentImmediate(second, full);
    ApplyHierarchyTagEdit(World, {first, second}, &Undo, nullptr, "Damage.Fire", false);
    EXPECT_FALSE(World.HasComponent<Tags>(first));
    EXPECT_STREQ(World.GetComponent<Tags>(second)->Names, full.Names);
}

TEST_F(RenderSortingEditorTests, HierarchyTagsFollowTheDisplayToggleAndComponentEdits)
{
    const auto entity = Mesh();
    World.AddComponentImmediate(entity, Components::GameplayTags{"Damage.Fire"});
    UIElement row;
    HierarchyLayerControls controls;
    const auto bind = [&] {
        controls.Present(World, entity, row, 500.0f, {}, &Undo, nullptr);
        std::vector<std::string> names;
        if (auto* group = FindChildWithClass<UIElement>(row, "hierarchy-gameplay-tags"))
            for (const auto& child : group->GetChildren())
                if (auto* pill = dynamic_cast<Label*>(child.get()); pill && pill->HasClass("gameplay-tag-pill"))
                {
                    EXPECT_EQ(pill->GetTooltip(), pill->GetText());
                    names.push_back(pill->GetText());
                }
        return names;
    };
    EXPECT_TRUE(bind().empty());
    ASSERT_TRUE(controls.HandleCommand(HierarchyCommandIds::kCmdShowTags));
    EXPECT_EQ(bind(), (std::vector<std::string>{"Damage.Fire"}));
    controls.NeedsRefresh(World);
    const auto unrelated = Mesh();
    World.AddComponentImmediate(unrelated, Components::SkinnedMeshRenderer{});
    EXPECT_FALSE(controls.NeedsRefresh(World));
    World.AddComponentImmediate(entity, Components::GameplayTags{"State.Stunned Damage.Ice"});
    EXPECT_FALSE(controls.NeedsRefresh(World));
    EXPECT_EQ(bind(), (std::vector<std::string>{"State.Stunned", "Damage.Ice"}));
    for (const float width : {300.0f, 160.0f})
    {
        controls.Present(World, entity, row, width, {}, &Undo, nullptr);
        auto* group = FindChildWithClass<UIElement>(row, "hierarchy-gameplay-tags");
        ASSERT_NE(group, nullptr);
        ASSERT_EQ(group->GetChildren().size(), 2u);
        for (size_t i = 0; i < 2; ++i)
        {
            auto* pill = dynamic_cast<Label*>(group->GetChildren()[i].get());
            ASSERT_NE(pill, nullptr);
            EXPECT_TRUE(pill->HasClass("hierarchy-tag-glyph"));
            EXPECT_EQ(pill->GetText(), width == 300.0f ? std::to_string(i + 1) : "");
            EXPECT_EQ(pill->GetTooltip(), i == 0 ? "State.Stunned" : "Damage.Ice");
        }
    }
    EXPECT_EQ(bind(), (std::vector<std::string>{"State.Stunned", "Damage.Ice"}));
    World.RemoveComponentImmediate<Components::GameplayTags>(entity);
    EXPECT_FALSE(controls.NeedsRefresh(World));
    EXPECT_TRUE(bind().empty());
    ASSERT_TRUE(controls.HandleCommand(HierarchyCommandIds::kCmdShowTags));
    World.AddComponentImmediate(entity, Components::GameplayTags{"Damage.Fire"});
    EXPECT_TRUE(bind().empty());
}

// The Hierarchy row's sorting layer picker: a pooled row picks for the entity it shows now, by
// stable layer id, in one undo step, and the column refreshes when the layers or a sorting edit change.
TEST_F(RenderSortingEditorTests, PooledSortingPickerUsesTheCurrentEntityAndTheLayerId)
{
    auto layers = Rendering::SortingLayers::Defaults();
    layers.Layers.push_back({1234, "Meadow Canopy", 99});
    std::string error;
    ASSERT_TRUE(Rendering::SortingLayers::SetCurrent(layers, error));
    const auto first = Mesh();
    const auto second = Mesh();
    UIElement row;
    HierarchyLayerControls controls;
    ASSERT_TRUE(controls.HandleCommand(HierarchyCommandIds::kCmdShowSortingLayer));
    controls.Present(World, first, row, 350.0f, [first]() { return std::vector{first}; }, &Undo, nullptr);
    controls.Present(World, second, row, 350.0f, [second]() { return std::vector{second}; }, &Undo, nullptr);
    auto* picker = FindChildWithClass<Dropdown>(row, "hierarchy-sorting-layer-dropdown");
    ASSERT_NE(picker, nullptr);
    EXPECT_TRUE(row.HasClass("has-sorting-layer"));
    EXPECT_TRUE(row.HasClass("render-layer-narrow")) << "below 400 px the pickers take their short form";
    EXPECT_FALSE(row.HasClass("has-render-layer"));

    picker->SetSelectedIndex(static_cast<int>(layers.Layers.size()) - 1);
    EXPECT_FALSE(World.HasComponent<Sorting>(first));
    ASSERT_TRUE(World.HasComponent<Sorting>(second));
    EXPECT_EQ(World.GetComponent<Sorting>(second)->Layer, 1234);
    EXPECT_EQ(picker->GetSelectedValue(), "1234");
    Undo.Undo();
    EXPECT_FALSE(World.HasComponent<Sorting>(second)) << "the undo restores the absent component";

    EXPECT_TRUE(controls.NeedsRefresh(World));
    EXPECT_FALSE(controls.NeedsRefresh(World));
    Sorting edited{};
    edited.Layer = 10;
    World.AddComponentImmediate(second, edited);
    EXPECT_TRUE(controls.NeedsRefresh(World));
    ASSERT_TRUE(Rendering::SortingLayers::SetCurrent(Rendering::SortingLayers::Defaults(), error));
    EXPECT_TRUE(controls.NeedsRefresh(World));
}

// Both columns on a skinned mesh: the render layer picker shows the layers of its MeshRenderer (a skinned
// model's entity carries one) beside the sorting picker, and a row that shows no entity hides both.
TEST_F(RenderSortingEditorTests, BothLayerColumnsShareASkinnedRowAndAGhostRowHidesThem)
{
    const auto entity = Mesh();
    World.AddComponentImmediate(entity, Components::SkinnedMeshRenderer{});
    auto renderer = *World.GetComponent<Components::MeshRenderer>(entity);
    renderer.RenderLayers.Bits = 0x8u;
    World.AddComponentImmediate(entity, renderer);
    UIElement row;
    HierarchyLayerControls controls;
    ASSERT_TRUE(controls.HandleCommand(HierarchyCommandIds::kCmdShowRenderLayer));
    ASSERT_TRUE(controls.HandleCommand(HierarchyCommandIds::kCmdShowSortingLayer));
    controls.Present(World, entity, row, 600.0f, [entity]() { return std::vector{entity}; }, &Undo, nullptr);
    auto* renderPicker = FindChildWithClass<Dropdown>(row, "hierarchy-render-layer-dropdown");
    ASSERT_NE(renderPicker, nullptr);
    EXPECT_EQ(renderPicker->GetSelectedValue(), "8");
    EXPECT_NE(FindChildWithClass<Dropdown>(row, "hierarchy-sorting-layer-dropdown"), nullptr);
    EXPECT_TRUE(row.HasClass("has-render-layer"));
    EXPECT_TRUE(row.HasClass("has-sorting-layer"));
    EXPECT_FALSE(row.HasClass("render-layer-narrow"));

    controls.Hide(row);
    EXPECT_FALSE(row.HasClass("has-render-layer"));
    EXPECT_FALSE(row.HasClass("has-sorting-layer"));
}

// The render layer picker sets one project-named layer on every target in one undo step.
TEST_F(RenderSortingEditorTests, TheRenderLayerPickerSetsOneNamedLayerOnTheSelectionInOneStep)
{
    Rendering::RenderLayerNames names{};
    ASSERT_EQ(names.Set(3, "Props"), "");
    Rendering::SetRenderLayerNames(names);
    const auto first = Mesh();
    const auto second = Mesh();
    World.GetComponentForWrite<Components::MeshRenderer>(second)->RenderLayers.Bits = 0b0110u;
    UIElement row;
    HierarchyLayerControls controls;
    ASSERT_TRUE(controls.HandleCommand(HierarchyCommandIds::kCmdShowRenderLayer));
    controls.Present(World, first, row, 600.0f, [first, second]() { return std::vector{first, second}; }, &Undo,
                     nullptr);
    auto* picker = FindChildWithClass<Dropdown>(row, "hierarchy-render-layer-dropdown");
    ASSERT_NE(picker, nullptr);

    picker->SetSelectedValue(std::to_string(Rendering::RenderLayerMask::FromLayer(3).Bits));
    EXPECT_EQ(picker->GetSelectedLabel(), "Props") << "the option carries the project's name";
    EXPECT_EQ(World.GetComponent<Components::MeshRenderer>(first)->RenderLayers.Bits, 0b1000u);
    EXPECT_EQ(World.GetComponent<Components::MeshRenderer>(second)->RenderLayers.Bits, 0b1000u);
    EXPECT_EQ(Undo.GetUndoCount(), 1u);
    Undo.Undo();
    EXPECT_EQ(World.GetComponent<Components::MeshRenderer>(second)->RenderLayers.Bits, 0b0110u);
    Rendering::SetRenderLayerNames({});
}

// A mask with more than one layer shows as a mask; a rename refreshes the column with only the render layer on.
TEST_F(RenderSortingEditorTests, AMultiLayerMaskShowsAsAMaskAndARenameRefreshesTheNames)
{
    const auto entity = Mesh();
    World.GetComponentForWrite<Components::MeshRenderer>(entity)->RenderLayers.Bits = 0b0110u;
    UIElement row;
    HierarchyLayerControls controls;
    ASSERT_TRUE(controls.HandleCommand(HierarchyCommandIds::kCmdShowRenderLayer));
    controls.Present(World, entity, row, 600.0f, [entity]() { return std::vector{entity}; }, &Undo, nullptr);
    auto* picker = FindChildWithClass<Dropdown>(row, "hierarchy-render-layer-dropdown");
    ASSERT_NE(picker, nullptr);
    EXPECT_EQ(picker->GetSelectedLabel(), "Mask 0x00000006");
    EXPECT_FALSE(controls.NeedsRefresh(World)) << "only the sorting column follows world changes";

    Rendering::RenderLayerNames names{};
    ASSERT_EQ(names.Set(0, "World"), "");
    Rendering::SetRenderLayerNames(names);
    RefreshRenderLayerFields();
    EXPECT_TRUE(controls.NeedsRefresh(World)) << "a rename on the settings page refreshes the column";
    EXPECT_FALSE(controls.NeedsRefresh(World));

    World.GetComponentForWrite<Components::MeshRenderer>(entity)->RenderLayers.Bits = 0b0001u;
    controls.Present(World, entity, row, 600.0f, [entity]() { return std::vector{entity}; }, &Undo, nullptr);
    EXPECT_EQ(picker->GetSelectedLabel(), "World");
    Rendering::SetRenderLayerNames({});
}

TEST_F(RenderSortingEditorTests, SavesCustomLayersWithoutChangingOtherProjectSettings)
{
    auto store = OpenProjectSettings(ProjectRoot);
    std::string error;
    ASSERT_TRUE(store.Load(&error));
    store.SetString("unrelated", "preserved");
    ASSERT_TRUE(store.Save(&error));
    auto layers = Rendering::SortingLayers::Defaults();
    layers.Layers.push_back({765, "Canopy", 97});
    ASSERT_TRUE(SaveSortingLayerSettings(ProjectRoot, layers, error)) << error;
    EXPECT_EQ(Rendering::SortingLayers::Load(ProjectRoot).Layers, layers.Layers);
    EXPECT_EQ(Rendering::SortingLayers::Current().Layers, layers.Layers);
    ASSERT_TRUE(store.Load(&error));
    std::string unrelated;
    ASSERT_TRUE(store.TryGetString("unrelated", unrelated));
    EXPECT_EQ(unrelated, "preserved");
    layers.Layers.back().Name = "Default";
    EXPECT_FALSE(SaveSortingLayerSettings(ProjectRoot, layers, error));
    EXPECT_FALSE(error.empty());
    EXPECT_EQ(Rendering::SortingLayers::Load(ProjectRoot).Layers.back().Name, "Canopy");
    EXPECT_EQ(Rendering::SortingLayers::Current().Layers.back().Name, "Canopy");
}

TEST_F(RenderSortingEditorTests, LoadingAnotherProjectClearsOutgoingCustomLayers)
{
    auto layers = Rendering::SortingLayers::Defaults();
    layers.Layers.push_back({765, "Canopy", 97});
    std::string error;
    ASSERT_TRUE(SaveSortingLayerSettings(ProjectRoot, layers, error));
    const auto other = ProjectRoot / "OtherProject";
    std::filesystem::create_directories(other);
    auto store = OpenProjectSettings(other);
    ASSERT_TRUE(store.Load(&error));
    ASSERT_TRUE(Rendering::SortingLayers::SetCurrent(Rendering::SortingLayers::FromJson(store.Json()), error));
    EXPECT_EQ(Rendering::SortingLayers::Current().Layers, Rendering::SortingLayers::Defaults().Layers);
}

TEST_F(RenderSortingEditorTests, RemovingLayerReservesItsIdForOldSceneReferences)
{
    auto layers = Rendering::SortingLayers::Defaults();
    layers.Layers.push_back({765, "Canopy", 97});
    std::string error;
    ASSERT_TRUE(SaveSortingLayerSettings(ProjectRoot, layers, error));
    layers.Layers.pop_back();
    ASSERT_TRUE(SaveSortingLayerSettings(ProjectRoot, layers, error));
    auto store = OpenProjectSettings(ProjectRoot);
    ASSERT_TRUE(store.Load(&error));
    int64_t nextId = 0;
    ASSERT_TRUE(store.TryGetInt64("sortingLayerNextId", nextId));
    EXPECT_EQ(nextId, 766);
}

TEST_F(RenderSortingEditorTests, DiagnosticReportsEffectiveParentOrderAndRefreshes)
{
    const auto parent = Mesh();
    const auto child = Mesh();
    Sorting group{};
    group.Layer = 30;
    group.OrderInLayer = 7;
    group.GroupChildren = true;
    World.AddComponentImmediate(parent, group);
    World.AddComponentImmediate(child, Components::Parent{parent});
    UIElement content;
    std::vector<std::function<void()>> refresh;
    InspectorContext context;
    context.World = &World;
    context.Entity = child;
    context.Parent = &content;
    context.SimulationRefreshCallbacks = &refresh;
    AddRenderSortingDiagnostic(context);
    ASSERT_EQ(content.GetChildren().size(), 1u);
    const auto* card = dynamic_cast<EditorUI::CollapsibleInfoCard*>(content.GetChildren().front().get());
    ASSERT_NE(card, nullptr);
    EXPECT_NE(card->GetFullText().find("Effective layer: Foreground. Order in layer: 7."), std::string::npos);
    group.Layer = -30;
    group.OrderInLayer = -2;
    World.AddComponentImmediate(parent, group);
    ASSERT_EQ(refresh.size(), 1u);
    refresh.front()();
    EXPECT_NE(card->GetFullText().find("Effective layer: Background. Order in layer: -2."), std::string::npos);
}

TEST_F(RenderSortingEditorTests, DiagnosticOnlyShowsAnEnabledAncestorGroup)
{
    const auto entity = Mesh();
    UIElement content;
    std::vector<std::function<void()>> refresh;
    InspectorContext context;
    context.World = &World;
    context.Entity = entity;
    context.Parent = &content;
    context.SimulationRefreshCallbacks = &refresh;
    AddRenderSortingDiagnostic(context);
    auto* card = content.GetChildren().front().get();
    const auto isHidden = [card]()
    {
        return card->Style().Get(Style::Display) == DisplayMode::None;
    };
    EXPECT_TRUE(isHidden());
    Sorting group{};
    group.GroupChildren = true;
    World.AddComponentImmediate(entity, group);
    refresh.front()();
    EXPECT_TRUE(isHidden()) << "A group's own settings are not overridden";
    const auto parent = Mesh();
    World.AddComponentImmediate(parent, group);
    World.AddComponentImmediate(entity, Components::Parent{parent});
    refresh.front()();
    EXPECT_FALSE(isHidden());
    World.RemoveComponentImmediate<Sorting>(parent);
    refresh.front()();
    EXPECT_TRUE(isHidden());
}

template<typename Control>
Control* FindControl(UIElement& element)
{
    if (auto* control = dynamic_cast<Control*>(&element))
        return control;
    for (const auto& child : element.GetChildren())
        if (auto* control = FindControl<Control>(*child))
            return control;
    return nullptr;
}

TEST_F(RenderSortingEditorTests, DefaultFieldsEditWithoutAnExistingComponentAndUndoRestoresAbsence)
{
    const auto entity = Mesh();
    UIElement content;
    InspectorContext context;
    context.World = &World;
    context.Entity = entity;
    context.Parent = &content;
    context.Undo = &Undo;
    AddRenderSortingFields(context);
    auto* layer = FindControl<Dropdown>(content);
    auto* order = FindControl<IntField>(content);
    ASSERT_NE(layer, nullptr);
    ASSERT_NE(order, nullptr);
    EXPECT_EQ(layer->GetSelectedValue(), "0");
    EXPECT_EQ(order->GetValue(), 0);
    EXPECT_FALSE(World.HasComponent<Sorting>(entity));
    EXPECT_FALSE(Undo.CanUndo());
    layer->SetSelectedValue("10");
    ASSERT_TRUE(World.HasComponent<Sorting>(entity));
    EXPECT_EQ(World.GetComponent<Sorting>(entity)->Layer, 10);
    Undo.Undo();
    EXPECT_FALSE(World.HasComponent<Sorting>(entity));
    order->SetValueWithoutNotify(12);
    order->NotifyValueChanging();
    ASSERT_TRUE(World.HasComponent<Sorting>(entity));
    EXPECT_EQ(World.GetComponent<Sorting>(entity)->OrderInLayer, 12);
    EXPECT_TRUE(Undo.HasOpenInteractiveEdit());
    order->NotifyValueChanged();
    EXPECT_FALSE(Undo.HasOpenInteractiveEdit());
    Undo.Undo();
    EXPECT_FALSE(World.HasComponent<Sorting>(entity));
    EXPECT_FALSE(Undo.CanUndo());
    Undo.Redo();
    EXPECT_EQ(World.GetComponent<Sorting>(entity)->OrderInLayer, 12);
}

TEST_F(RenderSortingEditorTests, OrderGestureEditsMixedSelectionInOneUndoStep)
{
    const auto first = Mesh();
    const auto second = Mesh();
    Sorting initial{};
    initial.Layer = 10;
    initial.OrderInLayer = 17;
    initial.GroupChildren = true;
    World.AddComponentImmediate(second, initial);
    InspectorContext context;
    context.World = &World;
    context.Entity = first;
    context.Entities = {first, second};
    context.Undo = &Undo;
    auto handlers = MakeRenderSortingOrderHandlers(context);
    handlers.first(3);
    handlers.first(8);
    handlers.second(8);
    EXPECT_EQ(World.GetComponent<Sorting>(first)->OrderInLayer, 8);
    EXPECT_EQ(World.GetComponent<Sorting>(second)->OrderInLayer, 8);
    EXPECT_EQ(World.GetComponent<Sorting>(second)->Layer, 10);
    EXPECT_TRUE(World.GetComponent<Sorting>(second)->GroupChildren);
    Undo.Undo();
    EXPECT_FALSE(World.HasComponent<Sorting>(first));
    EXPECT_EQ(World.GetComponent<Sorting>(second)->OrderInLayer, 17);
    EXPECT_FALSE(Undo.CanUndo());
    Undo.Redo();
    EXPECT_EQ(World.GetComponent<Sorting>(first)->OrderInLayer, 8);
    EXPECT_EQ(World.GetComponent<Sorting>(second)->OrderInLayer, 8);
}

TEST_F(RenderSortingEditorTests, CancelAndDefaultOrderLeaveNoImplicitOverride)
{
    const auto entity = Mesh();
    InspectorContext context;
    context.World = &World;
    context.Entity = entity;
    context.Undo = &Undo;
    {
        auto handlers = MakeRenderSortingOrderHandlers(context);
        handlers.first(4);
        ASSERT_TRUE(World.HasComponent<Sorting>(entity));
    }
    EXPECT_FALSE(World.HasComponent<Sorting>(entity));
    EXPECT_FALSE(Undo.CanUndo());
    auto handlers = MakeRenderSortingOrderHandlers(context);
    handlers.first(4);
    handlers.second(0);
    EXPECT_FALSE(World.HasComponent<Sorting>(entity));
    EXPECT_FALSE(Undo.CanUndo());
    EXPECT_FALSE(Undo.HasOpenInteractiveEdit());
}

}
}

namespace GameEngine::Editor
{
namespace
{
Dropdown* LayerPicker(UIElement& row, const char* name)
{
    for (const auto& child : row.GetChildren())
        if (child->HasClass(name)) return static_cast<Dropdown*>(child.get());
    return nullptr;
}
void ItemIdentities(const UIElement& element, std::vector<uint64_t>& ids)
{
    if (element.HasClass("dropdown-item")) ids.push_back(element.GetInstanceId());
    for (const auto& child : element.GetChildren()) ItemIdentities(*child, ids);
}
std::vector<uint64_t> ItemIdentities(const UIElement& element)
{
    std::vector<uint64_t> ids;
    ItemIdentities(element, ids);
    return ids;
}
}
}
