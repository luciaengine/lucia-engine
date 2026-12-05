#include "Editor/Settings/PhysicsProjectSettings.h"

#include "Editor/Settings/SettingsStore.h"
#include "Logger/Logger.h"
#include "Engine/Build/GameConfig.h"

#include <algorithm>
#include <cstdint>
#include <string>

namespace GameEngine::Editor::PhysicsProjectSettings
{
namespace
{
constexpr const char* kPhysicsKey = "physics";
constexpr const char* kBackendKey = "backend";
constexpr const char* kGravityKey = "gravity";
constexpr const char* kFixedTimeStepKey = "fixedTimeStep";
constexpr const char* kMaxSubStepsKey = "maxSubSteps";
constexpr const char* kCollisionStepsKey = "collisionSteps";
} // namespace

Physics::PhysicsWorldSettings Load(const std::filesystem::path& workspaceRoot)
{
    if (workspaceRoot.empty())
        return {};
    SettingsStore store = OpenProjectSettings(workspaceRoot);
    if (!store.Load())
        return {};
    const auto& root = store.Json();
    const auto physics = root.find(kPhysicsKey);
    return physics == root.end() ? Physics::PhysicsWorldSettings{} : ReadPhysicsSettings(*physics);
}

bool SaveSimulationSettings(const std::filesystem::path& workspaceRoot,
                            const Physics::PhysicsWorldSettings& settings)
{
    if (workspaceRoot.empty())
        return false;

    SettingsStore store = OpenProjectSettings(workspaceRoot);
    std::string err;
    // An unreadable file leaves the store holding a fresh empty document, so
    // saving into it would replace the whole file and take every sibling block
    // with it. A missing file loads as empty and succeeds, so refusing here does
    // not block writing the settings for the first time.
    if (!store.Load(&err))
    {
        Logger::Log::Error("PhysicsProjectSettings: not saving into unreadable project settings "
                           "({}); the file is left untouched",
                           err);
        return false;
    }

    auto& root = store.Json();
    if (!root.is_object())
        root = nlohmann::json::object();
    auto& physics = root[kPhysicsKey];
    if (!physics.is_object())
        physics = nlohmann::json::object();

    if (settings.backend != Physics::PhysicsBackend::ProjectDefault)
        physics[kBackendKey] = Physics::PhysicsBackendName(settings.backend);
    else
        physics.erase(kBackendKey);
    physics[kGravityKey] =
        nlohmann::json::array({settings.gravity.x, settings.gravity.y, settings.gravity.z});
    physics[kFixedTimeStepKey] = settings.fixedTimeStep;
    physics[kMaxSubStepsKey] = settings.maxSubSteps;
    physics[kCollisionStepsKey] = settings.collisionSteps;

    if (!store.Save(&err))
    {
        Logger::Log::Error("PhysicsProjectSettings: failed to save project settings: {}", err);
        return false;
    }
    return true;
}

} // namespace GameEngine::Editor::PhysicsProjectSettings
