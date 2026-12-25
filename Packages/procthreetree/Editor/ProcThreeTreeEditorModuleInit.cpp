#include "ProcThreeTreeEditorPlugin.h"

namespace
{

struct ProcThreeTreeEditorModuleRegistrar
{
    ProcThreeTreeEditorModuleRegistrar()
    {
        GameEngine::ProcThreeTreeEditor::RegisterProcThreeTreeEditorPlugin();
    }
    // Teardown runs in ProcThreeTreeEditorPlugin::OnEditorShutdown() while Editor registries
    // and EngineCore are still alive; never unregister from a static destructor during exit.
};

ProcThreeTreeEditorModuleRegistrar s_Registrar;

} // namespace
