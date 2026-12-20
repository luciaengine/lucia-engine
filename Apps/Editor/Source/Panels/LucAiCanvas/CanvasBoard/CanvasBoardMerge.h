#pragma once

#include "Graph/GraphModel.h"

namespace GameEngine::Editor::LucAi
{
/// Merge local changes with a peer's latest board. Conflicting fields keep the peer value.
Graph::Model MergeBoardChanges(const Graph::Model& base, const Graph::Model& local,
                              const Graph::Model& remote, bool& conflict);
/// Check the graph and its AI Board node connections before accepting it from the room.
bool IsValidSharedBoard(const Graph::Model& graph);
}
