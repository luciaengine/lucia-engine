#include "Engine/Loading/PortalPreloaderSystem.h"

#include "Components/Rendering/Camera.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"

#include <utility>

namespace GameEngine::Loading
{

namespace
{

constexpr Mathematics::Vector3 kDefaultForward{0.0f, 0.0f, 1.0f};

bool TryFindActiveCameraPose(ECS::World& world,
                             Mathematics::Vector3& outPosition,
                             Mathematics::Vector3& outForward)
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
                outPosition = worldTransform.Position - Mathematics::WorldPosition{};
                outForward = Mathematics::Vector3(worldTransform.Basis[2]).NormalizeOr(kDefaultForward);
            }
            else
            {
                outPosition = localTransform->Position - Mathematics::WorldPosition{};
                outForward = Mathematics::Vector3(localTransform->Basis[2]).NormalizeOr(kDefaultForward);
            }
            found = true;
        });
    return found;
}

} // namespace

PortalPreloaderSystem::PortalPreloaderSystem(PortalPreloaderConfig config, double frameBudgetMs)
    : m_Preloader(config), m_FrameBudgetMs(frameBudgetMs >= 0.0 ? frameBudgetMs : 0.0)
{
}

void PortalPreloaderSystem::Update(ECS::World& world, float32)
{
    Mathematics::Vector3 viewerPosition{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 viewerForward = kDefaultForward;
    if (TryFindActiveCameraPose(world, viewerPosition, viewerForward))
    {
        m_Preloader.UpdateViewer(viewerPosition, viewerForward);
    }
    m_LastTickResult = m_Preloader.Tick(m_FrameBudgetMs);
}

void PortalPreloaderSystem::SetCallbacks(PortalPrepareStepCallback prepareStep,
                                         PortalReleaseCallback onRelease,
                                         PortalCommitCallback onCommit)
{
    m_Preloader.SetCallbacks(std::move(prepareStep), std::move(onRelease), std::move(onCommit));
}

bool PortalPreloaderSystem::RegisterOrUpdatePortal(const PortalDescriptor& descriptor)
{
    return m_Preloader.RegisterOrUpdatePortal(descriptor);
}

bool PortalPreloaderSystem::RemovePortal(PortalId id)
{
    return m_Preloader.RemovePortal(id);
}

std::optional<PortalStatusInfo> PortalPreloaderSystem::GetPortalInfo(PortalId id) const
{
    return m_Preloader.GetPortalInfo(id);
}

std::optional<DestinationStatusInfo> PortalPreloaderSystem::GetDestinationInfo(std::string_view destinationKey) const
{
    return m_Preloader.GetDestinationInfo(destinationKey);
}

bool PortalPreloaderSystem::IsDestinationReady(std::string_view destinationKey) const
{
    const auto info = m_Preloader.GetDestinationInfo(destinationKey);
    return info.has_value() && info->State == PortalPreloadState::Ready;
}

bool PortalPreloaderSystem::IsDestinationPending(std::string_view destinationKey) const
{
    const auto info = m_Preloader.GetDestinationInfo(destinationKey);
    return info.has_value() &&
           (info->State == PortalPreloadState::Queued || info->State == PortalPreloadState::Preparing);
}

std::optional<PortalId> PortalPreloaderSystem::FindBestReadyPortal() const
{
    return m_Preloader.FindBestReadyPortal();
}

PortalCommitResult PortalPreloaderSystem::CommitPortal(PortalId id)
{
    return m_Preloader.CommitPortal(id);
}

PortalPreloaderStats PortalPreloaderSystem::GetStats() const
{
    return m_Preloader.GetStats();
}

} // namespace GameEngine::Loading
