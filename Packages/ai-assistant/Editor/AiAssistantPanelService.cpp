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
struct Draft
{
    std::string Text;
    std::filesystem::path Project;
    AiAssistantPanelService::Preview Image;
    AiAssistantPanelService::Origin From;
};

Draft& Pending()
{
    static Draft pending;
    return pending;
}

Draft& LastReply()
{
    static Draft last;
    return last;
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

void AiAssistantPanelService::RememberReply(std::filesystem::path project, std::string text)
{
    LastReply() = {std::move(text), std::move(project), {}, {}};
}

std::string AiAssistantPanelService::ReplyFor(const std::filesystem::path& project)
{
    return !project.empty() && LastReply().Project == project ? LastReply().Text : std::string{};
}

void AiAssistantPanelService::Prefill(std::string text, std::filesystem::path project, Preview image, Origin origin)
{
    Pending() = {std::move(text), std::move(project), std::move(image), std::move(origin)};
}

std::string AiAssistantPanelService::TakePrefill(const std::filesystem::path& project, Preview* image, Origin* origin)
{
    auto draft = std::exchange(Pending(), Draft{});
    if (image)
        image->reset();
    if (origin)
        *origin = {};
    if (!draft.Project.empty() && draft.Project != project)
        return {};
    if (image)
        *image = std::move(draft.Image);
    if (origin)
        *origin = std::move(draft.From);
    return std::move(draft.Text);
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
