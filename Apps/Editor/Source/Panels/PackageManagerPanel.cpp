#include "Panels/PackageManagerPanel.h"

#include "Packages/OpenPencilPackageOptions.h"
#include "UI/ControlLayoutLoader.h"
#include "UI/Controls/Checkbox.h"
#include "UI/Controls/Dropdown.h"

#include "Editor/Settings/AssetPreviewSettings.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/ListView.h"
#include "UI/EditorSearchBars.h"
#include "UI/PanelSearchBar.h"
#include "Types/Fnv1a.h"
#include "UI/Controls/Splitter.h"
#include "UI/Controls/TextField.h"
#include "UI/Controls/Toggle.h"
#include "UI/Controls/WeightedPane.h"
#include "UI/Layout/ElementOverrideHelpers.h"
#include "UI/StyleProperties.h"
#include "UI/UIElement.h"
#include "UI/UIEvents.h"

#include "Logger/Logger.h"
#include "Platform/Shell.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <memory>
#include <string>

namespace GameEngine
{

namespace
{

// Master (list) vs detail (controls) split. Detail is wider so its action
// cluster has room — the "buttons don't fit" complaint came from cramming the
// controls into the row width.
constexpr float kListPaneWeight = 0.42f;
constexpr float kDetailPaneWeight = 0.58f;
constexpr size_t kGitCommitShortLen = 12;

std::unique_ptr<Label> MakeLabel(const std::string& cssClass, const std::string& text)
{
    auto label = std::make_unique<Label>();
    label->AddClass(cssClass);
    label->SetText(text);
    return label;
}

std::unique_ptr<Label> MakePill(const std::string& variant, const std::string& text)
{
    auto label = std::make_unique<Label>();
    label->AddClass("pkg-pill");
    label->AddClass(variant);
    label->SetText(text);
    return label;
}

std::unique_ptr<UIElement> MakeInfoRow(const std::string& key, const std::string& value)
{
    auto row = std::make_unique<UIElement>();
    row->AddClass("pkg-info-row");
    row->AddChild(MakeLabel("pkg-info-key", key));
    row->AddChild(MakeLabel("pkg-info-val", value));
    return row;
}

std::unique_ptr<Button> MakeActionButton(const std::string& id, const std::string& text)
{
    auto button = std::make_unique<Button>();
    button->SetId(id);
    button->SetText(text);
    button->AddClass("small");
    button->AddClass("secondary");
    return button;
}

std::unique_ptr<UIElement> MakePackageIcon(const PackageManagerEntry& entry, bool detail)
{
    auto icon = std::make_unique<UIElement>();
    icon->SetId(detail ? "PackageDetailIcon" : "pkg-icon-" + entry.Name);
    icon->AddClass(detail ? "pkg-detail-icon" : "pkg-row-icon");
    icon->SetTooltip(entry.Name);
    if (icon)
    {
        if (entry.IconPath.empty())
            icon->AddClass("box-icon");
        else
            UI::Layout::SetBackgroundPath(*icon, entry.IconPath);
    }
    return icon;
}

std::string TrimAscii(const std::string& value)
{
    size_t start = 0;
    while (start < value.size() && std::isspace(static_cast<unsigned char>(value[start])))
        ++start;
    size_t end = value.size();
    while (end > start && std::isspace(static_cast<unsigned char>(value[end - 1])))
        --end;
    return value.substr(start, end - start);
}

bool IsGitHubUrl(const std::string& url)
{
    return url.rfind("https://github.com/", 0) == 0 || url.rfind("http://github.com/", 0) == 0;
}

std::string FormatUpstreamCommitUrl(const PackageUpstreamEntryStatus& up, const std::string& commit)
{
    const std::string base = PackageManagerPanel::FormatUpstreamRepoUrl(up.Url);
    if (base.empty() || commit.empty() || !IsGitHubUrl(base))
        return base;
    return base + "/commit/" + commit.substr(0, kGitCommitShortLen);
}

const PackageUpstreamEntryStatus* FindPrimaryUpstreamUpdate(const PackageManagerEntry& entry)
{
    for (const PackageUpstreamEntryStatus& up : entry.Upstreams)
    {
        if (up.State == PackageUpstreamState::UpdateAvailable &&
            !PackageManagerPanel::FormatUpstreamUpdateUrl(up).empty())
        {
            return &up;
        }
    }
    for (const PackageUpstreamEntryStatus& up : entry.Upstreams)
    {
        if (!PackageManagerPanel::FormatUpstreamRepoUrl(up.Url).empty())
            return &up;
    }
    return nullptr;
}

void MakeElementOpenUrl(UIElement& element,
                        const std::string& url,
                        const std::string& tooltip,
                        const std::function<void(const std::string&)>& opener,
                        bool addLinkClass)
{
    if (url.empty())
        return;
    if (addLinkClass)
        element.AddClass("pkg-upstream-link");
    element.SetTooltip(tooltip.empty() ? url : tooltip);
    element.RegisterEventHandler(kEventMouseDown, [url, opener](UIEvent& e) {
        if (e.Button != 0)
            return;
        if (opener)
            opener(url);
        e.Stop();
    });
}

// "file" is the internal source kind for a local folder dependency; users read
// it as "local".
std::string KindLabel(const std::string& sourceKind)
{
    return sourceKind == "file" ? "local" : sourceKind;
}

} // namespace

class PackageManagerPanel::PackageListProvider final : public ListChangeTrackingProvider
{
  public:
    explicit PackageListProvider(const std::vector<PackageManagerEntry>& entries) : m_Entries(entries) {}
    int GetItemCount() const override { return static_cast<int>(m_Entries.size()); }
    ListId GetItemId(int index) const override
    {
        return Hashing::Fnv1a64(m_Entries[static_cast<size_t>(index)].Name);
    }
    float GetItemHeight(int) const override { return 36.0f; }
  private:
    const std::vector<PackageManagerEntry>& m_Entries;
};

PackageManagerPanel::PackageManagerPanel()
    : DockPanel("Packages")
{
    AddClass("package-manager-panel");
    // The panel carries its own scoped styles (fields, list rows, pills, detail)
    // instead of borrowing inspector CSS context that isn't present here.
    RequestSubtreeStyleAssetPath("UI/panels/PackageManagerPanel.css", "editor");
    BuildLayout();
    m_PreviewSettingsSubscription = Editor::PackagePreviewsChanged().Subscribe(
        [this]() { PostSafeAction([this]() { RefreshList(); }); });
}

PackageManagerPanel::~PackageManagerPanel()
{
    EditorSearchBars::Unregister(m_SearchBar);
    m_ListView->SetDataProvider(nullptr);
    m_ListView->SetSelectionModel(nullptr);
}

void PackageManagerPanel::BuildToolbar(UIElement& root)
{
    auto* toolbar = Editor::ControlLayoutLoader::Mount(root, "UI/controls/PackageToolbar/PackageToolbar.uxml");
    if (!toolbar)
        return;
    m_AddField = dynamic_cast<TextField*>(toolbar->FindById(HashStringId("PackageAddField")));
    auto* mode = dynamic_cast<Dropdown*>(toolbar->FindById(HashStringId("PackageImportMode")));
    auto* addButton = dynamic_cast<Button*>(toolbar->FindById(HashStringId("PackageAddButton")));
    auto* browseButton = dynamic_cast<Button*>(toolbar->FindById(HashStringId("PackageAddBrowseButton")));
    m_CheckUpdatesButton = dynamic_cast<Button*>(toolbar->FindById(HashStringId("PackageCheckUpdatesButton")));
    auto* refreshButton = dynamic_cast<Button*>(toolbar->FindById(HashStringId("PackageRefreshButton")));
    m_RefreshStatusLabel = dynamic_cast<Label*>(toolbar->FindById(HashStringId("PackageRefreshStatus")));
    if (!m_AddField || !mode || !addButton || !browseButton || !refreshButton)
        return;
    if (m_CheckUpdatesButton)
    {
        m_CheckUpdatesButton->SetTooltip(
            "Check upstream repositories for newer commits or releases");
        m_CheckUpdatesButton->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) {
            if (!m_Actions.CheckAllUpdates)
                return;
            SetActionStatus("Checking upstream repositories...", false);
            m_Actions.CheckAllUpdates();
        });
    }
    m_AddField->SetTooltip("Package folder, Git package spec or Three.js repository URL");
    mode->SetOptionsFromLabels({"Lucia package", "Three.js → Native Lucia", "Keep Three.js"}, 0);
    mode->SetTooltip("Choose how to import the repository in the package field");
    addButton->SetTooltip("Add the package using the selected import mode");
    addButton->RegisterEventHandler(kEventButtonClick, [this, mode](UIEvent&) {
        OnAddClicked(m_AddField->GetValue(), static_cast<PackageImportMode>(mode->GetSelectedIndex()));
    });
    browseButton->SetTooltip("Add a local package via the folder dialog");
    browseButton->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) {
        if (!m_Actions.AddBrowse)
            return;
        RunAction(
            [this](std::string& outError) {
                std::string name;
                bool cancelled = false;
                if (!m_Actions.AddBrowse(name, outError, cancelled))
                    return false;
                if (!cancelled)
                    SetActionStatus("Added '" + name + "' — mounts on project reopen.", false);
                return true;
            },
            std::string());
    });
    refreshButton->SetTooltip(
        "Re-resolve all packages (git: refill at locked pins; local: re-scan package.json)");
    refreshButton->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) {
        if (!m_Actions.Refresh)
            return;
        if (m_RefreshStatusLabel)
            m_RefreshStatusLabel->AddClass("hidden");
        RunAction([this](std::string& outError) {
            if (!m_Actions.Refresh(outError))
                return false;
            SetActionStatus("", false);
            if (m_RefreshStatusLabel)
                m_RefreshStatusLabel->RemoveClass("hidden");
            return true;
        }, "");
    });
}

