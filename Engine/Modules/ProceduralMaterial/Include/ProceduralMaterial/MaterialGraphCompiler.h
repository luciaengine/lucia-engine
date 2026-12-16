// Procedural material graph compiler adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#pragma once

#include "ProceduralMaterial/MaterialGraphTypes.h"

#include <span>
#include <string>
#include <string_view>

namespace GameEngine::ProceduralMaterial
{

std::span<const GraphNodeSpec> GetMaterialNodeLibrary();
const GraphNodeSpec* FindMaterialNodeSpec(std::string_view type);

bool ParseMaterialGraphJson(std::string_view jsonText, MaterialGraphDocument& outDoc,
                            std::string& outError);

bool CompileMaterialGraph(const MaterialGraphDocument& doc, CompiledMaterialGraph& outCompiled,
                          std::string& outError);

bool CompileMaterialGraphJson(std::string_view jsonText, CompiledMaterialGraph& outCompiled,
                              std::string& outError);

} // namespace GameEngine::ProceduralMaterial
