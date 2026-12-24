#include "ProcThreeTreePlugin.h"

namespace
{

struct ProcThreeTreeModuleRegistrar
{
    ProcThreeTreeModuleRegistrar()
    {
        GameEngine::ProcThreeTree::RegisterProcThreeTreeEnginePlugin();
    }
};

ProcThreeTreeModuleRegistrar s_Registrar;

} // namespace
