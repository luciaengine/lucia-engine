#pragma once

#include <functional>

namespace GameEngine
{
struct WindowInputRouterConfig;
}

namespace GameEngine::Editor
{
/// Deliver WebKit pointer callbacks during a suspendable editor frame.
void BindWebEditorPointerInput(const WindowInputRouterConfig& input);

/// Run a browser input action in the next editor frame, where storage calls can suspend.
void QueueWebEditorFrameAction(std::function<void()> action);
}
