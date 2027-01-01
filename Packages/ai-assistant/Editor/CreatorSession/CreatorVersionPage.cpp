#include "CreatorProjectPages.h"

#include "DebugServer/DebugServerReply.h"
#include "Types/StringUtils.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/TextField.h"

#include <algorithm>

namespace GameEngine::CreatorSession
{
using nlohmann::json;

bool CreatorProjectPages::BindVersions()
{
    m_Templates = Find<Dropdown>("ProjectTemplate"_sid);
    m_GameName = Find<TextField>("ProjectName"_sid);
    m_VersionName = Find<TextField>("RevisionLabel"_sid);
    m_CopyName = Find<TextField>("CopyName"_sid);
    m_From = Find<Dropdown>("CompareFrom"_sid);
    m_To = Find<Dropdown>("CompareTo"_sid);
    m_Changes = Find<Label>("RevisionChanges"_sid);
    m_ProjectStatus = Find<Label>("ProjectOperation"_sid);
    if (!m_Templates || !m_GameName || !m_VersionName || !m_CopyName || !m_From || !m_To ||
        !m_Changes || !m_ProjectStatus)
        return false;
    m_GameName->SetPlaceholder("New game name");
    m_VersionName->SetPlaceholder("What changed?");
    m_CopyName->SetPlaceholder("Name for the restored game");
    Connect("RefreshVersions"_sid, [this] { Start("creator_list_revisions", {}); });
    Connect("CreateProject"_sid, [this] {
        Start("creator_create_game", {{"templateId", m_Templates->GetSelectedValue()},
                                       {"name", std::string(TrimWhitespaceView(m_GameName->GetValue()))}});
    });
    Connect("CreateVersion"_sid, [this] {
        Start("creator_create_revision", {{"label", std::string(TrimWhitespaceView(m_VersionName->GetValue()))}});
    });
    Connect("RestoreVersion"_sid, [this] {
        Start("creator_restore_revision", {{"revisionId", m_From->GetSelectedValue()},
                                           {"name", std::string(TrimWhitespaceView(m_CopyName->GetValue()))}});
    });
    Connect("CompareVersions"_sid, [this] {
        Start("creator_compare_revisions", {{"from", m_From->GetSelectedValue()}, {"to", m_To->GetSelectedValue()}});
    });
    for (auto* dropdown : {m_From, m_To})
        dropdown->SetOnValueChanged([this](const std::string&) { m_Changes->SetText(""); });
    return true;
}

void CreatorProjectPages::ReloadTemplates()
{
    json result;
    std::vector<Dropdown::Option> choices;
    auto& plugins = Editor::EditorPluginRegistry::Get();
    if (plugins.TryInvokeCommand("creator_list_game_templates", {}, result) && result.contains("templates"))
    {
        for (const auto& entry : result.at("templates"))
        {
            Dropdown::Option option;
            option.value = entry.at("templateId").get<std::string>();
            option.label = entry.at("name").get<std::string>();
            option.description = entry.value("description", "");
            choices.push_back(std::move(option));
        }
    }
    const auto previous = m_Templates->GetSelectedValue();
    SetChoices(*m_Templates, std::move(choices), previous, 0, "Templates unavailable");
}

void CreatorProjectPages::ShowVersions(const json& versions)
{
    std::vector<Dropdown::Option> choices;
    for (const auto& row : versions)
    {
        Dropdown::Option item;
        item.value = row.at("revisionId").get<std::string>();
        item.label = row.at("label").get<std::string>() + " · " + item.value.substr(0, 8);
        item.description = FormatCount(row.at("fileCount").get<size_t>(), "file", "files") +
                           " · " + FormatMebibytes(row.at("bytes").get<uint64_t>());
        choices.push_back(std::move(item));
    }
    auto from = m_From->GetSelectedValue();
    auto to = m_To->GetSelectedValue();
    if (!m_NewVersion.empty())
    {
        from = to;
        to = std::move(m_NewVersion);
        m_NewVersion.clear();
    }
    SetChoices(*m_From, choices, from, choices.size() > 1 ? 1 : 0, "No saved versions");
    SetChoices(*m_To, std::move(choices), to, 0, "No saved versions");
    m_Changes->SetText("");
}

void CreatorProjectPages::ShowChanges(const json& comparison)
{
    std::string message;
    size_t shown = 0;
    for (const auto* key : {"changed", "added", "removed"})
    {
        const auto& group = comparison.at(key);
        if (!message.empty())
            message += " · ";
        message += FormatGroupedInteger(group.size()) + " " + key;
    }
    for (const auto* key : {"changed", "added", "removed"})
    {
        for (const auto& path : comparison.at(key))
        {
            if (++shown <= 12)
                message += "\n" + path.get<std::string>() + "  (" + key + ")";
        }
    }
    if (shown > 12)
        message += "\n" + FormatGroupedInteger(shown - 12) + " more files. Ask the assistant for the full list.";
    m_Changes->SetText(message);
}

void CreatorProjectPages::FinishProjectAction(std::string_view method, const json& result)
{
    if (method == "creator_list_revisions")
        ShowVersions(result.at("revisions"));
    else if (method == "creator_create_revision")
    {
        m_NewVersion = result.at("revisionId").get<std::string>();
        m_ProjectStatus->SetText("Saved “" + result.at("label").get<std::string>() + "” with " +
            FormatCount(result.at("fileCount").get<size_t>(), "file", "files") + ".");
        m_VersionName->SetValueWithoutNotify("");
        Start("creator_list_revisions", {});
    }
    else if (method == "creator_compare_revisions")
    {
        ShowChanges(result);
        m_ProjectStatus->SetText("");
    }
    else
    {
        auto* name = method == "creator_create_game" ? m_GameName : m_CopyName;
        name->SetValueWithoutNotify("");
        m_ProjectStatus->SetText("New project ready. This game stays open.\n" + result.at("projectRoot").get<std::string>());
    }
}
} // namespace GameEngine::CreatorSession
