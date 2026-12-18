#pragma once

#include <filesystem>

namespace GameEngine::Tools
{
/// Bake the closed groups in a fresh output directory and reject ambiguous entity ownership.
void WriteWorldCells(const std::filesystem::path& output, const std::filesystem::path& bounds,
                     const std::filesystem::path& source);
}
