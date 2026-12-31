#pragma once

#include "Editor/OhMyGame/OhMyGameClient.h"
#include "Providers/IAgentProvider.h"

#include <filesystem>
#include <optional>
#include <string_view>

namespace GameEngine
{
/// Connects the AI Assistant panel to the local OhMyGame studio daemon (`127.0.0.1` HTTP API).
/// Uses OhMyGame's own BYOK model providers, coding agents, and active project AI board context.
class OhMyGameSessionProvider final : public IAgentProvider
{
public:
    static constexpr std::string_view kId = "ohmygame";
    static constexpr std::string_view kDefaultExecutable = "omg";

    explicit OhMyGameSessionProvider(std::filesystem::path workingDirectory,
                                     std::filesystem::path homeDirectory = {});

    /// Testing constructor that targets an explicit OhMyGame endpoint instead of reading endpoint.json.
    OhMyGameSessionProvider(std::filesystem::path workingDirectory,
                            Editor::OhMyGame::Endpoint endpointOverride);

    std::string_view Id() const override { return kId; }
    ProviderCapabilities Capabilities() const override;

    SetupStatus CheckSetup(const CancelToken& cancel, SetupSurface surface,
                           const SetupStepSink& onStep) const override;
    std::vector<SetupStep> SetupPlan() const override;
    std::optional<SetupStep> FindSetupProblemWithoutRunning(
        std::span<const std::filesystem::path> pathFolders) const override;

    void RunTurn(const AgentTurnRequest& request, AgentTurnEvents& events,
                 const CancelToken& cancel) override;

private:
    std::optional<Editor::OhMyGame::Endpoint> ConfiguredEndpoint() const;

    std::filesystem::path m_WorkingDirectory;
    std::filesystem::path m_HomeDirectory;
    std::optional<Editor::OhMyGame::Endpoint> m_EndpointOverride;
};
} // namespace GameEngine
