#pragma once

#include "TreadmarksField.h"

#include <cstdint>
#include <vector>

namespace GameEngine::Treadmarks
{

struct TreadmarksMeshData
{
    std::vector<float> Positions; // XYZ tightly packed
    std::vector<float> Normals;   // XYZ tightly packed
    std::vector<float> Uvs;       // UV tightly packed
    std::vector<std::uint32_t> Indices;
    std::vector<std::uint8_t> AlbedoRgba;
    std::uint32_t Width = 0u;
    std::uint32_t Height = 0u;
};

TreadmarksMeshData BuildTreadmarksMesh(const TreadmarksField& field);

} // namespace GameEngine::Treadmarks
