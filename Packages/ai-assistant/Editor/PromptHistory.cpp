#include "PromptHistory.h"

#include "AgentConversationController.h"
#include "AssistantActionLedger.h"
#include "CreatorSession/CreatorReferences.h"
#include "CreatorSession/CreatorSessionService.h"

#include <algorithm>
#include <utility>

namespace GameEngine
{
namespace
{
using CreatorSession::CreatorSessionService;

std::string_view StatusText(MessageStatus status)
{
    switch (status)
    {
    case MessageStatus::Complete: return "Completed";
    case MessageStatus::Failed: return "Failed";
    case MessageStatus::Stopped: return "Stopped";
    case MessageStatus::Cancelled: return "Canceled";
    default: return {};
    }
}

std::string_view ActionText(AssistantActionState state)
{
    switch (state)
    {
    case AssistantActionState::Done: return "Done";
    case AssistantActionState::Failed: return "Failed";
    case AssistantActionState::Refused: return "Refused";
    case AssistantActionState::Declined: return "Declined";
    case AssistantActionState::Cancelled: return "Canceled";
    case AssistantActionState::Waiting: return "Waiting";
    }
    return {};
}
} // namespace

bool PromptHistory::CheckProject()
{
    const auto epoch = CreatorSessionService::Get().Session().Epoch();
    if (m_Epoch == epoch)
        return false;
    const bool changed = m_Epoch != 0;
    m_Requests.clear();
    m_Pending.clear();
    m_Reading = {};
    m_Loading = {};
    m_Epoch = epoch;
    return changed;
}

std::string PromptHistory::RequestId(const Conversation& conversation, size_t index) const
{
    const auto found = m_Requests.find(conversation.TurnOf(index));
    return found == m_Requests.end() ? std::string() : found->second;
}

void PromptHistory::Accepted(const Conversation& conversation, Draft draft)
{
    CheckProject();
    if (conversation.Messages().empty() || (draft.Epoch && draft.Epoch != m_Epoch))
        return;
    const auto turn = conversation.TurnOf(conversation.Messages().size() - 1);
    const auto* user = conversation.UserMessage(turn);
    const auto* reply = conversation.Reply(turn);
    if (!user || !reply || m_Requests.contains(turn))
        return;
    auto id = CreatorSessionService::Get().RecordRequest(draft.Variation ? "variation" : "prompt",
        draft.Author.empty() ? "You" : draft.Author, draft.Source.empty() ? "Keyboard" : draft.Source,
        user->Text, user->Files, {{"mode", "chat"}, {"provider", reply->ProviderId}, {"model", reply->Model}},
        std::move(draft.Parent));
    if (id.empty())
        return;
    m_Requests.emplace(turn, std::move(id));
    m_Pending.push_back(turn);
}

void PromptHistory::Update(const AgentConversationController& controller)
{
    CheckProject();
    const auto& conversation = controller.GetConversation();
    if (conversation.Messages().empty())
        m_Requests.clear();
    std::erase_if(m_Pending, [&](auto turn) {
        const auto* reply = conversation.Reply(turn);
        const auto request = m_Requests.find(turn);
        if (!reply || request == m_Requests.end())
            return true;
        const auto status = StatusText(reply->Status);
        if (status.empty())
            return false;
        nlohmann::json details = {{"status", status}, {"provider", reply->ProviderId},
                                  {"model", reply->AnsweredModel.empty() ? reply->Model : reply->AnsweredModel}};
        for (const auto& action : controller.Actions())
        {
            if (action.Turn != turn)
                continue;
            // Do not log raw tool arguments or service responses.
            details["actions"].push_back({{"tool", action.Tool}, {"state", ActionText(action.State)},
                {"subject", action.Subject}, {"undoId", action.UndoEntryId}, {"undo", action.UndoName}});
        }
        CreatorSessionService::Get().Session().Record("reply", "Lucia", std::string(status),
            reply->Text.empty() ? std::string(status) : reply->Text, std::move(details), request->second);
        return true;
    });
}

std::optional<PromptHistory::Recovered> PromptHistory::TakeVariation()
{
    CheckProject();
    auto& service = CreatorSessionService::Get();
    if (auto id = service.TakeVariation(); !id.empty())
    {
        m_Reading = {};
        m_Loading = {};
        const auto* request = service.Session().Timeline().Find(id);
        if (!request)
            return std::nullopt;
        m_Loading.Text = request->DraftText();
        m_Loading.Parent = std::move(id);
        const auto source = CreatorSession::References::ForActivity(request);
        if (source.Type == CreatorSession::References::Source::Kind::None)
            return std::exchange(m_Loading, {});
        if (source.CanRead())
        {
            m_Reading = service.ReferenceJobs().Submit([project = service.BoundProjectRoot(), source] {
                return CreatorSession::References::Read(project, source);
            });
        }
        if (!m_Reading.IsValid())
        {
            m_Loading.Error = source.CanRead() ? "Could not open the original files."
                                               : "References are still saving. Try again in a moment.";
            return std::exchange(m_Loading, {});
        }
    }
    if (!m_Reading.IsValid() || !m_Reading.IsDone())
        return std::nullopt;
    if (!m_Reading.TryGetResult(m_Loading.Files) || m_Loading.Files.empty())
        m_Loading.Error = "The original files could not be verified. Your draft is unchanged.";
    m_Reading = {};
    return std::exchange(m_Loading, {});
}
} // namespace GameEngine