void PackageManagerPanel::BuildLayout()
{
    auto root = std::make_unique<UIElement>();
    root->AddClass("pkg-root");

    auto search = BuildPanelSearchBar("PackageSearchField", [this](const std::string& query) { SetSearchQuery(query); });
    m_SearchBar = search.RootPtr;
    search.RootPtr->SetPlaceholder("Search packages");
    search.RootPtr->AddClass("pkg-search");
    root->AddChild(std::move(search.Root));
    EditorSearchBars::Register(m_SearchBar);

    BuildToolbar(*root);

    // Status line: package count / reopen notice.
    auto status = std::make_unique<Label>();
    status->AddClass("pkg-status");
    status->SetText("No project open.");
    m_StatusLabel = status.get();
    root->AddChild(std::move(status));

    // Inline outcome of the last action (add/remove/pin/check/...).
    auto actionStatus = std::make_unique<Label>();
    actionStatus->SetId("PackageActionStatus");
    actionStatus->AddClass("pkg-action-status");
    actionStatus->SetText("");
    m_ActionStatusLabel = actionStatus.get();
    root->AddChild(std::move(actionStatus));

    // Resolution errors/warnings that no row owns (cycles, alias collisions).
    auto issues = std::make_unique<UIElement>();
    issues->AddClass("pkg-issues");
    m_IssuesBox = issues.get();
    root->AddChild(std::move(issues));

    // Body: master list | splitter | detail.
    auto body = std::make_unique<UIElement>();
    body->AddClass("pkg-body");

    auto listPane = std::make_unique<WeightedPane>(kListPaneWeight);
    listPane->AddClass("pkg-pane");
    {
        auto list = std::make_unique<ListView>();
        list->SetId("PackageList");
        list->AddClass("pkg-list");
        list->SetFocusable(true);
        m_ListView = list.get();
        m_ListProvider = std::make_unique<PackageListProvider>(m_VisibleEntries);
        list->SetDataProvider(m_ListProvider.get());
        list->SetSelectionModel(&m_Selection);
        list->SetItemFactory([](ListId, IListDataProvider*) { return std::make_unique<UIElement>(); });
        list->SetItemBinder([this](UIElement* row, ListId, int index, IListDataProvider*) {
            BindRow(*row, m_VisibleEntries[static_cast<size_t>(index)]);
        });
        m_Selection.SetOnChanged([this]() {
            m_ConfirmRemovePackage.clear();
            PostSafeAction([this]() { RebuildDetail(m_VisibleEntries); });
        });
        list->RegisterEventHandler(kEventKeyDown, [this](UIEvent& event) { m_ListView->HandleArrowKey(event); });
        listPane->AddChild(std::move(list));
    }
    body->AddChild(std::move(listPane));

    auto splitter = std::make_unique<Splitter>();
    splitter->AddClass("splitter");
    splitter->AddClass("row");
    splitter->AddClass("pkg-splitter");
    body->AddChild(std::move(splitter));

    auto detailPane = std::make_unique<WeightedPane>(kDetailPaneWeight);
    detailPane->AddClass("pkg-pane");
    {
        auto detailScroll = std::make_unique<ScrollView>();
        detailScroll->AddClass("pkg-detail");
        m_DetailContainer = detailScroll->GetViewport();
        m_DetailContainer->SetId("PackageDetails");
        detailPane->AddChild(std::move(detailScroll));
    }
    body->AddChild(std::move(detailPane));

    root->AddChild(std::move(body));
    AddChild(std::move(root));
}

