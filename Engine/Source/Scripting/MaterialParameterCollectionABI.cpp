#include "ScriptThunks.h"
#include "Core/Engine.h"
#include "Engine/Rendering/MaterialCollectionValues.h"

extern "C" GE_API GE_Result GE_CDECL GE_MaterialCollection_Set(const char* collection, const char* parameter,
    int vector, float x, float y, float z, float w) try
{
    using namespace GameEngine;
    auto& engine = EngineCore::GetInstance();
    if (!engine.IsInitialized())
        return ScriptingAbi::EngineNotRunning();
    if (!ScriptingAbi::IsMainThreadOutsideJobFor(engine))
        return ScriptingAbi::RefuseThread("MaterialParameterCollection", ScriptingAbi::ThreadRule::Main);
    auto* world = engine.GetPrimaryWorld();
    if (!world || !collection || !parameter || (vector != 0 && vector != 1))
        return GE_Result_InvalidArg;
    const bool success = vector
        ? Engine::Renderer::SetMaterialCollectionVector(*world, collection, parameter, {x, y, z, w})
        : Engine::Renderer::SetMaterialCollectionScalar(*world, collection, parameter, x);
    return success ? GE_Result_Ok : GE_Result_Fail;
}
catch (...) { return GE_Result_Fail; }
