#pragma once

#include "ECS/ECS.h"

#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine::Editor
{
struct SceneViewportCustomDrop;
}

namespace GameEngine::ProcThreeTreeEditor
{

struct ProcThreeTreeLibraryDragPayload
{
    std::string Species;
    std::string Kind;
    int32_t CatalogId = -1;
    std::string Variant;
    std::vector<std::string> SpeciesList;
    /// Aligned with SpeciesList. An empty entry uses the catalog defaults.
    std::vector<std::string> Recipes;
};

struct ProcThreeTreeMatsynthDragPayload
{
    std::string PresetName;
    uint32_t Size = 512;
    uint64_t Seed = 1;
};

std::vector<ECS::EntityHandle> PerformDropLibrarySpecies(const Editor::SceneViewportCustomDrop& drop);

} // namespace GameEngine::ProcThreeTreeEditor
