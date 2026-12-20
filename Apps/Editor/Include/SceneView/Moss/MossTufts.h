#pragma once

#include "ECS/ECS.h"
#include "UndoRedo/IEditorCommand.h"

#include <filesystem>
#include <memory>
#include <nlohmann/json_fwd.hpp>

namespace GameEngine::Editor
{
class EditorChangeNotifications;

// Replaces the generated children of a painted coat with ordinary shared-mesh instances.
std::unique_ptr<IEditorCommand> MakeMossTuftEdit(ECS::World& world, ECS::EntityHandle patch,
                                                 const std::filesystem::path& directory, const nlohmann::json& rows, EditorChangeNotifications* changes);
} // namespace GameEngine::Editor