void PackageManagerPanel::SetDataSource(SnapshotProvider provider, PackageManagerActions actions)
{
    m_ImportPending = std::make_shared<bool>(false);
    m_Provider = std::move(provider);
    m_Actions = std::move(actions);
    RefreshList();
}

std::string PackageManagerPanel::FormatUpstreamRepoUrl(const std::string& rawUrl)
{
    std::string url = TrimAscii(rawUrl);
    if (url.empty())
        return {};
    constexpr std::string_view kGitSshPrefix = "git@github.com:";
    if (url.rfind(kGitSshPrefix, 0) == 0)
        url = "https://github.com/" + url.substr(kGitSshPrefix.size());
    if (url.rfind("https://", 0) != 0 && url.rfind("http://", 0) != 0)
        return {};
    while (!url.empty() && url.back() == '/')
        url.pop_back();
    if (url.size() > 4 && url.compare(url.size() - 4, 4, ".git") == 0)
        url.resize(url.size() - 4);
    return url;
}

std::string PackageManagerPanel::FormatUpstreamUpdateUrl(const PackageUpstreamEntryStatus& upstream)
{
    const std::string base = FormatUpstreamRepoUrl(upstream.Url);
    if (base.empty())
        return {};
    if (upstream.State == PackageUpstreamState::UpdateAvailable && IsGitHubUrl(base))
    {
        if (upstream.Track == "tags")
        {
            if (!upstream.PinnedCommit.empty() && !upstream.RemoteCommit.empty())
            {
                return base + "/compare/" + upstream.PinnedCommit.substr(0, kGitCommitShortLen) + "..." +
                       upstream.RemoteCommit.substr(0, kGitCommitShortLen);
            }
            if (!upstream.LatestRef.empty())
                return base + "/releases/tag/" + upstream.LatestRef;
            return base + "/releases";
        }
        if (!upstream.PinnedCommit.empty() && !upstream.RemoteCommit.empty())
        {
            return base + "/compare/" + upstream.PinnedCommit.substr(0, kGitCommitShortLen) + "..." +
                   upstream.RemoteCommit.substr(0, kGitCommitShortLen);
        }
        if (!upstream.RemoteCommit.empty())
            return base + "/commit/" + upstream.RemoteCommit.substr(0, kGitCommitShortLen);
    }
    return base;
}

void PackageManagerPanel::OpenUpstreamUrl(const std::string& url)
{
    if (url.empty())
        return;
    const bool opened = m_Actions.OpenUrl ? m_Actions.OpenUrl(url) : Platform::OpenUrl(url);
    if (!opened)
        SetActionStatus("Could not open browser for " + url, true);
}

void PackageManagerPanel::SetActionStatus(const std::string& text, bool isError)
{
    m_ActionStatus = text;
    m_ActionStatusIsError = isError;
    if (isError && !text.empty())
        Logger::Log::Error("PackageManager: {}", text);
}

void PackageManagerPanel::SetActionStatusAndRefresh(const std::string& text, bool isError)
{
    SetActionStatus(text, isError);
    PostSafeAction([this]() { RefreshList(); });
}

void PackageManagerPanel::RunAction(const std::function<bool(std::string& outError)>& action,
                                    const std::string& successText)
{
    std::string error;
    if (!action(error))
        SetActionStatus(error, true);
    else if (!successText.empty())
        SetActionStatus(successText, false);
    // Defer the rebuild — the click handler runs inside a row being torn down.
    PostSafeAction([this]() { RefreshList(); });
}

void PackageManagerPanel::OnAddClicked(const std::string& input, PackageImportMode mode)
{
    if (input.empty())
    {
        SetActionStatus("Type a package path or a git URL (git+https://host/repo.git#ref).", true);
        PostSafeAction([this]() { RefreshList(); });
        return;
    }
    if (mode != PackageImportMode::Package)
    {
        if (!m_Actions.ImportThreeExample || *m_ImportPending)
            return;
        *m_ImportPending = true;
        SetActionStatus("Importing Three.js example…", false);
        std::weak_ptr<bool> pending = m_ImportPending;
        m_Actions.ImportThreeExample(input, mode, [this, pending, input](std::string name, std::string error) {
            const auto state = pending.lock();
            if (!state)
                return;
            *state = false;
            if (error.empty())
            {
                if (m_AddField && m_AddField->GetValue() == input)
                    m_AddField->SetValue(std::string());
                if (m_Actions.Refresh)
                    m_Actions.Refresh(error);
            }
            SetActionStatus(error.empty() ? "Added " + name + ". Reopen the project to use its prefab." : error,
                            !error.empty());
            RefreshList();
        });
        return;
    }
    if (!m_Actions.Add)
        return;
    RunAction(
        [this, input](std::string& outError) {
            std::string name;
            if (!m_Actions.Add(input, name, outError))
                return false;
            if (m_AddField)
                m_AddField->SetValue(std::string());
            SetActionStatus("Added '" + name + "' — mounts on project reopen.", false);
            return true;
        },
        std::string());
}

