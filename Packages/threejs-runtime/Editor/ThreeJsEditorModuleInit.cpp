#include "ThreeJsDemoModal.h"
#include "ThreeJsEditorPlugin.h"

#include "Editor/Registries/EditorPanelRegistry.h"

namespace
{

GameEngine::ThreeJsRuntime::ThreeJsEditorPlugin s_Plugin;

struct TrackedThreeJsDemoModal final : GameEngine::ThreeJsRuntime::ThreeJsDemoModal
{
    ~TrackedThreeJsDemoModal() override { s_Plugin.SetDemoModal(nullptr); }
};

struct ThreeJsEditorModuleRegistrar
{
    ThreeJsEditorModuleRegistrar()
    {
        GameEngine::Editor::EditorPanelRegistry::Get().RegisterOverlay(
            {"threejs.demoModal", []() -> std::unique_ptr<GameEngine::UIElement> {
                 auto modal = std::make_unique<TrackedThreeJsDemoModal>();
                 s_Plugin.SetDemoModal(modal.get());
                 return modal;
             }});
        GameEngine::Editor::EditorPluginRegistry::Get().RegisterPlugin(s_Plugin);
    }
};

ThreeJsEditorModuleRegistrar s_Registrar;

} // namespace
