#include "GodotImportModal.h"

#include "GodotProjectParser.h"
#include "GodotSceneConverter.h"

#include "Assets/AssetManager.h"
#include "Core/Engine.h"
#include "Input/KeyCodes.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "Logger/Logger.h"
#include "Platform/Shell.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"
#include "UI/Assets/UILayoutAsset.h"
#include "UI/Assets/UIStyleAsset.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Checkbox.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ProgressBar.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/TextField.h"
#include "UI/UIEvents.h"
#include "UI/UIManager.h"

#include <chrono>
#include <future>
#include <sstream>
#include <system_error>
#include <thread>
#include <utility>

namespace GameEngine::GodotImport
{
namespace
{

constexpr const char* kHiddenClass = "godot-import-hidden";

void SetHidden(UIElement* element, bool hidden)
{
    if (!element)
        return;
    if (hidden)
        element->AddClass(kHiddenClass);
    else
        element->RemoveClass(kHiddenClass);
}

void RunBackgroundWork(std::function<void()> task)
{
    if (JobSystem::WorkStealingThreadPool* pool = EngineCore::GetInstance().FindJobSystem())
    {
        pool->EnqueueWork(std::move(task), JobSystem::JobPriority::Background);
        return;
    }
    std::thread(std::move(task)).detach();
}

std::string MakeTimestampId()
{
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
    return "import-" + std::to_string(ms);
}

std::string RelativeToAssets(const std::filesystem::path& assetsRoot, const std::filesystem::path& destDir)
{
    std::error_code ec;
    const std::filesystem::path absAssets = std::filesystem::absolute(assetsRoot, ec).lexically_normal();
    const std::filesystem::path absDest = std::filesystem::absolute(destDir, ec).lexically_normal();
    const std::filesystem::path rel = std::filesystem::relative(absDest, absAssets, ec);
    if (ec || rel.empty() || rel.string().starts_with(".."))
        return "GodotImport";
    return rel.generic_string();
}

} // namespace

GodotImportModal::GodotImportModal()
{
    AddClass("modal-overlay");
    SetOverlayLayer(OverlayLayer::BlockingDialog);
    RequestSubtreeStyleAssetPath(kStyleAssetPath, kAssetSourceAlias);
}

GodotImportModal::~GodotImportModal()
{
    CleanupStage();
}

void GodotImportModal::SetProjectContext(std::filesystem::path assetsRoot,
                                         std::filesystem::path cacheRoot)
{
    m_AssetsRoot = std::move(assetsRoot);
    m_CacheRoot = std::move(cacheRoot);
}

void GodotImportModal::SetOnOpenScene(std::function<void(const std::filesystem::path&)> cb)
{
    m_OnOpenScene = std::move(cb);
}

void GodotImportModal::SetOnAssetsChanged(std::function<void(const std::vector<std::filesystem::path>&)> cb)
{
    m_OnAssetsChanged = std::move(cb);
}

bool GodotImportModal::EnsureLayoutBound()
{
    if (m_LayoutBound)
        return true;

    UIManager* ui = GetOwnerManager();
    if (!ui || !EngineCore::GetInstance().IsInitialized())
        return false;

    auto& am = EngineCore::GetInstance().GetAssetManager();
    const GUID layoutGuid = am.ResolveAssetGuid(kLayoutAssetPath, kAssetSourceAlias);
    if (layoutGuid.IsNull())
    {
        Logger::Log::Error("GodotImport: layout asset '{}' did not resolve from source '{}'",
                           kLayoutAssetPath, kAssetSourceAlias);
        return false;
    }

    auto layoutAsset = am.GetAsset(layoutGuid);
    if (!layoutAsset)
    {
        auto loadFuture = std::make_shared<std::promise<bool>>();
        auto fut = loadFuture->get_future();
        auto handle = am.LoadAsset(
            layoutGuid,
            [loadFuture](Result<SharedPtr<Asset>, AssetError> r) {
                loadFuture->set_value(r.IsOk() && r.Value() && r.Value()->GetType() == AssetType::UILayout);
            },
            AssetLoadPriority::High);
        if (!fut.get())
        {
            Logger::Log::Error("GodotImport: failed to load layout asset '{}'", kLayoutAssetPath);
            return false;
        }
        layoutAsset = am.GetAsset(layoutGuid);
    }

    if (!layoutAsset || layoutAsset->GetType() != AssetType::UILayout)
        return false;

    if (!ui->BindLayoutToSubtreeChildrenFromAsset(this, *static_cast<UILayoutAsset*>(layoutAsset.get())))
    {
        Logger::Log::Error("GodotImport: failed to bind layout '{}'", kLayoutAssetPath);
        return false;
    }

    m_LayoutBound = true;
    WireControls();
    return true;
}

void GodotImportModal::WireControls()
{
    m_ConfigSection = FindById("godot-import-config-section"_sid);
    m_BusySection = FindById("godot-import-busy-section"_sid);
    m_CompleteSection = FindById("godot-import-complete-section"_sid);
    m_ErrorSection = FindById("godot-import-error-section"_sid);
    m_SourceField = dynamic_cast<TextField*>(FindById("godot-import-source-field"_sid));
    m_ScenesHeaderLabel = dynamic_cast<Label*>(FindById("godot-import-scenes-header"_sid));
    m_ScenesScroll = dynamic_cast<ScrollView*>(FindById("godot-import-scenes-scroll"_sid));
    m_ScenesList = FindById("godot-import-scenes-list"_sid);
    m_DestField = dynamic_cast<TextField*>(FindById("godot-import-dest-field"_sid));
    m_CollidersCheckbox = dynamic_cast<Checkbox*>(FindById("godot-import-colliders-checkbox"_sid));
    m_WarningLabel = dynamic_cast<Label*>(FindById("godot-import-warning-label"_sid));
    m_PhaseLabel = dynamic_cast<Label*>(FindById("godot-import-phase-label"_sid));
    m_ProgressBar = dynamic_cast<ProgressBar*>(FindById("godot-import-progress-bar"_sid));
    m_SummaryLabel = dynamic_cast<Label*>(FindById("godot-import-summary-label"_sid));
    m_OpenRow = FindById("godot-import-open-row"_sid);
    m_ErrorLabel = dynamic_cast<Label*>(FindById("godot-import-error-label"_sid));

    if (m_SourceField)
    {
        m_SourceField->SetOnCommit([this]() {
            if (!m_SourceField)
                return;
            const std::string v = m_SourceField->GetValue();
            if (!v.empty())
                StartScan(PathFromUtf8(v));
        });
    }

    if (auto* btn = FindById("godot-import-browse-source"_sid))
        btn->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { OnBrowseSource(); });
    if (auto* btn = FindById("godot-import-browse-dest"_sid))
        btn->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { OnBrowseDestination(); });
    if (auto* btn = FindById("godot-import-cancel"_sid))
        btn->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { OnCancelClicked(); });
    if (auto* btn = FindById("godot-import-run"_sid))
        btn->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { OnImportClicked(); });
    if (auto* btn = FindById("godot-import-complete-dismiss"_sid))
        btn->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { Hide(); });
    if (auto* btn = FindById("godot-import-error-dismiss"_sid))
        btn->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { Hide(); });

    if (UIElement* backdrop = FindById("godot-import-backdrop"_sid))
    {
        backdrop->RegisterEventHandler(kEventKeyDown, [this](UIEvent& e) {
            if (!m_Visible)
                return;
            if (e.Key == Input::kKeyCode_Escape && !m_Busy.load())
            {
                e.Handled = true;
                OnCancelClicked();
            }
        });
    }
}

