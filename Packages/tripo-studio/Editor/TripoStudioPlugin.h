#pragma once

#include "Editor/Registries/EditorPluginRegistry.h"

#include <memory>

namespace GameEngine::Editor { class IModelGeneratorProvider; }

namespace GameEngine::TripoStudio
{
/// The Tripo Studio package in the editor: starts the connection when the package attaches,
/// registers the AI Board 3D generator provider, and answers the tripo_* debug-server methods on
/// the connection's job channel.
class TripoStudioPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override;
    void OnEditorAttach(const Editor::EditorHostServices& host) override;
    void OnEditorShutdown() override;
    bool TryStartDeferredCommand(std::string_view method, const nlohmann::json& parameters,
                                 Editor::DeferredCommandPoll& poll) override;

private:
    std::shared_ptr<Editor::IModelGeneratorProvider> m_ModelProvider;
};
} // namespace GameEngine::TripoStudio