void PackageManagerPanel::RefreshList()
{
    if (!m_ListView)
        return;

    if (m_ActionStatusLabel)
    {
        m_ActionStatusLabel->SetText(m_ActionStatus);
        m_ActionStatusLabel->RemoveClass("error");
        if (m_ActionStatusIsError)
            m_ActionStatusLabel->AddClass("error");
    }

    while (m_IssuesBox && !m_IssuesBox->GetChildren().empty())
        m_IssuesBox->RemoveChild(m_IssuesBox->GetChildren().back().get());

    if (!m_Provider)
    {
        if (m_StatusLabel)
        {
            m_StatusLabel->SetText("No project open.");
            m_StatusLabel->RemoveClass("notice");
        }
        m_Entries.clear();
        RebuildRows({});
        RebuildDetail({});
        return;
    }

    const PackageManagerSnapshot snapshot = m_Provider();
    const auto& entries = snapshot.Entries;

    m_CheckInProgress = snapshot.UpstreamCheckInProgress;
    if (m_CheckUpdatesButton)
    {
        m_CheckUpdatesButton->SetText(snapshot.UpstreamCheckInProgress ? "Checking..."
                                                                         : "Check Updates");
        m_CheckUpdatesButton->SetEnabled(static_cast<bool>(m_Actions.CheckAllUpdates) &&
                                         !snapshot.UpstreamCheckInProgress);
    }

    // The reopen notice reflects real manifest-vs-mount drift: a pending
    // enable/disable, an added package not yet mounted, re-pinned/relocated
    // content, or a removed package still mounted.
    const bool anyDrift =
        snapshot.StaleMountCount > 0 ||
        std::any_of(entries.begin(), entries.end(), [](const PackageManagerEntry& e) {
            return e.MountDrift || (!e.Missing && e.Enabled != e.Mounted);
        });
    if (m_StatusLabel)
    {
        std::string statusText;
        if (entries.empty())
            statusText = "No packages in Packages/manifest.json.";
        else if (anyDrift)
            statusText = std::to_string(entries.size()) +
                         " package(s) — changes saved; REOPEN the project to apply "
                         "(mounts and code modules update on open).";
        else
            statusText = std::to_string(entries.size()) + " package(s) resolved.";

        if (snapshot.UpstreamUpdateCount > 0)
            statusText += " · Updates available for " + std::to_string(snapshot.UpstreamUpdateCount) +
                          (snapshot.UpstreamUpdateCount == 1 ? " package" : " packages");
        if (snapshot.UpstreamCheckInProgress)
            statusText += " · checking upstream...";

        m_StatusLabel->SetText(statusText);
        m_StatusLabel->RemoveClass("notice");
        if (anyDrift)
            m_StatusLabel->AddClass("notice");
    }

    if (m_IssuesBox)
    {
        for (const std::string& error : snapshot.Errors)
            m_IssuesBox->AddChild(MakeLabel("pkg-issue-error", error));
        for (const std::string& warning : snapshot.Warnings)
            m_IssuesBox->AddChild(MakeLabel("pkg-issue-warn", warning));
    }

    m_Entries = entries;
    // The resolver groups disabled packages last. Keep the switch in place when it changes.
    std::ranges::sort(m_Entries, {}, &PackageManagerEntry::Name);
    ApplyFilter();
}

void PackageManagerPanel::SetSearchQuery(const std::string& query)
{
    if (m_SearchQuery == query)
        return;
    m_SearchQuery = query;
    PostSafeAction([this]() { ApplyFilter(); });
}

void PackageManagerPanel::ApplyFilter()
{
    std::vector<PackageManagerEntry> visible;
    for (const PackageManagerEntry& entry : m_Entries)
    {
        if (ContainsIgnoreCase(entry.Name, m_SearchQuery) ||
            ContainsIgnoreCase(entry.DisplayName, m_SearchQuery) ||
            ContainsIgnoreCase(entry.SourceKind, m_SearchQuery) ||
            ContainsIgnoreCase(entry.Version, m_SearchQuery))
            visible.push_back(entry);
    }
    RebuildRows(visible);
    RebuildDetail(visible);
}

void PackageManagerPanel::RebuildRows(const std::vector<PackageManagerEntry>& entries)
{
    if (!m_ListView)
        return;
    m_VisibleEntries = entries;
    std::vector<UI::Interaction::ItemId> retained;
    for (const auto& entry : entries)
    {
        const auto id = Hashing::Fnv1a64(entry.Name);
        if (m_Selection.IsSelected(id))
            retained.push_back(id);
    }
    const auto anchor = m_Selection.GetAnchor();
    const bool anchorSurvives = std::find(retained.begin(), retained.end(), anchor) != retained.end();
    if (retained.size() != m_Selection.GetSelection().size() || (!anchorSurvives && anchor != 0))
        m_Selection.SetSelection(retained, anchorSurvives ? anchor : (retained.empty() ? 0 : retained.front()));
    m_ListView->RefreshFromProvider();
}