void GodotImportModal::ShowSection(ModalState state)
{
    SetHidden(m_ConfigSection, state != ModalState::Config);
    SetHidden(m_BusySection, state != ModalState::Busy);
    SetHidden(m_CompleteSection, state != ModalState::Complete);
    SetHidden(m_ErrorSection, state != ModalState::Error);
}

void GodotImportModal::SetWarning(const std::string& message)
{
    if (!m_WarningLabel)
        return;
    m_WarningLabel->SetText(message);
    SetHidden(m_WarningLabel, message.empty());
}

void GodotImportModal::SetError(const std::string& message)
{
    if (m_ErrorLabel)
        m_ErrorLabel->SetText(message);
    ShowSection(ModalState::Error);
}

void GodotImportModal::Show(const std::filesystem::path& initialSource)
{
    if (m_Busy.load())
        return;
    if (!EnsureLayoutBound())
        return;

    m_Visible = true;
    AddClass("visible");

    m_SourcePath = initialSource;
    m_SceneRows.clear();
    if (m_ScenesList)
        m_ScenesList->RemoveAllChildren();
    if (m_ScenesScroll)
        m_ScenesScroll->SetScrollY(0.0f);
    if (m_SourceField)
        m_SourceField->SetValue(initialSource.empty() ? "" : PathToUtf8(initialSource));
    if (m_DestField)
        m_DestField->SetValue(PathToUtf8(m_AssetsRoot / "GodotImport"));
    if (m_ScenesHeaderLabel)
        m_ScenesHeaderLabel->SetText("Scenes in project");
    SetWarning("");
    ShowSection(ModalState::Config);

    if (!initialSource.empty())
        StartScan(initialSource);
}

