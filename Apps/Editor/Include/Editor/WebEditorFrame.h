#pragma once

#include <filesystem>
#include <functional>

namespace GameEngine::Editor
{
/// Deliver browser input callbacks during a suspendable editor frame.
bool DeferWebEditorInput();

/// Run a browser input action in the next editor frame, where storage calls can suspend.
void QueueWebEditorFrameAction(std::function<void()> action);

/// Keep the outgoing project reserved until opening the new one succeeds.
bool ReserveWebProject(const std::filesystem::path& path, bool creating = false);
void FinishWebProjectChange(bool opened);
}
