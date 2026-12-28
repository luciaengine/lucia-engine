#pragma once

namespace GameEngine::WebLibrary
{

/// Releases every bulk instance batch and unsubscribes its world submission producer (at shutdown).
void DropPageInstances();

} // namespace GameEngine::WebLibrary
