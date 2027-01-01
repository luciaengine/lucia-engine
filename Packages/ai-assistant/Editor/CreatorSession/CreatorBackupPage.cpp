#include "CreatorBackupPage.h"

#include "CreatorSessionService.h"
#include "Projects/Creator/ProjectBackupStore.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/TextField.h"
#include "UI/StyleUtil.h"

#include <algorithm>
#include <utility>

namespace GameEngine::CreatorSession
{
namespace
{
constexpr size_t kFilesPerPage = 16;

Editor::IProjectBackups* Backups() { return CreatorSessionService::Get().Workspace().Backups; }

template<class T>
T* Control(UIElement& owner, StringId id)
{
    return dynamic_cast<T*>(owner.FindById(id));
}

void Visible(UIElement& owner, StringId id, bool show)
{
    if (auto* element = owner.FindById(id))
        UIUtil::SetClassPresent(*element, "hidden", !show);
}

void LabelText(UIElement& owner, StringId id, const std::string& text)
{
    if (auto* label = Control<Label>(owner, id); label && label->GetText() != text)
        label->SetText(text);
}

std::string Title(const Editor::BackupView& view)
{
    if (view.Busy)
        return view.Saving ? "Backing up…" : "Checking files…";
    if (!view.Unsaved.empty())
        return "Unsaved changes";
    if (!view.Files.Error.empty())
        return "Backup needs attention";
    if (!view.Checked)
        return "Changes detected";
    if (view.Synced())
        return "In sync with remote";
    if (view.Destination.empty() && view.Current())
        return "Backed up locally";
    if (!view.Files.Pending() && !view.Destination.empty())
        return "Waiting for remote backup";
    return view.Files.Pending() == 1 ? "1 file pending" : std::to_string(view.Files.Pending()) + " files pending";
}
} // namespace

void CreatorBackupPage::Bind(UIElement& owner, std::function<void()> browse)
{
    m_Root = &owner;
    const auto press = [&](StringId id, std::function<void()> action) {
        if (auto* button = Control<Button>(owner, id))
            button->SetOnClick([action = std::move(action)](const UIEvent&) {
                if (Backups())
                    action();
            });
    };
    press("StudioVersions"_sid, std::move(browse));
    press("StudioRefreshBackup"_sid, [this] { Refresh(); });
    press("StudioSaveBackup"_sid, [this] {
        Warning({});
        Backups()->SaveNow();
    });
    press("StudioUseRemote"_sid, [this] {
        auto* field = Control<TextField>(*m_Root, "StudioDestination"_sid);
        if (!field || field->GetValue().empty())
            return Warning("Enter the destination first.");
        Configure(field->GetValue(), false);
    });
    press("StudioDisconnect"_sid, [this] { Configure({}, false); });
    press("StudioAutoBackup"_sid, [this] {
        const auto& view = Backups()->View();
        Configure(view.Destination, !view.Automatic);
    });
    press("StudioPrevFiles"_sid, [this] {
        if (m_Page)
            --m_Page;
        m_Version = UINT64_MAX;
    });
    press("StudioNextFiles"_sid, [this] {
        ++m_Page;
        m_Version = UINT64_MAX;
    });
#if defined(__EMSCRIPTEN__)
    Visible(owner, "StudioDestinationCard"_sid, false);
#endif
    m_Version = UINT64_MAX;
}

void CreatorBackupPage::Refresh()
{
    m_Version = UINT64_MAX;
    m_Page = 0;
    Warning({});
    if (auto* service = Backups())
        service->Refresh();
}

void CreatorBackupPage::Configure(std::string destination, bool automatic)
{
    auto error = Backups()->Configure(std::move(destination), automatic);
    if (error.empty())
    {
        if (auto* field = Control<TextField>(*m_Root, "StudioDestination"_sid))
            field->SetValueWithoutNotify("");
        m_Page = 0;
    }
    Warning(error);
}

void CreatorBackupPage::Warning(const std::string& text)
{
    if (!m_Root)
        return;
    LabelText(*m_Root, "StudioBackupWarning"_sid, text);
    Visible(*m_Root, "StudioBackupWarning"_sid, !text.empty());
}

void CreatorBackupPage::Update()
{
    auto* service = Backups();
    if (!m_Root || !service)
        return;
    const auto& view = service->View();
    if (m_Version == view.Version)
        return;
    m_Version = view.Version;
    const auto& files = view.Files;
    const bool remote = !view.Destination.empty();
    const auto title = Title(view);
    if (auto* button = m_Root->FindById("StudioBackup"_sid))
        button->SetTooltip(title + ". Review files and backup settings.");
    if (auto* icon = m_Root->FindById("StudioCloud"_sid))
    {
        UIUtil::SetClassPresent(*icon, "studio-verified", view.Synced());
        UIUtil::SetClassPresent(*icon, "studio-icon-sync", view.Synced());
        UIUtil::SetClassPresent(*icon, "studio-cloud", !view.Synced());
        UIUtil::SetClassPresent(*icon, "studio-color", !view.Synced());
    }
    const bool pending = !view.Unsaved.empty() || !files.Error.empty() ||
        (!view.Busy && (files.Pending() || (remote && !view.Synced())));
    Visible(*m_Root, "StudioSyncDot"_sid, view.Synced() || pending);
    if (auto* dot = m_Root->FindById("StudioSyncDot"_sid))
        UIUtil::SetClassPresent(*dot, "studio-pending", !view.Synced());
    LabelText(*m_Root, "StudioBackupState"_sid, title);
    std::string message = view.Unsaved.empty() ? files.Error : view.Unsaved;
    if (message.empty() && !view.Busy)
    {
        if (!files.Commit.empty())
            message = "Git " + files.Commit.substr(0, 10) + " · ";
        message += view.Synced() ? "Remote branch and saved files match." :
            remote ? "Back up to the connected repository." : "No remote connected.";
    }
    LabelText(*m_Root, "StudioBackupMessage"_sid, message);
    LabelText(*m_Root, "StudioWhere"_sid, remote ? view.Destination : "Local only");
    Visible(*m_Root, "StudioDisconnect"_sid, remote);
    if (auto* button = Control<Button>(*m_Root, "StudioAutoBackup"_sid))
        button->SetText(view.Automatic ? "Turn off automatic backups" :
                        remote ? "Turn on automatic uploads" : "Turn on automatic backups");
    for (auto id : {"StudioAutoBackup"_sid, "StudioRefreshBackup"_sid, "StudioUseRemote"_sid,
                    "StudioDisconnect"_sid, "StudioSaveBackup"_sid})
        if (auto* button = m_Root->FindById(id))
            button->SetEnabled(!view.Busy && (id != "StudioSaveBackup"_sid || view.Unsaved.empty()));

    const size_t count = files.Pending();
    const auto pages = std::max<size_t>(1, (count + kFilesPerPage - 1) / kFilesPerPage);
    m_Page = std::min(pages - 1, m_Page);
    Visible(*m_Root, "StudioPageControls"_sid, pages > 1);
    LabelText(*m_Root, "StudioPage"_sid, std::to_string(m_Page + 1) + " of " + std::to_string(pages));
    LabelText(*m_Root, "StudioPendingCount"_sid, count ? "Still to back up · " + std::to_string(count) : "Project files");
    std::string text;
    if (!view.Unsaved.empty())
        text = view.Unsaved;
    for (size_t i = m_Page * kFilesPerPage; i < std::min(count, (m_Page + 1) * kFilesPerPage); ++i)
    {
        if (!text.empty())
            text += "\n";
        if (i < files.Added.size())
            text += "New   " + files.Added[i];
        else if (i < files.Added.size() + files.Changed.size())
            text += "Changed   " + files.Changed[i - files.Added.size()];
        else
            text += "Removed   " + files.Removed[i - files.Added.size() - files.Changed.size()];
    }
    if (text.empty())
        text = view.Busy ? "Checking saved files…" :
            view.Current() && (!remote || view.Synced()) ? "No files pending." : "Waiting for verification.";
    LabelText(*m_Root, "StudioPendingFiles"_sid, text);
}
} // namespace GameEngine::CreatorSession
