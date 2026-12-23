// The Hierarchy's model-thumbnail lookup (FindModelGuidForEntityOrChildren) with and
// without the caller's child lists: the row binds pass the panel's tree, so the walk
// must find what the whole-world scan finds, and follow the lists it is given.

#include <gtest/gtest.h>

#include "Assets/AssetManager.h"
#include "Assets/AssetRegistry.h"
#include "AssetCore/GUID.h"
#include "Components/GameLogicGraphRef.h"
#include "Components/Hierarchy.h"
#include "Components/Measure/MeasureComponent.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/TileMap/TileMapLayerRef.h"
#include "Components/Transform.h"
#include "Core/CpuProfiler.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "Editor/Hierarchy/HierarchyEntity/HierarchyEntityIcon.h"
#include "Types/FlatMap.h"
#include "UI/UIElement.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
using GameEngine::FlatMap;
using GameEngine::GUID;
using GameEngine::Components::MeshRenderer;
using GameEngine::Components::Parent;
using GameEngine::Components::Transform;
using GameEngine::ECS::EntityHandle;
using GameEngine::ECS::World;
using GameEngine::Editor::FindModelGuidForEntityOrChildren;

// Each parent's children, in list order, as the Hierarchy panel's provider keeps them.
class ChildLists
{
public:
    void Add(EntityHandle parent, EntityHandle child) { m_Children.GetOrInsert(parent).push_back(child); }

    std::span<const EntityHandle> operator()(EntityHandle parent) const
    {
        const std::vector<EntityHandle>* children = m_Children.Find(parent);
        if (!children)
            return {};
        return *children;
    }

private:
    FlatMap<EntityHandle, std::vector<EntityHandle>> m_Children;
};

EntityHandle MakeNode(World& world, ChildLists& lists, EntityHandle parent = {})
{
    const EntityHandle entity = world.CreateEntity();
    world.AddComponentImmediate<Transform>(entity, Transform{});
    if (parent.IsValid())
    {
        world.AddComponentImmediate<Parent>(entity, Parent{parent});
        lists.Add(parent, entity);
    }
    return entity;
}

void DrawModel(World& world, EntityHandle entity, const GUID& model)
{
    MeshRenderer renderer{};
    renderer.modelAssetGuid.Set(model);
    world.AddComponentImmediate<MeshRenderer>(entity, renderer);
}

// A unit as a blueprint instance makes one: a root that draws nothing, a
// pivot, and the part that draws the model two levels down.
struct Unit
{
    EntityHandle Root;
    EntityHandle Pivot;
    EntityHandle Part;
};

Unit MakeUnit(World& world, ChildLists& lists, const GUID& model)
{
    Unit unit;
    unit.Root = MakeNode(world, lists);
    unit.Pivot = MakeNode(world, lists, unit.Root);
    unit.Part = MakeNode(world, lists, unit.Pivot);
    DrawModel(world, unit.Part, model);
    return unit;
}

TEST(HierarchyModelThumbnail, TheChildListsFindTheModelTheScanFinds)
{
    World world;
    ChildLists lists;
    const GUID model = GUID::Generate();
    const Unit unit = MakeUnit(world, lists, model);
    MakeUnit(world, lists, GUID::Generate()); // a neighbor the walk must not reach

    EXPECT_EQ(FindModelGuidForEntityOrChildren(&world, unit.Root), model);
    EXPECT_EQ(FindModelGuidForEntityOrChildren(&world, unit.Root, lists), model);
    EXPECT_EQ(FindModelGuidForEntityOrChildren(&world, unit.Pivot, lists), model);
    EXPECT_EQ(FindModelGuidForEntityOrChildren(&world, unit.Part, lists), model);
}

TEST(HierarchyModelThumbnail, TheWalkFollowsTheListsItIsGiven)
{
    World world;
    ChildLists before;
    const GUID model = GUID::Generate();
    const Unit unit = MakeUnit(world, before, model);
    const EntityHandle elsewhere = MakeNode(world, before);

    // The world moves the pivot. The walk answers from the lists, which hold the
    // tree the rows show, until the lists move the pivot too.
    world.GetComponentForWrite<Parent>(unit.Pivot)->Entity = elsewhere;
    EXPECT_TRUE(FindModelGuidForEntityOrChildren(&world, unit.Root).IsNull());
    EXPECT_EQ(FindModelGuidForEntityOrChildren(&world, unit.Root, before), model);

    ChildLists after;
    after.Add(elsewhere, unit.Pivot);
    after.Add(unit.Pivot, unit.Part);
    EXPECT_TRUE(FindModelGuidForEntityOrChildren(&world, unit.Root, after).IsNull());
    EXPECT_EQ(FindModelGuidForEntityOrChildren(&world, elsewhere, after), model);
}

