#pragma once

#include "ECS/Systems.h"
#include "Physics/PhysicsTypes.h"

namespace GameEngine::PhysicsECS
{
// Ensures PhysicsWorldService is initialized for the current ECS world.
// If a PhysicsWorldSettingsComponent exists, it is used; otherwise defaults apply.
class PhysicsWorldBootstrapSystem : public ECS::ISystem
{
public:
    static constexpr ECS::SystemRunsIn RunsIn = ECS::SystemRunsIn::PlayOnly;

    const char* GetName() const override { return "PhysicsWorldBootstrap"; }
    static void SetProjectSettings(const Physics::PhysicsWorldSettings& settings);
    static Physics::PhysicsWorldSettings GetProjectSettings();
    /// Replaces the active solver after a single-scene load released the outgoing bodies.
    static void OnSceneReplaced(ECS::World& world);
    void Update(ECS::World& world, float32 deltaTime) override;
};
} // namespace GameEngine::PhysicsECS

