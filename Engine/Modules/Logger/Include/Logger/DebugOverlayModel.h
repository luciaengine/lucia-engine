#pragma once

#include "Logger/ConsoleVariables.h"
#include "Logger/LogLevel.h"

#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <vector>

namespace Logger
{

struct FrameStatsSnapshot
{
    double LastFrameMs = 0.0;
    double AvgFrameMs = 0.0;
    double Fps = 0.0;
    double MinFrameMs = 0.0;
    double MaxFrameMs = 0.0;
};

/// Lightweight in-game debug overlay stats & log-filter model paired with Logger::RingBufferSink.
class DebugOverlayModel
{
  public:
    explicit DebugOverlayModel(size_t frameWindow = 120);

    void RecordFrameTimeMs(double frameMs);
    FrameStatsSnapshot ComputeFrameStats() const;

    void SetEnabled(bool enabled) { m_Enabled = enabled; }
    bool IsEnabled() const { return m_Enabled; }

  private:
    bool m_Enabled = false;
    size_t m_FrameWindow = 120;
    std::deque<double> m_FrameTimesMs;
};

/// Token-authenticated loopback remote console session dispatching into ConsoleVariables.
class RemoteConsoleSession
{
  public:
    RemoteConsoleSession(ConsoleVariables& cvars, std::string_view sessionToken);

    bool ValidateToken(std::string_view token) const { return !m_Token.empty() && token == m_Token; }
    CVarCommandResult HandleRequest(std::string_view token, std::string_view commandLine);

    void RotateToken(std::string_view newToken) { m_Token = std::string(newToken); }

  private:
    ConsoleVariables& m_CVars;
    std::string m_Token;
};

} // namespace Logger
