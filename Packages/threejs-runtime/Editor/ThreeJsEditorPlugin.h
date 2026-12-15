#pragma once

#include "Editor/Registries/EditorPluginRegistry.h"
#include "Types/ScopedSubscription.h"

#include <chrono>
#include <filesystem>
#include <memory>
#include <string>

namespace GameEngine::ThreeJsRuntime
{

class ThreeJsSession;

class ThreeJsEditorPlugin final : public Editor::IEditorPlugin
{
public:
    ThreeJsEditorPlugin();
    ~ThreeJsEditorPlugin() override;

    const Plugins::PluginDescriptor& GetDescriptor() const override;
    void OnEditorAttach(const Editor::EditorHostServices& host) override;
    void OnEditorUpdate() override;
    void OnSceneInvalidated() override;
    void OnEditorShutdown() override;
    bool TryInvokeCommand(std::string_view method, const nlohmann::json& params, nlohmann::json& outResult) override;

private:
    bool StartSession(const std::filesystem::path& entryScript, const std::filesystem::path& explicitThree,
                      const std::filesystem::path& explicitWeb, int32_t width, int32_t height,
                      double devicePixelRatio, std::string& outError);

    std::unique_ptr<ThreeJsSession> m_Session;
    std::chrono::steady_clock::time_point m_LastUpdate{};
    bool m_HasLastUpdate = false;
    bool m_Attached = false;
    std::shared_ptr<bool> m_Alive;
    ScopedSubscription m_RunDemoMenuItem;
    ScopedSubscription m_StopMenuItem;
};

} // namespace GameEngine::ThreeJsRuntime
