#pragma once

// Counts observed device frame advances for a resource ring.

#include <cstdint>

namespace GameEngine::Rendering
{

// The device token detects advances when its pacing slot wraps. Each new token
// advances a caller's resource ring by one, regardless of how many device
// frames elapsed since that caller last used the ring.
class DeviceFrameCounter
{
public:
    // This device frame's counter, stepped iff the token changed since the last call.
    // Idempotent within a device frame, so several observers of the same frame (a
    // per-view declaration, a second subsystem entry point) all select the same
    // element; a repeated token holds the counter rather than spending rotation
    // margin inside one frame.
    uint64_t Tick(uint32_t deviceFrameToken)
    {
        if (m_Started && deviceFrameToken != m_LastDeviceFrameToken)
            ++m_Counter;
        m_LastDeviceFrameToken = deviceFrameToken;
        m_Started = true;
        return m_Counter;
    }

private:
    uint64_t m_Counter = 0;
    uint32_t m_LastDeviceFrameToken = 0;
    bool m_Started = false; // false until the first Tick, which claims counter 0
};

} // namespace GameEngine::Rendering
