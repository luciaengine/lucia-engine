#pragma once

#include "ECS/ECS.h"

#include <vector>

namespace GameEngine
{
class UIElement;
namespace ECS { class World; }
namespace Editor
{
class EditorChangeNotifications;
class UndoRedoService;

/// Opens the tag picker for the entities targeted by a Hierarchy row action.
void OpenHierarchyTagPicker(UIElement& source, ECS::World& world, std::vector<ECS::EntityHandle> entities,
                            UndoRedoService* undo, EditorChangeNotifications* notifications);
}
}
