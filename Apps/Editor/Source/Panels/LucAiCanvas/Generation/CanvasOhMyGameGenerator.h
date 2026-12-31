#pragma once

#include "Editor/OhMyGame/OhMyGameClient.h"
#include "Panels/LucAiCanvas/Generation/CanvasImageGenerator.h"

#include <atomic>
#include <filesystem>

namespace GameEngine::Editor::LucAi
{
/// Generates an image, video, or 3D model through the local OhMyGame daemon
/// (`gen_image`, `gen_video`, `gen_3d`) and copies the output into `Assets/AIBoard/OhMyGame/`.
GenerationResult GenerateOhMyGameCanvasMedia(const GenerationTask& task,
                                             const std::filesystem::path& projectRoot,
                                             const std::atomic<bool>& cancel,
                                             const Editor::OhMyGame::Endpoint* endpointOverride = nullptr);
} // namespace GameEngine::Editor::LucAi
