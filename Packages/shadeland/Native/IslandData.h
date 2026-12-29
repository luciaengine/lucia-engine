#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine::Shadeland
{
// Game export carries the package module without its build directory.
void LoadIslandData(std::string& manifest, std::vector<uint8_t>& payload);
} // namespace GameEngine::Shadeland