void PackageManagerPanel::BindRow(UIElement& element, const PackageManagerEntry& entry)
{
    auto* row = &element;
    row->RemoveAllChildren();
    row->SetId("pkg-row-" + entry.Name);
    row->AddClass("pkg-row");
    row->RemoveClass("enabled");
    row->RemoveClass("disabled");
    row->RemoveClass("missing");
    row->AddClass(entry.Enabled ? "enabled" : "disabled");
    if (entry.Missing)
        row->AddClass("missing");
    row->SetTooltip("Select to manage this package");

    auto main = std::make_unique<UIElement>();
    main->AddClass("pkg-row-main");

    if (Editor::GetPackagePreviewsEnabled())
        main->AddChild(MakePackageIcon(entry, false));
    main->AddChild(MakeLabel("pkg-row-name", entry.Name));
    main->AddChild(MakeLabel("pkg-row-version", entry.Version));
    auto rowSpacer = std::make_unique<UIElement>();
    rowSpacer->AddClass("pkg-row-spacer");
    main->AddChild(std::move(rowSpacer));
    // Status badges share the main row and keep its height stable.
    const bool showDrift =
        !entry.Missing && (entry.MountDrift || (entry.Enabled != entry.Mounted));
    const bool showUpdate = entry.UpstreamState == PackageUpstreamState::UpdateAvailable;
    const bool checkFailed = entry.UpstreamState == PackageUpstreamState::Error;
    if (entry.Missing || showDrift || showUpdate || checkFailed)
    {
        auto badges = std::make_unique<UIElement>();
        badges->AddClass("pkg-row-badges");
        if (showUpdate)
        {
            auto badge = MakeLabel("pkg-badge", "UPDATE");
            badge->SetId("pkg-badge-update-" + entry.Name);
            badge->AddClass("update");
            std::string updateUrl;
            if (const PackageUpstreamEntryStatus* up = FindPrimaryUpstreamUpdate(entry))
                updateUrl = FormatUpstreamUpdateUrl(*up);
            if (!updateUrl.empty())
            {
                badge->AddClass("clickable");
                MakeElementOpenUrl(
                    *badge,
                    updateUrl,
                    (entry.UpstreamSummary.empty()
                         ? std::string("An upstream update is available for this package")
                         : entry.UpstreamSummary) +
                        "\nClick to open in browser: " + updateUrl,
                    [this](const std::string& url) { OpenUpstreamUrl(url); },
                    false);
            }
            else
            {
                badge->SetTooltip(entry.UpstreamSummary.empty()
                                      ? "An upstream update is available for this package"
                                      : entry.UpstreamSummary);
            }
            badges->AddChild(std::move(badge));
        }
        if (checkFailed)
        {
            auto badge = MakeLabel("pkg-badge", "FAILED");
            badge->SetId("pkg-badge-failed-" + entry.Name);
            badge->AddClass("missing");
            badge->SetTooltip(entry.UpstreamSummary);
            badges->AddChild(std::move(badge));
        }
        if (entry.Missing)
        {
            auto badge = MakeLabel("pkg-badge", "MISSING");
            badge->SetId("pkg-missing-" + entry.Name);
            badge->AddClass("missing");
            badges->AddChild(std::move(badge));
        }
        if (showDrift)
        {
            auto badge = MakeLabel("pkg-badge", "REOPEN");
            badge->AddClass("drift");
            badges->AddChild(std::move(badge));
        }
        main->AddChild(std::move(badges));
    }
    main->AddChild(MakePill(entry.SourceKind, KindLabel(entry.SourceKind)));

    auto toggle = std::make_unique<Toggle>();
    toggle->SetId("pkg-toggle-" + entry.Name);
    toggle->AddClass("small");
    toggle->SetValueWithoutNotify(entry.Enabled);
    toggle->SetEnabled(static_cast<bool>(m_Actions.Toggle));
    toggle->SetTooltip(std::string(entry.Enabled ? "Disable " : "Enable ") + entry.Name);
    toggle->SetOnValueChanged([this, name = entry.Name](const bool& enabled) {
        RunAction([this, name, enabled](std::string& error) {
            if (!m_Actions.Toggle({name}, !enabled, error))
                return false;
            std::string status = std::string(enabled ? "Enabled '" : "Disabled '") + name + "'.";
            if (!enabled && m_Provider)
            {
                const PackageManagerSnapshot updated = m_Provider();
                for (const PackageManagerEntry& e : updated.Entries)
                {
                    if (e.Name == name && !e.Missing && e.Enabled != e.Mounted)
                    {
                        status += " Runtime C++ module unloads on project reopen.";
                        break;
                    }
                }
            }
            SetActionStatus(status, false);
            return true;
        }, std::string());
    });
    main->AddChild(std::move(toggle));

    row->AddChild(std::move(main));
}

void PackageManagerPanel::RebuildDetail(const std::vector<PackageManagerEntry>& entries)
{
    if (!m_DetailContainer)
        return;
    m_DetailContainer->RemoveAllChildren();

    const auto selectionCount = m_Selection.GetSelection().size();
    if (selectionCount > 1)
    {
        m_DetailContainer->AddChild(MakeLabel("pkg-detail-name",
            std::to_string(selectionCount) + " packages selected"));
        auto actions = std::make_unique<UIElement>();
        actions->AddClass("pkg-actions");
        for (bool disable : {false, true})
        {
            auto button = MakeActionButton(disable ? "PackageDisableSelected" : "PackageEnableSelected",
                disable ? "Disable selected" : "Enable selected");
            const bool canToggle = std::any_of(entries.begin(), entries.end(), [this, disable](const auto& entry) {
                return m_Selection.IsSelected(Hashing::Fnv1a64(entry.Name)) && entry.Enabled == disable;
            });
            button->SetEnabled(m_Actions.Toggle && canToggle);
            button->RegisterEventHandler(kEventButtonClick,
                [this, disable](UIEvent&) { ToggleSelectedPackages(disable); });
            actions->AddChild(std::move(button));
        }
        m_DetailContainer->AddChild(std::move(actions));
        m_DetailContainer->AddChild(MakeLabel(
            "pkg-detail-state",
            "Toggling applies immediately (loaded runtime C++ modules unload on project reopen)."));
        return;
    }

    const PackageManagerEntry* selected = nullptr;
    for (const PackageManagerEntry& entry : entries)
    {
        if (m_Selection.IsSelected(Hashing::Fnv1a64(entry.Name)))
        {
            selected = &entry;
            break;
        }
    }

    if (!selected)
    {
        m_DetailContainer->AddChild(MakeLabel(
            "pkg-detail-empty", entries.empty()
                                    ? (m_SearchQuery.empty() ? "No packages to show." : "No packages match your search.")
                                    : "Select a package to view its details and controls."));
        return;
    }

    const PackageManagerEntry& entry = *selected;

    auto head = std::make_unique<UIElement>();
    head->AddClass("pkg-detail-head");
    if (Editor::GetPackagePreviewsEnabled())
        head->AddChild(MakePackageIcon(entry, true));
    head->AddChild(MakeLabel("pkg-detail-name", entry.Name));
    head->AddChild(MakeLabel("pkg-detail-version", entry.Version));
    m_DetailContainer->AddChild(std::move(head));

    auto kindRow = std::make_unique<UIElement>();
    kindRow->AddClass("pkg-detail-kindrow");
    kindRow->AddChild(MakePill(entry.SourceKind, KindLabel(entry.SourceKind)));
    kindRow->AddChild(MakeLabel("pkg-detail-state", entry.Enabled ? "enabled" : "disabled"));
    m_DetailContainer->AddChild(std::move(kindRow));
    if (!entry.Description.empty())
        m_DetailContainer->AddChild(MakeLabel("pkg-description", entry.Description));

    if (Editor::GetPackagePreviewsEnabled() && !entry.ScreenshotPath.empty())
    {
        auto screenshot = std::make_unique<UIElement>();
        screenshot->SetId("PackageDetailScreenshot");
        screenshot->AddClass("pkg-screenshot");
        screenshot->SetTooltip(entry.Name + " screenshot");
        BackgroundImageSource source{};
        source.Kind = BackgroundImageSource::SourceKind::Path;
        source.Value = entry.ScreenshotPath;
        screenshot->Style().Set(Style::BackgroundImage, std::move(source));
        screenshot->MarkDirty(UIElement::VisualDirty);
        m_DetailContainer->AddChild(std::move(screenshot));
    }

    if (entry.Name == Editor::kOpenPencilPackageId && entry.SourceKind == "engine" &&
        m_Actions.GetOpenPencilOption && m_Actions.SetOpenPencilOption)
    {
        auto options = Editor::ControlLayoutLoader::Load("UI/controls/OpenPencilPackageOptions/OpenPencilPackageOptions.uxml", {});
        if (options)
        {
            for (const auto& option : Editor::kOpenPencilPackageOptions)
            {
                auto* box = dynamic_cast<Checkbox*>(options->FindById(HashStringId(option.CheckboxId)));
                if (!box)
                    continue;
                box->SetValueWithoutNotify(m_Actions.GetOpenPencilOption(option.Setting));
                box->SetOnValueChanged([this, key = option.Setting](const bool& enabled) {
                    RunAction([this, key, enabled](std::string& error) {
                        return m_Actions.SetOpenPencilOption(key, enabled, error);
                    }, "Applied OpenPencil tab changes.");
                });
            }
            m_DetailContainer->AddChild(std::move(options));
        }
    }
    BuildDetailInfo(*m_DetailContainer, entry);
    if (entry.SourceKind != "engine" || entry.HasUpstream)
        BuildDetailActions(*m_DetailContainer, entry);
}

