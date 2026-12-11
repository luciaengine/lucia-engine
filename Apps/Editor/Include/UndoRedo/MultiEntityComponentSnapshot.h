#pragma once

#include "UndoRedo/History/HistoryComponentTargets.h"
#include "UndoRedo/UndoRedoService.h"

#include <string>
#include <utility>
#include <vector>

namespace GameEngine::Editor::MultiEntityUndo
{

/// One component across a fixed selection, using the shared transactional snapshot format.
inline UndoRedoService::SnapshotTarget MakeComponentSnapshotTarget(
    ECS::World* world, std::vector<ECS::EntityHandle> entities, ECS::ComponentTypeId typeId,
    EditorChangeNotifications* notifications, std::string /*debugLabel*/)
{
    return MakeComponentSnapshotTarget(world, std::move(entities), typeId, notifications);
}

} // namespace GameEngine::Editor::MultiEntityUndo
