#pragma once

#include "Input/InputSystem.h"

namespace GameEngine::Editor
{

/// Registers the Input Bindings settings category (conflict policy, device
/// prompt switching, and gamepad stick noise threshold) and loads persisted
/// preference values.
void RegisterInputBindingsSettingsCategory();

/// Preferred conflict resolution policy applied when rebinding an action.
Input::ConflictPolicy GetInputConflictPolicy();

/// Whether UI input prompts switch automatically when the active device changes.
bool GetAutoSwitchDevicePrompts();

/// Minimum analog stick deflection treated as active gamepad input.
float GetGamepadStickThreshold();

} // namespace GameEngine::Editor
