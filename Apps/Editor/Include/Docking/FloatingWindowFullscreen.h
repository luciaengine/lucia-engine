#pragma once

#include <cstdint>
#include <optional>
#include <span>

namespace GameEngine::Editor
{

/// Saved window state across fullscreen transitions for floating dock windows.
struct FloatingWindowFullscreenState
{
    bool savedAlwaysOnTop = false;
    bool wasAlwaysOnTopBeforeFullscreen = false;
};

/// Lightweight descriptor of an open editor window considered for fullscreen toggling.
struct FullscreenWindowCandidate
{
    uintptr_t handle = 0;
    bool isFocused = false;
    bool isFloating = false;
};

/// Resolves which window should toggle fullscreen:
/// 1. \p explicitTarget if non-zero and present in \p candidates;
/// 2. the first focused candidate (supporting fullscreen on active floating dock windows);
/// 3. the first candidate (typically the main editor window);
/// 4. 0 when no valid candidate exists.
uintptr_t ResolveFullscreenToggleTarget(std::span<const FullscreenWindowCandidate> candidates,
                                        uintptr_t explicitTarget = 0);

/// Records \p isAlwaysOnTop before entering fullscreen on a floating dock window.
/// Returns true when AlwaysOnTop should be cleared prior to entering fullscreen.
bool PrepareEnterWindowFullscreen(bool isAlwaysOnTop, FloatingWindowFullscreenState& state);

/// Returns the saved AlwaysOnTop state to restore after exiting fullscreen (if one was saved)
/// and clears \p state.
std::optional<bool> ResolveExitWindowFullscreenAlwaysOnTop(FloatingWindowFullscreenState& state);

} // namespace GameEngine::Editor
