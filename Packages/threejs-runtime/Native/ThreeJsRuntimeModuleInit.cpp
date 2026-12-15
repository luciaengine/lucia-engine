#include "ThreeJsRuntimePlugin.h"

namespace
{

struct ThreeJsRuntimeModuleRegistrar
{
    ThreeJsRuntimeModuleRegistrar() { GameEngine::ThreeJsRuntime::RegisterThreeJsRuntimeEnginePlugin(); }
};

ThreeJsRuntimeModuleRegistrar s_Registrar;

} // namespace
