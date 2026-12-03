#pragma once

#include "Rendering/ShaderGraph/SgTypes.h"

namespace GameEngine::ShaderGraph
{

class SgGraphCompiler
{
  public:
    static SgCompileResult ValidateFunction(const SgMaterialFunction& function, const SgNodeLibraryIndex& library);
    static SgCompileResult Compile(const SgGraphDocument& doc, const SgNodeLibraryIndex& library);
};

} // namespace GameEngine::ShaderGraph
