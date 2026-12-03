#include "Platform/SystemMetrics.h"

namespace GameEngine::Platform
{
namespace
{
// Android and iOS give an application no user setting for these two timings.
// The values are the fixed timings of Android's text controls; iOS publishes none.
constexpr std::chrono::milliseconds kCaretBlinkHalfPeriod{500};
constexpr std::chrono::milliseconds kDoubleTapInterval{300};
} // namespace

std::optional<std::chrono::milliseconds> GetCaretBlinkHalfPeriod()
{
    return kCaretBlinkHalfPeriod;
}

std::chrono::milliseconds GetDoubleClickInterval()
{
    return kDoubleTapInterval;
}

} // namespace GameEngine::Platform
