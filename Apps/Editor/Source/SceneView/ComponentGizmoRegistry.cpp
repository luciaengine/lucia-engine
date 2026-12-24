#include "SceneView/ComponentGizmoRegistry.h"

#include "ECS/Entity.h"

#include <algorithm>

namespace GameEngine::Editor::SceneTools
{

ComponentGizmoRegistry& ComponentGizmoRegistry::Get()
{
    static ComponentGizmoRegistry registry;
    return registry;
}

void ComponentGizmoRegistry::Register(ECS::ComponentTypeId typeId, ComponentGizmoDraw draw)
{
    const auto existing = std::find_if(m_Draws.begin(), m_Draws.end(),
                                       [typeId](const auto& entry) { return entry.first == typeId; });
    if (existing != m_Draws.end())
        existing->second = draw;
    else
        m_Draws.emplace_back(typeId, draw);
}

void ComponentGizmoRegistry::Unregister(ECS::ComponentTypeId typeId)
{
    m_Draws.erase(std::remove_if(m_Draws.begin(), m_Draws.end(),
                                 [typeId](const auto& entry) { return entry.first == typeId; }),
                  m_Draws.end());
}

void ComponentGizmoRegistry::RegisterWorld(WorldGizmoDraw draw)
{
    if (draw && std::find(m_WorldDraws.begin(), m_WorldDraws.end(), draw) == m_WorldDraws.end())
        m_WorldDraws.push_back(draw);
}

void ComponentGizmoRegistry::DrawWorld(GizmoRenderContext& context, const ECS::World& world) const
{
    for (const auto draw : m_WorldDraws)
        draw(context, world);
}

void ComponentGizmoRegistry::Draw(GizmoRenderContext& context, const ECS::World& world, ECS::EntityHandle entity) const
{
    if (!world.IsValid(entity))
        return;
    for (const auto& [typeId, draw] : m_Draws)
    {
        if (draw && world.HasComponent(entity, typeId) && world.IsComponentEnabled(entity, typeId))
            draw(context, world, entity);
    }
}

} // namespace GameEngine::Editor::SceneTools
