#include "Logger/DebugOverlayModel.h"

#include <algorithm>
#include <limits>

namespace Logger
{

DebugOverlayModel::DebugOverlayModel(size_t frameWindow)
    : m_FrameWindow(std::max<size_t>(1, frameWindow))
{
}

void DebugOverlayModel::RecordFrameTimeMs(double frameMs)
{
    if (frameMs <= 0.0)
        return;
    m_FrameTimesMs.push_back(frameMs);
    while (m_FrameTimesMs.size() > m_FrameWindow)
        m_FrameTimesMs.pop_front();
}

FrameStatsSnapshot DebugOverlayModel::ComputeFrameStats() const
{
    FrameStatsSnapshot s{};
    if (m_FrameTimesMs.empty())
        return s;

    s.LastFrameMs = m_FrameTimesMs.back();
    s.MinFrameMs = std::numeric_limits<double>::infinity();
    s.MaxFrameMs = 0.0;
    double sum = 0.0;
    for (double t : m_FrameTimesMs)
    {
        sum += t;
        s.MinFrameMs = std::min(s.MinFrameMs, t);
        s.MaxFrameMs = std::max(s.MaxFrameMs, t);
    }
    s.AvgFrameMs = sum / static_cast<double>(m_FrameTimesMs.size());
    s.Fps = (s.AvgFrameMs > 1e-6) ? (1000.0 / s.AvgFrameMs) : 0.0;
    return s;
}

RemoteConsoleSession::RemoteConsoleSession(ConsoleVariables& cvars, std::string_view sessionToken)
    : m_CVars(cvars), m_Token(sessionToken)
{
}

CVarCommandResult RemoteConsoleSession::HandleRequest(std::string_view token, std::string_view commandLine)
{
    if (!ValidateToken(token))
        return CVarCommandResult{false, "Unauthorized: invalid remote console token.", false};
    return m_CVars.ExecuteCommand(commandLine);
}

} // namespace Logger