void GodotImportModal::Hide()
{
    m_Visible = false;
    RemoveClass("visible");
}

void GodotImportModal::OnCancelClicked()
{
    if (m_Busy.load())
        return;
    Hide();
}

void GodotImportModal::OnBrowseSource()
{
    const std::filesystem::path picked = Platform::SelectFile(
        m_SourcePath, "Godot Project or Scene", "*.tscn;project.godot");
    if (picked.empty())
        return;
    m_SourcePath = picked;
    if (m_SourceField)
        m_SourceField->SetValue(PathToUtf8(picked));
    StartScan(picked);
}

void GodotImportModal::OnBrowseDestination()
{
    const std::filesystem::path current =
        m_DestField && !m_DestField->GetValue().empty()
            ? PathFromUtf8(m_DestField->GetValue())
            : (m_AssetsRoot / "GodotImport");
    const std::filesystem::path picked = Platform::SelectFolder(current);
    if (picked.empty())
        return;
    if (m_DestField)
        m_DestField->SetValue(PathToUtf8(picked));
}

void GodotImportModal::StartScan(const std::filesystem::path& sourcePath)
{
    if (m_Busy.exchange(true))
        return;

    SetWarning("");
    if (m_ScenesHeaderLabel)
        m_ScenesHeaderLabel->SetText("Scanning project...");
    if (m_ScenesList)
        m_ScenesList->RemoveAllChildren();
    m_SceneRows.clear();

    auto post = GetPostHandle();
    RunBackgroundWork([this, post, sourcePath]() {
        GodotProjectInfo info;
        std::string err;
        const bool ok = ParseGodotProject(sourcePath, info, &err);
        post.Post([this, ok, info = std::move(info), err = std::move(err), sourcePath]() mutable {
            m_Busy.store(false);
            if (!ok)
            {
                if (m_ScenesHeaderLabel)
                    m_ScenesHeaderLabel->SetText("Scenes in project");
                SetWarning(err.empty() ? "Failed to scan Godot project." : err);
                return;
            }
            {
                std::lock_guard lock(m_Mutex);
                m_ProjectInfo = info;
            }
            PopulateSceneList(info, sourcePath);
        });
    });
}

