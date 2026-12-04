#include "Panels/BuildPanel.h"
#include "Panels/BuildPanel/ExportRequirementsSection.h"
#include "AssetCore/PathNormalization.h"
#include "Editor/Registries/BuildExporterRegistry.h"
#include "Editor/Settings/BuildFolderDefaults.h"
#include "Editor/Settings/BuildRenderPipelineSettings.h"
#include "Editor/Settings/BuildSettingsStore.h"
#include "Core/ApplicationPaths.h"
#include "Core/Engine.h"
#include "Core/EngineVersion.h"
#include "Editor/Settings/Render/RenderPipelineSettings.h"
#include "Editor/Settings/SettingsStore.h"
#include "Projects/ProjectStartupScene.h"
#include "Engine/Build/BuildPipeline.h"
#include "Engine/Build/PlayerSourcePreparation.h"
#include "Engine/Build/BuildPlatforms.h"
#include "Engine/Build/ExportRequirements.h"
#include "Engine/Build/GameConfig.h"
#include "Engine/Build/PlayerBuildConfig.h"
#include "JobSystem/JobChannel.h"
#include "Logger/Logger.h"
#include "Platform/Clipboard.h"
#include "Platform/Shell.h"
#include "UI/UIElement.h"
#include "UI/UIEvents.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/ProgressBar.h"
#include "UI/Controls/TextField.h"
#include "UI/UIManager.h"
#include "UI/UIStyle.h"
#include "UI/StyleProperties.h"
#include "Scheduler/Scheduler.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"

#include <array>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <functional>
#include <iomanip>
#include <iterator>
#include <sstream>
#include <system_error>

