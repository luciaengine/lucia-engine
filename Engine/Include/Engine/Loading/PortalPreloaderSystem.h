#pragma once

#include "Core/EngineAPI.h"
#include "ECS/Systems.h"
#include "Engine/Loading/PortalPreloader.h"

#include <optional>
#include <string_view>

namespace GameEngine::Loading
{

/// ECS system ticking PortalPreloader budgets around the active camera WorldTransform
/// and exposing ready/pending destination state.
class PortalPreloaderSystem : public ECS::ISystem
{
public:
    static constexpr ECS::SystemCadence Cadence = ECS::SystemCadence::Frame;

    GE_API explicit PortalPreloaderSystem(PortalPreloaderConfig config = {}, double frameBudgetMs = 2.0);

    const char* GetName() const override { return "PortalPreloaderSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    GE_API void Update(ECS::World& world, float32 deltaTime) override;

    PortalPreloader& GetPreloader() { return m_Preloader; }
    const PortalPreloader& GetPreloader() const { return m_Preloader; }

    void SetFrameBudgetMs(double budgetMs) { m_FrameBudgetMs = budgetMs >= 0.0 ? budgetMs : 0.0; }
    double GetFrameBudgetMs() const { return m_FrameBudgetMs; }

    GE_API void SetCallbacks(PortalPrepareStepCallback prepareStep,
                             PortalReleaseCallback onRelease = {},
                             PortalCommitCallback onCommit = {});

    GE_API bool RegisterOrUpdatePortal(const PortalDescriptor& descriptor);
    GE_API bool RemovePortal(PortalId id);

    GE_API std::optional<PortalStatusInfo> GetPortalInfo(PortalId id) const;
    GE_API std::optional<DestinationStatusInfo> GetDestinationInfo(std::string_view destinationKey) const;
    GE_API bool IsDestinationReady(std::string_view destinationKey) const;
    GE_API bool IsDestinationPending(std::string_view destinationKey) const;
    GE_API std::optional<PortalId> FindBestReadyPortal() const;
    GE_API PortalCommitResult CommitPortal(PortalId id);
    GE_API PortalPreloaderStats GetStats() const;

    const PortalTickResult& GetLastTickResult() const { return m_LastTickResult; }

private:
    PortalPreloader m_Preloader;
    double m_FrameBudgetMs = 2.0;
    PortalTickResult m_LastTickResult{};
};

} // namespace GameEngine::Loading
