#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine::ProcThreeTreeEditor
{

struct ProcThreeTreeLibraryDragPayload
{
    std::string Species;
    std::string Kind;
    int32_t CatalogId = -1;
    std::string Variant;
    std::vector<std::string> SpeciesList;
};

struct ProcThreeTreeMatsynthDragPayload
{
    std::string PresetName;
    uint32_t Size = 512;
    uint64_t Seed = 1;
};

} // namespace GameEngine::ProcThreeTreeEditor
