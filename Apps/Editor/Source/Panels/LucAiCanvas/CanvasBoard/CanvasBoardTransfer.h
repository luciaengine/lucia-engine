#pragma once

#include "Graph/GraphModel.h"

#include <filesystem>
#include <string>

namespace GameEngine::Editor::LucAi
{
/// A portable graph embeds the images used by this board. An empty result indicates success.
std::string ExportCanvasBoard(const Graph::Model& board, const std::filesystem::path& project,
                              const std::filesystem::path& destination);
/// Restore the graph and its local images. Leave the receiving board alone on failure.
std::string ImportCanvasBoard(const std::filesystem::path& source, const std::filesystem::path& project,
                              Graph::Model& board);
}
