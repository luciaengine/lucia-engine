#include "ThreeJsInputForwarder.h"

#include "ThreeJsSession.h"

#include "Input/GamepadCodes.h"
#include "Input/InputSystem.h"
#include "Input/KeyCodes.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>

namespace GameEngine::ThreeJsRuntime
{

namespace
{

constexpr Input::ContextId kThreeJsScrollContext = Input::HashInput("ThreeJs.ViewportScroll");
constexpr Input::ActionId kThreeJsScrollXAction = Input::HashInput("ThreeJs.ScrollX");
constexpr Input::ActionId kThreeJsScrollYAction = Input::HashInput("ThreeJs.ScrollY");

struct KeyDomMapping
{
    int KeyCode;
    const char* DomCode;
    const char* DomKey;
    const char* ShiftDomKey;
};

constexpr KeyDomMapping kTrackedKeys[] = {
    // Letters A-Z
    {Input::kKeyCode_A, "KeyA", "a", "A"},
    {Input::kKeyCode_B, "KeyB", "b", "B"},
    {Input::kKeyCode_C, "KeyC", "c", "C"},
    {Input::kKeyCode_D, "KeyD", "d", "D"},
    {Input::kKeyCode_E, "KeyE", "e", "E"},
    {Input::kKeyCode_F, "KeyF", "f", "F"},
    {Input::kKeyCode_G, "KeyG", "g", "G"},
    {Input::kKeyCode_H, "KeyH", "h", "H"},
    {Input::kKeyCode_I, "KeyI", "i", "I"},
    {Input::kKeyCode_J, "KeyJ", "j", "J"},
    {Input::kKeyCode_K, "KeyK", "k", "K"},
    {Input::kKeyCode_L, "KeyL", "l", "L"},
    {Input::kKeyCode_M, "KeyM", "m", "M"},
    {Input::kKeyCode_N, "KeyN", "n", "N"},
    {Input::kKeyCode_O, "KeyO", "o", "O"},
    {Input::kKeyCode_P, "KeyP", "p", "P"},
    {Input::kKeyCode_Q, "KeyQ", "q", "Q"},
    {Input::kKeyCode_R, "KeyR", "r", "R"},
    {Input::kKeyCode_S, "KeyS", "s", "S"},
    {Input::kKeyCode_T, "KeyT", "t", "T"},
    {Input::kKeyCode_U, "KeyU", "u", "U"},
    {Input::kKeyCode_V, "KeyV", "v", "V"},
    {Input::kKeyCode_W, "KeyW", "w", "W"},
    {Input::kKeyCode_X, "KeyX", "x", "X"},
    {Input::kKeyCode_Y, "KeyY", "y", "Y"},
    {Input::kKeyCode_Z, "KeyZ", "z", "Z"},
    // Top-row digits 0-9
    {Input::kKeyCode_0, "Digit0", "0", ")"},
    {Input::kKeyCode_1, "Digit1", "1", "!"},
    {Input::kKeyCode_2, "Digit2", "2", "@"},
    {Input::kKeyCode_3, "Digit3", "3", "#"},
    {Input::kKeyCode_4, "Digit4", "4", "$"},
    {Input::kKeyCode_5, "Digit5", "5", "%"},
    {Input::kKeyCode_6, "Digit6", "6", "^"},
    {Input::kKeyCode_7, "Digit7", "7", "&"},
    {Input::kKeyCode_8, "Digit8", "8", "*"},
    {Input::kKeyCode_9, "Digit9", "9", "("},
    // Function keys F1-F12
    {Input::kKeyCode_F1, "F1", "F1", "F1"},
    {Input::kKeyCode_F2, "F2", "F2", "F2"},
    {Input::kKeyCode_F3, "F3", "F3", "F3"},
    {Input::kKeyCode_F4, "F4", "F4", "F4"},
    {Input::kKeyCode_F5, "F5", "F5", "F5"},
    {Input::kKeyCode_F6, "F6", "F6", "F6"},
    {Input::kKeyCode_F7, "F7", "F7", "F7"},
    {Input::kKeyCode_F8, "F8", "F8", "F8"},
    {Input::kKeyCode_F9, "F9", "F9", "F9"},
    {Input::kKeyCode_F10, "F10", "F10", "F10"},
    {Input::kKeyCode_F11, "F11", "F11", "F11"},
    {Input::kKeyCode_F12, "F12", "F12", "F12"},
    // Navigation
    {Input::kKeyCode_Up, "ArrowUp", "ArrowUp", "ArrowUp"},
    {Input::kKeyCode_Down, "ArrowDown", "ArrowDown", "ArrowDown"},
    {Input::kKeyCode_Left, "ArrowLeft", "ArrowLeft", "ArrowLeft"},
    {Input::kKeyCode_Right, "ArrowRight", "ArrowRight", "ArrowRight"},
    {Input::kKeyCode_Home, "Home", "Home", "Home"},
    {Input::kKeyCode_End, "End", "End", "End"},
    {Input::kKeyCode_PageUp, "PageUp", "PageUp", "PageUp"},
    {Input::kKeyCode_PageDown, "PageDown", "PageDown", "PageDown"},
    {Input::kKeyCode_Insert, "Insert", "Insert", "Insert"},
    // Editing / Control
    {Input::kKeyCode_Space, "Space", " ", " "},
    {Input::kKeyCode_Enter, "Enter", "Enter", "Enter"},
    {Input::kKeyCode_Escape, "Escape", "Escape", "Escape"},
    {Input::kKeyCode_Tab, "Tab", "Tab", "Tab"},
    {Input::kKeyCode_Backspace, "Backspace", "Backspace", "Backspace"},
    {Input::kKeyCode_Delete, "Delete", "Delete", "Delete"},
    // Modifiers
    {Input::kKeyCode_LeftShift, "ShiftLeft", "Shift", "Shift"},
    {Input::kKeyCode_RightShift, "ShiftRight", "Shift", "Shift"},
    {Input::kKeyCode_LeftControl, "ControlLeft", "Control", "Control"},
    {Input::kKeyCode_RightControl, "ControlRight", "Control", "Control"},
    {Input::kKeyCode_LeftAlt, "AltLeft", "Alt", "Alt"},
    {Input::kKeyCode_RightAlt, "AltRight", "Alt", "Alt"},
    {Input::kKeyCode_LeftSuper, "MetaLeft", "Meta", "Meta"},
    {Input::kKeyCode_RightSuper, "MetaRight", "Meta", "Meta"},
    // Punctuation
    {Input::kKeyCode_Apostrophe, "Quote", "'", "\""},
    {Input::kKeyCode_Comma, "Comma", ",", "<"},
    {Input::kKeyCode_Minus, "Minus", "-", "_"},
    {Input::kKeyCode_Period, "Period", ".", ">"},
    {Input::kKeyCode_Slash, "Slash", "/", "?"},
    {Input::kKeyCode_Semicolon, "Semicolon", ";", ":"},
    {Input::kKeyCode_Equal, "Equal", "=", "+"},
    {Input::kKeyCode_LeftBracket, "BracketLeft", "[", "{"},
    {Input::kKeyCode_Backslash, "Backslash", "\\", "|"},
    {Input::kKeyCode_RightBracket, "BracketRight", "]", "}"},
    {Input::kKeyCode_GraveAccent, "Backquote", "`", "~"},
};

static_assert(std::size(kTrackedKeys) <= 96u, "Increase kMaxTrackedKeys in ThreeJsInputForwarder.h");

} // namespace

std::string ThreeJsInputForwarder::DomKeyFromCode(std::string_view code, bool shiftDown)
{
    for (const auto& entry : kTrackedKeys)
    {
        if (code == entry.DomCode)
            return shiftDown ? entry.ShiftDomKey : entry.DomKey;
    }
    if (code.size() == 4 && code.rfind("Key", 0) == 0)
    {
        const unsigned char c = static_cast<unsigned char>(code[3]);
        return std::string(1, static_cast<char>(shiftDown ? std::toupper(c) : std::tolower(c)));
    }
    if (code.size() == 6 && code.rfind("Digit", 0) == 0)
        return std::string(1, code[5]);
    return std::string(code);
}

size_t ThreeJsInputForwarder::TrackedKeyCount()
{
    return std::size(kTrackedKeys);
}

void ThreeJsInputForwarder::EnsureScrollActionsRegistered(Input::InputSystem& input)
{
    if (m_ScrollContextRegistered)
        return;

    Input::ActionDesc scrollX{};
    scrollX.id = kThreeJsScrollXAction;
    scrollX.isAxis = true;
    scrollX.bindings.push_back({Input::DeviceType::Mouse, Input::kMouseScrollAxisX, 1.0f});
    input.RegisterAction(kThreeJsScrollContext, scrollX);

    Input::ActionDesc scrollY{};
    scrollY.id = kThreeJsScrollYAction;
    scrollY.isAxis = true;
    scrollY.bindings.push_back({Input::DeviceType::Mouse, Input::kMouseScrollAxisY, 1.0f});
    input.RegisterAction(kThreeJsScrollContext, scrollY);

    m_ScrollContextRegistered = true;
}

void ThreeJsInputForwarder::SetScrollContextEnabled(Input::InputSystem* input, bool enabled)
{
    if (!m_ScrollContextRegistered || !input)
        return;
    input->SetContextEnabled(kThreeJsScrollContext, enabled);
}

void ThreeJsInputForwarder::ForwardInput(ThreeJsSession& session, Input::InputSystem* input)
{
    if (!session.IsRunning() || !session.WebGLRenderer().HasUsedWebGL())
        return;
    if (!input || !input->IsWindowFocused())
        return;

    EnsureScrollActionsRegistered(*input);
    SetScrollContextEnabled(input, true);

    // Sync Pointer Lock requests between JS (requestPointerLock / exitPointerLock) and InputSystem.
    const bool jsRequestedLock = session.Shims().IsPointerLockRequested();
    if (jsRequestedLock && !m_HostPointerLockRequested)
    {
        input->LockPointer();
        m_HostPointerLockRequested = true;
    }
    else if (!jsRequestedLock && m_HostPointerLockRequested)
    {
        input->UnlockPointer();
        m_HostPointerLockRequested = false;
    }
    const bool hostLocked = (input->GetPointerLockState() == Input::PointerLockState::Locked);
    if (hostLocked != m_PrevPointerLocked)
    {
        session.Shims().SetPointerLockActive(hostLocked, false);
        if (!hostLocked)
        {
            m_HostPointerLockRequested = false;
            input->UnlockPointer();
        }
        m_PrevPointerLocked = hostLocked;
    }

    const bool shiftDown =
        input->IsKeyDown(Input::kKeyCode_LeftShift) || input->IsKeyDown(Input::kKeyCode_RightShift);
    const bool ctrlDown =
        input->IsKeyDown(Input::kKeyCode_LeftControl) || input->IsKeyDown(Input::kKeyCode_RightControl);
    const bool altDown =
        input->IsKeyDown(Input::kKeyCode_LeftAlt) || input->IsKeyDown(Input::kKeyCode_RightAlt);
    const bool metaDown =
        input->IsKeyDown(Input::kKeyCode_LeftSuper) || input->IsKeyDown(Input::kKeyCode_RightSuper);

    for (size_t i = 0; i < std::size(kTrackedKeys); ++i)
    {
        const bool down = input->IsKeyDown(kTrackedKeys[i].KeyCode);
        if (down == m_PrevKeyDown[i])
            continue;
        m_PrevKeyDown[i] = down;
        const char* evName = down ? "keydown" : "keyup";
        const char* domKey = shiftDown ? kTrackedKeys[i].ShiftDomKey : kTrackedKeys[i].DomKey;
        const nlohmann::json evJson = {{"type", evName},
                                       {"code", kTrackedKeys[i].DomCode},
                                       {"key", domKey},
                                       {"shiftKey", shiftDown},
                                       {"ctrlKey", ctrlDown},
                                       {"altKey", altDown},
                                       {"metaKey", metaDown},
                                       {"repeat", false}};
        const std::string js = "(() => { const e = " + evJson.dump() +
                               "; e.target=document.body; e.preventDefault=function(){}; window.dispatchEvent(e); })();";
        std::string err;
        session.JsRuntime().EvaluateScript(js, "<threejs-input-key>", err);
    }

    if (input->IsPointerInWindow() || hostLocked)
    {
        const Mathematics::Vector2 pos = input->GetMousePosition();
        const std::array<bool, 3> btnDown{{
            input->IsMouseButtonDown(Input::kMouseButton_Left),
            input->IsMouseButtonDown(Input::kMouseButton_Middle),
            input->IsMouseButtonDown(Input::kMouseButton_Right),
        }};
        // DOM PointerEvent.buttons bitmask: left=1, right=2, middle=4.
        const int buttonsMask = (btnDown[0] ? 1 : 0) | (btnDown[2] ? 2 : 0) | (btnDown[1] ? 4 : 0);

        float dx = 0.0f;
        float dy = 0.0f;
        if (hostLocked)
        {
            const Mathematics::Vector2 rawDelta = input->GetMouseDelta();
            dx = rawDelta.x;
            dy = rawDelta.y;
            if (dx == 0.0f && dy == 0.0f && m_HasPrevMousePos)
            {
                dx = pos.x - m_PrevMouseX;
                dy = pos.y - m_PrevMouseY;
            }
            m_PrevMouseX = pos.x;
            m_PrevMouseY = pos.y;
            m_HasPrevMousePos = true;
        }
        else
        {
            if (!m_HasPrevMousePos)
            {
                m_PrevMouseX = pos.x;
                m_PrevMouseY = pos.y;
                m_HasPrevMousePos = true;
            }
            dx = pos.x - m_PrevMouseX;
            dy = pos.y - m_PrevMouseY;
            m_PrevMouseX = pos.x;
            m_PrevMouseY = pos.y;
        }

        for (int domButton = 0; domButton < 3; ++domButton)
        {
            if (btnDown[domButton] && !m_PrevMouseButtons[domButton])
            {
                m_PrevMouseButtons[domButton] = true;
                const nlohmann::json payload = {
                    {"x", pos.x},      {"y", pos.y},        {"button", domButton}, {"buttons", buttonsMask},
                    {"shiftKey", shiftDown}, {"ctrlKey", ctrlDown}, {"altKey", altDown},   {"metaKey", metaDown},
                };
                std::string err;
                session.JsRuntime().EvaluateScript(
                    "(() => { const c = document.querySelector('canvas'); if (!c) return; const p = " + payload.dump() +
                        "; const e = { type: 'pointerdown', pointerId: 1, button: p.button, buttons: p.buttons, "
                        "x: p.x, y: p.y, clientX: p.x, clientY: p.y, shiftKey: p.shiftKey, ctrlKey: p.ctrlKey, "
                        "altKey: p.altKey, metaKey: p.metaKey, target: c, preventDefault(){} }; c.dispatchEvent(e); "
                        "document.dispatchEvent(e); })();",
                    "<threejs-input-pdown>", err);

                if (domButton == 2)
                {
                    session.JsRuntime().EvaluateScript(
                        "(() => { const c = document.querySelector('canvas'); if (!c) return; const p = " +
                            payload.dump() +
                            "; const e = { type: 'contextmenu', button: 2, buttons: p.buttons, clientX: p.x, "
                            "clientY: p.y, shiftKey: p.shiftKey, ctrlKey: p.ctrlKey, altKey: p.altKey, "
                            "metaKey: p.metaKey, target: c, preventDefault(){} }; c.dispatchEvent(e); })();",
                        "<threejs-input-contextmenu>", err);
                }

                if (domButton == 0)
                {
                    const auto now = std::chrono::steady_clock::now();
                    const bool isDoubleClick =
                        m_HasLastLeftClick &&
                        (now - m_LastLeftClickTime) <= std::chrono::milliseconds(350) &&
                        std::hypot(pos.x - m_LastLeftClickX, pos.y - m_LastLeftClickY) <= 6.0f;
                    if (isDoubleClick)
                    {
                        m_HasLastLeftClick = false;
                        session.JsRuntime().EvaluateScript(
                            "(() => { const c = document.querySelector('canvas'); if (!c) return; const p = " +
                                payload.dump() +
                                "; const e = { type: 'dblclick', button: 0, detail: 2, x: p.x, y: p.y, "
                                "clientX: p.x, clientY: p.y, shiftKey: p.shiftKey, ctrlKey: p.ctrlKey, "
                                "altKey: p.altKey, metaKey: p.metaKey, target: c, preventDefault(){} }; "
                                "c.dispatchEvent(e); document.dispatchEvent(e); })();",
                            "<threejs-input-dblclick>", err);
                    }
                    else
                    {
                        m_HasLastLeftClick = true;
                        m_LastLeftClickTime = now;
                        m_LastLeftClickX = pos.x;
                        m_LastLeftClickY = pos.y;
                    }
                }
            }
            else if (!btnDown[domButton] && m_PrevMouseButtons[domButton])
            {
                m_PrevMouseButtons[domButton] = false;
                const nlohmann::json payload = {
                    {"x", pos.x},      {"y", pos.y},        {"button", domButton}, {"buttons", buttonsMask},
                    {"shiftKey", shiftDown}, {"ctrlKey", ctrlDown}, {"altKey", altDown},   {"metaKey", metaDown},
                };
                std::string err;
                session.JsRuntime().EvaluateScript(
                    "(() => { const c = document.querySelector('canvas'); if (!c) return; const p = " + payload.dump() +
                        "; c.dispatchEvent({ type: 'pointerup', pointerId: 1, button: p.button, buttons: p.buttons, "
                        "x: p.x, y: p.y, clientX: p.x, clientY: p.y, shiftKey: p.shiftKey, ctrlKey: p.ctrlKey, "
                        "altKey: p.altKey, metaKey: p.metaKey, preventDefault(){} }); if (p.buttons === 0 && "
                        "c.releasePointerCapture) c.releasePointerCapture(1); })();",
                    "<threejs-input-pup>", err);
            }
        }

        if (dx != 0.0f || dy != 0.0f)
        {
            const nlohmann::json movePayload = {
                {"x", pos.x},       {"y", pos.y},        {"dx", dx},           {"dy", dy},
                {"buttons", buttonsMask}, {"shiftKey", shiftDown}, {"ctrlKey", ctrlDown}, {"altKey", altDown},
                {"metaKey", metaDown},
            };
            std::string err;
            session.JsRuntime().EvaluateScript(
                "(() => { const c = document.querySelector('canvas'); if (!c) return; const p = " +
                    movePayload.dump() +
                    "; const pm = { type: 'pointermove', pointerId: 1, buttons: p.buttons, x: p.x, y: p.y, "
                    "clientX: p.x, clientY: p.y, movementX: p.dx, movementY: p.dy, shiftKey: p.shiftKey, "
                    "ctrlKey: p.ctrlKey, altKey: p.altKey, metaKey: p.metaKey, target: c, preventDefault(){} }; "
                    "c.dispatchEvent(pm); "
                    "const mm = { type: 'mousemove', buttons: p.buttons, clientX: p.x, clientY: p.y, "
                    "movementX: p.dx, movementY: p.dy, shiftKey: p.shiftKey, ctrlKey: p.ctrlKey, altKey: p.altKey, "
                    "metaKey: p.metaKey, target: c, preventDefault(){} }; "
                    "c.dispatchEvent(mm); document.dispatchEvent(mm); })();",
                "<threejs-input-pmove>", err);
        }

        const float scrollX = input->GetActionState(kThreeJsScrollXAction).value;
        const float scrollY = input->GetActionState(kThreeJsScrollYAction).value;
        if (std::abs(scrollX) > 1e-4f || std::abs(scrollY) > 1e-4f)
        {
            const std::string wheelJson = nlohmann::json{
                {"x", pos.x},
                {"y", pos.y},
                {"dx", scrollX * 120.0f},
                {"dy", -scrollY * 120.0f},
                {"shiftKey", shiftDown},
                {"ctrlKey", ctrlDown},
                {"altKey", altDown},
                {"metaKey", metaDown},
            }.dump();
            std::string err;
            session.JsRuntime().EvaluateScript(
                "(() => { const c = document.querySelector('canvas'); if (!c) return; const p = " + wheelJson +
                    "; const e = { type: 'wheel', deltaX: p.dx, deltaY: p.dy, deltaZ: 0, deltaMode: 0, "
                    "clientX: p.x, clientY: p.y, shiftKey: p.shiftKey, ctrlKey: p.ctrlKey, altKey: p.altKey, "
                    "metaKey: p.metaKey, target: c, preventDefault(){} }; c.dispatchEvent(e); "
                    "document.dispatchEvent(e); })();",
                "<threejs-input-wheel>", err);
        }
    }
    else
    {
        m_HasPrevMousePos = false;
    }

    // Sync standard W3C gamepads (4 slots).
    for (int gpIdx = 0; gpIdx < Input::kMaxGamepads; ++gpIdx)
    {
        const bool connected = input->IsGamepadConnected(gpIdx);
        std::array<float, 4> axes{};
        std::array<float, 17> buttons{};
        if (connected)
        {
            // InputScriptApi: LeftY/RightY +1 is up; W3C standard Gamepad -1 is up.
            axes[0] = input->GetGamepadAxis(gpIdx, Input::GamepadAxis::LeftX);
            axes[1] = -input->GetGamepadAxis(gpIdx, Input::GamepadAxis::LeftY);
            axes[2] = input->GetGamepadAxis(gpIdx, Input::GamepadAxis::RightX);
            axes[3] = -input->GetGamepadAxis(gpIdx, Input::GamepadAxis::RightY);

            auto btnVal = [&](Input::GamepadButton btn) -> float {
                return input->IsGamepadButtonDown(gpIdx, btn) ? 1.0f : 0.0f;
            };
            const float lt = std::clamp(input->GetGamepadAxis(gpIdx, Input::GamepadAxis::LeftTrigger), 0.0f, 1.0f);
            const float rt = std::clamp(input->GetGamepadAxis(gpIdx, Input::GamepadAxis::RightTrigger), 0.0f, 1.0f);

            buttons[0] = btnVal(Input::GamepadButton::A);
            buttons[1] = btnVal(Input::GamepadButton::B);
            buttons[2] = btnVal(Input::GamepadButton::X);
            buttons[3] = btnVal(Input::GamepadButton::Y);
            buttons[4] = btnVal(Input::GamepadButton::LeftBumper);
            buttons[5] = btnVal(Input::GamepadButton::RightBumper);
            buttons[6] = lt;
            buttons[7] = rt;
            buttons[8] = btnVal(Input::GamepadButton::Back);
            buttons[9] = btnVal(Input::GamepadButton::Start);
            buttons[10] = btnVal(Input::GamepadButton::LeftThumb);
            buttons[11] = btnVal(Input::GamepadButton::RightThumb);
            buttons[12] = btnVal(Input::GamepadButton::DpadUp);
            buttons[13] = btnVal(Input::GamepadButton::DpadDown);
            buttons[14] = btnVal(Input::GamepadButton::DpadLeft);
            buttons[15] = btnVal(Input::GamepadButton::DpadRight);
            buttons[16] = btnVal(Input::GamepadButton::Guide);
        }

        GamepadSnapshot& prev = m_PrevGamepads[gpIdx];
        bool changed = (connected != prev.Connected);
        if (!changed && connected)
        {
            for (size_t i = 0; i < axes.size() && !changed; ++i)
            {
                if (std::abs(axes[i] - prev.Axes[i]) > 1e-4f)
                    changed = true;
            }
            for (size_t i = 0; i < buttons.size() && !changed; ++i)
            {
                if (std::abs(buttons[i] - prev.Buttons[i]) > 1e-4f)
                    changed = true;
            }
        }
        if (changed)
        {
            session.Shims().UpdateGamepad(gpIdx, connected, axes, buttons);
            prev.Connected = connected;
            prev.Axes = axes;
            prev.Buttons = buttons;
        }
    }
}

void ThreeJsInputForwarder::ReleaseAll(ThreeJsSession* session, Input::InputSystem* input)
{
    SetScrollContextEnabled(input, false);
    if (input && (m_HostPointerLockRequested || m_PrevPointerLocked))
        input->UnlockPointer();
    const bool canDispatch = session && session->IsRunning() && session->WebGLRenderer().HasUsedWebGL();
    if (canDispatch)
    {
        if (m_HostPointerLockRequested || m_PrevPointerLocked)
            session->Shims().SetPointerLockActive(false, false);
        for (int gpIdx = 0; gpIdx < Input::kMaxGamepads; ++gpIdx)
        {
            if (m_PrevGamepads[gpIdx].Connected)
                session->Shims().UpdateGamepad(gpIdx, false, {}, {});
        }
        for (size_t i = 0; i < std::size(kTrackedKeys); ++i)
        {
            if (!m_PrevKeyDown[i])
                continue;
            const nlohmann::json evJson = {
                {"type", "keyup"}, {"code", kTrackedKeys[i].DomCode}, {"key", kTrackedKeys[i].DomKey}};
            const std::string js = "(() => { const e = " + evJson.dump() +
                                   "; e.ctrlKey=false; e.metaKey=false; e.altKey=false; e.shiftKey=false; "
                                   "e.repeat=false; e.target=document.body; e.preventDefault=function(){}; "
                                   "window.dispatchEvent(e); })();";
            std::string err;
            session->JsRuntime().EvaluateScript(js, "<threejs-input-key-release>", err);
        }
        for (int domButton = 0; domButton < 3; ++domButton)
        {
            if (!m_PrevMouseButtons[domButton])
                continue;
            const std::string js =
                nlohmann::json{{"x", m_PrevMouseX}, {"y", m_PrevMouseY}, {"button", domButton}}.dump();
            std::string err;
            session->JsRuntime().EvaluateScript(
                "(() => { const c = document.querySelector('canvas'); if (!c) return; const p = " + js +
                    "; c.dispatchEvent({ type: 'pointerup', pointerId: 1, button: p.button, buttons: 0, "
                    "x: p.x, y: p.y, clientX: p.x, clientY: p.y, preventDefault(){} }); if (c.releasePointerCapture) "
                    "c.releasePointerCapture(1); })();",
                "<threejs-input-pup-release>", err);
        }
    }
    m_PrevKeyDown.fill(false);
    m_PrevMouseButtons.fill(false);
    m_HasPrevMousePos = false;
    m_HostPointerLockRequested = false;
    m_PrevPointerLocked = false;
    m_PrevGamepads = {};
}

bool ThreeJsInputForwarder::DispatchTouchEvent(ThreeJsSession& session, std::string_view type,
                                                 const std::vector<BrowserShims::TouchPoint>& changedTouches,
                                                 bool shiftKey, bool ctrlKey, bool altKey, bool metaKey)
{
    if (!session.IsRunning())
        return false;
    return session.Shims().DispatchTouchEvent(type, changedTouches, shiftKey, ctrlKey, altKey, metaKey);
}

} // namespace GameEngine::ThreeJsRuntime
