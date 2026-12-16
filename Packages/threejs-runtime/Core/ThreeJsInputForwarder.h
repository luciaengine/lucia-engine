#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <string>
#include <string_view>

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
};

} // namespace GameEngine::ThreeJsRuntime
