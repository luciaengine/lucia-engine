#pragma once

#include "Input/GamepadEdgeTracker.h"
#include "Input/InputSystem.h"

namespace GameEngine::CreatorSession
{
/// A controller belongs to the game until its player joins the tuning panel.
/// The editor sees its buttons while the runtime sees an empty, reserved slot.
class CreatorControllers
{
public:
    bool Joined(int index) const
    {
        return index >= 0 && index < Input::kMaxGamepads && m_Joined[index];
    }

    bool Join(const Input::InputSystem& editor, Input::InputSystem& game, int index)
    {
        if (&editor == &game || !editor.IsGamepadConnected(index) || Joined(index))
            return false;
        game.SetGamepadSuspended(index, true);
        m_Joined[index] = true;
        m_FirstPoll[index] = true;
        return true;
    }

    void Release(Input::InputSystem& game, int index)
    {
        if (!Joined(index))
            return;
        game.SetGamepadSuspended(index, false);
        m_Joined[index] = false;
    }

    void ReleaseAll(Input::InputSystem& game)
    {
        for (int i = 0; i < Input::kMaxGamepads; ++i)
            Release(game, i);
    }

    void Poll(const Input::InputSystem& editor, Input::InputSystem& game,
              const std::function<void(int, Input::GamepadButton)>& press)
    {
        Input::GamepadFrame frame;
        for (int i = 0; i < Input::kMaxGamepads; ++i)
        {
            if (!Joined(i))
                continue;
            if (!editor.IsGamepadConnected(i))
            {
                Release(game, i);
                continue;
            }
            auto& slot = frame.slots[i];
            slot.connected = true;
            for (int code = 0; code < Input::kGamepadButtonCount; ++code)
                slot.buttons[code] = editor.IsGamepadButtonDown(i, static_cast<Input::GamepadButton>(code));
        }
        m_Edges.Report(frame, [](int, const float*, int, bool) {},
                       [&](int i, Input::GamepadButton button, bool down) {
                           if (!down || !Joined(i) || m_FirstPoll[i])
                               return;
                           if (button == Input::GamepadButton::B)
                               Release(game, i);
                           else if (!frame.slots[i].buttons[static_cast<int>(Input::GamepadButton::B)])
                               press(i, button);
                       });
        for (auto& first : m_FirstPoll)
            first = false;
    }

private:
    Input::GamepadEdgeTracker m_Edges;
    bool m_Joined[Input::kMaxGamepads]{};
    bool m_FirstPoll[Input::kMaxGamepads]{};
};
} // namespace GameEngine::CreatorSession
