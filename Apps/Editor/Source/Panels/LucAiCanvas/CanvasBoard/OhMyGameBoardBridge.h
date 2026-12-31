#pragma once

#include "Editor/OhMyGame/OhMyGameClient.h"
#include "Graph/GraphModel.h"

#include <atomic>
#include <filesystem>
#include <string>
#include <string_view>

namespace GameEngine::Editor::LucAi
{
struct OhMyGameBoardSyncResult
{
    std::string Error;
    std::string BoardId;
    std::string BoardName;
    size_t NodeCount = 0;
    size_t EdgeCount = 0;
};

/// Parses an OhMyGame CanvasBoardData JSON payload and converts its nodes, edges,
/// inline prompts, and referenced local assets into a Lucia AI Board Graph::Model.
OhMyGameBoardSyncResult ImportOhMyGameBoardJson(std::string_view boardDataJson,
                                                 const std::filesystem::path& projectRoot,
                                                 Graph::Model& outBoard);

/// Serializes a Lucia AI Board Graph::Model into a JSON array of OhMyGame
/// `canvas_edit` operations (`op: "add"` and `op: "connect"`).
std::string BuildOhMyGameBoardEditsJson(const Graph::Model& board,
                                        const std::filesystem::path& projectRoot);

/// Fetches a board via OhMyGame `canvas_board` and converts it into `outBoard`.
OhMyGameBoardSyncResult PullOhMyGameBoard(const Editor::OhMyGame::Endpoint& endpoint,
                                          const std::filesystem::path& projectRoot,
                                          std::string_view boardId,
                                          Graph::Model& outBoard,
                                          const std::atomic<bool>* cancel = nullptr);

/// Pushes a Lucia AI Board to OhMyGame via `canvas_edit`.
/// Returns an empty string on success, or a user-facing error message.
std::string PushOhMyGameBoard(const Editor::OhMyGame::Endpoint& endpoint,
                              const std::filesystem::path& projectRoot,
                              std::string_view boardId,
                              const Graph::Model& board,
                              const std::atomic<bool>* cancel = nullptr);
} // namespace GameEngine::Editor::LucAi