TEST(HierarchyModelThumbnail, TheWalkTakesTheShallowestModelInListOrder)
{
    World world;
    ChildLists lists;
    const EntityHandle root = MakeNode(world, lists);
    const EntityHandle branch = MakeNode(world, lists, root);
    const GUID deep = GUID::Generate();
    DrawModel(world, MakeNode(world, lists, branch), deep);
    const GUID first = GUID::Generate();
    DrawModel(world, MakeNode(world, lists, root), first);
    const GUID second = GUID::Generate();
    DrawModel(world, MakeNode(world, lists, root), second);

    EXPECT_EQ(FindModelGuidForEntityOrChildren(&world, root, lists), first);
    EXPECT_EQ(FindModelGuidForEntityOrChildren(&world, branch, lists), deep);
}

#if GE_ENABLE_CPU_PROFILING
// A measure with its two endpoints as the Scene View's measure tool makes one; returns its start.
EntityHandle AddMeasure(World& world, ChildLists& lists)
{
    const EntityHandle measure = MakeNode(world, lists);
    GameEngine::Components::MeasureComponent ends{};
    ends.StartEntity = MakeNode(world, lists, measure);
    ends.EndEntity = MakeNode(world, lists, measure);
    world.AddComponentImmediate(measure, ends);
    return ends.StartEntity;
}

// Gives `icon` the glyph of each of `rows` in turn, as the Hierarchy binds its rows, inside one
// profiler frame, and returns how many times that frame read the measures' endpoints.
std::uint32_t BindRowsAndCountEndpointReads(World& world, ChildLists& lists, std::span<const EntityHandle> rows,
                                            GameEngine::UIElement& icon)
{
    auto& profiler = GameEngine::Profiling::CpuProfiler::Get();
    profiler.BeginFrame();
    for (const EntityHandle row : rows)
        GameEngine::Editor::ApplyHierarchyEntityIconClassesToIcon(&world, &icon, row, lists);
    profiler.BeginFrame();

    std::vector<std::pair<std::string_view, GameEngine::Profiling::CpuProfiler::Sample>> samples;
    profiler.CopyFrameSamples(samples);
    for (const auto& [name, sample] : samples)
    {
        if (name == "HierarchyEntityIcon.ReadMeasureEndpoints")
            return sample.count;
    }
    return 0;
}
#endif

// Binding 200 rows that draw nothing reads the measures' endpoints once, not once per row; a new
// measure is read once more. The endpoints still get the measure point glyph.
TEST(HierarchyModelThumbnail, RowsReadTheMeasureEndpointsOncePerStructureChange)
{
#if !GE_ENABLE_CPU_PROFILING
    GTEST_SKIP() << "the CPU profiler is compiled out, so it counts no reads";
#else
    World world;
    ChildLists lists;
    std::vector<EntityHandle> rows;
    for (int row = 0; row < 200; ++row)
        rows.push_back(MakeNode(world, lists));
    const EntityHandle firstStart = AddMeasure(world, lists);

    auto& profiler = GameEngine::Profiling::CpuProfiler::Get();
    const bool wasEnabled = profiler.IsEnabled();
    profiler.SetEnabled(true);
    GameEngine::UIElement icon;
    const std::uint32_t firstBind = BindRowsAndCountEndpointReads(world, lists, rows, icon);
    const std::uint32_t secondBind = BindRowsAndCountEndpointReads(world, lists, rows, icon);
    const EntityHandle secondStart = AddMeasure(world, lists);
    rows.push_back(secondStart);
    const std::uint32_t afterNewMeasure = BindRowsAndCountEndpointReads(world, lists, rows, icon);
    profiler.SetEnabled(wasEnabled);

    EXPECT_EQ(firstBind, 1u) << "200 rows read the endpoints " << firstBind << " times";
    EXPECT_EQ(secondBind, 0u) << "an unchanged world read the endpoints again";
    EXPECT_EQ(afterNewMeasure, 1u) << "a new measure was not read once";
    GameEngine::Editor::ApplyHierarchyEntityIconClassesToIcon(&world, &icon, firstStart, lists);
    EXPECT_TRUE(icon.HasClass("hierarchy-entity-measure-point"));
    GameEngine::Editor::ApplyHierarchyEntityIconClassesToIcon(&world, &icon, secondStart, lists);
    EXPECT_TRUE(icon.HasClass("hierarchy-entity-measure-point"));
    GameEngine::Editor::ApplyHierarchyEntityIconClassesToIcon(&world, &icon, rows.front(), lists);
    EXPECT_FALSE(icon.HasClass("hierarchy-entity-measure-point"));
#endif
}

