#include "ECSModules/Rendering/Systems/Trail3DSystem.h"

#include "Components/Rendering/RenderLayer.h"
#include "Components/Rendering/Trail3D.h"
#include "Components/Transform.h"
#include "ECS/Components.h"
#include "ECS/ECSTemplates.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/Trail3DRenderFeature.h"
#include "Mathematics/Vector3.h"

#include <algorithm>
#include <cmath>
#include <unordered_set>
#include <vector>

namespace GameEngine::Engine::Renderer
{
namespace
{
using Components::RenderLayer;
using Components::Trail3D;
using Components::Trail3DAlignment;
using Components::WorldTransform;
using Mathematics::Vector3;

uint64 EntityKey(ECS::EntityHandle handle)
{
    return (static_cast<uint64>(handle.Version) << 32u) | static_cast<uint64>(handle.Index);
}

Vector3 ResolveEntityRibbonAxis(const WorldTransform& wt, Trail3DAlignment alignment)
{
    if (alignment == Trail3DAlignment::TransformZ)
        return wt.Basis.Transform(Vector3(0.0f, 0.0f, 1.0f));
    return wt.Basis.Transform(Vector3(0.0f, 1.0f, 0.0f));
}
} // namespace

Trail3DSystem::Trail3DSystem(RenderServices* renderServices)
    : m_RenderServices(renderServices)
{
}

void Trail3DSystem::ClearEntityTrail(ECS::EntityHandle entity)
{
    m_Histories.erase(EntityKey(entity));
}

const Trail3DHistory* Trail3DSystem::FindHistory(ECS::EntityHandle entity) const
{
    const auto it = m_Histories.find(EntityKey(entity));
    return it != m_Histories.end() ? &it->second : nullptr;
}

void Trail3DSystem::Update(ECS::World& world, float32 deltaTime)
{
    const double dt = (std::isfinite(deltaTime) && deltaTime > 0.0f) ? static_cast<double>(deltaTime) : 0.0;
    m_ElapsedSeconds += dt;

    std::unordered_set<uint64> aliveKeys;
    std::vector<Trail3DDraw> draws;

    world.Query<ECS::Read<Trail3D>, ECS::Read<WorldTransform>>().Each(
        [&](ECS::EntityHandle entity, const Trail3D& trail, const WorldTransform& wt)
        {
            const uint64 key = EntityKey(entity);
            aliveKeys.insert(key);

            if (!trail.Enabled)
            {
                m_Histories.erase(key);
                return;
            }

            Trail3DHistory& history = m_Histories[key];
            if (trail.Emitting)
            {
                const Vector3 axis = ResolveEntityRibbonAxis(wt, trail.Alignment);
                history.Record(wt.Position, axis, m_ElapsedSeconds, trail);
            }
            history.Prune(m_ElapsedSeconds, trail);

            if (history.SampleCount() < 2u)
                return;

            Trail3DDraw draw{};
            draw.Entity = entity;
            draw.Config = trail;
            draw.NowSeconds = m_ElapsedSeconds;
            draw.History = history;
            if (const auto* layer = world.GetComponent<RenderLayer>(entity))
                draw.RenderLayers = layer->mask;
            draws.push_back(std::move(draw));
        });

    for (auto it = m_Histories.begin(); it != m_Histories.end();)
    {
        if (aliveKeys.find(it->first) == aliveKeys.end())
            it = m_Histories.erase(it);
        else
            ++it;
    }

    if (m_RenderServices)
    {
        auto& feature = m_RenderServices->EnsureFeature<Trail3DRenderFeature>(*m_RenderServices);
        feature.SetTrailDraws(world.GetWorldId(), draws);
    }
}

} // namespace GameEngine::Engine::Renderer