namespace GameEngine {

namespace
{
constexpr float kBuildPanelOutputControlHeightPx = 24.0f;
constexpr float kBuildPanelOutputFontPx = 14.0f;
constexpr size_t kBuildPanelColumnCount = 7;
constexpr int kBuildColumnPlatform = 0;
constexpr int kBuildColumnVersion = 1;
constexpr int kBuildColumnEnabled = 2;
constexpr int kBuildColumnProgress = 3;
constexpr int kBuildColumnCompleted = 4;
constexpr int kBuildColumnTime = 5;
constexpr int kBuildColumnOutput = 6;

std::filesystem::path ResolveBuildOutputDirectory(const std::filesystem::path& projectRoot,
                                                  const std::string& platformName)
{
    const auto outputPath = PathFromUtf8(Editor::LoadBuildStringSetting(
        Editor::BuildPlatformPrefKey(platformName, "outputDir"), std::string(Editor::kDefaultBuildFolderName)));
    return (outputPath.is_absolute() ? outputPath : projectRoot / outputPath) / platformName;
}

std::array<std::filesystem::path, 4> BuildOutputPaths(const std::filesystem::path& output)
{
    // Staging and promotion use sibling directories. Fold paths because output
    // can be on a case-insensitive volume, even before the directories exist.
    std::array paths{output, output, output, output};
    paths[1] += ".staging";
    paths[2] += ".previous";
    paths[3] += ".discard";
    for (auto& path : paths)
    {
        std::error_code error;
        const auto canonical = std::filesystem::weakly_canonical(path, error);
        const auto& comparisonPath = error ? path : canonical;
        path = PathFromUtf8(AssetPaths::NormalizeForRegistryKey(comparisonPath));
    }
    return paths;
}

bool BuildOutputsOverlap(const std::array<std::filesystem::path, 4>& first,
                         const std::array<std::filesystem::path, 4>& second)
{
    for (const auto& left : first)
        for (const auto& right : second)
            if (left == right || !RelativePathUnderRoot(left, right).empty() ||
                !RelativePathUnderRoot(right, left).empty())
                return true;
    return false;
}

static std::string BuildPlatformDisplayName(const std::string& platformName)
{
    return GameEngine::GetBuildPlatformDisplayName(platformName);
}
} // namespace

static std::function<void()> s_OnBuildVersionChanged;

static std::vector<BuildPlatformEntry> MakeDefaultPlatforms()
{
    std::vector<BuildPlatformEntry> platforms;
    for (const GameEngine::BuildPlatformInfo& info : GameEngine::GetBuildPlatforms())
    {
        BuildPlatformEntry entry;
        entry.Name = std::string(info.Name);
        entry.Version = std::string(info.DefaultVersion);
        entry.Enabled = info.EnabledByDefault;
        platforms.push_back(std::move(entry));
    }
    return platforms;
}

BuildPanel::BuildPanel()
    : DockPanel("Build")
{
    m_Platforms = MakeDefaultPlatforms();
    LoadVersionsFromSettings();
    BuildUI();
    ShowEnabledPlatformRequirements();
    s_OnBuildVersionChanged = [this]() { RefreshVersionsFromSettings(); };
}

void BuildPanel::LoadVersionsFromSettings()
{
    const auto& root = EngineCore::GetInstance().GetWorkspaceRoot();
    Editor::SettingsStore prefs = root.empty() ? Editor::OpenEditorPreferences() : Editor::OpenProjectSettings(root);
    std::string err;
    prefs.Load(&err);
    for (BuildPlatformEntry& entry : m_Platforms)
    {
        std::string key = "build.platform." + entry.Name + ".version";
        std::string version;
        if (prefs.TryGetString(key, version) && !version.empty())
            entry.Version = version;
        else
            entry.Version = "1";
    }
}

void BuildPanel::RefreshVersionsFromSettings()
{
    LoadVersionsFromSettings();
    RebuildRows();
}

void BuildPanel::RecheckExportRequirements()
{
    if (m_RequirementsSection)
        m_RequirementsSection->Recheck();
}

void BuildPanel::SetOnOpenDocsPage(std::function<void(std::string_view page)> onOpenDocsPage)
{
    if (m_RequirementsSection)
        m_RequirementsSection->SetOnOpenDocsPage(std::move(onOpenDocsPage));
}

void BuildPanel::ShowEnabledPlatformRequirements()
{
    std::vector<const ExportRequirement*> requirements;
    for (const BuildPlatformEntry& platform : m_Platforms)
    {
        if (platform.Enabled)
            std::ranges::copy(ExportRequirementsForPlatform(platform.Name), std::back_inserter(requirements));
    }
    if (m_RequirementsSection)
        m_RequirementsSection->ShowRequirements(std::move(requirements));
}

struct BuildPanel::PlatformBuild
{
    BuildSettings settings;
    Editor::BuildExporterDescriptor exporter;
    PlatformStatus status;
    std::unique_ptr<BuildPipeline> pipeline;
    JobSystem::TaskHandle job;
    std::chrono::steady_clock::time_point started;
    std::chrono::steady_clock::time_point finished;
};

BuildPanel::~BuildPanel()
{
    s_OnBuildVersionChanged = nullptr;
    // Cancel, then wait: a build waiting for the editor's native module builds
    // (BuildPipeline::WaitForNativeModuleBuilds) waits on main-thread Ticks, and this
    // destructor blocks the main thread, so a plain wait would never return.
    for (const auto& build : m_Builds)
        build->pipeline->RequestCancel();
    for (const auto& build : m_Builds)
        if (build->job.IsValid())
            build->job.Wait();
}

void NotifyBuildVersionChanged()
{
    if (s_OnBuildVersionChanged)
        s_OnBuildVersionChanged();
}

void BuildPanel::BuildUI()
{
    auto container = std::make_unique<UIElement>();
    container->AddClass("build-panel");
    m_MainContainer = container.get();

    // Scroll area: header (sticky) + rows in same content so columns line up like list view
    auto scroll = std::make_unique<ScrollView>();
    scroll->AddClass("build-panel-scroll");
    m_ScrollView = scroll.get();
    auto scrollContent = std::make_unique<UIElement>();
    scrollContent->AddClass("build-panel-scroll-content");

    m_ColumnWidths = { 102.0f, 48.0f, 50.0f, 78.0f, 58.0f, 48.0f, 48.0f };
    m_ColumnOrder = { 2, 0, 1, 3, 5, 4, 6 };

    auto header = std::make_unique<UIElement>();
    header->AddClass("build-panel-header");
    m_Header = header.get();

    m_Header->RegisterEventHandler(kEventMouseMove, [this](UIEvent& e) {
        if (m_IsResizingColumn && m_ResizeColumnIndex >= 0 && m_ResizeColumnIndex < (int)m_ColumnWidths.size())
        {
            float delta = e.X - m_ResizeStartX;
            float minW = 36.0f;
            if (m_ResizeColumnIndex == 0) minW = 72.0f;
            else if (m_ResizeColumnIndex == 1) minW = 36.0f;
            else if (m_ResizeColumnIndex == 2) minW = 40.0f;
            else if (m_ResizeColumnIndex == 3) minW = 60.0f;
            else if (m_ResizeColumnIndex == 4) minW = 48.0f;
            else if (m_ResizeColumnIndex == 5) minW = 40.0f;
            float next = std::max(minW, m_ResizeStartWidth + delta);
            if (m_ColumnWidths[(size_t)m_ResizeColumnIndex] != next)
            {
                m_ColumnWidths[(size_t)m_ResizeColumnIndex] = next;
                ApplyColumnWidths();
            }
            m_ResizeStartX = e.X;
            m_ResizeStartWidth = next;
            e.Stop();
            return;
        }
    });
    m_Header->RegisterEventHandler(kEventMouseUp, [this](UIEvent& e) {
        if (e.Button != 0)
            return;
        if (m_IsResizingColumn)
        {
            m_IsResizingColumn = false;
            m_ResizeColumnIndex = -1;
            ApplyColumnWidths();
            e.Stop();
            return;
        }
        if (m_IsDraggingHeader && m_Header && m_DragHeaderVisualIndex >= 0 && m_DragHeaderVisualIndex < (int)m_ColumnOrder.size())
        {
            const auto& children = m_Header->GetChildren();
            int dropVisual = -1;
            for (size_t i = 0; i < children.size(); ++i)
            {
                UIElement* cell = children[i].get();
                float cx = cell->GetLayoutX();
                float cw = cell->GetLayoutWidth();
                if (e.X >= cx && e.X <= cx + cw)
                {
                    dropVisual = (int)i;
                    break;
                }
            }
            const int dragIdx = m_DragHeaderVisualIndex;
            const bool doReorder = (dropVisual >= 0 && dropVisual != dragIdx && dropVisual < (int)m_ColumnOrder.size());
            const bool doSortClick = (dropVisual >= 0 && dropVisual == dragIdx);
            const int sortLogicalCol = (dropVisual >= 0 && dropVisual < (int)m_ColumnOrder.size()) ? m_ColumnOrder[(size_t)dropVisual] : -1;

            m_IsDraggingHeader = false;
            m_DragHeaderVisualIndex = -1;
            e.Stop();

            if (doReorder)
            {
                int logicalCol = m_ColumnOrder[(size_t)dragIdx];
                m_ColumnOrder.erase(m_ColumnOrder.begin() + dragIdx);
                const int insertAt = (dropVisual > dragIdx) ? (dropVisual - 1) : dropVisual;
                m_ColumnOrder.insert(m_ColumnOrder.begin() + insertAt, logicalCol);
                /* Defer rebuild so we're not in event dispatch (RemoveChild would defer and leave stale children). */
                m_Header->PostAction([this]() {
                    if (!m_Header || !m_RowsContainer)
                        return;
                    RebuildHeader();
                    RebuildRows();
                    ApplyColumnWidths();
                });
            }
            else if (doSortClick && sortLogicalCol >= 0 && sortLogicalCol < (int)kBuildPanelColumnCount)
            {
                m_Header->PostAction([this, sortLogicalCol]() {
                    if (!m_Header || !m_RowsContainer)
                        return;
                    OnBuildHeaderClicked(sortLogicalCol);
                });
            }
        }
    });

    scrollContent->AddChild(std::move(header));
    RebuildHeader();
    ApplyColumnWidths();

    UpdateBuildHeaderSortIndicators();

    auto rowsContainer = std::make_unique<UIElement>();
    rowsContainer->AddClass("build-panel-rows");
    m_RowsContainer = rowsContainer.get();
    scrollContent->AddChild(std::move(rowsContainer));
    scroll->AddContent(std::move(scrollContent));
    container->AddChild(std::move(scroll));

    RebuildRows();

    // Output folder row (between platform list and footer)
    {
        auto outputRow = std::make_unique<UIElement>();
        outputRow->AddClass("build-panel-output-row");
        outputRow->Style()
            .Set(Style::Display, DisplayMode::Flex)
            .Set(Style::FlexDir, FlexDirection::Row)
            .Set(Style::FlexWrap, false)
            .Set(Style::AlignItems, AlignItems::Center)
            .Set(Style::Gap, StyleLength::Px(8.0f))
            .Set(Style::PaddingLeft, StyleLength::Px(12.0f))
            .Set(Style::PaddingRight, StyleLength::Px(12.0f))
            .Set(Style::PaddingTop, StyleLength::Px(8.0f))
            .Set(Style::PaddingBottom, StyleLength::Px(4.0f));

        auto outputLabel = std::make_unique<Label>();
        outputLabel->SetText("Build path:");
        outputLabel->AddClass("build-panel-output-label");
        outputLabel->Style()
            .Set(Style::MinWidth, StyleLength::Px(52.0f))
            .Set(Style::Height, StyleLength::Px(kBuildPanelOutputControlHeightPx))
            .Set(Style::MinHeight, StyleLength::Px(kBuildPanelOutputControlHeightPx))
            .Set(Style::MaxHeight, StyleLength::Px(kBuildPanelOutputControlHeightPx))
            .Set(Style::FontSize, StyleLength::Px(kBuildPanelOutputFontPx));
        outputRow->AddChild(std::move(outputLabel));

        // Load current output dir from settings
        std::string currentOutputDir(Editor::kDefaultBuildFolderName);
        {
            // Use the first enabled platform's key (or fallback to first platform)
            std::string platformKey;
            for (const auto& p : m_Platforms)
                if (p.Enabled) { platformKey = p.Name; break; }
            if (platformKey.empty() && !m_Platforms.empty())
                platformKey = m_Platforms[0].Name;
            if (!platformKey.empty())
            {
                std::string key = "build.platform." + platformKey + ".outputDir";
                const auto& root = EngineCore::GetInstance().GetWorkspaceRoot();
                auto prefs = root.empty() ? Editor::OpenEditorPreferences() : Editor::OpenProjectSettings(root);
                std::string err;
                prefs.Load(&err);
                std::string val;
                if (prefs.TryGetString(key, val) && !val.empty())
                    currentOutputDir = val;
            }
        }

        auto outputField = std::make_unique<TextField>();
        outputField->SetValue(currentOutputDir);
        outputField->SetTooltip("Output folder used for generated build artifacts.");
        outputField->AddClass("build-panel-output-field");
        outputField->Style()
            .Set(Style::FlexGrow, 1.0f)
            .Set(Style::MinWidth, StyleLength::Px(0.0f))
            .Set(Style::Height, StyleLength::Px(kBuildPanelOutputControlHeightPx))
            .Set(Style::MinHeight, StyleLength::Px(kBuildPanelOutputControlHeightPx))
            .Set(Style::MaxHeight, StyleLength::Px(kBuildPanelOutputControlHeightPx))
            .Set(Style::FontSize, StyleLength::Px(kBuildPanelOutputFontPx));
        TextField* outputFieldPtr = outputField.get();
        m_OutputPathField = outputFieldPtr;
        outputRow->AddChild(std::move(outputField));

        auto browseButton = std::make_unique<Button>();
        browseButton->SetText("Browse");
        browseButton->SetTooltip("Choose build output folder");
        browseButton->AddClass("build-panel-output-browse-button");
        browseButton->Style()
            .Set(Style::Width, StyleLength::Px(68.0f))
            .Set(Style::MinWidth, StyleLength::Px(68.0f))
            .Set(Style::MaxWidth, StyleLength::Px(68.0f))
            .Set(Style::Height, StyleLength::Px(kBuildPanelOutputControlHeightPx))
            .Set(Style::MinHeight, StyleLength::Px(kBuildPanelOutputControlHeightPx))
            .Set(Style::MaxHeight, StyleLength::Px(kBuildPanelOutputControlHeightPx))
            .Set(Style::FontSize, StyleLength::Px(kBuildPanelOutputFontPx));
        browseButton->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { BrowseOutputDirectory(); });
        outputRow->AddChild(std::move(browseButton));

        // Save to all platforms when changed (Build panel output dir is a global setting;
        // per-platform granularity is available in the Settings panel).
        outputFieldPtr->RegisterEventHandler(kEventFocusOut, [this, outputFieldPtr](UIEvent&) {
            SaveOutputDirectoryForAllPlatforms(outputFieldPtr->GetValue());
        });

        container->AddChild(std::move(outputRow));
    }