TEST(HierarchyModelThumbnail, GameLogicGraphAndTileMapEntitiesGetExpectedIconClasses)
{
    World world;
    ChildLists lists;
    const EntityHandle commander = MakeNode(world, lists);
    world.AddComponentImmediate<GameEngine::Components::GameLogicGraphRef>(
        commander, GameEngine::Components::GameLogicGraphRef{});
    const EntityHandle battlefield = MakeNode(world, lists);
    world.AddComponentImmediate<GameEngine::Components::TileMapLayerRef>(
        battlefield, GameEngine::Components::TileMapLayerRef{});

    GameEngine::UIElement icon;
    GameEngine::Editor::ApplyHierarchyEntityIconClassesToIcon(&world, &icon, commander, lists);
    EXPECT_TRUE(icon.HasClass("hierarchy-entity-game-logic"));
    EXPECT_TRUE(GameEngine::Editor::EntityIconIsCssOnly(icon));

    GameEngine::Editor::ApplyHierarchyEntityIconClassesToIcon(&world, &icon, battlefield, lists);
    EXPECT_TRUE(icon.HasClass("hierarchy-entity-tilemap"));
    EXPECT_FALSE(GameEngine::Editor::EntityIconIsCssOnly(icon));
}

TEST(HierarchyModelThumbnail, TileMapLayerRefResolvesAtlasTextureForHierarchyThumbnail)
{
    namespace fs = std::filesystem;
    const fs::path tempRoot = fs::temp_directory_path() / "lucia_tilemap_thumb_test";
    std::error_code ec;
    fs::remove_all(tempRoot, ec);
    fs::create_directories(tempRoot / "TileMaps", ec);
    fs::create_directories(tempRoot / "Textures", ec);

    const fs::path atlasPath = tempRoot / "Textures/battlefield.png";
    const fs::path tsPath = tempRoot / "TileMaps/Battlefield.tileset";
    const fs::path tmPath = tempRoot / "TileMaps/Battlefield.tilemap";

    {
        std::ofstream out(atlasPath, std::ios::binary);
        out << "png";
    }
    {
        std::ofstream out(tsPath);
        out << R"({"schemaVersion":1,"assetType":"TileSet","atlasTexture":"Textures/battlefield.png","atlasWidthPx":32,"atlasHeightPx":32,"tileWidthPx":32,"tileHeightPx":32,"marginPx":0,"spacingPx":0,"columns":1,"rows":1,"terrainSets":[],"brushes":[],"tiles":[{"id":1,"u0":0,"v0":0,"u1":1,"v1":1,"probability":1}]})";
    }
    {
        std::ofstream out(tmPath);
        const std::string emptyRow = "0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0";
        std::string rows = R"("1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0")";
        for (int i = 1; i < 32; ++i)
            rows += ",\"" + emptyRow + "\"";
        out << R"({"schemaVersion":1,"assetType":"TileMap","cellWidth":1,"cellHeight":1,"nextLayerId":2,"layers":[{"id":1,"name":"Terrain","type":"tiles","tileset":"TileMaps/Battlefield.tileset","chunks":[{"x":0,"y":0,"rows":[)"
            << rows << R"(]}]}]})";
    }

    GameEngine::AssetManager assets;
    ASSERT_TRUE(assets.Initialize(tempRoot));
    const GUID mapGuid = assets.ResolveAssetGuid("TileMaps/Battlefield.tilemap");
    ASSERT_FALSE(mapGuid.IsNull());

    World world;
    ChildLists lists;
    const EntityHandle battlefield = MakeNode(world, lists);
    GameEngine::Components::TileMapLayerRef layerRef{};
    layerRef.TileMap.Set(mapGuid);
    layerRef.LayerId = 1;
    world.AddComponentImmediate<GameEngine::Components::TileMapLayerRef>(battlefield, layerRef);

    const fs::path resolved =
        GameEngine::Editor::TryResolveSpriteAlbedoTexturePath(&world, battlefield, &assets);
    EXPECT_EQ(fs::weakly_canonical(resolved), fs::weakly_canonical(atlasPath));

    fs::remove_all(tempRoot, ec);
}

} // namespace
