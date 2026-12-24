#pragma once

namespace GameEngine::ProcThreeTreeEditor
{

/// Registers the Scene View component gizmo and interactive Sculpt tool for ProcThreeTree entities.
void RegisterProcThreeTreeViewportTools();

/// Removes the Scene View component gizmo and Sculpt tool registered by this package.
void UnregisterProcThreeTreeViewportTools();

} // namespace GameEngine::ProcThreeTreeEditor
