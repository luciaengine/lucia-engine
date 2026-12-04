#pragma once

#include "Events/Event.h"

namespace GameEngine::Editor
{

/// Registers the Interface settings category (context-menu backend) and applies
/// the stored values so they take effect without visiting the page.
void RegisterInterfaceSettingsCategory();

/// Whether the top toolbar uses accented icons.
bool GetColoredToolbarIcons();

/// Main-thread notification when the Colored Icons preference changes.
Event<bool>& InterfaceColoredIconsChanged();

} // namespace GameEngine::Editor
