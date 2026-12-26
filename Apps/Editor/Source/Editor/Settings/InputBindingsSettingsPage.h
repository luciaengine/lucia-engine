#pragma once

namespace GameEngine::Editor
{

/// Registers the Input Bindings settings category (conflict policy, device
/// prompt switching, and gamepad stick noise threshold) and loads persisted
/// preference values.
void RegisterInputBindingsSettingsCategory();

} // namespace GameEngine::Editor
