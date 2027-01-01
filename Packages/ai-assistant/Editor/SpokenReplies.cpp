#include "SpokenReplies.h"

#include "Types/Utf8.h"
#include "UI/Controls/MarkdownText.h"

namespace GameEngine
{
namespace
{
// Keep long implementation reports readable on screen without occupying the speaker for minutes.
std::string Narration(const ConversationMessage& reply)
{
    constexpr size_t limit = 2400;
    auto text = MarkdownForSpeech(reply.Text);
    if (text.size() <= limit)
        return text;
    text.resize(Utf8PrefixLength(text, limit));
    const auto sentence = text.find_last_of(".!?\n");
    if (sentence != std::string::npos && sentence >= limit / 2)
        text.resize(sentence + 1);
    return text + "\nThe rest of the reply is on screen.";
}
} // namespace

void SpokenReplies::Follow(bool enabled, const Conversation& conversation)
{
    m_Enabled = false;
    Update(conversation, false);
    m_Enabled = enabled;
}

std::string SpokenReplies::Update(const Conversation& conversation, bool listening)
{
    const auto messages = conversation.Messages();
    if (messages.empty())
    {
        m_Observed = 0;
        return {};
    }
    // A turn number survives a retry and is never reused after clearing the conversation.
    size_t index = messages.size();
    while (index != 0 && conversation.TurnOf(index - 1) > m_Observed)
        --index;
    for (; index < messages.size(); ++index)
    {
        const auto& message = messages[index];
        if (message.Role != MessageRole::Assistant)
            continue;
        if (message.Status == MessageStatus::Queued || message.Status == MessageStatus::InProgress)
            break;
        m_Observed = conversation.TurnOf(index);
        if (m_Enabled && !listening && message.Status == MessageStatus::Complete)
            return Narration(message);
    }
    return {};
}

std::string SpokenReplies::Last(const Conversation& conversation) const
{
    const auto messages = conversation.Messages();
    for (auto it = messages.rbegin(); it != messages.rend(); ++it)
        if (it->Role == MessageRole::Assistant && it->Status == MessageStatus::Complete)
            return Narration(*it);
    return {};
}
} // namespace GameEngine
