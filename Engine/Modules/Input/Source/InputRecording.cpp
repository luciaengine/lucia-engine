#include "Input/InputRecording.h"

#include "Mathematics/Interpolation.h"
#include "Types/FormatNumber.h"
#include "Types/StringUtils.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <sstream>

namespace GameEngine::Input
{

void InputRecording::RecordEvent(RecordedInputEvent event)
{
    if (event.FrameIndex + 1 > TotalFrames)
        TotalFrames = event.FrameIndex + 1;
    Events.push_back(std::move(event));
}

void InputRecording::RecordMarker(uint64 frameIndex, std::string_view markerName)
{
    RecordedInputEvent ev{};
    ev.FrameIndex = frameIndex;
    ev.Kind = RecordedEventKind::Marker;
    ev.MarkerName = std::string(markerName);
    RecordEvent(std::move(ev));
}

void InputRecording::RecordCheckpoint(uint64 frameIndex, uint64 stateHash)
{
    Checkpoints.push_back(FrameStateCheckpoint{frameIndex, stateHash});
}

bool InputRecording::FindMarkerFrame(std::string_view markerName, uint64& outFrame) const
{
    for (const auto& ev : Events)
    {
        if (ev.Kind == RecordedEventKind::Marker && ev.MarkerName == markerName)
        {
            outFrame = ev.FrameIndex;
            return true;
        }
    }
    return false;
}

std::string InputRecording::ToJsonString() const
{
    nlohmann::json doc;
    doc["version"] = kFormatVersion;
    doc["name"] = Name;
    doc["seed"] = Seed;
    doc["fixedDeltaSeconds"] = FixedDeltaSeconds;
    doc["totalFrames"] = TotalFrames;

    nlohmann::json eventsJson = nlohmann::json::array();
    for (const auto& ev : Events)
    {
        nlohmann::json item;
        item["frame"] = ev.FrameIndex;
        item["kind"] = static_cast<uint8>(ev.Kind);
        item["code"] = ev.Code;
        item["action"] = ev.Action;
        item["modifiers"] = ev.Modifiers;
        item["x"] = ev.ValueX;
        item["y"] = ev.ValueY;
        if (!ev.MarkerName.empty())
            item["marker"] = ev.MarkerName;
        eventsJson.push_back(std::move(item));
    }
    doc["events"] = std::move(eventsJson);

    nlohmann::json checkpointsJson = nlohmann::json::array();
    for (const auto& cp : Checkpoints)
    {
        checkpointsJson.push_back({{"frame", cp.FrameIndex}, {"hash", cp.StateHash}});
    }
    doc["checkpoints"] = std::move(checkpointsJson);
    return doc.dump(2);
}

bool InputRecording::FromJsonString(std::string_view jsonText,
                                    InputRecording& outRecording,
                                    std::string* outError)
{
    nlohmann::json doc;
    try
    {
        doc = nlohmann::json::parse(jsonText.begin(), jsonText.end());
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = e.what();
        return false;
    }

    if (!doc.is_object())
    {
        if (outError)
            *outError = "Input recording root must be a JSON object.";
        return false;
    }

    InputRecording parsed{};
    parsed.Name = doc.value("name", std::string{});
    parsed.Seed = doc.value("seed", uint64{0});
    parsed.FixedDeltaSeconds = doc.value("fixedDeltaSeconds", 1.0f / 60.0f);
    parsed.TotalFrames = doc.value("totalFrames", uint64{0});

    if (doc.contains("events") && doc["events"].is_array())
    {
        for (const auto& item : doc["events"])
        {
            if (!item.is_object())
                continue;
            RecordedInputEvent ev{};
            ev.FrameIndex = item.value("frame", uint64{0});
            ev.Kind = static_cast<RecordedEventKind>(item.value("kind", uint8{0}));
            ev.Code = item.value("code", int32{0});
            ev.Action = item.value("action", int32{0});
            ev.Modifiers = item.value("modifiers", int32{0});
            ev.ValueX = item.value("x", 0.0f);
            ev.ValueY = item.value("y", 0.0f);
            ev.MarkerName = item.value("marker", std::string{});
            parsed.Events.push_back(std::move(ev));
        }
    }

    if (doc.contains("checkpoints") && doc["checkpoints"].is_array())
    {
        for (const auto& cp : doc["checkpoints"])
        {
            if (!cp.is_object())
                continue;
            parsed.Checkpoints.push_back(FrameStateCheckpoint{
                cp.value("frame", uint64{0}),
                cp.value("hash", uint64{0}),
            });
        }
    }

    outRecording = std::move(parsed);
    return true;
}

void InputReplayController::Load(const InputRecording* recording)
{
    m_Recording = recording;
    Stop();
}

void InputReplayController::Play()
{
    if (!m_Recording)
        return;
    m_StopAtFrame = UINT64_MAX;
    m_State = ReplayState::Playing;
}

void InputReplayController::Pause()
{
    if (m_State == ReplayState::Playing)
        m_State = ReplayState::Paused;
}

void InputReplayController::Stop()
{
    m_CurrentFrame = 0;
    m_StopAtFrame = UINT64_MAX;
    m_NextEventIndex = 0;
    m_NextCheckpointIndex = 0;
    m_LastDivergence = {};
    m_State = ReplayState::Stopped;
}

void InputReplayController::RewindCursorsTo(uint64 frameIndex)
{
    m_NextEventIndex = 0;
    m_NextCheckpointIndex = 0;
    if (!m_Recording)
        return;
    while (m_NextEventIndex < m_Recording->Events.size() &&
           m_Recording->Events[m_NextEventIndex].FrameIndex < frameIndex)
    {
        ++m_NextEventIndex;
    }
    while (m_NextCheckpointIndex < m_Recording->Checkpoints.size() &&
           m_Recording->Checkpoints[m_NextCheckpointIndex].FrameIndex < frameIndex)
    {
        ++m_NextCheckpointIndex;
    }
}

void InputReplayController::SeekToFrame(uint64 frameIndex)
{
    if (!m_Recording)
        return;
    m_CurrentFrame = std::min(frameIndex, m_Recording->TotalFrames);
    RewindCursorsTo(m_CurrentFrame);
    m_LastDivergence = {};
    if (m_State == ReplayState::PausedOnDivergence || m_State == ReplayState::Finished)
        m_State = ReplayState::Paused;
}

bool InputReplayController::RunToMarker(std::string_view markerName)
{
    if (!m_Recording)
        return false;
    uint64 markerFrame = 0;
    if (!m_Recording->FindMarkerFrame(markerName, markerFrame))
        return false;
    m_StopAtFrame = markerFrame;
    m_State = ReplayState::Playing;
    return true;
}

bool InputReplayController::StepFrame(std::vector<RecordedInputEvent>& outEvents,
                                      uint64* actualStateHash)
{
    outEvents.clear();
    if (!m_Recording)
        return false;
    if (m_State == ReplayState::PausedOnDivergence || m_State == ReplayState::Finished)
        return false;
    if (m_CurrentFrame >= m_Recording->TotalFrames)
    {
        m_State = ReplayState::Finished;
        return false;
    }

    const uint64 frame = m_CurrentFrame;
    while (m_NextEventIndex < m_Recording->Events.size() &&
           m_Recording->Events[m_NextEventIndex].FrameIndex == frame)
    {
        outEvents.push_back(m_Recording->Events[m_NextEventIndex]);
        ++m_NextEventIndex;
    }

    if (actualStateHash)
    {
        while (m_NextCheckpointIndex < m_Recording->Checkpoints.size() &&
               m_Recording->Checkpoints[m_NextCheckpointIndex].FrameIndex == frame)
        {
            const uint64 expected = m_Recording->Checkpoints[m_NextCheckpointIndex].StateHash;
            ++m_NextCheckpointIndex;
            if (*actualStateHash != expected)
            {
                m_LastDivergence = DivergenceInfo{frame, expected, *actualStateHash};
                m_State = ReplayState::PausedOnDivergence;
                return false;
            }
        }
    }

    ++m_CurrentFrame;
    if (m_CurrentFrame >= m_Recording->TotalFrames)
        m_State = ReplayState::Finished;
    else if (m_CurrentFrame >= m_StopAtFrame)
    {
        m_StopAtFrame = UINT64_MAX;
        m_State = ReplayState::Paused;
    }
    return true;
}

namespace
{

float64 PercentileNearestRank(const std::vector<float64>& sorted, float64 fraction)
{
    if (sorted.empty())
        return 0.0;
    const double rank = std::ceil(Math::Clamp01(fraction) * static_cast<double>(sorted.size()));
    const size_t idx = (rank <= 1.0) ? 0u : std::min(static_cast<size_t>(rank) - 1u, sorted.size() - 1u);
    return sorted[idx];
}

} // namespace

FrameBudgetReport FrameBudgetEvaluator::Evaluate(const std::vector<float64>& frameTimesMs,
                                                 const FrameBudgetSpec& budget)
{
    FrameBudgetReport report{};
    report.SampleCount = frameTimesMs.size();
    if (frameTimesMs.empty())
        return report;

    std::vector<float64> sorted = frameTimesMs;
    std::sort(sorted.begin(), sorted.end());
    report.P50Ms = PercentileNearestRank(sorted, 0.50);
    report.P95Ms = PercentileNearestRank(sorted, 0.95);
    report.P99Ms = PercentileNearestRank(sorted, 0.99);
    report.MaxMs = sorted.back();

    std::vector<std::string> failures;
    auto checkLimit = [&](const char* label, float64 actual, float64 limit) {
        if (limit > 0.0 && actual > limit)
        {
            report.Passed = false;
            failures.push_back(std::string(label) + " " + FormatFixed(actual, 2) +
                               " ms > budget " + FormatFixed(limit, 2) + " ms");
        }
    };

    checkLimit("p50", report.P50Ms, budget.MaxP50Ms);
    checkLimit("p95", report.P95Ms, budget.MaxP95Ms);
    checkLimit("p99", report.P99Ms, budget.MaxP99Ms);
    checkLimit("max", report.MaxMs, budget.MaxSingleFrameMs);
    report.FailureReason = Join(failures, "; ");
    return report;
}

} // namespace GameEngine::Input
