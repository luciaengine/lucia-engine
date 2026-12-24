#include "ProcThreeTreeEditorPlugin.h"

namespace
{

struct ProcThreeTreeEditorModuleRegistrar
{
    ProcThreeTreeEditorModuleRegistrar()
    {
        GameEngine::ProcThreeTreeEditor::RegisterProcThreeTreeEditorPlugin();
    }
};

ProcThreeTreeEditorModuleRegistrar s_Registrar;

} // namespace