void GodotImportModal::PopulateSceneList(const GodotProjectInfo& info, const std::filesystem::path& preferredScene)
{
    if (!m_ScenesList)
        return;
    m_ScenesList->RemoveAllChildren();
    m_SceneRows.clear();

    const bool selectSingle = ToLowerAscii(preferredScene.extension().string()) == ".tscn";
    const std::filesystem::path mainScenePath =
        !info.MainSceneResPath.empty() ? ResolveGodotResourcePath(info, info.MainSceneResPath) : std::filesystem::path{};

    for (const std::filesystem::path& scenePath : info.SceneFiles)
    {
        auto row = std::make_unique<Checkbox>();
        std::error_code ec;
        const std::filesystem::path rel = std::filesystem::relative(scenePath, info.ProjectRoot, ec);
        row->SetText(ec || rel.empty() ? scenePath.filename().string() : rel.generic_string());
        const bool isPreferred = selectSingle && scenePath.lexically_normal() == preferredScene.lexically_normal();
        const bool isMain = !selectSingle && !mainScenePath.empty() &&
                            scenePath.lexically_normal() == mainScenePath.lexically_normal();
        row->SetValue(isPreferred || isMain || (!selectSingle && mainScenePath.empty()));
        m_SceneRows.push_back(SceneRow{row.get(), scenePath});
        m_ScenesList->AddChild(std::move(row));
    }

    if (m_ScenesHeaderLabel)
    {
        m_ScenesHeaderLabel->SetText(info.Name + " (" + std::to_string(info.SceneFiles.size()) + " scenes)");
    }
    if (m_DestField && !info.Name.empty())
    {
        std::string safeName = info.Name;
        for (char& ch : safeName)
        {
            if (ch == ' ' || ch == '/' || ch == '\\' || ch == ':')
                ch = '_';
        }
        m_DestField->SetValue(PathToUtf8(m_AssetsRoot / "GodotImport" / safeName));
    }
    if (info.SceneFiles.empty())
        SetWarning("No .tscn scene files found under the selected path.");
}

void GodotImportModal::OnImportClicked()
{
    std::vector<std::filesystem::path> selected;
    for (const SceneRow& row : m_SceneRows)
    {
        if (row.Box && row.Box->GetValue())
            selected.push_back(row.Path);
    }
    if (selected.empty())
    {
        SetWarning("Select at least one .tscn scene to import.");
        return;
    }

    const std::filesystem::path destDir =
        m_DestField && !m_DestField->GetValue().empty()
            ? PathFromUtf8(m_DestField->GetValue())
            : (m_AssetsRoot / "GodotImport");
    const bool importColliders = m_CollidersCheckbox ? m_CollidersCheckbox->GetValue() : true;
    StartImport(std::move(selected), destDir, importColliders);
}

