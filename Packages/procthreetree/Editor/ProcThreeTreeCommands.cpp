#include "ProcThreeTreeCommands.h"

#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "EditorChangeNotifications.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"

#include <algorithm>

namespace GameEngine::ProcThreeTreeEditor
{
namespace
{

Components::HierarchyOrder NextOrder(ECS::World* world)
{
    Components::HierarchyOrder order{};
    if (!world)
        return order;
    std::vector<ECS::EntityHandle> alive;
    world->GetAliveEntitiesSnapshot(alive);
    for (const auto& e : alive)
    {
        if (const auto* existing = world->GetComponent<Components::HierarchyOrder>(e))
            order.order = std::max(order.order, existing->order + 1);
    }
    return order;
}

} // namespace

void NotifyProcThreeTreeChanged(Editor::EditorChangeNotifications* notifications,
                                ECS::World* world,
                                ECS::EntityHandle entity)
{
    if (!notifications || !world)
        return;
    Editor::EditorChangeNotifications::ComponentChangedEvent ev{};
    ev.world = world;
    ev.entity = entity;
    ev.componentType = ECS::GetComponentTypeId<Components::ProcThreeTree>();
    ev.kind = Editor::EditorChangeNotifications::ChangeKind::Commit;
    notifications->NotifyComponentChanged(ev);
}

void NotifyProcThreeTreePreview(Editor::EditorChangeNotifications* notifications,
                                ECS::World* world,
                                ECS::EntityHandle entity)
{
    if (!notifications || !world)
        return;
    Editor::EditorChangeNotifications::ComponentChangedEvent ev{};
    ev.world = world;
    ev.entity = entity;
    ev.componentType = ECS::GetComponentTypeId<Components::ProcThreeTree>();
    ev.kind = Editor::EditorChangeNotifications::ChangeKind::Preview;
    notifications->NotifyComponentChanged(ev);
}

CreateProcThreeTreeCommand::CreateProcThreeTreeCommand(ECS::World* world,
                                                       ECS::EntityHandle parent,
                                                       int32_t order,
                                                       std::string name,
                                                       std::string recipeJson,
                                                       EntityMutationCallbacks callbacks)
    : m_World(world)
    , m_Parent(parent)
    , m_Order(order)
    , m_Name(std::move(name))
    , m_RecipeJson(std::move(recipeJson))
    , m_Callbacks(std::move(callbacks))
{
}

void CreateProcThreeTreeCommand::Do()
{
    if (!m_World)
        return;
    // Later recipe edits replay against this handle after the creation step is redone.
    if (!m_Created.IsValid())
        m_Created = m_World->CreateEntity();
    else if (!m_World->ReviveEntityImmediatePreserveHandle(m_Created))
        return;
    m_World->AddComponentImmediate(m_Created, Components::MakeName(m_Name));
    m_World->AddComponentImmediate(m_Created, Components::Transform{});
    Components::HierarchyOrder order{};
    order.order = m_Order;
    m_World->AddComponentImmediate(m_Created, order);
    if (m_Parent.IsValid() && m_World->IsValid(m_Parent))
        m_World->AddComponentImmediate(m_Created, Components::Parent{m_Parent});

    Components::ProcThreeTree comp{};
    ProcThreeTree::SetRecipeJson(comp, m_RecipeJson);
    m_World->AddComponentImmediate(m_Created, comp);

    if (m_Callbacks.NotifyEntityCreated)
        m_Callbacks.NotifyEntityCreated(m_Created);
    if (m_Callbacks.NotifyWorldStructureChanged)
        m_Callbacks.NotifyWorldStructureChanged();
    if (m_Callbacks.SelectEntity)
        m_Callbacks.SelectEntity(m_Created);
}

void CreateProcThreeTreeCommand::Undo()
{
    if (!m_World || !m_Created.IsValid() || !m_World->IsValid(m_Created))
        return;
    m_World->DestroyEntityImmediatePreserveHandle(m_Created);
    if (m_Callbacks.NotifyWorldStructureChanged)
        m_Callbacks.NotifyWorldStructureChanged();
}

ModifyProcThreeTreeRecipeCommand::ModifyProcThreeTreeRecipeCommand(
    ECS::World* world,
    ECS::EntityHandle entity,
    std::string oldRecipeJson,
    std::string newRecipeJson,
    std::string description,
    Editor::EditorChangeNotifications* notifications)
    : m_World(world)
    , m_Entity(entity)
    , m_OldRecipeJson(std::move(oldRecipeJson))
    , m_NewRecipeJson(std::move(newRecipeJson))
    , m_Description(std::move(description))
    , m_Notifications(notifications)
{
}

void ModifyProcThreeTreeRecipeCommand::ApplyRecipe(const std::string& json, bool replay)
{
    if (!m_World || !m_Entity.IsValid() || !m_World->IsValid(m_Entity))
        return;
    if (const auto* existing = m_World->GetComponent<Components::ProcThreeTree>(m_Entity))
    {
        Components::ProcThreeTree updated = *existing;
        ProcThreeTree::SetRecipeJson(updated, json);
        m_World->AddComponentImmediate(m_Entity, updated);
        if (m_Notifications)
            m_Notifications->NotifyComponentChange<Components::ProcThreeTree>(
                m_World, m_Entity, replay ? Editor::EditChangeKind::UndoRedo : Editor::EditChangeKind::Commit);
    }
}

void ModifyProcThreeTreeRecipeCommand::Do()
{
    ApplyRecipe(m_NewRecipeJson, false);
}

void ModifyProcThreeTreeRecipeCommand::Undo()
{
    ApplyRecipe(m_OldRecipeJson, true);
}

void ModifyProcThreeTreeRecipeCommand::Redo()
{
    ApplyRecipe(m_NewRecipeJson, true);
}

ScatterProcThreeTreeForestCommand::ScatterProcThreeTreeForestCommand(
    ECS::World* world,
    std::vector<ProcThreeTree::ForestPlacement> placements,
    EntityMutationCallbacks callbacks)
    : m_World(world)
    , m_Placements(std::move(placements))
    , m_Callbacks(std::move(callbacks))
{
}

void ScatterProcThreeTreeForestCommand::Do()
{
    if (!m_World || m_Placements.empty())
        return;
    m_Created.clear();
    m_Root = m_World->CreateEntity();
    m_World->AddComponent<Components::Name>(m_Root, Components::MakeName("TreeGen Forest"));
    m_World->AddComponent<Components::Transform>(m_Root, Components::Transform{});
    m_World->AddComponent<Components::HierarchyOrder>(m_Root, NextOrder(m_World));

    int32_t childOrder = 0;
    for (const auto& p : m_Placements)
    {
        ECS::EntityHandle e = m_World->CreateEntity();
        m_World->AddComponent<Components::Name>(e, Components::MakeName(p.Species));
        const Components::Transform xf = Components::Transform::FromTRS(
            Mathematics::WorldPosition::FromVector3(p.Position),
            Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(0.0f, 1.0f, 0.0f), p.RotationY),
            Mathematics::Vector3(p.Scale, p.Scale, p.Scale));
        m_World->AddComponent<Components::Transform>(e, xf);
        m_World->AddComponent<Components::Parent>(e, Components::Parent{m_Root});
        Components::HierarchyOrder ord{};
        ord.order = childOrder++;
        m_World->AddComponent<Components::HierarchyOrder>(e, ord);

        Components::ProcThreeTree comp{};
        ProcThreeTree::SetRecipeJson(
            comp, p.RecipeJson.empty()
                      ? ("{\"species\":\"" + p.Species + "\",\"seed\":" + std::to_string(p.Seed) + "}")
                      : p.RecipeJson);
        m_World->AddComponent<Components::ProcThreeTree>(e, comp);
        m_Created.push_back(e);
    }

    if (m_Callbacks.NotifyEntityCreated)
        m_Callbacks.NotifyEntityCreated(m_Root);
    if (m_Callbacks.NotifyWorldStructureChanged)
        m_Callbacks.NotifyWorldStructureChanged();
    if (m_Callbacks.SelectEntity)
        m_Callbacks.SelectEntity(m_Root);
}

void ScatterProcThreeTreeForestCommand::Undo()
{
    if (!m_World)
        return;
    for (const ECS::EntityHandle& e : m_Created)
    {
        if (e.IsValid() && m_World->IsValid(e))
            m_World->DestroyEntity(e);
    }
    m_Created.clear();
    if (m_Root.IsValid() && m_World->IsValid(m_Root))
        m_World->DestroyEntity(m_Root);
    m_Root = {};
    if (m_Callbacks.NotifyWorldStructureChanged)
        m_Callbacks.NotifyWorldStructureChanged();
}

} // namespace GameEngine::ProcThreeTreeEditor
