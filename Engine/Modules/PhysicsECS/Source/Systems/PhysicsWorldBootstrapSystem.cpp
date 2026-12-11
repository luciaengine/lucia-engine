#include "PhysicsECS/Systems/PhysicsWorldBootstrapSystem.h"

#include "PhysicsECS/PhysicsWorldService.h"
#include "PhysicsECS/PhysicsEntityEventCallbacks.h"

#include "PhysicsECS/Components/PhysicsWorldSettingsComponent.h"

#include "ECS/Query.h"
#include "Logger/Logger.h"

#include <mutex>

namespace GameEngine::PhysicsECS
{
namespace
{
std::mutex s_ProjectMutex;
Physics::PhysicsWorldSettings s_ProjectSettings;

Physics::PhysicsWorldSettings ReadWorldSettings(ECS::World& world)
{
    auto settings = PhysicsWorldBootstrapSystem::GetProjectSettings();
    bool foundSettings = false;
    int settingsCount = 0;

    world.Query<ECS::Read<GameEngine::Components::PhysicsWorldSettingsComponent>>().Each(
        [&](ECS::EntityHandle /*e*/, const GameEngine::Components::PhysicsWorldSettingsComponent& c)
        {
            ++settingsCount;
            if (!foundSettings)
            {
                auto effective = c;
                effective.ApplyProjectDefaults(settings);
                settings = effective.settings;
                foundSettings = true;
            }
        });

    if (settingsCount > 1)
    {
        Logger::Log::Warning("[PhysicsECS] Multiple PhysicsWorldSettingsComponent found ({}); using the first one encountered", settingsCount);
    }

    return settings;
}

void ApplyClockSettings(ECS::World& world, const Physics::PhysicsWorldSettings& settings)
{
    // The scene's physics rate sets the rate of the world's clock; the clock refuses a step of 0 or less.
    ECS::SimulationClock& clock = world.GetSimulationClock();
    clock.SetFixedDeltaSeconds(settings.fixedTimeStep);
    if (settings.maxSubSteps > 0)
        clock.SetMaxStepsPerFrame(static_cast<uint32>(settings.maxSubSteps));
}
}

void PhysicsWorldBootstrapSystem::SetProjectSettings(const Physics::PhysicsWorldSettings& settings)
{
    std::lock_guard lock(s_ProjectMutex);
    s_ProjectSettings = settings;
    Physics::SetProjectPhysicsBackend(settings.backend);
}

Physics::PhysicsWorldSettings PhysicsWorldBootstrapSystem::GetProjectSettings()
{
    std::lock_guard lock(s_ProjectMutex);
    auto settings = s_ProjectSettings;
    settings.backend = Physics::PhysicsBackend::ProjectDefault;
    return settings;
}

void PhysicsWorldBootstrapSystem::OnSceneReplaced(ECS::World& world)
{
    if (!PhysicsWorldService::IsInitialized())
        return;
    auto settings = ReadWorldSettings(world);
    settings.backend = Physics::ResolvePhysicsBackend(settings.backend);
    if (settings == PhysicsWorldService::GetSettings())
        return;
    PhysicsWorldService::Shutdown();
    PhysicsWorldService::Initialize(settings, world.GetJobSystem());
    ApplyClockSettings(world, settings);
    PhysicsEntityEventCallbacks::NotifyWorldStateChanged();
}

void PhysicsWorldBootstrapSystem::Update(ECS::World& world, float32 /*deltaTime*/)
{
    if (PhysicsWorldService::IsInitialized())
        return;
    const auto settings = ReadWorldSettings(world);
    PhysicsWorldService::Initialize(settings, world.GetJobSystem());
    ApplyClockSettings(world, settings);
    // A new physics world starts a play session, and a play session starts at tick 0.
    world.GetSimulationClock().Reset();
    PhysicsEntityEventCallbacks::NotifyWorldStateChanged();
}
} // namespace GameEngine::PhysicsECS
