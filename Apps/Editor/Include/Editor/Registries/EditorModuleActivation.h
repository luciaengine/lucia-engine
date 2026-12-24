#pragma once

#include "ECS/ModuleRegistration.h"

#include <functional>
#include <string_view>

namespace GameEngine::Editor
{

using EditorModuleAvailabilityResolver = std::function<bool(std::string_view moduleId)>;

/// Installs (or clears when empty) the editor's live package-module activation gate.
/// When unset, every registered module entry is treated as active.
void SetEditorModuleAvailabilityResolver(EditorModuleAvailabilityResolver resolver);

/// Returns true when no resolver is installed, when `moduleId` is empty, or when the
/// resolver reports `moduleId` as currently active.
bool IsEditorModuleActive(std::string_view moduleId);

/// Convenience overload for entries stamped with `ECS::ModuleRegistrationStamp`.
bool IsEditorModuleActive(const ECS::ModuleRegistrationStamp& module);

} // namespace GameEngine::Editor
