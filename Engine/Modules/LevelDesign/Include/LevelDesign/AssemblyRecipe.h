#pragma once

#include "LevelDesign/SpatialPlacement.h"

#include <cstdint>

namespace GameEngine::LevelDesign
{

struct AssemblyPart
{
    PlacementObject Object;
    std::string Prefab;
};

struct AssemblyRecipe
{
    std::string Id;
    Mathematics::Vector3 Origin;
    Mathematics::Quaternion Rotation;
    std::vector<AssemblyPart> Parts;
    std::uint32_t Columns = 1;
    std::uint32_t Rows = 1;
    Mathematics::Vector3 ColumnStep{ 1, 0, 0 };
    Mathematics::Vector3 RowStep{ 0, 0, 1 };
};

struct AssemblyResult
{
    std::vector<AssemblyPart> Parts;
    std::vector<PlacementIssue> Issues;
};

/// Expand local parts into a row-major grid in the recipe's frame.
AssemblyResult ExpandAssemblyRecipe(const AssemblyRecipe& recipe);

} // namespace GameEngine::LevelDesign
