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

} // namespace GameEngine::ProcThreeTreeEditor