    auto requirements = std::make_unique<ExportRequirementsSection>();
    m_RequirementsSection = requirements.get();
    container->AddChild(std::move(requirements));

    // Build status label
    {
        auto statusLabel = std::make_unique<Label>();
        statusLabel->AddClass("build-panel-status-label");
        m_StatusLabel = statusLabel.get();
        container->AddChild(std::move(statusLabel));
    }

    // Footer: Settings button (left), Build button (right)
    auto footer = std::make_unique<UIElement>();
    footer->AddClass("build-panel-footer");
    auto settingsBtn = std::make_unique<Button>();
    settingsBtn->AddClass("build-panel-settings-button");
    settingsBtn->SetText("Settings");
    settingsBtn->SetTooltip("Open build settings");
    settingsBtn->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) {
        if (m_OnOpenBuildSettings)
            m_OnOpenBuildSettings();
    });
    footer->AddChild(std::move(settingsBtn));
    auto buildBtn = std::make_unique<Button>();
    buildBtn->AddClass("build-panel-action-button");
    buildBtn->SetText("Build");
    buildBtn->SetTooltip("Build the enabled platforms");
    m_BuildButton = buildBtn.get();
    buildBtn->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) {
        if (IsBuilding())
            OnCancelClicked();
        else
            OnBuildClicked();
    });
    footer->AddChild(std::move(buildBtn));
    container->AddChild(std::move(footer));

    AddChild(std::move(container));
}

static const char* GetHeaderLabel(int logicalCol)
{
    switch (logicalCol) {
        case kBuildColumnPlatform: return "Platform";
        case kBuildColumnVersion: return "Version";
        case kBuildColumnEnabled: return "On";
        case kBuildColumnProgress: return "Progress";
        case kBuildColumnCompleted: return "Done";
        case kBuildColumnTime: return "Time";
        case kBuildColumnOutput: return "Folder";
        default: return "";
    }
}

static const char* GetHeaderCellClass(int logicalCol)
{
    switch (logicalCol) {
        case kBuildColumnPlatform: return "build-panel-header-platform";
        case kBuildColumnVersion: return "build-panel-header-version";
        case kBuildColumnEnabled: return "build-panel-header-enabled";
        case kBuildColumnProgress: return "build-panel-header-progress";
        case kBuildColumnCompleted: return "build-panel-header-completed";
        case kBuildColumnTime: return "build-panel-header-time";
        case kBuildColumnOutput: return "build-panel-header-output";
        default: return "";
    }
}

static std::string FormatBuildDuration(double seconds)
{
    if (seconds <= 0.0)
        return "--";

    const auto totalSeconds = static_cast<long long>(seconds);
    const long long hours = totalSeconds / 3600;
    const long long minutes = (totalSeconds / 60) % 60;
    const long long secs = totalSeconds % 60;

    std::ostringstream oss;
    oss << std::setfill('0');
    if (hours > 0)
        oss << hours << ':' << std::setw(2) << minutes << ':' << std::setw(2) << secs;
    else
        oss << std::setw(2) << minutes << ':' << std::setw(2) << secs;
    return oss.str();
}

void BuildPanel::RebuildHeader()
{
    if (UIElement::IsInEventDispatch())
    {
        if (m_RebuildHeaderPosted)
            return;
        m_RebuildHeaderPosted = true;
        this->PostAction([this]() {
            m_RebuildHeaderPosted = false;
            RebuildHeader();
        });
        return;
    }

    m_RebuildHeaderPosted = false;

    if (!m_Header || m_ColumnOrder.size() != kBuildPanelColumnCount)
        return;
    m_Header->RemoveAllChildren();
    m_HeaderCells.clear();
    m_HeaderCells.reserve(kBuildPanelColumnCount);
    m_HeaderSortIcons.clear();
    m_HeaderSortIcons.reserve(kBuildPanelColumnCount);

    for (size_t vi = 0; vi < kBuildPanelColumnCount; ++vi)
    {
        int logicalCol = m_ColumnOrder[vi];
        bool hasDivider = (vi + 1u < kBuildPanelColumnCount);

        auto cell = std::make_unique<UIElement>();
        cell->AddClass("build-panel-header-cell");
        cell->AddClass(GetHeaderCellClass(logicalCol));
        auto label = std::make_unique<Label>();
        label->AddClass("header-label");
        label->SetText(GetHeaderLabel(logicalCol));
        cell->AddChild(std::move(label));

        auto sortIcon = std::make_unique<UIElement>();
        sortIcon->AddClass("header-sort-icon");
        {
            sortIcon->Style().Set(Style::Display, DisplayMode::None);
        }
        m_HeaderSortIcons.push_back(sortIcon.get());
        cell->AddChild(std::move(sortIcon));

        if (hasDivider && logicalCol >= 0 && logicalCol < (int)m_ColumnWidths.size())
        {
            auto divider = std::make_unique<UIElement>();
            divider->AddClass("build-panel-header-divider");
            int idx = logicalCol;
            divider->RegisterEventHandler(kEventMouseDown, [this, idx](UIEvent& e) {
                if (e.Button != 0 || idx < 0 || idx >= (int)m_ColumnWidths.size())
                    return;
                m_IsResizingColumn = true;
                m_ResizeColumnIndex = idx;
                m_ResizeStartX = e.X;
                m_ResizeStartWidth = m_ColumnWidths[(size_t)idx];
                ApplyColumnWidths();
                e.Capture(m_Header);
                e.Stop();
            });
            cell->AddChild(std::move(divider));
        }

        int visualIndex = (int)vi;
        cell->RegisterEventHandler(kEventMouseDown, [this, visualIndex](UIEvent& e) {
            if (e.Button != 0 || m_IsResizingColumn)
                return;
            m_IsDraggingHeader = true;
            m_DragHeaderVisualIndex = visualIndex;
            e.Capture(m_Header);
        });
        cell->AddClass("build-panel-header-draggable");

        m_HeaderCells.push_back(cell.get());
        m_Header->AddChild(std::move(cell));
    }
    UpdateBuildHeaderSortIndicators();
}

int BuildPanel::VisualIndexForLogicalColumn(int logicalCol) const
{
    for (size_t i = 0; i < m_ColumnOrder.size(); ++i)
        if (m_ColumnOrder[i] == logicalCol)
            return (int)i;
    return -1;
}

