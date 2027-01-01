#pragma once

#include "UI/TextCursor.h"
#include <chrono>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace GameEngine::UI
{
// An entry holds the state on the opposite side of one edit. Swapping it on
// undo/redo preserves the caret and selection without storing both strings.
class TextEditHistory
{
    using Clock = std::chrono::steady_clock;
    struct Entry
    {
        std::string Text;
        int Caret;
        int Start;
        int End;
        std::vector<TextCursor> Extra;
        size_t Bytes() const { return Text.size() + Extra.size() * sizeof(TextCursor); }
    };

    static constexpr size_t kMaxEntries = 64;
    static constexpr size_t kMaxBytes = 2 * 1024 * 1024;
    std::vector<Entry> m_Entries;
    size_t m_Position = 0;
    size_t m_Bytes = 0;
    int m_TypingCaret = -1;
    Clock::time_point m_LastTyping{};

  public:
    static void Record(std::unique_ptr<TextEditHistory>& history, const std::string& text,
                       int caret, int start, int end, const std::vector<TextCursor>& extra = {},
                       int nextTypingCaret = -1)
    {
        const size_t bytes = text.size() + extra.size() * sizeof(TextCursor);
        if (bytes > kMaxBytes)
        {
            history.reset();
            return;
        }
        if (!history)
            history = std::make_unique<TextEditHistory>();
        auto& h = *history;
        const auto now = Clock::now();
        const bool merge = nextTypingCaret >= 0 && h.m_TypingCaret == caret && start == end &&
                           extra.empty() && now - h.m_LastTyping < std::chrono::seconds(1);
        h.m_TypingCaret = extra.empty() ? nextTypingCaret : -1;
        h.m_LastTyping = now;
        if (merge)
            return;
        while (h.m_Entries.size() > h.m_Position)
        {
            h.m_Bytes -= h.m_Entries.back().Bytes();
            h.m_Entries.pop_back();
        }
        while (h.m_Entries.size() >= kMaxEntries || h.m_Bytes + bytes > kMaxBytes)
        {
            h.m_Bytes -= h.m_Entries.front().Bytes();
            h.m_Entries.erase(h.m_Entries.begin());
        }
        h.m_Entries.push_back({text, caret, start, end, extra});
        h.m_Bytes += bytes;
        h.m_Position = h.m_Entries.size();
    }

    bool Step(bool redo, std::string& text, int& caret, int& start, int& end,
              std::vector<TextCursor>* extra = nullptr)
    {
        m_TypingCaret = -1;
        if (redo ? m_Position == m_Entries.size() : m_Position == 0)
            return false;
        Entry& e = m_Entries[redo ? m_Position++ : --m_Position];
        m_Bytes -= e.Bytes();
        e.Text.swap(text);
        std::swap(e.Caret, caret);
        std::swap(e.Start, start);
        std::swap(e.End, end);
        if (extra)
            e.Extra.swap(*extra);
        m_Bytes += e.Bytes();
        if (m_Bytes > kMaxBytes)
        {
            // Evict the most distant history first, including oversized pastes.
            while (m_Position && m_Bytes > kMaxBytes)
            {
                m_Bytes -= m_Entries.front().Bytes();
                m_Entries.erase(m_Entries.begin());
                --m_Position;
            }
            while (m_Bytes > kMaxBytes)
            {
                m_Bytes -= m_Entries.back().Bytes();
                m_Entries.pop_back();
            }
        }
        return true;
    }
};
} // namespace GameEngine::UI
