#pragma once

#include "Conversation.h"
#include "JobSystem/JobChannel.h"

#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace GameEngine
{
class AgentConversationController;

/// The composer owns the draft. Only accepted requests cross into the project journal.
class PromptHistory
{
public:
    struct Draft
    {
        std::string Author, Source, Parent;
        bool Variation = false;
        uint64_t Epoch = 0;
    };

    struct Recovered
    {
        std::string Text, Parent, Error;
        std::vector<PromptFile> Files;
    };

    /// Clear associations on project switch. A conversation may outlive its project.
    bool CheckProject();
    std::string RequestId(const Conversation& conversation, size_t index) const;
    void Accepted(const Conversation& conversation, Draft draft);
    void Update(const AgentConversationController& controller);
    /// A timeline request loads its archived attachments on a blocking worker.
    std::optional<Recovered> TakeVariation();

private:
    uint64_t m_Epoch = 0;
    std::unordered_map<Conversation::TurnId, std::string> m_Requests;
    std::vector<Conversation::TurnId> m_Pending;
    JobSystem::TaskHandle m_Reading;
    Recovered m_Loading;
};
} // namespace GameEngine