void BuildPanel::RebuildRows()
{
    if (UIElement::IsInEventDispatch())
    {
        if (m_RebuildRowsPosted)
            return;
        m_RebuildRowsPosted = true;
        this->PostAction([this]() {
            m_RebuildRowsPosted = false;
            RebuildRows();
        });
        return;
    }

    m_RebuildRowsPosted = false;

    if (!m_RowsContainer || m_ColumnOrder.size() != kBuildPanelColumnCount)
        return;

    m_RowsContainer->RemoveAllChildren();
    m_RowIndicators.clear();
    m_RowIndicators.reserve(m_Platforms.size());

    const int enabledVisualIndex = VisualIndexForLogicalColumn(2);

    for (size_t rowIndex = 0; rowIndex < m_Platforms.size(); ++rowIndex)
    {
        const BuildPlatformEntry& entry = m_Platforms[rowIndex];
        RowIndicators& indicators = m_RowIndicators.emplace_back();

        auto row = std::make_unique<UIElement>();
        row->AddClass("build-panel-row");
        if (entry.Enabled)
            row->AddClass("build-panel-row-enabled");
        row->Style()
            .Set(Style::MinHeight, StyleLength::Px(24.0f))
            .Set(Style::Height, StyleLength::Px(24.0f));

        for (size_t vi = 0; vi < kBuildPanelColumnCount; ++vi)
        {
            int logicalCol = m_ColumnOrder[vi];
            std::unique_ptr<UIElement> cell;
            switch (logicalCol)
            {
            case kBuildColumnPlatform: {
                cell = std::make_unique<UIElement>();
                cell->AddClass("build-panel-row-cell");
                cell->AddClass("build-panel-col-platform");
                auto platformLabel = std::make_unique<Label>();
                platformLabel->SetText(BuildPlatformDisplayName(entry.Name));
                cell->AddChild(std::move(platformLabel));
                break;
            }
            case kBuildColumnVersion: {
                cell = std::make_unique<UIElement>();
                cell->AddClass("build-panel-row-cell");
                cell->AddClass("build-panel-col-version");
                auto versionLabel = std::make_unique<Label>();
                versionLabel->SetText(entry.Version.empty() ? "." : entry.Version);
                cell->AddChild(std::move(versionLabel));
                break;
            }
            case kBuildColumnEnabled: {
                cell = std::make_unique<UIElement>();
                cell->AddClass("build-panel-row-cell");
                cell->AddClass("build-panel-col-enabled");
                /* Use a plain element for the checkbox so it doesn't consume the click (Button would e.Stop() and prevent disable from working) */
                auto enabledBox = std::make_unique<UIElement>();
                enabledBox->AddClass("build-panel-completed-checkbox");
                if (entry.Enabled)
                    enabledBox->AddClass("todo-checkbox-checked");
                int enabledVi = enabledVisualIndex;
                cell->RegisterEventHandler(kEventMouseDown, [this, rowIndex, enabledVi](UIEvent& e) {
                    if (e.Button != 0 || rowIndex >= m_Platforms.size())
                        return;
                    BuildPlatformEntry& platform = m_Platforms[rowIndex];
                    platform.Enabled = !platform.Enabled;
                    const bool enabled = platform.Enabled;
                    if (!m_RowsContainer)
                        return;
                    const auto& rows = m_RowsContainer->GetChildren();
                    if (rowIndex >= rows.size())
                        return;
                    UIElement* rowEl = rows[rowIndex].get();
                    if (enabled)
                        rowEl->AddClass("build-panel-row-enabled");
                    else
                        rowEl->RemoveClass("build-panel-row-enabled");
                    const auto& rowCells = rowEl->GetChildren();
                    if (enabledVi >= 0 && enabledVi < (int)rowCells.size() && !rowCells[(size_t)enabledVi]->GetChildren().empty())
                    {
                        UIElement* box = rowCells[(size_t)enabledVi]->GetChildren()[0].get();
                        if (enabled)
                            box->AddClass("todo-checkbox-checked");
                        else
                            box->RemoveClass("todo-checkbox-checked");
                    }
                    MarkDirty(UIElement::StyleDirty | UIElement::VisualDirty);
                    ShowEnabledPlatformRequirements();
                    e.Stop();
                });
                cell->AddChild(std::move(enabledBox));
                break;
            }
            case kBuildColumnProgress: {
                cell = std::make_unique<UIElement>();
                cell->AddClass("build-panel-row-cell");
                cell->AddClass("build-panel-col-progress");
                auto progress = std::make_unique<ProgressBar>();
                progress->AddClass("build-panel-progress");
                progress->SetValueWithoutNotify(entry.Progress);
                progress->SetTooltip(entry.BuildMessage);
                indicators.Progress = progress.get();
                cell->AddChild(std::move(progress));
                break;
            }
            case kBuildColumnCompleted: {
                cell = std::make_unique<UIElement>();
                cell->AddClass("build-panel-row-cell");
                cell->AddClass("build-panel-col-completed");
                auto completedDot = std::make_unique<UIElement>();
                completedDot->AddClass("build-panel-enabled-dot");
                if (entry.Completed)
                    completedDot->AddClass("enabled");
                else if (entry.BuildFailed)
                    completedDot->AddClass("build-panel-build-failed");
                indicators.Completed = completedDot.get();
                cell->AddChild(std::move(completedDot));
                break;
            }
            case kBuildColumnTime: {
                cell = std::make_unique<UIElement>();
                cell->AddClass("build-panel-row-cell");
                cell->AddClass("build-panel-col-time");
                auto timeLabel = std::make_unique<Label>();
                timeLabel->SetText(FormatBuildDuration(entry.BuildElapsedSeconds));
                indicators.Time = timeLabel.get();
                cell->AddChild(std::move(timeLabel));
                break;
            }
            case kBuildColumnOutput: {
                cell = std::make_unique<UIElement>();
                cell->AddClass("build-panel-row-cell");
                cell->AddClass("build-panel-col-output");
                auto button = std::make_unique<Button>();
                button->AddClass("icon-button");
                button->AddClass("folder-open-icon");
                button->AddClass("build-panel-reveal-output");
                button->SetTooltip("Reveal " + BuildPlatformDisplayName(entry.Name) + " build output");
                button->RegisterEventHandler(kEventButtonClick, [this, rowIndex](UIEvent&) {
                    if (rowIndex < m_Platforms.size())
                        RevealBuildOutput(m_Platforms[rowIndex]);
                });
                cell->AddChild(std::move(button));
                break;
            }
            default:
                cell = std::make_unique<UIElement>();
                cell->AddClass("build-panel-row-cell");
                break;
            }
            row->AddChild(std::move(cell));
        }

        m_RowsContainer->AddChild(std::move(row));
    }
    ApplyColumnWidths();
}

void BuildPanel::OnBuildHeaderClicked(int logicalCol)
{
    if (logicalCol < 0 || logicalCol >= kBuildColumnOutput)
        return;
    if (m_SortColumn == logicalCol)
        m_SortAscending = !m_SortAscending;
    else
    {
        m_SortColumn = logicalCol;
        m_SortAscending = true;
    }

    const bool asc = m_SortAscending;
    switch (m_SortColumn)
    {
    case kBuildColumnPlatform:
        std::sort(m_Platforms.begin(), m_Platforms.end(), [asc](const BuildPlatformEntry& a, const BuildPlatformEntry& b) {
            const auto first = GetBuildPlatformIndex(a.Name);
            const auto second = GetBuildPlatformIndex(b.Name);
            return asc ? first < second : first > second;
        });
        break;
    case kBuildColumnVersion:
        std::sort(m_Platforms.begin(), m_Platforms.end(), [asc](const BuildPlatformEntry& a, const BuildPlatformEntry& b) {
            int c = a.Version.compare(b.Version);
            return asc ? (c < 0) : (c > 0);
        });
        break;
    case kBuildColumnEnabled:
        std::sort(m_Platforms.begin(), m_Platforms.end(), [asc](const BuildPlatformEntry& a, const BuildPlatformEntry& b) {
            return asc ? (a.Enabled < b.Enabled) : (a.Enabled > b.Enabled);
        });
        break;
    case kBuildColumnProgress:
        std::sort(m_Platforms.begin(), m_Platforms.end(), [asc](const BuildPlatformEntry& a, const BuildPlatformEntry& b) {
            return asc ? (a.Progress < b.Progress) : (a.Progress > b.Progress);
        });
        break;
    case kBuildColumnCompleted:
        std::sort(m_Platforms.begin(), m_Platforms.end(), [asc](const BuildPlatformEntry& a, const BuildPlatformEntry& b) {
            return asc ? (a.Completed < b.Completed) : (a.Completed > b.Completed);
        });
        break;
    case kBuildColumnTime:
        std::sort(m_Platforms.begin(), m_Platforms.end(), [asc](const BuildPlatformEntry& a, const BuildPlatformEntry& b) {
            return asc ? (a.BuildElapsedSeconds < b.BuildElapsedSeconds) : (a.BuildElapsedSeconds > b.BuildElapsedSeconds);
        });
        break;
    default:
        break;
    }

    UpdateBuildHeaderSortIndicators();
    RebuildRows();
}

