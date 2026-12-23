#include "Docking/FloatingWindowFullscreen.h"

namespace GameEngine::Editor
{

uintptr_t ResolveFullscreenToggleTarget(std::span<const FullscreenWindowCandidate> candidates,
                                        uintptr_t explicitTarget)
{
    if (explicitTarget != 0)
    {
        for (const auto& candidate : candidates)
        {
            if (candidate.handle == explicitTarget)
                return explicitTarget;
        }
    }

    for (const auto& candidate : candidates)
    {
        if (candidate.handle != 0 && candidate.isFocused)
            return candidate.handle;
    }

    for (const auto& candidate : candidates)
    {
        if (candidate.handle != 0)
            return candidate.handle;
    }

    return 0;
}

bool PrepareEnterWindowFullscreen(bool isAlwaysOnTop, FloatingWindowFullscreenState& state)
{
    state.savedAlwaysOnTop = true;
    state.wasAlwaysOnTopBeforeFullscreen = isAlwaysOnTop;
    return isAlwaysOnTop;
}

std::optional<bool> ResolveExitWindowFullscreenAlwaysOnTop(FloatingWindowFullscreenState& state)
{
    if (!state.savedAlwaysOnTop)
        return std::nullopt;
    const bool restore = state.wasAlwaysOnTopBeforeFullscreen;
    state.savedAlwaysOnTop = false;
    state.wasAlwaysOnTopBeforeFullscreen = false;
    return restore;
}

} // namespace GameEngine::Editor
