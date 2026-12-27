#pragma once

#include "AssetCore/GUID.h"
#include "Components/Transform.h"
#include "ECS/ECS.h"

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace GameEngine
{
class AssetRegistry;
}

namespace GameEngine::ECS
{
class World;
}

namespace GameEngine::SpecialtyShowcase
{

struct ShowcaseSceneOverrides
{
    GUID SubjectAsset;
    GUID SurfaceMaterialAsset;
    float DemoScale = 1.0f;
    bool ReplacePrevious = true;

    bool operator==(const ShowcaseSceneOverrides&) const = default;
    void Sanitize();
};

struct ShowcaseSceneSpawnReport
{
    ECS::EntityHandle RootEntity{};
    int ModuleIndex = 0;
    std::string Slug;
    int EntitiesSpawned = 0;
    std::vector<std::filesystem::path> WrittenFiles;
    std::string Summary;
};

using RegisterAssetsFn = std::function<void(const std::vector<std::filesystem::path>&)>;

// Spawns a 3D showcase diorama generated from the selected Specialty Showcase evaluator, writes
// report JSON plus module-specific PNG/OBJ/MAT assets under outputAssetDir, and applies optional
// hero object / material replacement overrides.
ShowcaseSceneSpawnReport SpawnShowcaseDemoInWorld(
    ECS::World& world,
    int catalogIndex,
    const ShowcaseSceneOverrides& overrides,
    const std::filesystem::path& outputAssetDir,
    const RegisterAssetsFn& registerAssets,
    AssetRegistry* registry,
    const Components::Transform& rootTransform = {});

} // namespace GameEngine::SpecialtyShowcase
