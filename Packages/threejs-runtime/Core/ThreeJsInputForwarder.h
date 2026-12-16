#pragma once

#include "BrowserShims.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Input
{
class InputSystem;
}

namespace GameEngine::ThreeJsRuntime
{

class ThreeJsSession;

/// Tracks keyboard, pointer, hover, modifier, and wheel state from Lucia's InputSystem and dispatches
/// standard DOM keyboard/pointer/wheel/contextmenu events into an active ThreeJsSession.
class ThreeJsInputForwarder
{
public:
    static std::string DomKeyFromCode(std::string_view code, bool shiftDown = false);
    static size_t TrackedKeyCount();

    void ForwardInput(ThreeJsSession& session, Input::InputSystem* input);
    void ReleaseAll(ThreeJsSession* session, Input::InputSystem* input);
    bool DispatchTouchEvent(ThreeJsSession& session, std::string_view type,
                            const std::vector<BrowserShims::TouchPoint>& changedTouches, bool shiftKey = false,
                            bool ctrlKey = false, bool altKey = false, bool metaKey = false);

private:
    void EnsureScrollActionsRegistered(Input::InputSystem& input);
    void SetScrollContextEnabled(Input::InputSystem* input, bool enabled);

    static constexpr size_t kMaxTrackedKeys = 96;
    std::array<bool, kMaxTrackedKeys> m_PrevKeyDown{};
    std::array<bool, 3> m_PrevMouseButtons{};
    float m_PrevMouseX = 0.0f;
    float m_PrevMouseY = 0.0f;
    bool m_HasPrevMousePos = false;
    bool m_ScrollContextRegistered = false;
    std::chrono::steady_clock::time_point m_LastLeftClickTime{};
    float m_LastLeftClickX = 0.0f;
    float m_LastLeftClickY = 0.0f;
    bool m_HasLastLeftClick = false;
    bool m_HostPointerLockRequested = false;
    bool m_PrevPointerLocked = false;
    struct GamepadSnapshot
    {
        bool Connected = false;
        std::array<float, 4> Axes{};
        std::array<float, 17> Buttons{};
    };
    std::array<GamepadSnapshot, 4> m_PrevGamepads{};
};

} // namespace GameEngine::ThreeJsRuntime