void BuildPanel::UpdateBuildHeaderSortIndicators()
{
    if (m_HeaderSortIcons.size() != m_HeaderCells.size() || m_ColumnOrder.size() != kBuildPanelColumnCount)
        return;
    for (size_t vi = 0; vi < kBuildPanelColumnCount && vi < m_HeaderSortIcons.size() && vi < m_HeaderCells.size(); ++vi)
    {
        int logicalCol = m_ColumnOrder[vi];
        UIElement* icon = m_HeaderSortIcons[vi];
        UIElement* cell = m_HeaderCells[vi];
        if (!icon || !cell)
            continue;
        if (logicalCol == m_SortColumn)
        {
            icon->Style().Set(Style::Display, DisplayMode::Block);
            cell->AddClass("sorted");
            if (m_SortAscending)
            {
                icon->AddClass("ascending");
                icon->RemoveClass("descending");
            }
            else
            {
                icon->AddClass("descending");
                icon->RemoveClass("ascending");
            }
        }
        else
        {
            icon->Style().Set(Style::Display, DisplayMode::None);
            cell->RemoveClass("sorted");
            icon->RemoveClass("ascending");
            icon->RemoveClass("descending");
        }
    }
}

void BuildPanel::ApplyColumnWidths()
{
    auto apply = [](UIElement* el, float width) {
        if (!el || width <= 0.0f)
            return;
        el->Style()
            .Set(Style::FlexGrow, 0.0f)
            .Set(Style::FlexShrink, 0.0f)
            .Set(Style::FlexBasis, StyleLength::Px(width))
            .Set(Style::MinWidth, StyleLength::Px(width))
            .Set(Style::MaxWidth, StyleLength::Px(width));
    };

    if (m_ColumnWidths.size() >= kBuildPanelColumnCount && m_ColumnOrder.size() >= kBuildPanelColumnCount && m_HeaderCells.size() >= kBuildPanelColumnCount)
    {
        for (size_t vi = 0; vi < kBuildPanelColumnCount; ++vi)
            apply(m_HeaderCells[vi], m_ColumnWidths[(size_t)m_ColumnOrder[vi]]);
    }

    if (!m_RowsContainer || m_ColumnOrder.size() < kBuildPanelColumnCount || m_ColumnWidths.size() < kBuildPanelColumnCount)
        return;
    for (const auto& rowPtr : m_RowsContainer->GetChildren())
    {
        UIElement* row = rowPtr.get();
        const auto& cells = row->GetChildren();
        if (cells.size() >= kBuildPanelColumnCount)
        {
            for (size_t vi = 0; vi < kBuildPanelColumnCount; ++vi)
                apply(cells[vi].get(), m_ColumnWidths[(size_t)m_ColumnOrder[vi]]);
        }
    }

    /* Force layout recompute so progress bar (width: 100% of cell) updates when column size changes */
    MarkDirty(UIElement::LayoutDirty | UIElement::StyleDirty);
}

// ---------------------------------------------------------------------------
// Build Pipeline Integration
// ---------------------------------------------------------------------------

static std::string LoadBuildIconForPlatform(const std::string& platformName)
{
    const auto& root = EngineCore::GetInstance().GetWorkspaceRoot();
    auto prefs = root.empty() ? Editor::OpenEditorPreferences() : Editor::OpenProjectSettings(root);
    std::string err;
    prefs.Load(&err);

    const std::string useGlobalKey = "build.platform." + platformName + ".useGlobalIcon";
    bool useGlobal = true;
    prefs.TryGetBool(useGlobalKey, useGlobal);

    std::string iconPath;
    if (useGlobal)
    {
        prefs.TryGetString("build.globalIcon", iconPath);
        return iconPath;
    }

    const std::string platformKey = "build.platform." + platformName + ".icon";
    prefs.TryGetString(platformKey, iconPath);
    return iconPath;
}

// The refusal of a build with no scene: the list the platform reads, and a startup scene that is gone.
static std::string DescribeMissingBuildScene(const std::string& platformName)
{
    const std::string sceneList = Editor::LoadBuildPlatformUseGlobalScenes(platformName)
                                      ? std::string("the Global scene list")
                                      : "the " + BuildPlatformDisplayName(platformName) + " scene list";
    std::string message = "No scene to build. In Settings > Build, drop a scene on " + sceneList + ".";
    const auto& root = EngineCore::GetInstance().GetWorkspaceRoot();
    Editor::SettingsStore prefs = root.empty() ? Editor::OpenEditorPreferences() : Editor::OpenProjectSettings(root);
    std::string err;
    prefs.Load(&err);
    // LoadEffectiveBuildScenes logs the nested-key instruction on the same click, so this path puts it in the message only.
    const std::string nestedFix = Editor::DescribeNestedProjectStartupScene(prefs);
    if (!nestedFix.empty())
        return message + " " + nestedFix + ".";
    const std::string startupScene = Editor::ReadProjectStartupScene(prefs);
    if (!startupScene.empty())
        message += " The project's startup scene '" + startupScene +
                   "' is not a scene file in the Assets folder: correct " + Editor::kProjectStartupSceneKey +
                   " in .Editor/ProjectSettings.json.";
    return message;
}

static bool RelativePathStartsWithParentTraversal(const std::filesystem::path& rel)
{
    auto it = rel.begin();
    return it != rel.end() && it->string() == "..";
}

static std::string BuildOutputSettingValueForPath(const std::filesystem::path& selectedPath,
                                                  const std::filesystem::path& workspaceRoot)
{
    std::error_code ec;
    std::filesystem::path normalized = std::filesystem::weakly_canonical(selectedPath, ec);
    if (ec)
    {
        ec.clear();
        normalized = std::filesystem::absolute(selectedPath, ec);
    }
    if (ec)
        normalized = selectedPath.lexically_normal();

    if (!workspaceRoot.empty())
    {
        ec.clear();
        const auto rel = std::filesystem::relative(normalized, workspaceRoot, ec);
        if (!ec && !rel.empty() && !RelativePathStartsWithParentTraversal(rel))
            return rel.generic_string();
    }

    return normalized.string();
}

void BuildPanel::SaveOutputDirectoryForAllPlatforms(const std::string& value)
{
    const auto& root = EngineCore::GetInstance().GetWorkspaceRoot();
    auto prefs = root.empty() ? Editor::OpenEditorPreferences() : Editor::OpenProjectSettings(root);
    std::string err;
    prefs.Load(&err);
    for (const auto& p : m_Platforms)
    {
        const std::string key = "build.platform." + p.Name + ".outputDir";
        prefs.SetString(key, value);
    }
    prefs.Save(&err);
}

void BuildPanel::RevealBuildOutput(const BuildPlatformEntry& platform)
{
    std::filesystem::path path = platform.OutputDirectory;
    if (path.empty())
    {
        BuildSettings settings;
        settings.platformName = platform.Name;
        settings.projectRoot = EngineCore::GetInstance().GetWorkspaceRoot();
        settings.outputDirectory = ResolveBuildOutputDirectory(settings.projectRoot, platform.Name);
        Editor::BuildExporterDescriptor exporter;
        path = Editor::BuildExporterRegistry::Get().TryFindForPlatform(platform.Name, exporter) && exporter.OutputDirectory
            ? exporter.OutputDirectory(settings) : settings.outputDirectory;
    }
    std::error_code error;
    if (std::filesystem::is_directory(path, error) && Platform::OpenPath(path))
        return;

    Platform::SetClipboardText(PathToUtf8(path).c_str());
    for (auto parent = path.parent_path(); !parent.empty(); parent = parent.parent_path())
    {
        if (std::filesystem::is_directory(parent, error) && Platform::OpenPath(parent))
        {
            if (m_StatusLabel)
                m_StatusLabel->SetText("Opened the nearest folder. Build output path copied.");
            return;
        }
        if (parent == parent.root_path())
            break;
    }
    if (m_StatusLabel)
        m_StatusLabel->SetText("Build output path copied");
}

