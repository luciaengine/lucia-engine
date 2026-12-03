#pragma once

#include "Rendering/ShaderGraph/SgTypes.h"

namespace GameEngine::ShaderGraph
{
SgNodeDefinition ReflectParameterCollection(const SgGraphDocument& document, const std::string& typeId,
                                            const std::filesystem::path& path, std::vector<SgDiagnostic>& errors);
}
