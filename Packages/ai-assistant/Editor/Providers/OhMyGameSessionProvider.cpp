#include "OhMyGameSessionProvider.h"

#include "PromptFiles/PromptFiles.h"

#include "Providers/CancelToken.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <string>
#include <utility>

namespace GameEngine
{
namespace
{
using Json = nlohmann::json;

constexpr size_t kMaxImagesPerTurn = 4;
constexpr std::chrono::milliseconds kTurnTimeout = std::chrono::minutes(10);

std::string StartFix(SetupSurface /*surface*/)
{
    return "Start OhMyGame (`omg open`) on this computer, or install it from ohmygame.ai.";
}

std::string ExtractSessionId(const Json& data)
{
    if (!data.is_object())
        return {};
    for (const char* key : {"chat", "chatId", "id"})
    {
        if (auto it = data.find(key); it != data.end() && it->is_string())
            return it->get<std::string>();
    }
    if (auto it = data.find("chat"); it != data.end() && it->is_object())
    {
        if (auto idIt = it->find("id"); idIt != it->end() && idIt->is_string())
            return idIt->get<std::string>();
    }
    return {};
}
} // namespace

OhMyGameSessionProvider::OhMyGameSessionProvider(std::filesystem::path workingDirectory,
                                                 std::filesystem::path homeDirectory)
    : m_WorkingDirectory(std::move(workingDirectory)), m_HomeDirectory(std::move(homeDirectory))
{
}

OhMyGameSessionProvider::OhMyGameSessionProvider(std::filesystem::path workingDirectory,
                                                 Editor::OhMyGame::Endpoint endpointOverride)
    : m_WorkingDirectory(std::move(workingDirectory)), m_EndpointOverride(std::move(endpointOverride))
{
}

std::optional<Editor::OhMyGame::Endpoint> OhMyGameSessionProvider::ConfiguredEndpoint() const
{
    if (m_EndpointOverride)
        return m_EndpointOverride;
    return Editor::OhMyGame::ReadEndpointFile(m_HomeDirectory);
}

ProviderCapabilities OhMyGameSessionProvider::Capabilities() const
{
    return {
        .Streams = false,
        .OwnsTranscript = true,
        .NeedsKey = false,
        .CanActWithTools = true,
        .SendsImages = true,
        .OpensProjectImages = true,
        .ReadsProjectFiles = true,
        .RequiresProjectImages = true,
        .MaxImages = kMaxImagesPerTurn,
    };
}

std::vector<SetupStep> OhMyGameSessionProvider::SetupPlan() const
{
    return {
        {.Name = "OhMyGame studio", .State = SetupStepState::Waiting, .Found = "Looking for a running OhMyGame daemon."},
        {.Name = "Project link", .State = SetupStepState::Waiting, .Found = "Uses OhMyGame's configured models and project AI board."},
    };
}

std::optional<SetupStep> OhMyGameSessionProvider::FindSetupProblemWithoutRunning(
    std::span<const std::filesystem::path> /*pathFolders*/) const
{
    if (ConfiguredEndpoint())
        return std::nullopt;
    return SetupStep{
        .Name = "OhMyGame studio",
        .State = SetupStepState::Failed,
        .Found = "No running OhMyGame endpoint file was found.",
        .Fix = StartFix(SetupSurface::Panel),
    };
}

SetupStatus OhMyGameSessionProvider::CheckSetup(const CancelToken& cancel,
                                                SetupSurface surface,
                                                const SetupStepSink& onStep) const
{
    SetupStatus status;
    std::optional<Editor::OhMyGame::Endpoint> endpoint = ConfiguredEndpoint();
    if (!endpoint)
    {
        SetupStep step{
            .Name = "OhMyGame studio",
            .State = SetupStepState::Failed,
            .Found = "OhMyGame endpoint file (run/endpoint.json) was not found.",
            .Fix = StartFix(surface),
        };
        if (onStep)
            onStep(step);
        status.Steps.push_back(std::move(step));
        status.Steps.push_back({
            .Name = "Project link",
            .State = SetupStepState::Waiting,
            .Found = "Checked once OhMyGame studio is running.",
        });
        return status;
    }

    if (!Editor::OhMyGame::CheckHealth(endpoint->Url, std::chrono::milliseconds(2000), &cancel.Flag()))
    {
        SetupStep step{
            .Name = "OhMyGame studio",
            .State = SetupStepState::Failed,
            .Found = "OhMyGame daemon at " + endpoint->Url + " did not answer /v1/health.",
            .Fix = StartFix(surface),
        };
        if (onStep)
            onStep(step);
        status.Steps.push_back(std::move(step));
        status.Steps.push_back({
            .Name = "Project link",
            .State = SetupStepState::Waiting,
            .Found = "Checked once OhMyGame studio is running.",
        });
        return status;
    }

    SetupStep studioStep{
        .Name = "OhMyGame studio",
        .State = SetupStepState::Passed,
        .Found = "Connected to OhMyGame at " + endpoint->Url + ".",
    };
    if (onStep)
        onStep(studioStep);
    status.Steps.push_back(std::move(studioStep));

    SetupStep projectStep{
        .Name = "Project link",
        .State = SetupStepState::Passed,
        .Found = "Uses OhMyGame's configured BYOK models, coding agents, and AI board.",
    };
    if (onStep)
        onStep(projectStep);
    status.Steps.push_back(std::move(projectStep));
    return status;
}

void OhMyGameSessionProvider::RunTurn(const AgentTurnRequest& request,
                                      AgentTurnEvents& events,
                                      const CancelToken& cancel)
{
    std::string refusal = PromptFiles::SendRefusal(request.Images, Capabilities());
    for (const auto& image : request.Images)
    {
        if (!refusal.empty())
            break;
        refusal = PromptFiles::ProjectImageRefusal(image, m_WorkingDirectory);
    }
    if (!refusal.empty())
    {
        TurnResult result;
        result.Error = std::move(refusal);
        events.OnFinished(result);
        return;
    }
    std::optional<Editor::OhMyGame::Endpoint> endpoint = ConfiguredEndpoint();
    if (!endpoint ||
        !Editor::OhMyGame::CheckHealth(endpoint->Url, std::chrono::milliseconds(2000), &cancel.Flag()))
    {
        TurnResult result;
        result.Outcome = cancel.IsCancelled() ? TurnOutcome::Stopped : TurnOutcome::Failed;
        result.NotReady = !cancel.IsCancelled();
        if (!cancel.IsCancelled())
            result.Error = "OhMyGame is not running. " + StartFix(SetupSurface::Panel);
        events.OnFinished(result);
        return;
    }

    Json payload = Json::object();
    payload["text"] = request.UserText;
    if (!request.SessionId.empty())
        payload["chat"] = request.SessionId;
    if (!request.Model.empty())
        payload["model"] = request.Model;

    if (!request.Images.empty())
    {
        Json images = Json::array();
        for (const auto& image : request.Images)
            images.push_back(image.BlockPath);
        payload["images"] = std::move(images);
    }

    const Editor::OhMyGame::CallResult call = Editor::OhMyGame::CallAndWait(
        *endpoint, "chat_send", payload.dump(), m_WorkingDirectory,
        /*approveYes=*/false, kTurnTimeout, &cancel.Flag());

    TurnResult result;
    if (call.Cancelled || cancel.IsCancelled())
    {
        result.Outcome = TurnOutcome::Stopped;
        events.OnFinished(result);
        return;
    }

    if (!call.Ok)
    {
        result.Outcome = TurnOutcome::Failed;
        result.SessionNotFound = (call.ErrorCode == "not_found" && !request.SessionId.empty());
        result.Error = !call.ErrorMessage.empty()
                           ? call.ErrorMessage
                           : "OhMyGame could not complete the chat request.";
        events.OnFinished(result);
        return;
    }

    if (!call.DataJson.empty())
    {
        const Json data = Json::parse(call.DataJson, nullptr, false);
        if (data.is_object())
        {
            const std::string sessionId = ExtractSessionId(data);
            if (!sessionId.empty())
                events.OnSessionId(sessionId);
            if (auto it = data.find("model"); it != data.end() && it->is_string())
                result.Model = it->get<std::string>();
            if (auto it = data.find("inputTokens"); it != data.end() && it->is_number_unsigned())
                result.InputTokens = it->get<uint64_t>();
            if (auto it = data.find("outputTokens"); it != data.end() && it->is_number_unsigned())
                result.OutputTokens = it->get<uint64_t>();
            if (auto it = data.find("costUsd"); it != data.end() && it->is_number())
                result.CostUsd = it->get<double>();
        }
    }

    result.Outcome = TurnOutcome::Succeeded;
    result.Text = call.Text;
    if (!result.Text.empty())
        events.OnTextDelta(result.Text);
    events.OnFinished(result);
}
} // namespace GameEngine
