#pragma once

#include "ECS/ECS.h"

#include <functional>
#include <string_view>
#include <vector>

namespace GameEngine
{
class UIElement;
namespace ECS { class World; }
namespace Editor
{
class EditorChangeNotifications;
class UndoRedoService;

/// Applies one edit to all targeted entities as a single undo step.
void ApplyHierarchyTagEdit(ECS::World& world, const std::vector<ECS::EntityHandle>& entities,
                           UndoRedoService* undo, EditorChangeNotifications* notifications,
                           std::string_view name, bool removing);

/// Opens the tag picker for the entities targeted by a Hierarchy row action.
void OpenHierarchyTagPicker(UIElement& source, ECS::World& world, std::vector<ECS::EntityHandle> entities,
                            UndoRedoService* undo, EditorChangeNotifications* notifications,
                            std::function<ECS::World*()> panelWorld);
}
}