void BuildPanel::BrowseOutputDirectory()
{
    const auto& root = EngineCore::GetInstance().GetWorkspaceRoot();
    std::filesystem::path initialPath = root;
    if (m_OutputPathField && !m_OutputPathField->GetValue().empty())
    {
        initialPath = std::filesystem::path(m_OutputPathField->GetValue());
        if (initialPath.is_relative() && !root.empty())
            initialPath = root / initialPath;
    }

    std::error_code ec;
    if (!initialPath.empty() && !std::filesystem::is_directory(initialPath, ec))
    {
        const auto parent = initialPath.parent_path();
        if (!parent.empty() && std::filesystem::is_directory(parent, ec))
            initialPath = parent;
    }

    const std::filesystem::path selected = Platform::SelectFolder(initialPath);
    if (selected.empty())
        return;

    const std::string value = BuildOutputSettingValueForPath(selected, root);
    if (m_OutputPathField)
        m_OutputPathField->SetValueWithoutNotify(value);
    SaveOutputDirectoryForAllPlatforms(value);
}

BuildSettings BuildPanel::GatherBuildSettings(const std::string& platform)
{
    BuildSettings settings;

    auto& engine = EngineCore::GetInstance();
    const auto& wsRoot = engine.GetWorkspaceRoot();

    settings.platformName = platform;
    settings.scenes = Editor::LoadEffectiveBuildScenes(platform);

    settings.applicationIconPath = LoadBuildIconForPlatform(settings.platformName);

    settings.renderPipelinePath = ResolveBuildRenderPipelineForPlatform(settings.platformName);

    settings.outputDirectory = ResolveBuildOutputDirectory(wsRoot, settings.platformName);

    // Project and SDK paths.
    settings.projectRoot = wsRoot;
    settings.editorSDKPath = ApplicationPaths::GetExecutableDirectory() / "SDK";
    settings.runtimeDepsPath = ApplicationPaths::GetExecutableDirectory();

    // Player config derived from project settings.
    GameConfig& cfg = settings.playerConfig;
    cfg.gameName = Editor::LoadBuildStringSetting(Editor::kBuildGameNamePrefKey, Editor::kDefaultBuildGameName);
    cfg.startupScene = settings.scenes.empty() ? "" : settings.scenes[0];
    cfg.renderPipeline = settings.renderPipelinePath;
    cfg.windowWidth = 1920;
    cfg.windowHeight = 1080;
    cfg.windowMode = LoadBuildPlayerWindowMode();
    cfg.vsync = true;
    {
        auto prefs = wsRoot.empty() ? Editor::OpenEditorPreferences() : Editor::OpenProjectSettings(wsRoot);
        std::string err;
        (void)prefs.Load(&err);
        const auto& rootJson = prefs.Json();
        if (rootJson.is_object())
        {
            const auto itRendering = rootJson.find("rendering");
            if (itRendering != rootJson.end() && itRendering->is_object())
            {
                const auto itHdr = itRendering->find("hdr");
                if (itHdr != itRendering->end() && itHdr->is_object())
                {
                    const auto& hdr = *itHdr;
                    if (hdr.contains("enabled") && hdr["enabled"].is_boolean())
                        cfg.hdrEnabled = hdr["enabled"].get<bool>();
                    if (hdr.contains("mode") && hdr["mode"].is_string())
                        cfg.hdrMode = Rendering::HdrOutputModeFromString(hdr["mode"].get<std::string>());
                    if (hdr.contains("swapchainBitDepth"))
                    {
                        if (hdr["swapchainBitDepth"].is_number_integer() && hdr["swapchainBitDepth"].get<int>() == 16)
                            cfg.hdrSwapchainBitDepth = Rendering::HdrSwapchainBitDepth::Float16;
                        else if (hdr["swapchainBitDepth"].is_string())
                        {
                            std::string bitDepth = ToLowerAscii(hdr["swapchainBitDepth"].get<std::string>());
                            bitDepth.erase(std::remove_if(bitDepth.begin(), bitDepth.end(), [](char c) {
                                return c == '-' || c == '_' || c == ' ';
                            }), bitDepth.end());
                            cfg.hdrSwapchainBitDepth = (bitDepth == "16" || bitDepth == "float16" || bitDepth == "fp16" || bitDepth == "rgba16f")
                                                           ? Rendering::HdrSwapchainBitDepth::Float16
                                                           : Rendering::HdrSwapchainBitDepth::Bit10;
                        }
                        else
                            cfg.hdrSwapchainBitDepth = Rendering::HdrSwapchainBitDepth::Bit10;
                    }
                    if (hdr.contains("targetDisplay") && hdr["targetDisplay"].is_number_integer())
                        cfg.hdrTargetDisplay = hdr["targetDisplay"].get<int>();
                    if (hdr.contains("metadata") && hdr["metadata"].is_object())
                    {
                        const auto& metadata = hdr["metadata"];
                        auto readFloat = [&](const char* key, float& outValue) {
                            if (metadata.contains(key) && metadata[key].is_number())
                                outValue = metadata[key].get<float>();
                        };
                        readFloat("maxMasteringLuminance", cfg.hdrStaticMetadata.maxMasteringLuminance);
                        readFloat("minMasteringLuminance", cfg.hdrStaticMetadata.minMasteringLuminance);
                        readFloat("maxContentLightLevel", cfg.hdrStaticMetadata.maxContentLightLevel);
                        readFloat("maxFrameAverageLightLevel", cfg.hdrStaticMetadata.maxFrameAverageLightLevel);
                        readFloat("paperWhiteNits", cfg.hdrStaticMetadata.paperWhiteNits);
                    }
                }
            }
        }
    }

    // The executable owns custom application sources only. Gameplay native
    // sources elsewhere in Assets are built and staged as the user module.
    settings.userCppSources = GameEngine::CollectCustomPlayerSources(engine.GetResolvedAssetRoot());
    std::error_code ec;
    settings.compileScripts = true;

    // Build configuration from settings. The SDK stores libs per-config
    // (SDK/lib/Debug/, SDK/lib/Release/), so the user can choose; an unset
    // project takes the same default the settings UI displays, so the
    // configuration shown is the configuration built.
    {
        std::string configKey = "build.platform." + settings.platformName + ".buildConfig";
        std::string buildConfig;
        auto prefs = wsRoot.empty() ? Editor::OpenEditorPreferences() : Editor::OpenProjectSettings(wsRoot);
        std::string err;
        prefs.Load(&err);
        prefs.TryGetString(configKey, buildConfig);
        if (buildConfig.empty())
            buildConfig = std::string(DefaultPlayerBuildConfig());
        settings.buildConfiguration = buildConfig;
    }

    // Detect cmake generator. Prefer the generator used to build the Editor itself.
    // CMAKE_GENERATOR is baked at configure time via compile definition (if available),
    // otherwise fall back to a reasonable default.
#ifdef _WIN32
    // Try VS 2026 first (18.x), then VS 2022 (17.x). cmake --help shows available generators.
    settings.cmakeGenerator = ""; // empty = let cmake pick the default
#else
    settings.cmakeGenerator = "Ninja";
#endif

    // Engine version for SDK compatibility check.
#ifdef GE_ENGINE_VERSION
    settings.engineVersion = GE_ENGINE_VERSION;
#endif

    // Vcpkg toolchain — look for it relative to the Editor's SDK or project root.
    // The Engine build tree has dependencies/vcpkg/ at repo root.
    auto vcpkgCandidate = wsRoot / "dependencies" / "vcpkg" / "scripts" / "buildsystems" / "vcpkg.cmake";
    if (std::filesystem::exists(vcpkgCandidate, ec))
        settings.vcpkgToolchainFile = vcpkgCandidate;

    // vcpkg installed tree, optional: the Player links against the staged SDK alone,
    // and the runtime DLLs of the editor's own CRT flavor ship from beside the editor.
    // The tree supplies the other flavor's runtime DLLs for a cross-flavor package
    // (refused, naming this key, when absent) and extra Player link inputs.
    // Resolution: the explicit build.vcpkgInstalledDir setting first, then the dev
    // build tree the Editor itself runs from (vcpkg_installed sits at the preset build
    // root above the exe, or one level further up when presets share it). The second
    // probe leaves the staged output on purpose and is DEV-ONLY: the tree is never
    // staged. A packaged Editor with neither leaves this empty.
    {
        std::string vcpkgInstalledSetting;
        auto prefs = wsRoot.empty() ? Editor::OpenEditorPreferences() : Editor::OpenProjectSettings(wsRoot);
        std::string err;
        prefs.Load(&err);
        prefs.TryGetString("build.vcpkgInstalledDir", vcpkgInstalledSetting);
        if (!vcpkgInstalledSetting.empty() && std::filesystem::is_directory(vcpkgInstalledSetting, ec))
        {
            settings.vcpkgInstalledDir = vcpkgInstalledSetting;
        }
        else
        {
            const std::filesystem::path exeDir = ApplicationPaths::GetExecutableDirectory();
            for (const std::filesystem::path& candidate :
                 {exeDir / "../../../../vcpkg_installed", exeDir / "../../../../../vcpkg_installed"})
            {
                if (std::filesystem::is_directory(candidate, ec))
                {
                    settings.vcpkgInstalledDir = std::filesystem::weakly_canonical(candidate, ec);
                    break;
                }
            }
        }
    }

    return settings;
}

