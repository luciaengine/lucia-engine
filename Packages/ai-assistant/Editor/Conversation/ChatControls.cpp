#include "ChatControls.h"

#include "Editor/Settings/SettingsStore.h"

namespace GameEngine
{
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ChatControls, Suggest, AutoContinue, GoalEnabled, Objective,
                                                Prompt, Context, Images, Progress, Model, Effort, Session, Mode, GoalRounds)

void ChatControls::ClearCheckpoint()
{
    Prompt.clear();
    Context.clear();
    Images.clear();
    Progress.clear();
    Session.clear();
    Model.clear();
    Effort.clear();
    Mode.clear();
}

ChatControls ChatControls::Load(const std::filesystem::path& project, const std::string& provider)
{
    if (project.empty() || provider.empty())
        return {};
    auto store = Editor::OpenUserProjectSettings(project);
    store.Load();
    const auto entry = store.Json().find("aiAssistant.chat." + provider);
    if (entry == store.Json().end() || !entry->is_object())
        return {};
    try
    {
        return entry->get<ChatControls>();
    }
    catch (const nlohmann::json::exception&)
    {
        return {};
    }
}

void ChatControls::Save(const std::filesystem::path& project, const std::string& provider) const
{
    if (project.empty() || provider.empty())
        return;
    auto store = Editor::OpenUserProjectSettings(project);
    store.Load();
    store.SetJson("aiAssistant.chat." + provider, *this);
    store.Save();
}
}
