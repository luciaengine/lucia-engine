#pragma once

#include "Rendering/ShaderGraph/SgTypes.h"

namespace GameEngine::ShaderGraph
{

// Each boundary node has one typed value port. Its name parameter is the
// caller's pin ID, independent of node position and graph-local node IDs.
bool GetFunctionPort(const SgGraphNode& node, SgPortMeta& port, bool& input);
void ReflectMaterialFunction(const std::filesystem::path& path, const std::filesystem::path& root,
                             SgNodeLibraryIndex& library);

} // namespace GameEngine::ShaderGraph