void BuildPanel::OnBuildClicked()
{
    if (IsBuilding())
        return;

    std::vector<std::unique_ptr<PlatformBuild>> builds;
    for (const auto& row : m_Platforms)
    {
        if (!row.Enabled)
            continue;
        auto build = std::make_unique<PlatformBuild>();
        build->settings = GatherBuildSettings(row.Name);
        Editor::BuildExporterRegistry::Get().TryFindForPlatform(row.Name, build->exporter);
        build->status.platform = row.Name;
        build->status.outputDirectory = build->exporter.OutputDirectory
            ? build->exporter.OutputDirectory(build->settings) : build->settings.outputDirectory;
        build->status.progress.statusMessage = "Waiting to start...";
        build->pipeline = std::make_unique<BuildPipeline>(EngineCore::GetInstance().GetNativeScriptManager());
        builds.push_back(std::move(build));
    }
    if (builds.empty())
    {
        if (m_StatusLabel)
            m_StatusLabel->SetText("Enable at least one platform to build.");
        return;
    }

    for (auto first = builds.begin(); first != builds.end(); ++first)
    {
        const auto firstPaths = BuildOutputPaths((*first)->settings.outputDirectory);
        for (auto second = std::next(first); second != builds.end(); ++second)
        {
            if (!BuildOutputsOverlap(firstPaths, BuildOutputPaths((*second)->settings.outputDirectory)))
                continue;
            const std::string error = "Choose separate build folders for " +
                BuildPlatformDisplayName((*first)->status.platform) + " and " +
                BuildPlatformDisplayName((*second)->status.platform) + ".";
            (*first)->status.progress.errors.push_back(error);
            (*second)->status.progress.errors.push_back(error);
        }
    }

    // A job can finish its progress record just before returning to the channel.
    for (const auto& build : m_Builds)
        if (build->job.IsValid())
            build->job.Wait();

    if (!m_Builds.empty())
        RefreshBuildRows();

    {
        std::lock_guard<std::mutex> lock(m_ProgressMutex);
        ++m_BuildGeneration;
        m_Builds = std::move(builds);
        m_RunningBuilds = m_Builds.size();
    }
    m_Cancelling = false;
    RefreshBuildRows();

    if (!m_ExportChannel)
        m_ExportChannel = std::make_unique<JobSystem::JobChannel>(
            EngineCore::GetInstance().GetJobSystem(),
            JobSystem::JobChannelDesc{.Name = "Game export", .MaxRunning = static_cast<std::uint32_t>(m_Platforms.size())});

    for (const auto& build : m_Builds)
    {
        bool hasOutputConflict;
        {
            std::lock_guard<std::mutex> lock(m_ProgressMutex);
            hasOutputConflict = !build->status.progress.errors.empty();
        }
        if (hasOutputConflict)
        {
            FinishPlatformBuild(*build, false);
            continue;
        }
        build->job = m_ExportChannel->Submit([this, entry = build.get()] { RunPlatformBuild(*entry); });
        if (!build->job.IsValid())
        {
            {
                std::lock_guard<std::mutex> lock(m_ProgressMutex);
                build->status.progress.errors.push_back("The build job could not start.");
            }
            FinishPlatformBuild(*build, false);
        }
    }
    if (RefreshBuildRows())
        ScheduleBuildTimerTick();
}

void BuildPanel::RunPlatformBuild(PlatformBuild& build)
{
    {
        std::lock_guard<std::mutex> lock(m_ProgressMutex);
        build.started = std::chrono::steady_clock::now();
    }

    bool succeeded = false;
    try
    {
        if (build.settings.scenes.empty())
        {
            std::lock_guard<std::mutex> lock(m_ProgressMutex);
            build.status.progress.statusMessage = DescribeMissingBuildScene(build.status.platform);
            build.status.progress.errors.push_back(build.status.progress.statusMessage);
        }
        else if (!build.pipeline->IsCancelled())
        {
            Logger::Log::Info("Build: Starting build for platform '{}' ({} scene(s))",
                              build.status.platform, build.settings.scenes.size());
            const auto reportProgress = [this, &build](const BuildProgress& progress) {
                std::lock_guard<std::mutex> lock(m_ProgressMutex);
                build.status.progress = progress;
            };
            succeeded = build.exporter.Run
                ? build.exporter.Run(build.settings, *build.pipeline, reportProgress)
                : build.pipeline->Execute(build.settings, reportProgress);
        }
    }
    catch (const std::exception& error)
    {
        std::lock_guard<std::mutex> lock(m_ProgressMutex);
        build.status.progress.errors.push_back(error.what());
    }
    catch (...)
    {
        std::lock_guard<std::mutex> lock(m_ProgressMutex);
        build.status.progress.errors.push_back("Unexpected build error.");
    }
    FinishPlatformBuild(build, succeeded);
}

void BuildPanel::FinishPlatformBuild(PlatformBuild& build, bool succeeded)
{
    BuildProgress result;
    {
        std::lock_guard<std::mutex> lock(m_ProgressMutex);
        BuildProgress& progress = build.status.progress;
        progress.cancelled |= build.pipeline->IsCancelled();
        succeeded &= !progress.cancelled;
        if (succeeded)
        {
            progress.progress = 1.0f;
            if (progress.currentStage != BuildProgress::Stage::Complete)
                progress.statusMessage = "Build complete!";
        }
        else if (progress.cancelled)
            progress.statusMessage = "Build cancelled.";
        else if (progress.currentStage != BuildProgress::Stage::Failed)
            progress.statusMessage = progress.errors.empty() ? "Build failed." : progress.errors.back();
        progress.currentStage = succeeded ? BuildProgress::Stage::Complete : BuildProgress::Stage::Failed;
        build.finished = std::chrono::steady_clock::now();
        build.status.succeeded = succeeded;
        build.status.running = false;
        --m_RunningBuilds;
        result = progress;
    }

    for (const auto& warning : result.warnings)
        Logger::Log::Warning("Build [{}]: {}", build.status.platform, warning);
    for (const auto& error : result.errors)
        Logger::Log::Error("Build [{}]: {}", build.status.platform, error);
    if (succeeded || result.cancelled)
        Logger::Log::Info("Build [{}]: {}", build.status.platform, result.statusMessage);
    else
        Logger::Log::Error("Build [{}]: {}", build.status.platform, result.statusMessage);
}

