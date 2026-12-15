#include "FoilPlugin.h"

namespace
{

struct FoilModuleRegistrar
{
    FoilModuleRegistrar() { GameEngine::Foil::RegisterFoilEnginePlugin(); }
};

FoilModuleRegistrar s_Registrar;

} // namespace
