#pragma once

#include <nlohmann/json_fwd.hpp>

#include <string>

namespace GameEngine::ECS
{
class World;
}
namespace GameEngine::Physics
{
class PhysicsWorld;
}

namespace GameEngine::Editor
{
nlohmann::json PreviewGameplayExtensions();

// A paused editor exports stable scene IDs and numeric state. The receiving
// editor supplies its own world, entity handles and physics objects.
bool CapturePreviewGameplay(ECS::World& world, Physics::PhysicsWorld* physics,
                            nlohmann::json& state, std::string& error);
bool RestorePreviewGameplay(ECS::World& world, Physics::PhysicsWorld* physics,
                            const nlohmann::json& state, std::string& error);
} // namespace GameEngine::Editor
