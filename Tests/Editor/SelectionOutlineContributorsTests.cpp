#include <gtest/gtest.h>

#include "SceneView/SelectionOutlineContributors.h"
#include "SceneView/SelectionTool.h"

#include "Components/Hierarchy.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Transform.h"
#include "ECS/DisabledInHierarchySystem.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/SceneResolveService.h"

#include <vector>

namespace
{
using GameEngine::Components::Parent;
using GameEngine::Components::Transform;
using GameEngine::ECS::DisabledInHierarchySystem;
using GameEngine::ECS::Entity;
using GameEngine::ECS::EntityHandle;
using GameEngine::ECS::World;
using GameEngine::Editor::CollectSelectionOutlineContributors;

EntityHandle MakeOutlinedNode(World& world, EntityHandle parent = {})
{
    const EntityHandle entity = world.CreateEntity();
    world.AddComponentImmediate<Transform>(entity, Transform{});
    if (parent.IsValid())
        world.AddComponentImmediate<Parent>(entity, Parent{parent});
    return entity;
}
} // namespace

TEST(SelectionOutlineContributorsTests, RequestsOnlyThePrimaryRendererAndLeavesItDisabled)
{
    using GameEngine::Components::MeshRenderer;
    GameEngine::Editor::SceneTools::SelectedRenderer renderer;
    World world;
    GameEngine::Engine::Renderer::RenderServices services;
    GameEngine::Engine::Renderer::SceneResolveService resolves;
    const EntityHandle parent = MakeOutlinedNode(world);
    const EntityHandle child = MakeOutlinedNode(world, parent);
    MeshRenderer mesh{};
    mesh.modelAssetGuid.Set(GameEngine::GUID::Generate());
    for (const EntityHandle entity : {parent, child})
    {
        world.AddComponentImmediate(entity, mesh);
        Entity(&world, entity).SetEnabled<MeshRenderer>(false);
    }

    const EntityHandle selection[] = {child, parent};
    renderer.Update(world, {}, services, resolves);
    EXPECT_EQ(resolves.Counts().HeldEntities, 0u);
    renderer.Update(world, selection, services, resolves);
    EXPECT_EQ(resolves.Counts().HeldEntities, 1u);
    EXPECT_TRUE(resolves.IsResolving(world, parent));
    EXPECT_FALSE(resolves.IsResolving(world, child));
    EXPECT_FALSE(Entity(&world, parent).IsEnabled<MeshRenderer>());

    world.DestroyEntityImmediate(child);
    const EntityHandle stale[] = {child};
    renderer.Update(world, stale, services, resolves);
    EXPECT_EQ(resolves.Counts().HeldEntities, 1u);
}

TEST(SelectionOutlineContributorsTests, RetriesTheSelectedRendererWhenTheMaterialOrSceneChanges)
{
    using GameEngine::Components::MeshRenderer;
    GameEngine::Editor::SceneTools::SelectedRenderer renderer;
    World world;
    GameEngine::Engine::Renderer::RenderServices services;
    GameEngine::Engine::Renderer::SceneResolveService resolves;
    MeshRenderer mesh{};
    mesh.modelAssetGuid.Set(GameEngine::GUID::Generate());
    EntityHandle selection[] = {world.Create<MeshRenderer>(mesh).GetHandle()};
    renderer.Update(world, selection, services, resolves);
    EXPECT_TRUE(resolves.IsResolving(world, selection[0]));

    // Drop the outstanding request as a failed load would. Idle ticks must leave it alone.
    resolves.Reset();
    renderer.Update(world, selection, services, resolves);
    EXPECT_EQ(resolves.Counts().HeldEntities, 0u);
    mesh.materialAssetGuid.Set(GameEngine::GUID::Generate());
    *world.GetComponentForWrite<MeshRenderer>(selection[0]) = mesh;
    renderer.Update(world, selection, services, resolves);
    EXPECT_TRUE(resolves.IsResolving(world, selection[0]));

    world.Clear();
    selection[0] = world.Create<MeshRenderer>(mesh).GetHandle();
    renderer.Update(world, selection, services, resolves);
    EXPECT_TRUE(resolves.IsResolving(world, selection[0]));
}

// A selected parent outlines its subtree less the children switched off on their own. Switched off
// itself while it stays selected or hovered, it outlines nothing, and neither do its children, which
// the hierarchy pass takes out with it.
TEST(SelectionOutlineContributorsTests, EntitiesInactiveInTheHierarchyDrawNoOutline)
{
    World world;
    DisabledInHierarchySystem pass;
    const EntityHandle parent = MakeOutlinedNode(world);
    const EntityHandle child = MakeOutlinedNode(world, parent);
    const EntityHandle switchedOffChild = MakeOutlinedNode(world, parent);
    Entity(&world, switchedOffChild).SetEnabled(false);
    const EntityHandle selection[] = {parent};
    const EntityHandle descendants[] = {child, switchedOffChild};
    std::vector<EntityHandle> contributors;

    CollectSelectionOutlineContributors(world, {selection, descendants, {}, {}, true}, contributors);
    EXPECT_EQ(contributors, (std::vector<EntityHandle>{parent, child}));

    Entity(&world, parent).SetEnabled(false);
    pass.Update(world, 0.0f);
    CollectSelectionOutlineContributors(world, {selection, descendants, {}, {}, true}, contributors);
    EXPECT_TRUE(contributors.empty()) << "a switched-off parent and its children draw no outline";

    CollectSelectionOutlineContributors(world, {{}, {}, parent, descendants, true}, contributors);
    EXPECT_TRUE(contributors.empty()) << "hovering it outlines nothing either";
}
