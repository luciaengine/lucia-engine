#pragma once

#include "Editor/Registries/EditorPluginRegistry.h"

namespace GameEngine::TripoStudio
{
/// The Tripo Studio package in the editor: starts the connection when the package attaches and
/// answers the tripo_* debug-server methods on the connection's job channel.
class TripoStudioPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override;
    void OnEditorAttach(const Editor::EditorHostServices& host) override;
    void OnEditorShutdown() override;
    bool TryStartDeferredCommand(std::string_view method, const nlohmann::json& parameters,
                                 Editor::DeferredCommandPoll& poll) override;
};
} // namespace GameEngine::TripoStudio
