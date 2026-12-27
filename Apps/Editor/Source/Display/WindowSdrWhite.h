#pragma once

#include "Platform/Display.h"

#include <cmath>
#include <span>

namespace GameEngine::Editor
{

/// The OS reference white last applied to one window. Zero uses the device paper white.
class WindowSdrWhite
{
  public:
    bool Update(std::span<const Platform::MonitorInfo> monitors, int monitorIndex)
    {
        float current = 0.0f;
        for (const auto& monitor : monitors)
        {
            if (monitor.index == monitorIndex)
            {
                current = monitor.sdrWhiteLevelNits;
                break;
            }
        }
        if (std::abs(current - m_Nits) <= 0.5f)
            return false;
        m_Nits = current;
        return true;
    }

    float Nits() const { return m_Nits; }

  private:
    float m_Nits = 0.0f;
};

} // namespace GameEngine::Editor
