#pragma once

#include <cstdint>

namespace GameEngine::Platform
{
/// Play a normalized, timed pulse on the current controller or device.
bool PlayInputRumble(float low, float high, std::uint32_t milliseconds);

/// Stop the input pulse immediately where the backend permits it.
void StopInputRumble();
}
