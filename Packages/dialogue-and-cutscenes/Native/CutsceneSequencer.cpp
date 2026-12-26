#include "CutsceneSequencer.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::DialogueAndCutscenes
{

const char* CueStateLabel(CueState state)
{
    switch (state)
    {
    case CueState::Waiting:
        return "Waiting";
    case CueState::Active:
        return "Active";
    case CueState::Completed:
        return "Completed";
    case CueState::Cancelled:
        return "Cancelled";
    }
    return "Unknown";
}

const char* CueLineEndReasonLabel(CueLineEndReason reason)
{
    switch (reason)
    {
    case CueLineEndReason::None:
        return "None";
    case CueLineEndReason::Completed:
        return "Completed";
    case CueLineEndReason::Skipped:
        return "Skipped";
    case CueLineEndReason::Interrupted:
        return "Interrupted";
    }
    return "Unknown";
}

const char* CueEventKindLabel(CueEventKind kind)
{
    switch (kind)
    {
    case CueEventKind::Spawned:
        return "Spawned";
    case CueEventKind::MessagePosted:
        return "MessagePosted";
    case CueEventKind::Activated:
        return "Activated";
    case CueEventKind::Completed:
        return "Completed";
    case CueEventKind::Cancelled:
        return "Cancelled";
    }
    return "Unknown";
}

std::vector<CueHandle> CutsceneSequencer::BeginLine(std::span<const CueDefinition> cues)
{
    if (!m_LiveCues.empty())
        CancelAllLive(CueLineEndReason::Interrupted);

    ++m_LineGeneration;
    m_ReceivedMessages.clear();
    m_LastEndReason = CueLineEndReason::None;
    m_LineStarted = true;

    std::vector<CueHandle> spawned;
    spawned.reserve(cues.size());

    for (std::size_t i = 0; i < cues.size(); ++i)
    {
        const CueDefinition& def = cues[i];
        ActiveCueSnapshot cue;
        cue.Handle = CueHandle{m_NextHandleId++};
        cue.DefinitionIndex = i;
        cue.CueType = def.CueType;
        cue.Payload = def.Payload;
        cue.WaitForMessage = def.WaitForMessage;
        cue.DelayRemainingSeconds = (std::isfinite(def.DelaySeconds) && def.DelaySeconds > 0.0f)
            ? def.DelaySeconds
            : 0.0f;
        cue.DurationSeconds = (std::isfinite(def.DurationSeconds) && def.DurationSeconds > 0.0f)
            ? def.DurationSeconds
            : 0.0f;
        cue.ElapsedActiveSeconds = 0.0f;
        cue.State = CueState::Waiting;

        spawned.push_back(cue.Handle);
        RecordEvent(CueEventKind::Spawned, cue.Handle, cue.CueType, cue.Payload);
        m_LiveCues.push_back(std::move(cue));
    }

    if (m_LiveCues.empty())
        m_LastEndReason = CueLineEndReason::Completed;

    return spawned;
}

void CutsceneSequencer::Step(float deltaSeconds)
{
    if (m_LiveCues.empty())
        return;

    const float dt = (std::isfinite(deltaSeconds) && deltaSeconds > 0.0f) ? deltaSeconds : 0.0f;
    const std::uint64_t generation = m_LineGeneration;

    // Collect handles present at the start of this step so callbacks mutating
    // the sequencer cannot invalidate iterators.
    std::vector<CueHandle> workList;
    workList.reserve(m_LiveCues.size());
    for (const ActiveCueSnapshot& cue : m_LiveCues)
        workList.push_back(cue.Handle);

    for (const CueHandle handle : workList)
    {
        if (m_LineGeneration != generation)
            return;

        auto it = std::find_if(m_LiveCues.begin(), m_LiveCues.end(),
                               [handle](const ActiveCueSnapshot& item) { return item.Handle == handle; });
        if (it == m_LiveCues.end())
            continue;

        float remainingDt = dt;
        if (it->State == CueState::Waiting)
        {
            if (it->DelayRemainingSeconds > 0.0f)
            {
                const float consumed = std::min(it->DelayRemainingSeconds, remainingDt);
                it->DelayRemainingSeconds = std::max(0.0f, it->DelayRemainingSeconds - consumed);
                remainingDt = std::max(0.0f, remainingDt - consumed);
            }

            if (it->DelayRemainingSeconds <= 0.0f && IsMessageSatisfied(it->WaitForMessage))
            {
                it->State = CueState::Active;
                ActiveCueSnapshot snapshot = *it;
                RecordEvent(CueEventKind::Activated, snapshot.Handle, snapshot.CueType, snapshot.Payload);
                if (m_OnActivate)
                    m_OnActivate(snapshot);

                if (m_LineGeneration != generation)
                    return;

                // Re-locate after callback in case another cue changed.
                it = std::find_if(m_LiveCues.begin(), m_LiveCues.end(),
                                  [handle](const ActiveCueSnapshot& item) { return item.Handle == handle; });
                if (it == m_LiveCues.end() || it->State != CueState::Active)
                    continue;
            }
        }

        if (it->State == CueState::Active)
        {
            it->ElapsedActiveSeconds += remainingDt;
            if (it->ElapsedActiveSeconds >= it->DurationSeconds)
            {
                it->ElapsedActiveSeconds = it->DurationSeconds;
                it->State = CueState::Completed;
                ActiveCueSnapshot snapshot = *it;
                m_LiveCues.erase(it);
                ++m_CompletedCount;
                RecordEvent(CueEventKind::Completed, snapshot.Handle, snapshot.CueType, snapshot.Payload);
                if (m_OnComplete)
                    m_OnComplete(snapshot);

                if (m_LineGeneration != generation)
                    return;
            }
        }
    }

    if (m_LineGeneration == generation && m_LiveCues.empty() && m_LineStarted)
        m_LastEndReason = CueLineEndReason::Completed;
}

void CutsceneSequencer::PostMessage(std::string_view message)
{
    if (message.empty())
        return;
    const std::string text(message);
    m_ReceivedMessages.insert(text);
    RecordEvent(CueEventKind::MessagePosted, {}, {}, text);
}

void CutsceneSequencer::SkipLine()
{
    ++m_SkipCount;
    CancelAllLive(CueLineEndReason::Skipped);
}

void CutsceneSequencer::Interrupt()
{
    CancelAllLive(CueLineEndReason::Interrupted);
}

void CutsceneSequencer::Reset()
{
    CancelAllLive(CueLineEndReason::Interrupted);
    m_ReceivedMessages.clear();
    m_EventLog.clear();
    m_CompletedCount = 0;
    m_CancelledCount = 0;
    m_SkipCount = 0;
    m_LastEndReason = CueLineEndReason::None;
    m_LineStarted = false;
}

std::vector<ActiveCueSnapshot> CutsceneSequencer::GetLiveCues() const
{
    return m_LiveCues;
}

void CutsceneSequencer::CancelAllLive(CueLineEndReason reason)
{
    ++m_LineGeneration;
    m_ReceivedMessages.clear();
    m_LastEndReason = reason;

    if (m_LiveCues.empty())
        return;

    std::vector<ActiveCueSnapshot> toCancel = std::move(m_LiveCues);
    m_LiveCues.clear();

    for (ActiveCueSnapshot& cue : toCancel)
    {
        cue.State = CueState::Cancelled;
        ++m_CancelledCount;
        RecordEvent(CueEventKind::Cancelled, cue.Handle, cue.CueType,
                    std::string(CueLineEndReasonLabel(reason)));
        if (m_OnCancel)
            m_OnCancel(cue);
    }
}

void CutsceneSequencer::RecordEvent(CueEventKind kind, CueHandle handle, std::string cueType, std::string detail)
{
    CueEventRecord rec;
    rec.Kind = kind;
    rec.Handle = handle;
    rec.CueType = std::move(cueType);
    rec.Detail = std::move(detail);
    m_EventLog.push_back(std::move(rec));
}

bool CutsceneSequencer::IsMessageSatisfied(const std::string& message) const
{
    if (message.empty())
        return true;
    return m_ReceivedMessages.find(message) != m_ReceivedMessages.end();
}

} // namespace GameEngine::DialogueAndCutscenes
