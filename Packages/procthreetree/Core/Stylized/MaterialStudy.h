#pragma once

#include "ProcThreeTreeTypes.h"

#include <nlohmann/json_fwd.hpp>

namespace GameEngine::ProcThreeTree
{
/// A separately grown close-up of one of the six characteristic surfaces in each habitat.
GeneratedMip PaintStudy(const nlohmann::json& recipe, int study, bool pixel);
}
