#include "AiAssistantPanelService.h"

#if defined(__EMSCRIPTEN__)
#include "Core/Engine.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "JobSystem/JobChannel.h"
#include <memory>
#include <vector>
#endif

#include <utility>

namespace GameEngine
{
namespace
{
std::string& Pending()
{
    static std::string pending;
    return pending;
}

#if defined(__EMSCRIPTEN__)
class BrowserAssistantPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static constexpr Plugins::PluginDescriptor kDescriptor{
            "ai-assistant", "AI Assistant", "1.0.0"};
        return kDescriptor;
    }

    void OnEditorAttach(const Editor::EditorHostServices&) override
    {
        m_Requests = std::make_unique<JobSystem::JobChannel>(
            EngineCore::GetInstance().GetJobSystem(),
            JobSystem::JobChannelDesc{.Name = "Browser Assistant requests", .MaxRunning = 1});
    }

    void OnEditorUpdate() override
    {
        auto actions = std::exchange(m_FrameActions, {});
        for (auto& action : actions)
            action();
    }

    void OnEditorShutdown() override
    {
        m_FrameActions.clear();
        m_Requests.reset();
    }

    JobSystem::JobChannel* Requests() const { return m_Requests.get(); }

    void QueueFrameAction(std::function<void()> action)
    {
        m_FrameActions.push_back(std::move(action));
    }

private:
    std::unique_ptr<JobSystem::JobChannel> m_Requests;
    std::vector<std::function<void()>> m_FrameActions;
};

struct BrowserAssistantRegistrar
{
    BrowserAssistantPlugin Plugin;

    BrowserAssistantRegistrar() { Editor::EditorPluginRegistry::Get().RegisterPlugin(Plugin); }
};

BrowserAssistantRegistrar s_BrowserAssistant;
#endif
} // namespace

void AiAssistantPanelService::Prefill(std::string text)
{
    Pending() = std::move(text);
}

std::string AiAssistantPanelService::TakePrefill()
{
    return std::exchange(Pending(), std::string());
}

#if defined(__EMSCRIPTEN__)
JobSystem::JobChannel* AiAssistantPanelService::BrowserRequests()
{
    return s_BrowserAssistant.Plugin.Requests();
}

void AiAssistantPanelService::QueueBrowserFrameAction(std::function<void()> action)
{
    s_BrowserAssistant.Plugin.QueueFrameAction(std::move(action));
}
#endif
} // namespace GameEngine
