#include "CreatorProjectPages.h"

#include "CreatorSessionService.h"
#include "DebugServer/DebugServerReply.h"
#include "UI/AssetField.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/TextField.h"
#include "UI/StyleUtil.h"

#include <algorithm>

namespace GameEngine::CreatorSession
{
using nlohmann::json;

void CreatorProjectPages::Connect(StringId id, std::function<void()> callback)
{
    if (auto* button = Find<Button>(id))
        button->SetOnClick([this, callback = std::move(callback)](const UIEvent&) {
            if (m_Ready && m_Epoch == CreatorSessionService::Get().Session().Epoch())
                callback();
        });
}

void CreatorProjectPages::SetChoices(Dropdown& dropdown, std::vector<Dropdown::Option> choices,
                                     std::string_view previous, int initial, std::string_view emptyLabel)
{
    if (choices.empty())
    {
        dropdown.SetOptions({{"", std::string(emptyLabel), ""}});
        dropdown.SetEnabled(false);
        return;
    }
    const auto found = std::ranges::find(choices, previous, &Dropdown::Option::value);
    const int selected = found == choices.end() ? initial : static_cast<int>(found - choices.begin());
    dropdown.SetOptions(choices, selected);
    dropdown.SetEnabled(true);
}

void CreatorProjectPages::Bind()
{
    ReleaseControllers();
    m_Ready = BindAssets() && BindVersions() && BindTeam() && BindRoom();
    if (!m_Ready)
        return;
    Connect("CreatorPlay"_sid, [this] { Show(Page::Play); });
    Connect("CreatorAssets"_sid, [this] { Show(Page::Assets); });
    Connect("CreatorTeam"_sid, [this] { Show(Page::Team); });
    Connect("CreatorVersions"_sid, [this] { Show(Page::Versions); });
    if (m_Epoch != CreatorSessionService::Get().Session().Epoch())
        ResetProject();
    m_AssetVersion = 0;
    Show(m_Page);
    Busy(static_cast<bool>(m_Pending));
}

void CreatorProjectPages::ResetProject()
{
    m_Epoch = CreatorSessionService::Get().Session().Epoch();
    m_Pending = {};
    m_Method.clear();
    m_NewVersion.clear();
    m_AssetVersion = 0;
    m_TakeParent.clear();
    ResetTeam();
    ClearRoom();
    m_File->Clear();
    for (auto* input : {m_Prompt, m_GameName, m_VersionName, m_CopyName})
        input->SetValueWithoutNotify("");
    for (auto* label : {m_Changes, m_ProjectStatus, m_JobDetails, m_TakeStatus})
        label->SetText("");
    ClearSelection();
    ShowVersions(json::array());
    m_Page = Page::Play;
}

void CreatorProjectPages::Show(Page page)
{
    if (m_Page == Page::Team && page != Page::Team)
    {
        ReleaseControllers();
        ClearPreview(m_Picture, *m_RoomPicture);
        RefreshInk(nullptr);
        m_RoomVersion.reset();
    }
    m_Page = page;
    auto toggle = [this](StringId button, StringId section, Page which) {
        if (auto* item = m_Root.FindById(button))
            UIUtil::SetClassPresent(*item, "segmented-button-selected", m_Page == which);
        if (auto* item = m_Root.FindById(section))
            UIUtil::SetClassPresent(*item, "hidden", m_Page != which);
    };
    toggle("CreatorPlay"_sid, "TuningPage"_sid, Page::Play);
    toggle("CreatorAssets"_sid, "AssetPage"_sid, Page::Assets);
    toggle("CreatorTeam"_sid, "TeamPage"_sid, Page::Team);
    toggle("CreatorVersions"_sid, "VersionPage"_sid, Page::Versions);
    if (page == Page::Assets && m_AssetVersion != CreatorSessionService::Get().AssetVersion())
        ReloadJobs();
    if (page == Page::Versions)
    {
        ReloadTemplates();
        if (!m_Pending)
            Start("creator_list_revisions", {});
    }
}

void CreatorProjectPages::Busy(bool busy)
{
    for (auto id : {"CreateVersion"_sid, "CreateProject"_sid, "RefreshVersions"_sid})
        if (auto* button = Find<Button>(id))
            button->SetEnabled(!busy);
    const bool saved = !m_From->GetSelectedValue().empty();
    m_From->SetEnabled(!busy && saved);
    m_To->SetEnabled(!busy && saved);
    if (auto* compare = Find<Button>("CompareVersions"_sid))
        compare->SetEnabled(!busy && saved && !m_To->GetSelectedValue().empty());
    if (auto* restore = Find<Button>("RestoreVersion"_sid))
        restore->SetEnabled(!busy && saved);
    m_Replace->SetEnabled(!busy && !m_ReviewedJob.empty() && m_Slots->GetSelectedIndex() >= 0);
}

void CreatorProjectPages::Start(std::string_view method, const json& params)
{
    const bool replacing = method == "creator_adopt_asset_candidate";
    auto* label = replacing ? m_TakeStatus : m_ProjectStatus;
    if (m_Pending)
    {
        label->SetText("Wait for the current project operation to finish.");
        return;
    }
    auto& registry = Editor::EditorPluginRegistry::Get();
    if (!registry.TryStartDeferredCommand(method, params, m_Pending) || !m_Pending)
    {
        label->SetText("This editor cannot start the requested operation.");
        return;
    }
    m_Method = method;
    Busy(true);
    if (method != "creator_list_revisions")
        label->SetText(replacing ? "Checking the asset and destination..." : "Checking project files...");
}

void CreatorProjectPages::Update()
{
    if (!m_Ready)
        return;
    auto& service = CreatorSessionService::Get();
    if (m_Epoch != service.Session().Epoch())
    {
        ResetProject();
        Busy(false);
        Show(Page::Play);
    }
    RefreshRoom();
    if (m_Page == Page::Team && m_Root.GetOwnerManager())
        UpdateTeam();
    if (m_Page == Page::Assets && m_AssetVersion != service.AssetVersion())
        ReloadJobs();
    for (auto* label : {m_ProjectStatus, m_TakeStatus, m_Changes})
        UIUtil::SetClassPresent(*label, "hidden", label->GetText().empty());
    if (!m_Pending)
        return;
    json result;
    if (!m_Pending(result))
        return;

    m_Pending = {};
    Busy(false);
    const auto method = std::move(m_Method);
    if (method == "creator_adopt_asset_candidate")
    {
        ClearSelection();
        m_TakeStatus->SetText(Editor::IsRefusal(result) ? Editor::RefusalReason(result)
            : "Replaced one asset. Use Undo to compare with the original.");
    }
    else if (Editor::IsRefusal(result))
        m_ProjectStatus->SetText(Editor::RefusalReason(result));
    else
        FinishProjectAction(method, result);
    Busy(static_cast<bool>(m_Pending));
}
} // namespace GameEngine::CreatorSession
