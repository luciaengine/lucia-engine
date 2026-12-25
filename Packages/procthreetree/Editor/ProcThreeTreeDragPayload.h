#pragma once

#include <cstdint>
#include <string>

namespace GameEngine::ProcThreeTreeEditor
{

struct ProcThreeTreeLibraryDragPayload
{
    std::string Species;
    std::string Kind;
    int32_t CatalogId = -1;
};

} // namespace GameEngine::ProcThreeTreeEditor