void PackageManagerPanel::ToggleSelectedPackages(bool disable)
{
    if (!m_Actions.Toggle)
        return;
    std::vector<std::string> names;
    for (const auto& entry : m_VisibleEntries)
        if (m_Selection.IsSelected(Hashing::Fnv1a64(entry.Name)) && entry.Enabled == disable)
            names.push_back(entry.Name);
    RunAction([this, names, disable](std::string& outError) {
        if (!m_Actions.Toggle(names, disable, outError))
            return false;
        std::string status = std::string(disable ? "Disabled " : "Enabled ") +
                             std::to_string(names.size()) + " package(s).";
        if (disable && m_Provider)
        {
            const PackageManagerSnapshot updated = m_Provider();
            for (const PackageManagerEntry& e : updated.Entries)
            {
                if (!e.Missing && e.Enabled != e.Mounted &&
                    std::find(names.begin(), names.end(), e.Name) != names.end())
                {
                    status += " Loaded runtime C++ modules unload on project reopen.";
                    break;
                }
            }
        }
        SetActionStatus(status, false);
        return true;
    }, std::string());
}

void PackageManagerPanel::BuildDetailInfo(UIElement& detail, const PackageManagerEntry& entry)
{
    if (!entry.Spec.empty())
        detail.AddChild(MakeInfoRow("spec", entry.Spec));
    if (entry.SourceKind == "git")
    {
        if (!entry.GitRef.empty())
            detail.AddChild(MakeInfoRow("ref", entry.GitRef));
        if (!entry.GitCommit.empty())
            detail.AddChild(MakeInfoRow("commit", entry.GitCommit.substr(0, kGitCommitShortLen)));
    }
    if (!entry.Missing)
    {
        detail.AddChild(MakeInfoRow("priority", std::to_string(entry.Priority)));
        detail.AddChild(MakeInfoRow("modules", std::to_string(entry.ModuleCount) + " module(s)"));
    }

    // Drift / reopen / missing notice.
    if (entry.Missing)
    {
        auto note = MakeLabel("pkg-detail-state",
                              entry.Error.empty()
                                  ? "Not found — relocate the folder or remove the dependency."
                                  : entry.Error);
        note->AddClass("error");
        detail.AddChild(std::move(note));
    }
    else if (entry.MountDrift)
    {
        auto note =
            MakeLabel("pkg-detail-state", "Re-resolved to new content — applies on project reopen.");
        note->AddClass("notice");
        detail.AddChild(std::move(note));
    }
    else if (entry.Enabled != entry.Mounted)
    {
        auto note = MakeLabel("pkg-detail-state", entry.Mounted
                                                      ? "Loaded runtime C++ module unloads on project reopen."
                                                      : "Mounts on project reopen.");
        note->AddClass("notice");
        detail.AddChild(std::move(note));
    }

    if (entry.HasUpstream)
    {
        auto section = std::make_unique<UIElement>();
        section->AddClass("pkg-upstream-section");
        section->AddChild(MakeLabel("pkg-section-title", "Upstream"));

        std::string statusText;
        std::string statusClass;
        switch (entry.UpstreamState)
        {
            case PackageUpstreamState::Checking:
                statusText = "Checking upstream...";
                break;
            case PackageUpstreamState::UpToDate:
                statusText = entry.UpstreamSummary.empty() ? "Up to date with upstream."
                                                           : entry.UpstreamSummary;
                statusClass = "uptodate";
                break;
            case PackageUpstreamState::UpdateAvailable:
                statusText = "An upstream update is available.";
                statusClass = "update";
                break;
            case PackageUpstreamState::Error:
                statusText = entry.UpstreamSummary.empty()
                                 ? (entry.UpstreamError.empty() ? "Upstream check failed."
                                                                : entry.UpstreamError)
                                 : entry.UpstreamSummary;
                statusClass = "error";
                break;
            case PackageUpstreamState::Unknown:
            default:
                statusText = entry.UpstreamSummary.empty() ? "Not checked yet." : entry.UpstreamSummary;
                break;
        }
        auto statusLabel = MakeLabel("pkg-detail-state", statusText);
        statusLabel->SetId("PackageDetailUpstreamStatus");
        if (!statusClass.empty())
            statusLabel->AddClass(statusClass);
        if (entry.UpstreamState == PackageUpstreamState::UpdateAvailable)
        {
            if (const PackageUpstreamEntryStatus* up = FindPrimaryUpstreamUpdate(entry))
            {
                const std::string updateUrl = FormatUpstreamUpdateUrl(*up);
                MakeElementOpenUrl(
                    *statusLabel,
                    updateUrl,
                    "Open upstream update in browser: " + updateUrl,
                    [this](const std::string& url) { OpenUpstreamUrl(url); },
                    true);
            }
        }
        section->AddChild(std::move(statusLabel));

        const bool multiple = entry.Upstreams.size() > 1;
        size_t upstreamIndex = 0;
        for (const PackageUpstreamEntryStatus& up : entry.Upstreams)
        {
            const std::string repoUrl = FormatUpstreamRepoUrl(up.Url);
            const std::string updateUrl = FormatUpstreamUpdateUrl(up);
            if (multiple)
            {
                std::string heading = up.Name;
                if (up.State == PackageUpstreamState::UpdateAvailable)
                    heading += " — update available";
                else if (up.State == PackageUpstreamState::UpToDate)
                    heading += " — up to date";
                else if (up.State == PackageUpstreamState::Error)
                    heading += " — error";
                else if (up.State == PackageUpstreamState::Checking)
                    heading += " — checking...";
                auto sub = MakeLabel("pkg-upstream-name", heading);
                if (up.State == PackageUpstreamState::UpdateAvailable)
                {
                    sub->AddClass("update");
                    if (!updateUrl.empty())
                    {
                        MakeElementOpenUrl(
                            *sub,
                            updateUrl,
                            "Open upstream update in browser: " + updateUrl,
                            [this](const std::string& url) { OpenUpstreamUrl(url); },
                            true);
                    }
                }
                section->AddChild(std::move(sub));
            }
            if (!up.Url.empty())
            {
                auto source = MakeInfoRow("source", up.Name.empty() ? entry.Name : up.Name);
                source->SetTooltip(up.Url);
                if (!repoUrl.empty() && source->GetChildren().size() >= 2)
                {
                    UIElement* val = source->GetChildren()[1].get();
                    if (val)
                    {
                        val->SetId(upstreamIndex == 0 ? "PackageDetailUpstreamSource"
                                                      : "PackageDetailUpstreamSource-" + std::to_string(upstreamIndex));
                        MakeElementOpenUrl(
                            *val,
                            repoUrl,
                            "Open repository in browser: " + repoUrl,
                            [this](const std::string& url) { OpenUpstreamUrl(url); },
                            true);
                    }
                }
                section->AddChild(std::move(source));
            }
            const std::string tracked =
                up.Track == "tags"
                    ? (up.PinnedVersion.empty() ? up.Ref : up.PinnedVersion) + " (tags)"
                    : (up.Ref.empty() ? std::string("HEAD") : up.Ref);
            section->AddChild(MakeInfoRow("tracked", tracked));
            if (!up.PinnedCommit.empty())
            {
                auto pinnedRow = MakeInfoRow("pinned", up.PinnedCommit.substr(0, kGitCommitShortLen));
                const std::string commitUrl = FormatUpstreamCommitUrl(up, up.PinnedCommit);
                if (!commitUrl.empty() && pinnedRow->GetChildren().size() >= 2)
                {
                    UIElement* val = pinnedRow->GetChildren()[1].get();
                    if (val)
                    {
                        MakeElementOpenUrl(
                            *val,
                            commitUrl,
                            "Open pinned commit in browser: " + commitUrl,
                            [this](const std::string& url) { OpenUpstreamUrl(url); },
                            true);
                    }
                }
                section->AddChild(std::move(pinnedRow));
            }

            std::string latest;
            if (!up.LatestRef.empty() && up.Track == "tags")
            {
                latest = up.LatestRef;
                if (!up.RemoteCommit.empty())
                    latest += " (" + up.RemoteCommit.substr(0, kGitCommitShortLen) + ")";
            }
            else if (!up.RemoteCommit.empty())
            {
                latest = up.RemoteCommit.substr(0, kGitCommitShortLen);
            }
            if (!latest.empty())
            {
                if (up.State == PackageUpstreamState::UpdateAvailable)
                    latest += " — update available";
                auto latestRow = MakeInfoRow("latest", latest);
                if (!updateUrl.empty() && latestRow->GetChildren().size() >= 2)
                {
                    UIElement* val = latestRow->GetChildren()[1].get();
                    if (val)
                    {
                        val->SetId(upstreamIndex == 0 ? "PackageDetailUpstreamLatest"
                                                      : "PackageDetailUpstreamLatest-" + std::to_string(upstreamIndex));
                        if (up.State == PackageUpstreamState::UpdateAvailable)
                            val->AddClass("update");
                        MakeElementOpenUrl(
                            *val,
                            updateUrl,
                            (up.State == PackageUpstreamState::UpdateAvailable
                                 ? "Open upstream diff in browser: "
                                 : "Open repository in browser: ") +
                                updateUrl,
                            [this](const std::string& url) { OpenUpstreamUrl(url); },
                            true);
                    }
                }
                section->AddChild(std::move(latestRow));
            }
            if (multiple && up.State == PackageUpstreamState::Error && !up.Error.empty())
            {
                auto err = MakeLabel("pkg-detail-state", up.Error);
                err->AddClass("error");
                section->AddChild(std::move(err));
            }
            ++upstreamIndex;
        }

        if (entry.SourceKind == "engine" &&
            entry.UpstreamState == PackageUpstreamState::UpdateAvailable)
        {
            auto note = MakeLabel(
                "pkg-detail-state",
                "This package ships with the engine. Update it in the engine repository.");
            note->AddClass("notice");
            section->AddChild(std::move(note));
        }
        detail.AddChild(std::move(section));
    }
}