void GodotImportModal::StartImport(std::vector<std::filesystem::path> selectedScenes,
                                   std::filesystem::path destDir,
                                   bool importColliders)
{
    if (m_Busy.exchange(true))
        return;

    GodotProjectInfo projectCopy;
    {
        std::lock_guard lock(m_Mutex);
        projectCopy = m_ProjectInfo;
    }

    m_StageDir = m_CacheRoot / "GodotImport" / MakeTimestampId();
    m_StageAssetsDir = m_StageDir / "Assets";
    const std::string relDest = RelativeToAssets(m_AssetsRoot, destDir);

    if (m_PhaseLabel)
        m_PhaseLabel->SetText("Converting Godot scenes...");
    if (m_ProgressBar)
        m_ProgressBar->SetValue(0.0f);
    ShowSection(ModalState::Busy);
    m_RegistrationPending.store(true);

    auto post = GetPostHandle();
    const std::filesystem::path stageAssets = m_StageAssetsDir;
    const std::filesystem::path assetsRoot = m_AssetsRoot;
    auto onAssetsChanged = m_OnAssetsChanged;

    RunBackgroundWork([this, post, projectCopy, selectedScenes = std::move(selectedScenes),
                       stageAssets, assetsRoot, relDest, importColliders, onAssetsChanged]() {
        GodotImportOptions opts;
        opts.StageAssetsRoot = stageAssets;
        opts.RelativeDestination = relDest;
        opts.ImportColliders = importColliders;

        GodotImportReport report;
        const bool ok = ConvertGodotScenes(
            projectCopy, selectedScenes, opts, report,
            [this, post](const GodotConvertProgress& p) {
                const float frac = p.Total > 0
                                       ? static_cast<float>(p.Completed) / static_cast<float>(p.Total)
                                       : 0.0f;
                post.Post([this, phase = p.Phase, frac]() {
                    if (m_PhaseLabel)
                        m_PhaseLabel->SetText(phase);
                    if (m_ProgressBar)
                        m_ProgressBar->SetValue(frac);
                });
            });

        if (!ok)
        {
            const std::string err = report.Errors.empty() ? "Godot import failed." : report.Errors.front();
            post.Post([this, err]() {
                CleanupStage();
                m_RegistrationPending.store(false);
                m_Busy.store(false);
                SetError(err);
            });
            return;
        }

        // Move staged outputs into the project's Assets/ directory.
        std::vector<std::filesystem::path> movedFiles;
        movedFiles.reserve(report.EmittedFiles.size());
        std::error_code ec;
        for (const std::filesystem::path& stagedFile : report.EmittedFiles)
        {
            const std::filesystem::path rel = std::filesystem::relative(stagedFile, stageAssets, ec);
            if (ec || rel.empty())
                continue;
            const std::filesystem::path target = assetsRoot / rel;
            std::filesystem::create_directories(target.parent_path(), ec);
            std::filesystem::copy_file(stagedFile, target,
                                       std::filesystem::copy_options::overwrite_existing, ec);
            if (!ec)
                movedFiles.push_back(target);
        }

        std::vector<std::filesystem::path> finalScenes;
        finalScenes.reserve(report.Scenes.size());
        for (const GodotSceneImportResult& sc : report.Scenes)
            finalScenes.push_back(assetsRoot / PathFromUtf8(sc.RelativeScenePath));

        if (onAssetsChanged && !movedFiles.empty())
            onAssetsChanged(movedFiles);

        post.Post([this, report = std::move(report), finalScenes = std::move(finalScenes)]() mutable {
            CleanupStage();
            {
                std::lock_guard lock(m_Mutex);
                m_LastReport = std::move(report);
                m_FinalScenePaths = std::move(finalScenes);
            }
            m_RegistrationPending.store(false);
            m_Busy.store(false);

            size_t totalEntities = 0;
            size_t totalSubScenes = 0;
            size_t totalColliders = 0;
            std::ostringstream ss;
            {
                std::lock_guard lock(m_Mutex);
                for (const GodotSceneImportResult& s : m_LastReport.Scenes)
                {
                    totalEntities += s.EntityCount;
                    totalSubScenes += s.SubScenesExpanded;
                    totalColliders += s.ColliderEntities;
                }
                ss << "Imported " << m_LastReport.Scenes.size() << " scene(s): "
                   << totalEntities << " entities, "
                   << totalSubScenes << " sub-scene instance(s), "
                   << m_LastReport.ModelsEmitted << " model(s), "
                   << m_LastReport.MaterialsEmitted << " material(s), "
                   << m_LastReport.TexturesEmitted << " texture(s), "
                   << totalColliders << " collider(s).";
                if (!m_LastReport.Warnings.empty())
                    ss << "\nWarnings: " << m_LastReport.Warnings.size() << " (see Log for details).";
                for (const std::string& w : m_LastReport.Warnings)
                    Logger::Log::Warning("GodotImport: {}", w);
            }
            if (m_SummaryLabel)
                m_SummaryLabel->SetText(ss.str());
            RefreshOpenSceneButtons();
            ShowSection(ModalState::Complete);
        });
    });
}

void GodotImportModal::RefreshOpenSceneButtons()
{
    if (!m_OpenRow)
        return;
    m_OpenRow->RemoveAllChildren();

    if (m_RegistrationPending.load())
    {
        auto note = std::make_unique<Label>();
        note->SetText("Registering imported assets...");
        m_OpenRow->AddChild(std::move(note));
        return;
    }

    std::vector<std::filesystem::path> scenes;
    {
        std::lock_guard lock(m_Mutex);
        scenes = m_FinalScenePaths;
    }
    for (const std::filesystem::path& scenePath : scenes)
    {
        auto btn = std::make_unique<Button>();
        btn->SetText("Open " + scenePath.filename().string());
        btn->AddClass("secondary");
        btn->RegisterEventHandler(kEventButtonClick, [this, scenePath](UIEvent&) {
            if (m_OnOpenScene)
                m_OnOpenScene(scenePath);
            Hide();
        });
        m_OpenRow->AddChild(std::move(btn));
    }
}

void GodotImportModal::CleanupStage()
{
    if (m_StageDir.empty())
        return;
    std::error_code ec;
    std::filesystem::remove_all(m_StageDir, ec);
    m_StageDir.clear();
    m_StageAssetsDir.clear();
}

} // namespace GameEngine::GodotImport
