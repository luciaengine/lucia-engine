#include "ProcThreeTreeEditorPlugin.h"

namespace
{

struct ProcThreeTreeEditorModuleRegistrar
{
    ProcThreeTreeEditorModuleRegistrar()
    {
        GameEngine::ProcThreeTreeEditor::RegisterProcThreeTreeEditorPlugin();
    }
    ~ProcThreeTreeEditorModuleRegistrar()
    {
        GameEngine::ProcThreeTreeEditor::UnregisterProcThreeTreeEditorPlugin();
    }
};

ProcThreeTreeEditorModuleRegistrar s_Registrar;

} // namespace
