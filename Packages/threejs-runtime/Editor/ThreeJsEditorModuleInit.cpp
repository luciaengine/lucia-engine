#include "ThreeJsEditorPlugin.h"

namespace
{

GameEngine::ThreeJsRuntime::ThreeJsEditorPlugin s_Plugin;

struct ThreeJsEditorModuleRegistrar
{
    ThreeJsEditorModuleRegistrar() { GameEngine::Editor::EditorPluginRegistry::Get().RegisterPlugin(s_Plugin); }
};

ThreeJsEditorModuleRegistrar s_Registrar;

} // namespace
