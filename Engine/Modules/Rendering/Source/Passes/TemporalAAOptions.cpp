#include "Rendering/Passes/TemporalAAOptions.h"

#include "Types/ParseNumber.h"

#include <atomic>
#include <cstdlib>

namespace GameEngine {
namespace Rendering {
namespace Passes {
namespace {

bool ReadEnvFlagEnabled(const char* name)
{
    const char* raw = std::getenv(name);
    if (!raw || !*raw)
        return false;
    const auto parsed = ParseInt(raw);
    return parsed.has_value() && *parsed != 0;
}

std::atomic<bool> g_TaaSubpixelCorrection{true};
std::atomic<bool> g_UseTemporalSuperResolution{ReadEnvFlagEnabled("GE_USE_TSR")};

} // namespace

bool IsTaaSubpixelCorrectionEnabled()
{
    return g_TaaSubpixelCorrection.load(std::memory_order_relaxed);
}

void SetTaaSubpixelCorrectionEnabled(bool enabled)
{
    g_TaaSubpixelCorrection.store(enabled, std::memory_order_relaxed);
}

bool IsTemporalSuperResolutionEnabled()
{
    return g_UseTemporalSuperResolution.load(std::memory_order_relaxed);
}

void SetTemporalSuperResolutionEnabled(bool enabled)
{
    g_UseTemporalSuperResolution.store(enabled, std::memory_order_relaxed);
}

} // namespace Passes
} // namespace Rendering
} // namespace GameEngine