void PackageManagerPanel::BuildDetailActions(UIElement& detail, const PackageManagerEntry& entry)
{
    auto actions = std::make_unique<UIElement>();
    actions->AddClass("pkg-actions");

    const std::string name = entry.Name;

    if (entry.SourceKind != "engine")
    {
        const bool confirming = m_ConfirmRemovePackage == name;
        auto remove =
            MakeActionButton("pkg-remove-" + name, confirming ? "Confirm remove" : "Remove");
        if (confirming)
            remove->AddClass("confirm");
        remove->SetTooltip(confirming
                               ? "Deletes the dependency from Packages/manifest.json and its lock pin"
                               : "Click twice to remove from the project manifest");
        remove->RegisterEventHandler(kEventButtonClick, [this, name, confirming](UIEvent&) {
            if (!confirming)
            {
                m_ConfirmRemovePackage = name;
                PostSafeAction([this]() { RefreshList(); });
                return;
            }
            m_ConfirmRemovePackage.clear();
            if (!m_Actions.Remove)
                return;
            RunAction([this, name](std::string& outError)
                      { return m_Actions.Remove(name, outError); },
                      "Removed '" + name + "' — unmounts on project reopen.");
        });
        actions->AddChild(std::move(remove));
    }

    if (entry.HasUpstream)
    {
        const bool checking = entry.UpstreamState == PackageUpstreamState::Checking;
        auto check =
            MakeActionButton("pkg-check-" + name, checking ? "Checking..." : "Check updates");
        check->SetEnabled(!m_CheckInProgress && static_cast<bool>(m_Actions.CheckPackageUpdates));
        check->SetTooltip("Check for newer commits or releases without changing the package");
        check->RegisterEventHandler(kEventButtonClick, [this, name](UIEvent&) {
            if (m_Actions.CheckPackageUpdates)
                m_Actions.CheckPackageUpdates(name);
        });
        actions->AddChild(std::move(check));
    }

    if (entry.SourceKind == "git")
    {
        const std::string currentRef = entry.GitRef;
        const bool hasUpdate = entry.UpstreamState == PackageUpstreamState::UpdateAvailable;
        const std::string targetRef =
            (hasUpdate && !entry.UpstreamLatestRef.empty()) ? entry.UpstreamLatestRef : currentRef;
        const std::string updateLabel =
            targetRef != currentRef ? "Update to " + targetRef : "Update to latest";
        auto update = MakeActionButton("pkg-update-" + name, updateLabel);
        if (hasUpdate)
        {
            update->RemoveClass("secondary");
            update->AddClass("primary");
        }
        update->SetTooltip(targetRef != currentRef
                               ? "Re-pin to '" + targetRef + "' and re-acquire on next resolve"
                               : "Drop the lock pin and re-acquire the newest commit on '" +
                                     currentRef + "'");
        update->RegisterEventHandler(kEventButtonClick, [this, name, targetRef](UIEvent&) {
            if (!m_Actions.Repin)
                return;
            RunAction([this, name, targetRef](std::string& outError)
                      { return m_Actions.Repin(name, targetRef, outError); },
                      "Re-pinned '" + name + "' to '" + targetRef +
                          "' — applies on project reopen.");
        });
        actions->AddChild(std::move(update));

        auto refField = std::make_unique<TextField>();
        refField->SetId("pkg-ref-" + name);
        refField->AddClass("pkg-field");
        refField->AddClass("pkg-ref-field");
        refField->SetValue(currentRef);
        refField->SetTooltip("Tag, branch, or commit sha to pin to");
        TextField* refFieldPtr = refField.get();
        actions->AddChild(std::move(refField));

        auto pin = MakeActionButton("pkg-pin-" + name, "Pin");
        pin->SetTooltip("Re-pin to this ref (manifest #ref changes; lock pin re-resolves)");
        pin->RegisterEventHandler(kEventButtonClick, [this, name, refFieldPtr](UIEvent&) {
            if (!m_Actions.Repin)
                return;
            const std::string ref = refFieldPtr ? refFieldPtr->GetValue() : std::string();
            RunAction([this, name, ref](std::string& outError)
                      { return m_Actions.Repin(name, ref, outError); },
                      "Re-pinned '" + name + "' to '" + ref + "' — applies on project reopen.");
        });
        actions->AddChild(std::move(pin));
    }

    // Locate: recover a file: package whose directory moved. Offered for missing
    // non-git rows (embedded rows relocate into file: specs too).
    if (entry.Missing && entry.SourceKind != "git")
    {
        auto pathField = std::make_unique<TextField>();
        pathField->SetId("pkg-path-" + name);
        pathField->AddClass("pkg-field");
        pathField->AddClass("pkg-path-field");
        pathField->SetTooltip("New folder containing this package's package.json");
        TextField* pathFieldPtr = pathField.get();
        actions->AddChild(std::move(pathField));

        auto relocate = MakeActionButton("pkg-relocate-" + name, "Set Path");
        relocate->SetTooltip("Rewrite the manifest path to this folder (name must match)");
        relocate->RegisterEventHandler(kEventButtonClick, [this, name, pathFieldPtr](UIEvent&) {
            if (!m_Actions.Relocate)
                return;
            const std::string path = pathFieldPtr ? pathFieldPtr->GetValue() : std::string();
            RunAction([this, name, path](std::string& outError)
                      { return m_Actions.Relocate(name, path, outError); },
                      "Relocated '" + name + "' — mounts on project reopen.");
        });
        actions->AddChild(std::move(relocate));

        auto locate = MakeActionButton("pkg-locate-" + name, "Locate...");
        locate->SetTooltip("Pick the package's new folder");
        locate->RegisterEventHandler(kEventButtonClick, [this, name](UIEvent&) {
            if (!m_Actions.RelocateBrowse)
                return;
            RunAction(
                [this, name](std::string& outError) {
                    bool cancelled = false;
                    if (!m_Actions.RelocateBrowse(name, outError, cancelled))
                        return false;
                    if (!cancelled)
                        SetActionStatus("Relocated '" + name + "' — mounts on project reopen.",
                                        false);
                    return true;
                },
                std::string());
        });
        actions->AddChild(std::move(locate));
    }

    detail.AddChild(std::move(actions));
}

} // namespace GameEngine