bool BuildPanel::IsBuilding()
{
    std::lock_guard<std::mutex> lock(m_ProgressMutex);
    return m_RunningBuilds != 0;
}

BuildPanel::StatusSnapshot BuildPanel::GetBuildStatus()
{
    std::lock_guard<std::mutex> lock(m_ProgressMutex);
    StatusSnapshot status;
    status.generation = m_BuildGeneration;
    status.running = m_RunningBuilds != 0;
    status.succeeded = !status.running && !m_Builds.empty();
    for (const auto& build : m_Builds)
    {
        status.platforms.push_back(build->status);
        status.succeeded &= build->status.succeeded;
    }
    if (status.platforms.size() == 1)
    {
        status.progress = status.platforms.front().progress;
        status.outputDirectory = status.platforms.front().outputDirectory;
    }
    else if (!status.platforms.empty())
    {
        for (const auto& platform : status.platforms)
        {
            status.progress.progress += platform.progress.progress;
            status.progress.cancelled |= platform.progress.cancelled;
            for (const auto& error : platform.progress.errors)
                status.progress.errors.push_back(platform.platform + ": " + error);
            for (const auto& warning : platform.progress.warnings)
                status.progress.warnings.push_back(platform.platform + ": " + warning);
        }
        status.progress.progress /= static_cast<float>(status.platforms.size());
        if (status.running)
            status.progress.statusMessage = std::to_string(m_RunningBuilds) + " of " +
                                            std::to_string(status.platforms.size()) + " builds running...";
        else if (status.succeeded)
            status.progress.statusMessage = "All builds complete!";
        else if (status.progress.cancelled)
            status.progress.statusMessage = "Builds cancelled.";
        else
            status.progress.statusMessage = "Some builds failed. See platform progress for details.";
    }
    return status;
}

bool BuildPanel::RefreshBuildRows()
{
    const StatusSnapshot status = GetBuildStatus();
    {
        std::lock_guard<std::mutex> lock(m_ProgressMutex);
        const auto now = std::chrono::steady_clock::now();
        for (const auto& build : m_Builds)
        {
            const PlatformStatus& platform = build->status;
            const auto row = std::find_if(m_Platforms.begin(), m_Platforms.end(),
                [&platform](const BuildPlatformEntry& entry) { return entry.Name == platform.platform; });
            if (row == m_Platforms.end())
                continue;
            row->Progress = platform.progress.progress;
            row->BuildMessage = platform.progress.statusMessage;
            row->Completed = platform.succeeded;
            row->BuildFailed = !platform.running && !platform.succeeded && !platform.progress.cancelled;
            row->OutputDirectory = platform.running ? platform.outputDirectory : std::filesystem::path{};
            row->BuildElapsedSeconds = build->started == std::chrono::steady_clock::time_point{}
                ? 0.0 : std::chrono::duration<double>((platform.running ? now : build->finished) - build->started).count();
        }
    }
    // Keep the row buttons alive while the exporter updates their indicators.
    if (!m_RebuildRowsPosted && m_RowIndicators.size() == m_Platforms.size())
    {
        for (size_t rowIndex = 0; rowIndex < m_Platforms.size(); ++rowIndex)
        {
            const BuildPlatformEntry& entry = m_Platforms[rowIndex];
            const RowIndicators& indicators = m_RowIndicators[rowIndex];
            indicators.Progress->SetValueWithoutNotify(entry.Progress);
            indicators.Progress->SetTooltip(entry.BuildMessage);
            if (entry.Completed)
                indicators.Completed->AddClass("enabled");
            else
                indicators.Completed->RemoveClass("enabled");
            if (entry.BuildFailed)
                indicators.Completed->AddClass("build-panel-build-failed");
            else
                indicators.Completed->RemoveClass("build-panel-build-failed");
            indicators.Time->SetText(FormatBuildDuration(entry.BuildElapsedSeconds));
        }
    }
    UpdateBuildButtonState();
    if (m_StatusLabel)
        m_StatusLabel->SetText(m_Cancelling && status.running ? "Cancelling builds..." : status.progress.statusMessage);
    return status.running;
}

void BuildPanel::ScheduleBuildTimerTick()
{
    if (m_BuildTimerTickScheduled)
        return;

    UIManager* owner = GetOwnerManager();
    if (Scheduler::IScheduler* scheduler = owner ? owner->GetScheduler() : nullptr)
    {
        m_BuildTimerTickScheduled = true;
        // The task lives in the manager's scheduler, so it cannot outlive the manager; the
        // weak reference covers the panel being destroyed first.
        scheduler->ScheduleAfter(std::chrono::milliseconds(200), [panel = MakeWeakRef(this)]() {
            if (BuildPanel* live = panel.Get())
                live->RunBuildTimerTick();
        });
        return;
    }

    m_BuildTimerTickScheduled = true;
    PostSafeAction([this]() { RunBuildTimerTick(); });
}

void BuildPanel::RunBuildTimerTick()
{
    m_BuildTimerTickScheduled = false;
    if (RefreshBuildRows())
        ScheduleBuildTimerTick();
}

void BuildPanel::TriggerBuild()
{
    PostAction([this]() { OnBuildClicked(); });
}

void BuildPanel::TriggerBuildImmediate()
{
    OnBuildClicked();
}

bool BuildPanel::SetOnlyEnabledPlatform(const std::string& platformName)
{
    const std::string requested = ToLowerAscii(platformName);
    // An exporter that answers to several spellings makes them select the same
    // row ("steam deck" enables the stored "Steam" target).
    Editor::BuildExporterDescriptor requestedExporter;
    const bool hasRequestedExporter =
        Editor::BuildExporterRegistry::Get().TryFindForPlatform(platformName, requestedExporter);
    bool found = false;
    for (auto& platform : m_Platforms)
    {
        const bool match = ToLowerAscii(platform.Name) == requested ||
                           (hasRequestedExporter && requestedExporter.HandlesPlatform(platform.Name));
        platform.Enabled = match;
        if (match)
            found = true;
    }

    if (found)
    {
        RebuildRows();
        UpdateBuildButtonState();
        ShowEnabledPlatformRequirements();
    }
    return found;
}

void BuildPanel::OnCancelClicked()
{
    if (!IsBuilding())
        return;

    m_Cancelling = true;
    for (const auto& build : m_Builds)
        build->pipeline->RequestCancel();
    if (m_StatusLabel)
        m_StatusLabel->SetText("Cancelling builds...");
}

void BuildPanel::UpdateBuildButtonState()
{
    if (!m_BuildButton)
        return;
    if (IsBuilding())
        m_BuildButton->SetText("Cancel");
    else
        m_BuildButton->SetText("Build");
}

namespace
{
constexpr const char* kBuildPlayerWindowModePrefKey = "build.player.windowMode";

Editor::SettingsStore OpenBuildPlayerSettingsStore()
{
    const auto& root = EngineCore::GetInstance().GetWorkspaceRoot();
    if (!root.empty())
        return Editor::OpenProjectSettings(root);
    return Editor::OpenEditorPreferences();
}
} // namespace

WindowMode LoadBuildPlayerWindowMode()
{
    std::string storedMode;
    auto prefs = OpenBuildPlayerSettingsStore();
    std::string err;
    prefs.Load(&err);
    if (!prefs.TryGetString(kBuildPlayerWindowModePrefKey, storedMode) || storedMode.empty())
        return WindowMode::Windowed;

    WindowMode parsed = WindowMode::Windowed;
    if (TryParseWindowMode(storedMode, parsed))
        return parsed;
    return WindowMode::Windowed;
}

void SaveBuildPlayerWindowMode(WindowMode mode)
{
    auto prefs = OpenBuildPlayerSettingsStore();
    std::string err;
    prefs.Load(&err);
    prefs.SetString(kBuildPlayerWindowModePrefKey, WindowModeToString(mode));
    prefs.Save(&err);
}

} // namespace GameEngine
