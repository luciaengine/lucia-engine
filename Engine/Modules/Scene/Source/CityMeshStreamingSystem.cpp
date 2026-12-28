#include "Scene/CityMeshStreamingSystem.h"

#include "Components/Rendering/Camera.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"

#include <utility>

namespace GameEngine::Scene
{

namespace
{

constexpr Mathematics::Vector3 kDefaultForward{0.0f, 0.0f, 1.0f};

bool TryFindActiveCameraView(ECS::World& world, CityMeshViewState& outView)
{
    bool found = false;
    world.Query<ECS::Read<Components::Camera>, ECS::Read<Components::WorldTransform>>().Each(
        [&](ECS::EntityHandle entity,
            const Components::Camera&,
            const Components::WorldTransform& worldTransform)
        {
            if (found)
            {
                return;
            }
            const Components::Transform* localTransform = world.GetComponent<Components::Transform>(entity);
            if (worldTransform.HoldsPose(localTransform != nullptr))
            {
                outView.CameraPosition = worldTransform.Position - Mathematics::WorldPosition{};
                outView.CameraForward = Mathematics::Vector3(worldTransform.Basis[2]).NormalizeOr(kDefaultForward);
            }
            else
            {
                outView.CameraPosition = localTransform->Position - Mathematics::WorldPosition{};
                outView.CameraForward = Mathematics::Vector3(localTransform->Basis[2]).NormalizeOr(kDefaultForward);
            }
            outView.HasFrustum = false;
            found = true;
        });
    return found;
}

} // namespace

CityMeshStreamingSystem::CityMeshStreamingSystem(CityMeshStreamerConfig config, double frameBudgetMs)
    : m_Streamer(config), m_FrameBudgetMs(frameBudgetMs >= 0.0 ? frameBudgetMs : 0.0)
{
}

void CityMeshStreamingSystem::Update(ECS::World& world, float32)
{
    CityMeshViewState view{};
    if (!TryFindActiveCameraView(world, view))
    {
        view.CameraPosition = Mathematics::Vector3{0.0f, 0.0f, 0.0f};
        view.CameraForward = kDefaultForward;
        view.HasFrustum = false;
    }
    m_LastViewState = view;
    m_LastTelemetry = m_Streamer.Step(m_FrameBudgetMs, view);
}

void CityMeshStreamingSystem::SetRebuildCallback(CityChunkRebuildCallback callback)
{
    m_Streamer.SetRebuildCallback(std::move(callback));
}

uint64 CityMeshStreamingSystem::MarkDirty(CityChunkCoord coord,
                                          CityChunkDirtyFlags dirtyFlags,
                                          bool urgent)
{
    return m_Streamer.MarkDirty(coord, dirtyFlags, urgent);
}

} // namespace GameEngine::Scene
