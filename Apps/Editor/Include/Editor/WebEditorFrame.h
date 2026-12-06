#pragma once

#include <functional>

namespace GameEngine::Editor
{
/// Run a browser input action in the next editor frame, where storage calls can suspend.
void QueueWebEditorFrameAction(std::function<void()> action);
}
