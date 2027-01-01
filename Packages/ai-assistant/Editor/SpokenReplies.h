#pragma once

#include "Conversation.h"

namespace GameEngine
{
/// A reader advances exactly once per completed turn. Enabling it never replays old prompts.
class SpokenReplies
{
public:
    void Follow(bool enabled, const Conversation& conversation);
    bool Enabled() const { return m_Enabled; }
    std::string Update(const Conversation& conversation, bool listening);
    std::string Last(const Conversation& conversation) const;

private:
    bool m_Enabled = false;
    Conversation::TurnId m_Observed = 0;
};
} // namespace GameEngine
