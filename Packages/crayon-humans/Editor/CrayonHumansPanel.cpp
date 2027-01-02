#include "CrayonHumansPanel.h"

#include "Assets/AssetManager.h"
#include "Components/HierarchyQueries.h"
#include "Core/Engine.h"
#include "CrayonCharacterPreset.h"
#include "CrayonHumansDemoRig.h"
#include "CrayonHumansGizmo.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Editor/Registries/EditorSceneCommands.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Types/StringUtils.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/SearchFieldWithFilter.h"
#include "UI/Controls/TextField.h"
#include "UndoRedo/IEditorCommand.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace GameEngine::CrayonHumans
{
namespace
{

using Comp = Components::CrayonCharacter;
using History = Editor::UndoRedoService;
using Snapshot = History::SnapshotTarget::Snapshot;

void MountScrollContent(ScrollView* scroll, UIElement* content)
{
    if (!scroll)
        return;
    scroll->AddClass("inspector-scrollview");
    if (content && content->GetParent() == scroll)
    {
        if (auto owned = scroll->TakeChild(content))
            scroll->AddContent(std::move(owned));
    }
}

void SetClassEnabled(UIElement* element, const char* className, bool enabled)
{
    if (!element)
        return;
    if (enabled)
        element->AddClass(className);
    else
        element->RemoveClass(className);
}

int ParseIntSafe(const std::string& val, int fallback = 0)
{
    try
    {
        return std::stoi(val);
    }
    catch (...)
    {
        return fallback;
    }
}

std::string MakeExportSlug(std::string_view text)
{
    std::string out;
    out.reserve(text.size());
    for (unsigned char ch : text)
    {
        if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9'))
            out.push_back(static_cast<char>(ch));
        else if (ch >= 'A' && ch <= 'Z')
            out.push_back(static_cast<char>(ch - 'A' + 'a'));
        else if (ch == ' ' || ch == '_' || ch == '-')
        {
            if (!out.empty() && out.back() != '_')
                out.push_back('_');
        }
    }
    return out.empty() ? std::string("crayon_character") : out;
}

struct PanelEditTarget
{
    ECS::World* World = nullptr;
    ECS::EntityHandle Entity{};

    static bool Capture(const PanelEditTarget& t, Snapshot& bytes)
    {
        if (!t.World || !t.Entity.IsValid() || !t.World->IsValid(t.Entity))
            return false;
        const Comp* c = t.World->GetComponent<Comp>(t.Entity);
        if (!c)
            return false;
        bytes.resize(sizeof(Comp));
        std::memcpy(bytes.data(), c, sizeof(Comp));
        return true;
    }

    static bool Restore(const PanelEditTarget& t, const Snapshot& bytes)
    {
        if (!t.World || !t.Entity.IsValid() || !t.World->IsValid(t.Entity) || bytes.size() != sizeof(Comp))
            return false;
        Comp restored{};
        std::memcpy(&restored, bytes.data(), sizeof(Comp));
        t.World->AddComponentImmediate(t.Entity, restored);
        return true;
    }

    static void Notify(const PanelEditTarget&, Editor::EditChangeKind) {}
};

} // namespace

struct CrayonHumansPanel::SpawnCommand final : public Editor::IEditorCommand
{
    std::weak_ptr<bool> Alive;
    CrayonHumansPanel* Panel = nullptr;
    Comp InitialState{};
    ECS::EntityHandle Spawned{};

    const char* GetName() const override { return "Spawn Crayon Character"; }
    std::string GetDescription() const override { return "Spawn Crayon Character"; }

    void Do() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        if (!world)
            return;
        const CrayonDemoSpawnReport report = SpawnCrayonDemoEntity(*world, {}, InitialState);
        Spawned = report.RootEntity;
        if (Alive.lock() && Panel)
        {
            Panel->m_SpawnedRoot = Spawned;
            Panel->SetStatus(report.Message);
            Panel->UpdateFramingButtonStates();
            Panel->ScheduleRebuildControls();
        }
    }

    void Undo() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        if (world && Spawned.IsValid() && world->IsValid(Spawned))
        {
            Components::DestroySubtree(*world, Spawned);
            Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
        }
        Spawned = {};
        if (Alive.lock() && Panel)
        {
            Panel->m_SpawnedRoot = {};
            Panel->SetStatus("Removed stylized character.");
            Panel->ScheduleRebuildControls();
        }
    }
};

struct CrayonHumansPanel::ClearCommand final : public Editor::IEditorCommand
{
    std::weak_ptr<bool> Alive;
    CrayonHumansPanel* Panel = nullptr;
    ECS::EntityHandle Target{};
    Comp SavedState{};

    const char* GetName() const override { return "Clear Crayon Character"; }
    std::string GetDescription() const override { return "Clear Crayon Character"; }

    void Do() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        if (world && Target.IsValid() && world->IsValid(Target))
        {
            if (const Comp* c = world->GetComponent<Comp>(Target))
                SavedState = *c;
            Components::DestroySubtree(*world, Target);
            Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
        }
        Target = {};
        if (Alive.lock() && Panel)
        {
            Panel->m_SpawnedRoot = {};
            Panel->SetStatus("Cleared stylized character.");
        }
    }

    void Undo() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        if (!world)
            return;
        const CrayonDemoSpawnReport report = SpawnCrayonDemoEntity(*world, {}, SavedState);
        Target = report.RootEntity;
        if (Alive.lock() && Panel)
        {
            Panel->m_SpawnedRoot = Target;
            Panel->SetStatus("Restored stylized character.");
        }
    }
};

CrayonHumansPanel::CrayonHumansPanel()
    : AssetBoundDockPanel("Crayon Humans", kAssetSourceAlias, kLayoutAssetPath, kStyleAssetPath),
      m_Alive(std::make_shared<bool>(true))
{
    const auto presets = GetBuiltInCrayonPresets();
    const auto& initialPreset = presets[std::min<std::size_t>(m_Draft.ArchetypeIndex, presets.size() - 1u)];
    m_Attribution.Title = initialPreset.DisplayName;
    m_Attribution.Author = "Lucia Studio";
    m_Attribution.License = "CC BY 4.0";
    m_Attribution.SourceUrl = "https://creativecommons.org/licenses/by/4.0/";
    m_Attribution.Notes = "Made with Crayon Humans.";
    m_Attribution.Modified = true;
}

CrayonHumansPanel::~CrayonHumansPanel()
{
    if (m_Alive)
        *m_Alive = false;
}

void CrayonHumansPanel::OnLayoutBound()
{
    MountScrollContent(FindById<ScrollView>("CrayonScroll"_sid).Get(),
                       FindById<UIElement>("CrayonControlsHost"_sid).Get());

    if (auto* btn = FindById<Button>("CrayonSpawnButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { SpawnCharacter(); });
    if (auto* btn = FindById<Button>("CrayonClearButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { ClearCharacter(); });

    if (auto* btn = FindById<Button>("CrayonFrameFullButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { ApplyCameraFocus(CrayonCameraFocus::Full); });
    if (auto* btn = FindById<Button>("CrayonFrameFaceButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { ApplyCameraFocus(CrayonCameraFocus::Face); });
    if (auto* btn = FindById<Button>("CrayonFrameHandsButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { ApplyCameraFocus(CrayonCameraFocus::Hands); });
    if (auto* btn = FindById<Button>("CrayonFrameFeetButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { ApplyCameraFocus(CrayonCameraFocus::Feet); });
    if (auto* btn = FindById<Button>("CrayonToggleLookButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { ToggleLookDisplayMode(); });
    if (auto* btn = FindById<Button>("CrayonToggleSkeletonButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { ToggleSkeletonOverlay(); });

    if (auto* btn = FindById<Button>("CrayonTabBody"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { SelectTab(Tab::Body); });
    if (auto* btn = FindById<Button>("CrayonTabFace"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { SelectTab(Tab::Face); });
    if (auto* btn = FindById<Button>("CrayonTabSkin"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { SelectTab(Tab::Skin); });
    if (auto* btn = FindById<Button>("CrayonTabHair"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { SelectTab(Tab::Hair); });
    if (auto* btn = FindById<Button>("CrayonTabClothes"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { SelectTab(Tab::Clothes); });
    if (auto* btn = FindById<Button>("CrayonTabAnimate"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { SelectTab(Tab::Animate); });
    if (auto* btn = FindById<Button>("CrayonTabExport"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { SelectTab(Tab::Export); });

    if (auto* search = FindById<SearchFieldWithFilter>("CrayonSearchBar"_sid).Get())
    {
        search->SetPlaceholder("Search motions or presets");
        std::vector<Dropdown::Option> filterOpts;
        filterOpts.push_back({"-1", "All Categories"});
        for (std::size_t i = 0; i < kCrayonMotionCategoryCount; ++i)
        {
            filterOpts.push_back({std::to_string(i),
                                  CrayonMotionCategoryToString(static_cast<CrayonMotionCategory>(i))});
        }
        const int selectedFilterIdx = (m_MotionCategoryFilter >= 0) ? (m_MotionCategoryFilter + 1) : 0;
        search->SetFilterOptions(filterOpts, selectedFilterIdx);
        search->SetValue(m_SearchQuery);
        search->SetOnQueryChanging([this](const std::string& query) {
            m_SearchQuery = query;
            ScheduleRebuildControls();
        });
        search->SetOnQueryChanged([this](const std::string& query) {
            m_SearchQuery = query;
            ScheduleRebuildControls();
        });
        search->SetOnFilterChanged([this](const std::string& val) {
            m_MotionCategoryFilter = ParseIntSafe(val, -1);
            if (m_MotionCategoryFilter >= 0 && m_ActiveTab != Tab::Animate)
            {
                m_ActiveTab = Tab::Animate;
                UpdateTabButtonStates();
            }
            ScheduleRebuildControls();
        });
    }

    SyncDraftFromWorld();
    UpdateTabButtonStates();
    UpdateFramingButtonStates();
    RebuildControls();
}

void CrayonHumansPanel::OnLayoutReconciled()
{
    OnLayoutBound();
}

void CrayonHumansPanel::SelectTab(Tab tab)
{
    if (m_ActiveTab == tab)
        return;
    m_ActiveTab = tab;
    UpdateTabButtonStates();
    ScheduleRebuildControls();
}

void CrayonHumansPanel::UpdateTabButtonStates()
{
    SetClassEnabled(FindById<Button>("CrayonTabBody"_sid).Get(), "crayon-tab-btn-active", m_ActiveTab == Tab::Body);
    SetClassEnabled(FindById<Button>("CrayonTabFace"_sid).Get(), "crayon-tab-btn-active", m_ActiveTab == Tab::Face);
    SetClassEnabled(FindById<Button>("CrayonTabSkin"_sid).Get(), "crayon-tab-btn-active", m_ActiveTab == Tab::Skin);
    SetClassEnabled(FindById<Button>("CrayonTabHair"_sid).Get(), "crayon-tab-btn-active", m_ActiveTab == Tab::Hair);
    SetClassEnabled(FindById<Button>("CrayonTabClothes"_sid).Get(), "crayon-tab-btn-active", m_ActiveTab == Tab::Clothes);
    SetClassEnabled(FindById<Button>("CrayonTabAnimate"_sid).Get(), "crayon-tab-btn-active", m_ActiveTab == Tab::Animate);
    SetClassEnabled(FindById<Button>("CrayonTabExport"_sid).Get(), "crayon-tab-btn-active", m_ActiveTab == Tab::Export);
}

void CrayonHumansPanel::UpdateFramingButtonStates()
{
    const auto focus = static_cast<CrayonCameraFocus>(std::clamp<int>(m_Draft.CameraFocus, 0, 3));
    SetClassEnabled(FindById<Button>("CrayonFrameFullButton"_sid).Get(), "crayon-btn-active", focus == CrayonCameraFocus::Full);
    SetClassEnabled(FindById<Button>("CrayonFrameFaceButton"_sid).Get(), "crayon-btn-active", focus == CrayonCameraFocus::Face);
    SetClassEnabled(FindById<Button>("CrayonFrameHandsButton"_sid).Get(), "crayon-btn-active", focus == CrayonCameraFocus::Hands);
    SetClassEnabled(FindById<Button>("CrayonFrameFeetButton"_sid).Get(), "crayon-btn-active", focus == CrayonCameraFocus::Feet);

    const bool isClay = (m_Draft.DisplayMode == static_cast<std::uint8_t>(CrayonDisplayMode::BodyClay));
    if (auto* lookBtn = FindById<Button>("CrayonToggleLookButton"_sid).Get())
    {
        lookBtn->SetText(isClay ? "Clay" : "Textured");
        SetClassEnabled(lookBtn, "crayon-btn-active", isClay);
    }

    SetClassEnabled(FindById<Button>("CrayonToggleSkeletonButton"_sid).Get(),
                    "crayon-btn-active", m_Draft.ShowSkeleton);
}

void CrayonHumansPanel::SetStatus(const std::string& message)
{
    if (auto* label = FindById<Label>("CrayonStatusLabel"_sid).Get())
        label->SetText(message);
}

void CrayonHumansPanel::SyncDraftFromWorld()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle entity = ResolveTargetEntity(world);
    if (world && entity.IsValid())
    {
        if (const Comp* existing = world->GetComponent<Comp>(entity))
            m_Draft = *existing;
    }
}

ECS::EntityHandle CrayonHumansPanel::ResolveTargetEntity(ECS::World* world)
{
    if (!world)
        return {};
    if (m_SpawnedRoot.IsValid() && world->IsValid(m_SpawnedRoot) && world->HasComponent<Comp>(m_SpawnedRoot))
        return m_SpawnedRoot;
    ECS::EntityHandle found{};
    world->Query<ECS::Read<Comp>>().Each([&](ECS::EntityHandle e, const Comp&) {
        if (!found.IsValid())
            found = e;
    });
    return found;
}

void CrayonHumansPanel::ApplyParamEdit(const std::string& label,
                                       const std::function<void(Comp&)>& mutate,
                                       bool commit)
{
    mutate(m_Draft);
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle entity = ResolveTargetEntity(world);
    if (!world || !entity.IsValid())
        return;

    auto write = [world, entity, mutate]() {
        if (const Comp* cur = world->GetComponent<Comp>(entity))
        {
            Comp next = *cur;
            mutate(next);
            world->AddComponentImmediate(entity, next);
        }
    };
    if (!m_Undo)
    {
        write();
        return;
    }

    PanelEditTarget target{world, entity};
    if (!m_ActiveEdit)
    {
        m_ActiveEdit = m_Undo->BeginInteractiveEdit(
            label,
            History::SnapshotTarget(target, PanelEditTarget::Capture,
                                    PanelEditTarget::Restore, PanelEditTarget::Notify));
    }
    if (!m_ActiveEdit)
    {
        write();
        return;
    }
    if (commit)
    {
        write();
        m_ActiveEdit.Commit();
        m_ActiveEdit = History::InteractiveEdit{};
    }
    else
    {
        m_ActiveEdit.Preview([write] { write(); });
    }
}

void CrayonHumansPanel::SpawnCharacter()
{
    auto cmd = std::make_unique<SpawnCommand>();
    cmd->Alive = m_Alive;
    cmd->Panel = this;
    cmd->InitialState = m_Draft;
    if (m_Undo)
        m_Undo->Execute(std::move(cmd));
    else
        cmd->Do();
}

void CrayonHumansPanel::ClearCharacter()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle target = ResolveTargetEntity(world);
    if (!world || !target.IsValid())
    {
        SetStatus("No stylized character found to clear.");
        return;
    }
    auto cmd = std::make_unique<ClearCommand>();
    cmd->Alive = m_Alive;
    cmd->Panel = this;
    cmd->Target = target;
    if (m_Undo)
        m_Undo->Execute(std::move(cmd));
    else
        cmd->Do();
}

void CrayonHumansPanel::ApplyCameraFocus(CrayonCameraFocus focus)
{
    const auto focusByte = static_cast<std::uint8_t>(focus);
    ApplyParamEdit("Change Camera Framing", [focusByte](Comp& c) { c.CameraFocus = focusByte; }, true);
    UpdateFramingButtonStates();

    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle entity = ResolveTargetEntity(world);
    if (world && entity.IsValid())
    {
        FrameCrayonCharacterInSceneView(*world, entity, focus);
        SetStatus(std::string("Framed Scene View on ") + CrayonCameraFocusToString(focus) + ".");
    }
    else
    {
        SetStatus(std::string("Camera focus set to ") + CrayonCameraFocusToString(focus) +
                  " (spawn a character to frame it).");
    }
}

void CrayonHumansPanel::ToggleLookDisplayMode()
{
    const bool currentlyClay = (m_Draft.DisplayMode == static_cast<std::uint8_t>(CrayonDisplayMode::BodyClay));
    const std::uint8_t nextMode = currentlyClay
        ? static_cast<std::uint8_t>(CrayonDisplayMode::DressedTextured)
        : static_cast<std::uint8_t>(CrayonDisplayMode::BodyClay);
    ApplyParamEdit("Toggle Textured / Clay Look", [nextMode](Comp& c) { c.DisplayMode = nextMode; }, true);
    UpdateFramingButtonStates();
    SetStatus(std::string("Surface mode set to ") +
              CrayonDisplayModeToString(static_cast<CrayonDisplayMode>(nextMode)) + ".");
    if (m_ActiveTab == Tab::Skin)
        ScheduleRebuildControls();
}

void CrayonHumansPanel::ToggleSkeletonOverlay()
{
    const bool nextShow = !m_Draft.ShowSkeleton;
    ApplyParamEdit("Toggle Skeleton Overlay", [nextShow](Comp& c) { c.ShowSkeleton = nextShow; }, true);
    UpdateFramingButtonStates();
    SetStatus(nextShow ? "3D skeleton overlay enabled in Scene View." : "3D skeleton overlay hidden.");
    if (m_ActiveTab == Tab::Skin)
        ScheduleRebuildControls();
}

void CrayonHumansPanel::ExportAttributionSidecar()
{
    const auto format = static_cast<CrayonExportFormat>(
        std::clamp<int>(m_Draft.ExportFormat, 0, static_cast<int>(kCrayonExportFormatCount) - 1));
    const auto lod = static_cast<CrayonLodQuality>(std::clamp<int>(m_Draft.LodQuality, 0, 4));

    CrayonAttributionInfo info = m_Attribution;
    info.ExportFormat = CrayonExportFormatToString(format);
    info.LodQuality = CrayonLodQualityToString(lod);
    if (info.Title.empty())
        info.Title = "Stylized Character";
    if (info.License.empty())
        info.License = "CC BY 4.0";

    const std::string json = WriteAttributionSidecar(info);
    const std::filesystem::path dir =
        EngineCore::GetInstance().GetAssetManager().GetAssetRoot() / "Exports" / "CrayonHumans";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);

    const std::string slug = MakeExportSlug(info.Title);
    const std::filesystem::path outPath = dir / (slug + ".attribution.json");
    std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
    {
        SetStatus("Export failed: could not write attribution sidecar.");
        return;
    }
    out.write(json.data(), static_cast<std::streamsize>(json.size()));
    SetStatus("Exported CC BY 4.0 sidecar: " + outPath.filename().string());
}

void CrayonHumansPanel::ExportSelectedAsset()
{
    const auto format = static_cast<CrayonExportFormat>(
        std::clamp<int>(m_Draft.ExportFormat, 0, static_cast<int>(kCrayonExportFormatCount) - 1));
    const auto lod = static_cast<CrayonLodQuality>(std::clamp<int>(m_Draft.LodQuality, 0, 4));

    CrayonAttributionInfo info = m_Attribution;
    info.ExportFormat = CrayonExportFormatToString(format);
    info.LodQuality = CrayonLodQualityToString(lod);
    if (info.Title.empty())
        info.Title = "Stylized Character";
    if (info.License.empty())
        info.License = "CC BY 4.0";

    const std::filesystem::path dir =
        EngineCore::GetInstance().GetAssetManager().GetAssetRoot() / "Exports" / "CrayonHumans";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);

    const std::string slug = MakeExportSlug(info.Title);
    const std::filesystem::path sidecarPath = dir / (slug + ".attribution.json");
    const std::string sidecarJson = WriteAttributionSidecar(info);
    {
        std::ofstream sidecarOut(sidecarPath, std::ios::binary | std::ios::trunc);
        if (!sidecarOut.is_open())
        {
            SetStatus("Export failed: could not write sidecar in Exports/CrayonHumans.");
            return;
        }
        sidecarOut.write(sidecarJson.data(), static_cast<std::streamsize>(sidecarJson.size()));
    }

    std::filesystem::path assetPath;
    bool wroteAsset = false;
    if (format == CrayonExportFormat::Glb || format == CrayonExportFormat::Vrm)
    {
        assetPath = dir / (slug + CrayonExportFormatExtension(format));
        const std::vector<std::uint8_t> bytes = BuildCrayonCharacterGlbBytes(m_Draft);
        std::ofstream out(assetPath, std::ios::binary | std::ios::trunc);
        if (out.is_open())
        {
            out.write(reinterpret_cast<const char*>(bytes.data()),
                      static_cast<std::streamsize>(bytes.size()));
            wroteAsset = true;
        }
    }
    else if (format == CrayonExportFormat::Bvh)
    {
        assetPath = dir / (slug + ".bvh");
        const std::string bvh = BuildCrayonBvhExport(m_Draft, 30u);
        std::ofstream out(assetPath, std::ios::binary | std::ios::trunc);
        if (out.is_open())
        {
            out.write(bvh.data(), static_cast<std::streamsize>(bvh.size()));
            wroteAsset = true;
        }
    }
    else
    {
        assetPath = dir / (slug + "." + ToLowerAscii(CrayonExportFormatToString(format)) + ".manifest.json");
        const std::string manifest = BuildCrayonExportManifest(m_Draft, info);
        std::ofstream out(assetPath, std::ios::binary | std::ios::trunc);
        if (out.is_open())
        {
            out.write(manifest.data(), static_cast<std::streamsize>(manifest.size()));
            wroteAsset = true;
        }
    }

    if (!wroteAsset)
    {
        SetStatus("Export failed: could not write target export file.");
        return;
    }

    Editor::EditorSceneCommands::Get().RegisterImportedAssets({assetPath, sidecarPath});
    SetStatus("Exported " + assetPath.filename().string() + " + " + sidecarPath.filename().string());
}

void CrayonHumansPanel::ScheduleRebuildControls()
{
    PostSafeAction([alive = m_Alive, this] {
        if (alive && *alive)
            RebuildControls();
    });
}

Foldout* CrayonHumansPanel::AddSectionFoldout(UIElement* parent,
                                              std::string_view key,
                                              std::string_view title,
                                              bool expandedByDefault)
{
    if (!parent)
        return nullptr;
    auto it = m_SectionExpanded.find(key);
    if (it == m_SectionExpanded.end())
        it = m_SectionExpanded.emplace(std::string(key), expandedByDefault).first;

    auto fold = std::make_unique<Foldout>();
    Foldout* raw = fold.get();
    raw->SetTitle(std::string(title));
    raw->AddClass("rp-foldout");
    raw->AddClass("inspector-component-section");
    if (key == "search_matches") raw->SetIconClass("crayon-sec-icon-search");
    else if (key == "body_templates") raw->SetIconClass("crayon-sec-icon-body");
    else if (key == "body_sculpt") raw->SetIconClass("crayon-sec-icon-sculpt");
    else if (key == "body_rest_pose") raw->SetIconClass("crayon-sec-icon-skeleton");
    else if (key.starts_with("face_")) raw->SetIconClass("crayon-sec-icon-face");
    else if (key == "skin_surface") raw->SetIconClass("crayon-sec-icon-skin");
    else if (key == "skin_lod") raw->SetIconClass("crayon-sec-icon-skeleton");
    else if (key.starts_with("hair_")) raw->SetIconClass("crayon-sec-icon-hair");
    else if (key == "clothes_physics") raw->SetIconClass("crayon-sec-icon-wind");
    else if (key.starts_with("clothes_")) raw->SetIconClass("crayon-sec-icon-clothes");
    else if (key.starts_with("animate_") || key.starts_with("moves_")) raw->SetIconClass("crayon-sec-icon-animate");
    else if (key.starts_with("export_")) raw->SetIconClass("crayon-sec-icon-export");
    if (UIElement* titleEl = InspectorDrag::FindChildByClass(raw->GetHeader(), "foldout-title"))
        titleEl->AddClass("inspector-component-section-title");
    raw->SetExpanded(it->second);
    std::string keyCopy(key);
    raw->SetOnExpandedChanged([this, keyCopy](Foldout&, bool nowExpanded) {
        m_SectionExpanded[keyCopy] = nowExpanded;
    });
    parent->AddChild(std::move(fold));
    return raw;
}

void CrayonHumansPanel::AddFloatSlider(UIElement* parent,
                                       const char* label,
                                       float initial,
                                       float minVal,
                                       float maxVal,
                                       float defaultVal,
                                       const char* unit,
                                       const char* tooltip,
                                       std::function<void(Comp&, float)> setter)
{
    const auto row = InspectorDrag::AddFloatSliderRow(
        parent, label, initial, minVal, maxVal,
        [this, label, setter](float v) {
            ApplyParamEdit(std::string("Change ") + label, [setter, v](Comp& c) { setter(c, v); }, false);
        },
        [this, label, setter](float v) {
            ApplyParamEdit(std::string("Change ") + label, [setter, v](Comp& c) { setter(c, v); }, true);
        },
        tooltip, unit);
    InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, defaultVal);
}

void CrayonHumansPanel::BuildSearchResultsSection(UIElement* host)
{
    const std::string_view q = TrimWhitespaceView(m_SearchQuery);
    if (q.empty() || m_ActiveTab == Tab::Animate)
        return;

    Foldout* sec = AddSectionFoldout(host, "search_matches", "Search Matches", true);
    if (!sec)
        return;
    UIElement* body = sec->GetContentContainer();

    auto grid = std::make_unique<UIElement>();
    grid->AddClass("crayon-clip-grid");
    UIElement* gridRaw = grid.get();
    std::size_t hits = 0u;

    const auto presets = GetBuiltInCrayonPresets();
    for (std::size_t i = 0; i < presets.size(); ++i)
    {
        if (!ContainsIgnoreCase(presets[i].DisplayName, q) &&
            !ContainsIgnoreCase(presets[i].PersonaName, q))
            continue;
        auto btn = std::make_unique<Button>();
        btn->AddClass("small");
        btn->AddClass("secondary");
        btn->AddClass("crayon-clip-btn");
        btn->SetText("Body: " + presets[i].DisplayName);
        btn->SetOnClick([this, i](UIEvent&) {
            ApplyParamEdit("Apply Archetype", [i](Comp& c) { ApplyCrayonArchetypeToComponent(c, i); }, true);
            m_Attribution.Title = GetBuiltInCrayonPresets()[i].DisplayName;
            SetStatus("Applied archetype " + GetBuiltInCrayonPresets()[i].DisplayName + ".");
            ScheduleRebuildControls();
        });
        gridRaw->AddChild(std::move(btn));
        ++hits;
    }

    const auto looks = GetBuiltInCrayonOutfitLooks();
    for (const auto& look : looks)
    {
        if (!ContainsIgnoreCase(look.DisplayName, q))
            continue;
        auto btn = std::make_unique<Button>();
        btn->AddClass("small");
        btn->AddClass("secondary");
        btn->AddClass("crayon-clip-btn");
        btn->SetText(std::string("Look: ") + look.DisplayName);
        btn->SetOnClick([this, l = look.Look](UIEvent&) {
            ApplyParamEdit("Apply Outfit Look", [l](Comp& c) { ApplyCrayonOutfitLookToComponent(c, l); }, true);
            SetStatus(std::string("Applied outfit look ") + CrayonOutfitLookToString(l) + ".");
            ScheduleRebuildControls();
        });
        gridRaw->AddChild(std::move(btn));
        ++hits;
    }

    const auto motionMatches = SearchCrayonMotionClips(q, -1);
    for (std::size_t i = 0; i < motionMatches.size() && i < 8u; ++i)
    {
        const CrayonMotionClipInfo* clip = motionMatches[i];
        auto btn = std::make_unique<Button>();
        btn->AddClass("small");
        btn->AddClass("secondary");
        btn->AddClass("crayon-clip-btn");
        btn->SetText(std::string("Move: ") + clip->DisplayName);
        btn->SetOnClick([this, idx = clip->Index, name = clip->DisplayName](UIEvent&) {
            ApplyParamEdit("Select Motion Clip", [idx](Comp& c) {
                c.PreviewPose = idx;
                c.AnimatePreview = true;
            }, true);
            SetStatus(std::string("Playing motion: ") + name + ".");
            ScheduleRebuildControls();
        });
        gridRaw->AddChild(std::move(btn));
        ++hits;
    }

    if (hits == 0u)
    {
        InspectorUI::AddReadoutRow(body, "Matches", nullptr, "No archetypes, looks, or motions match \"" + std::string(q) + "\".", nullptr);
    }
    else
    {
        body->AddChild(std::move(grid));
    }
}

void CrayonHumansPanel::BuildBodyTab(UIElement* host)
{
    if (Foldout* sec = AddSectionFoldout(host, "body_templates", "Templates & Build", true))
    {
        UIElement* body = sec->GetContentContainer();

        const auto presets = GetBuiltInCrayonPresets();
        std::vector<Dropdown::Option> archetypeOpts;
        archetypeOpts.reserve(presets.size());
        for (std::size_t i = 0; i < presets.size(); ++i)
            archetypeOpts.push_back({std::to_string(i), presets[i].DisplayName});

        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Archetype", archetypeOpts, static_cast<int>(m_Draft.ArchetypeIndex),
                "Select one of the 8 stylized character archetypes."))
        {
            dd->SetOnValueChanged([this](const std::string& val) {
                const int idx = ParseIntSafe(val, 1);
                ApplyParamEdit("Change Archetype", [idx](Comp& c) {
                    ApplyCrayonArchetypeToComponent(c, static_cast<std::size_t>(std::max(0, idx)));
                }, true);
                const auto p = GetBuiltInCrayonPresets();
                const auto safeIdx = std::min<std::size_t>(static_cast<std::size_t>(std::max(0, idx)), p.size() - 1u);
                const auto& chosen = p[safeIdx];
                m_Attribution.Title = chosen.DisplayName;
                SetStatus("Applied archetype: " + chosen.DisplayName + " (" + chosen.PersonaName + ").");
                ScheduleRebuildControls();
            });
        }

        const auto& currentPreset =
            presets[std::min<std::size_t>(m_Draft.ArchetypeIndex, presets.size() - 1u)];
        InspectorUI::AddReadoutRow(
            body, "Persona", nullptr,
            currentPreset.PersonaName + " — " + currentPreset.PersonaRole, nullptr);

        const std::vector<Dropdown::Option> buildOpts = {
            {"0", "Neutral"}, {"1", "Feminine"}, {"2", "Masculine"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Base Build", buildOpts, static_cast<int>(m_Draft.BaseBuild),
                "Base body proportion blend (Neutral, Feminine, Masculine)."))
        {
            dd->SetOnValueChanged([this](const std::string& val) {
                const auto b = static_cast<std::uint8_t>(std::clamp(ParseIntSafe(val, 0), 0, 2));
                ApplyParamEdit("Change Base Build", [b](Comp& c) { c.BaseBuild = b; }, true);
            });
        }

        AddFloatSlider(body, "Height", m_Draft.HeightMeters, 0.70f, 2.50f, 1.68f, "m",
                       "Overall character standing height.", [](Comp& c, float v) { c.HeightMeters = v; });
        AddFloatSlider(body, "Age", m_Draft.Age, 0.0f, 1.0f, 0.30f, "",
                       "Macro age proportion blend from young to elder.", [](Comp& c, float v) { c.Age = v; });
        AddFloatSlider(body, "Weight", m_Draft.Weight, 0.0f, 1.0f, 0.50f, "",
                       "Macro body weight proportion blend.", [](Comp& c, float v) { c.Weight = v; });
        AddFloatSlider(body, "Muscle", m_Draft.Muscle, 0.0f, 1.0f, 0.45f, "",
                       "Macro athletic musculature blend.", [](Comp& c, float v) { c.Muscle = v; });
    }

    if (Foldout* sec = AddSectionFoldout(host, "body_sculpt", "Body Sculpting", true))
    {
        UIElement* body = sec->GetContentContainer();
        AddFloatSlider(body, "Head Scale", m_Draft.HeadScale, 0.65f, 2.10f, 1.15f, "x", "Head scale multiplier.", [](Comp& c, float v) { c.HeadScale = v; });
        AddFloatSlider(body, "Neck Length", m_Draft.NeckLength, 0.65f, 1.50f, 1.0f, "x", "Neck height proportion.", [](Comp& c, float v) { c.NeckLength = v; });
        AddFloatSlider(body, "Shoulder Width", m_Draft.ShoulderWidth, 0.70f, 1.45f, 0.98f, "x", "Upper torso shoulder width.", [](Comp& c, float v) { c.ShoulderWidth = v; });
        AddFloatSlider(body, "Chest Depth", m_Draft.ChestDepth, 0.70f, 1.45f, 1.0f, "x", "Chest front-to-back depth.", [](Comp& c, float v) { c.ChestDepth = v; });
        AddFloatSlider(body, "Waist Width", m_Draft.WaistWidth, 0.70f, 1.45f, 1.0f, "x", "Mid-torso waist width.", [](Comp& c, float v) { c.WaistWidth = v; });
        AddFloatSlider(body, "Hip Width", m_Draft.HipWidth, 0.70f, 1.45f, 1.0f, "x", "Pelvis and hip width.", [](Comp& c, float v) { c.HipWidth = v; });
        AddFloatSlider(body, "Arm Length", m_Draft.ArmLength, 0.65f, 1.40f, 1.0f, "x", "Upper and lower arm length.", [](Comp& c, float v) { c.ArmLength = v; });
        AddFloatSlider(body, "Leg Length", m_Draft.LegLength, 0.65f, 1.40f, 1.0f, "x", "Upper and lower leg length.", [](Comp& c, float v) { c.LegLength = v; });
        AddFloatSlider(body, "Limb Bulk", m_Draft.LimbBulk, 0.65f, 1.55f, 1.0f, "x", "Limb cross-section thickness.", [](Comp& c, float v) { c.LimbBulk = v; });
        AddFloatSlider(body, "Hand / Foot Scale", m_Draft.HandFootScale, 0.70f, 1.65f, 1.0f, "x", "Hand and foot scale.", [](Comp& c, float v) { c.HandFootScale = v; });

        if (UIElement* cell = InspectorUI::AddActionRowButtons(body, "crayon-action-row", {
            {"Reset Body", "Restore default Stylized Adult body proportions.", [this] {
                ApplyParamEdit("Reset Body Sculpt", [](Comp& c) {
                    c.BaseBuild = 0u;
                    c.NeckLength = 1.0f;
                    c.HandFootScale = 1.0f;
                    ApplyCrayonArchetypeToComponent(c, 1u);
                }, true);
                SetStatus("Reset body proportions to Stylized Adult.");
                ScheduleRebuildControls();
            }},
        }))
            cell->AddClass("crayon-button-group");
    }

    if (Foldout* sec = AddSectionFoldout(host, "body_rest_pose", "A / T Rest Pose Normalization", false))
    {
        UIElement* body = sec->GetContentContainer();
        const std::vector<Dropdown::Option> restOpts = {{"0", "A-Pose"}, {"1", "T-Pose"}};
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Source Rest Pose", restOpts, static_cast<int>(m_Draft.SourceRestPose),
                "Expected source asset rest posture."))
        {
            dd->SetOnValueChanged([this](const std::string& val) {
                const std::uint8_t rp = (val == "1") ? 1u : 0u;
                ApplyParamEdit("Change Source Rest Pose", [rp](Comp& c) { c.SourceRestPose = rp; }, true);
            });
        }
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Target Rest Pose", restOpts, static_cast<int>(m_Draft.TargetRestPose),
                "Target normalized rest posture (defaults to T-Pose)."))
        {
            dd->SetOnValueChanged([this](const std::string& val) {
                const std::uint8_t rp = (val == "1") ? 1u : 0u;
                ApplyParamEdit("Change Target Rest Pose", [rp](Comp& c) { c.TargetRestPose = rp; }, true);
            });
        }
        if (UIElement* cell = InspectorUI::AddActionRowButtons(body, "crayon-action-row", {
            {"Toggle A / T Pose", "Switch target rest pose between A-Pose and T-Pose.", [this] {
                const std::uint8_t next = (m_Draft.TargetRestPose == 0u) ? 1u : 0u;
                ApplyParamEdit("Toggle A/T Rest Pose", [next](Comp& c) { c.TargetRestPose = next; }, true);
                SetStatus(next == 0u ? "Target rest pose set to A-Pose." : "Target rest pose set to T-Pose.");
                ScheduleRebuildControls();
            }},
        }))
            cell->AddClass("crayon-button-group");
    }
}

void CrayonHumansPanel::BuildFaceTab(UIElement* host)
{
    if (Foldout* sec = AddSectionFoldout(host, "face_mood", "Expression Preset", true))
    {
        UIElement* body = sec->GetContentContainer();
        std::vector<Dropdown::Option> exprOpts;
        exprOpts.reserve(kCrayonExpressionPresetCount);
        for (std::size_t i = 0; i < kCrayonExpressionPresetCount; ++i)
        {
            exprOpts.push_back({std::to_string(i),
                                CrayonExpressionPresetToString(static_cast<CrayonExpressionPreset>(i))});
        }
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Expression", exprOpts, static_cast<int>(m_Draft.ExpressionPreset),
                "Drive 52-channel MorphTargetWeights and preview state from a facial expression preset."))
        {
            dd->SetOnValueChanged([this](const std::string& val) {
                const auto e = static_cast<std::uint8_t>(
                    std::clamp(ParseIntSafe(val, 0), 0, static_cast<int>(kCrayonExpressionPresetCount) - 1));
                ApplyParamEdit("Change Expression Preset", [e](Comp& c) { c.ExpressionPreset = e; }, true);
                SetStatus(std::string("Expression set to ") +
                          CrayonExpressionPresetToString(static_cast<CrayonExpressionPreset>(e)) + ".");
                ScheduleRebuildControls();
            });
        }

        AddFloatSlider(body, "Expression Strength", m_Draft.ExpressionStrength, 0.0f, 1.0f, 1.0f, "",
                       "Blend weight applied to the active expression preset.",
                       [](Comp& c, float v) { c.ExpressionStrength = v; });

        Animation::FacialPose previewPose;
        EvaluateCrayonFacialPose(ExtractCrayonFaceParams(m_Draft), 0.0f, previewPose);
        int activeChannels = 0;
        for (float w : previewPose.Weights)
        {
            if (w > 0.01f)
                ++activeChannels;
        }
        InspectorUI::AddReadoutRow(
            body, "Active Morphs", nullptr,
            std::to_string(activeChannels) + " / 52 facial channels active", nullptr);
    }

    if (Foldout* sec = AddSectionFoldout(host, "face_brows_eyes", "Brows & Eyes", true))
    {
        UIElement* body = sec->GetContentContainer();
        AddFloatSlider(body, "Brow Height", m_Draft.BrowHeight, -1.0f, 1.0f, 0.0f, "", "Raise or lower brows.", [](Comp& c, float v) { c.BrowHeight = v; });
        AddFloatSlider(body, "Brow Tilt", m_Draft.BrowTilt, -1.0f, 1.0f, 0.0f, "", "Tilt outer brows up or down.", [](Comp& c, float v) { c.BrowTilt = v; });
        AddFloatSlider(body, "Eye Size", m_Draft.EyeSize, -1.0f, 1.0f, 0.0f, "", "Widen or squint eyes.", [](Comp& c, float v) { c.EyeSize = v; });
        AddFloatSlider(body, "Eye Spacing", m_Draft.EyeSpacing, -1.0f, 1.0f, 0.0f, "", "Adjust horizontal eye spacing bias.", [](Comp& c, float v) { c.EyeSpacing = v; });
    }

    if (Foldout* sec = AddSectionFoldout(host, "face_cheeks_nose", "Cheeks & Nose", true))
    {
        UIElement* body = sec->GetContentContainer();
        AddFloatSlider(body, "Cheek Fullness", m_Draft.CheekFullness, -1.0f, 1.0f, 0.0f, "", "Puff or sculpt cheek fullness.", [](Comp& c, float v) { c.CheekFullness = v; });
        AddFloatSlider(body, "Nose Length", m_Draft.NoseLength, -1.0f, 1.0f, 0.0f, "", "Adjust nose bridge length bias.", [](Comp& c, float v) { c.NoseLength = v; });
        AddFloatSlider(body, "Nose Width", m_Draft.NoseWidth, -1.0f, 1.0f, 0.0f, "", "Adjust nostril flare / width.", [](Comp& c, float v) { c.NoseWidth = v; });
    }

    if (Foldout* sec = AddSectionFoldout(host, "face_jaw_mouth_tongue", "Jaw, Mouth & Tongue", true))
    {
        UIElement* body = sec->GetContentContainer();
        AddFloatSlider(body, "Jaw Width", m_Draft.JawWidth, -1.0f, 1.0f, 0.0f, "", "Adjust jaw prominence and closure.", [](Comp& c, float v) { c.JawWidth = v; });
        AddFloatSlider(body, "Mouth Width", m_Draft.MouthWidth, -1.0f, 1.0f, 0.0f, "", "Stretch or pucker mouth width.", [](Comp& c, float v) { c.MouthWidth = v; });
        AddFloatSlider(body, "Mouth Smile", m_Draft.MouthSmile, -1.0f, 1.0f, 0.0f, "", "Blend mouth corners from frown (-1) to smile (+1).", [](Comp& c, float v) { c.MouthSmile = v; });
        AddFloatSlider(body, "Tongue Out", m_Draft.TongueOut, 0.0f, 1.0f, 0.0f, "", "Extend tongue blendshape channel.", [](Comp& c, float v) { c.TongueOut = v; });

        if (UIElement* cell = InspectorUI::AddActionRowButtons(body, "crayon-action-row", {
            {"Reset Face", "Reset all face region sliders and expression preset to Neutral.", [this] {
                ApplyParamEdit("Reset Face", [](Comp& c) {
                    c.ExpressionPreset = 0u;
                    c.ExpressionStrength = 1.0f;
                    c.BrowHeight = 0.0f;
                    c.BrowTilt = 0.0f;
                    c.EyeSize = 0.0f;
                    c.EyeSpacing = 0.0f;
                    c.NoseLength = 0.0f;
                    c.NoseWidth = 0.0f;
                    c.CheekFullness = 0.0f;
                    c.JawWidth = 0.0f;
                    c.MouthWidth = 0.0f;
                    c.MouthSmile = 0.0f;
                    c.TongueOut = 0.0f;
                }, true);
                SetStatus("Reset face regions and expression to Neutral.");
                ScheduleRebuildControls();
            }},
        }))
            cell->AddClass("crayon-button-group");
    }
}

void CrayonHumansPanel::BuildSkinTab(UIElement* host)
{
    if (Foldout* sec = AddSectionFoldout(host, "skin_surface", "Surface Display & Shading", true))
    {
        UIElement* body = sec->GetContentContainer();
        const std::vector<Dropdown::Option> displayOpts = {
            {"0", "Dressed / Textured"},
            {"1", "Body / Clay"},
            {"2", "Weights"},
            {"3", "Wireframe / Mesh"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Display Mode", displayOpts, static_cast<int>(m_Draft.DisplayMode),
                "Switch surface viewport mode between Textured, Clay, Weights, and Wireframe."))
        {
            dd->SetOnValueChanged([this](const std::string& val) {
                const auto mode = static_cast<std::uint8_t>(std::clamp(ParseIntSafe(val, 0), 0, 3));
                ApplyParamEdit("Change Display Mode", [mode](Comp& c) { c.DisplayMode = mode; }, true);
                UpdateFramingButtonStates();
            });
        }

        const std::vector<Dropdown::Option> styleOpts = {
            {"0", "Matte Clay"}, {"1", "Toon Rim"}, {"2", "Crayon Hatch"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Shading Style", styleOpts, static_cast<int>(m_Draft.ShadingStyle),
                "Select stylized shading look preset."))
        {
            dd->SetOnValueChanged([this](const std::string& val) {
                const int idx = std::clamp(ParseIntSafe(val, 0), 0, 2);
                ApplyParamEdit("Change Shading Style", [idx](Comp& c) {
                    ApplyCrayonStylePresetToComponent(c, static_cast<std::size_t>(idx));
                }, true);
                ScheduleRebuildControls();
            });
        }

        const auto tones = GetBuiltInCrayonSkinTones();
        std::vector<Dropdown::Option> toneOpts;
        toneOpts.reserve(tones.size());
        for (std::size_t i = 0; i < tones.size(); ++i)
            toneOpts.push_back({std::to_string(i), tones[i].DisplayName});
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Skin Tone", toneOpts, static_cast<int>(m_Draft.SkinTonePreset),
                "Choose a curated skin tone preset."))
        {
            dd->SetOnValueChanged([this](const std::string& val) {
                const auto t = static_cast<std::uint8_t>(
                    std::clamp(ParseIntSafe(val, 2), 0, static_cast<int>(GetBuiltInCrayonSkinTones().size()) - 1));
                ApplyParamEdit("Change Skin Tone", [t](Comp& c) { c.SkinTonePreset = t; }, true);
            });
        }

        AddFloatSlider(body, "Rim Intensity", m_Draft.RimIntensity, 0.0f, 1.0f, 0.18f, "",
                       "Stylized rim highlight intensity.", [](Comp& c, float v) { c.RimIntensity = v; });
        AddFloatSlider(body, "Hatch Density", m_Draft.HatchDensity, 2.0f, 32.0f, 8.0f, "",
                       "Crayon cross-hatching stroke density.", [](Comp& c, float v) { c.HatchDensity = v; });

        InspectorDrag::AddToggleRow(
            body, "Show Skeleton", m_Draft.ShowSkeleton,
            [this](bool v) {
                ApplyParamEdit("Toggle Skeleton Overlay", [v](Comp& c) { c.ShowSkeleton = v; }, true);
                UpdateFramingButtonStates();
            },
            "Overlay the 3D skeleton gizmo on the character in Scene View.");
    }

    if (Foldout* sec = AddSectionFoldout(host, "skin_lod", "Mesh Detail (LOD)", true))
    {
        UIElement* body = sec->GetContentContainer();
        const std::vector<Dropdown::Option> lodOpts = {
            {"0", "LOD 0"}, {"1", "LOD 1"}, {"2", "LOD 2"}, {"3", "LOD 3"}, {"4", "Source"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "LOD Quality", lodOpts, static_cast<int>(m_Draft.LodQuality),
                "Select target mesh detail level."))
        {
            dd->SetOnValueChanged([this](const std::string& val) {
                const auto lod = static_cast<std::uint8_t>(std::clamp(ParseIntSafe(val, 1), 0, 4));
                ApplyParamEdit("Change LOD Quality", [lod](Comp& c) { c.LodQuality = lod; }, true);
                ScheduleRebuildControls();
            });
        }
        const auto currentLod = static_cast<CrayonLodQuality>(std::clamp<int>(m_Draft.LodQuality, 0, 4));
        InspectorUI::AddReadoutRow(
            body, "Detail Profile", nullptr,
            std::string(CrayonLodQualityDescription(currentLod)) + " (~" +
                FormatGroupedInteger(CrayonLodEstimatedTriangles(currentLod)) + " triangles)",
            nullptr);
    }
}

void CrayonHumansPanel::BuildHairTab(UIElement* host)
{
    if (Foldout* sec = AddSectionFoldout(host, "hair_groom", "Hair & Groom", true))
    {
        UIElement* body = sec->GetContentContainer();
        std::vector<Dropdown::Option> hairOpts;
        hairOpts.reserve(kCrayonHairStyleCount);
        for (std::size_t i = 0; i < kCrayonHairStyleCount; ++i)
            hairOpts.push_back({std::to_string(i), CrayonHairStyleToString(static_cast<CrayonHairStyle>(i))});

        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Hairstyle", hairOpts, static_cast<int>(m_Draft.HairStyle),
                "Select hairstyle preset."))
        {
            dd->SetOnValueChanged([this](const std::string& val) {
                const auto hs = static_cast<std::uint8_t>(
                    std::clamp(ParseIntSafe(val, 0), 0, static_cast<int>(kCrayonHairStyleCount) - 1));
                ApplyParamEdit("Change Hairstyle", [hs](Comp& c) { c.HairStyle = hs; }, true);
            });
        }

        AddFloatSlider(body, "Strand Length", m_Draft.HairLength, 0.0f, 1.0f, 0.45f, "",
                       "Overall hair strand length.", [](Comp& c, float v) { c.HairLength = v; });
        AddFloatSlider(body, "Volume", m_Draft.HairVolume, 0.0f, 1.0f, 0.55f, "",
                       "Hair crown and silhouette fullness.", [](Comp& c, float v) { c.HairVolume = v; });
        AddFloatSlider(body, "Curl", m_Draft.HairCurl, 0.0f, 1.0f, 0.20f, "",
                       "Strand curl and wave amplitude.", [](Comp& c, float v) { c.HairCurl = v; });
    }

    if (Foldout* sec = AddSectionFoldout(host, "hair_dynamics", "Moving Hair Dynamics", true))
    {
        UIElement* body = sec->GetContentContainer();
        InspectorDrag::AddToggleRow(
            body, "Moving Hair", m_Draft.MovingHair,
            [this](bool v) { ApplyParamEdit("Toggle Moving Hair", [v](Comp& c) { c.MovingHair = v; }, true); },
            "Enable secondary hair physics response during animation.");
        AddFloatSlider(body, "Hair Stiffness", m_Draft.HairStiffness, 0.0f, 1.0f, 0.50f, "",
                       "Resistance of hair strands to bending.", [](Comp& c, float v) { c.HairStiffness = v; });
        AddFloatSlider(body, "Hair Gravity", m_Draft.HairGravity, 0.0f, 1.0f, 0.65f, "",
                       "Downward gravitational pull on hair strands.", [](Comp& c, float v) { c.HairGravity = v; });
    }
}

void CrayonHumansPanel::BuildClothesTab(UIElement* host)
{
    if (Foldout* sec = AddSectionFoldout(host, "clothes_looks", "Outfit Looks", true))
    {
        UIElement* body = sec->GetContentContainer();
        const auto looks = GetBuiltInCrayonOutfitLooks();
        std::vector<Dropdown::Option> lookOpts;
        lookOpts.reserve(looks.size());
        for (std::size_t i = 0; i < looks.size(); ++i)
            lookOpts.push_back({std::to_string(i), looks[i].DisplayName});

        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Outfit Look", lookOpts, static_cast<int>(m_Draft.OutfitLook),
                "Apply a complete curated outfit look (Top, Bottom, Footwear, Fabric, and Fit)."))
        {
            dd->SetOnValueChanged([this](const std::string& val) {
                const auto l = static_cast<CrayonOutfitLook>(
                    std::clamp(ParseIntSafe(val, 0), 0, static_cast<int>(kCrayonOutfitLookCount) - 1));
                ApplyParamEdit("Apply Outfit Look", [l](Comp& c) { ApplyCrayonOutfitLookToComponent(c, l); }, true);
                SetStatus(std::string("Applied outfit look: ") + CrayonOutfitLookToString(l) + ".");
                ScheduleRebuildControls();
            });
        }
    }

    if (Foldout* sec = AddSectionFoldout(host, "clothes_wardrobe", "Wardrobe & Tailoring", true))
    {
        UIElement* body = sec->GetContentContainer();

        std::vector<Dropdown::Option> topOpts;
        for (std::size_t i = 0; i < kCrayonTopGarmentCount; ++i)
            topOpts.push_back({std::to_string(i), CrayonTopGarmentToString(static_cast<CrayonTopGarment>(i))});
        if (Dropdown* dd = InspectorUI::AddDropdownRow(body, "Top", topOpts, static_cast<int>(m_Draft.TopGarment), "Upper-body garment."))
        {
            dd->SetOnValueChanged([this](const std::string& val) {
                const auto v = static_cast<std::uint8_t>(std::clamp(ParseIntSafe(val, 0), 0, static_cast<int>(kCrayonTopGarmentCount) - 1));
                ApplyParamEdit("Change Top Garment", [v](Comp& c) { c.TopGarment = v; }, true);
            });
        }

        std::vector<Dropdown::Option> bottomOpts;
        for (std::size_t i = 0; i < kCrayonBottomGarmentCount; ++i)
            bottomOpts.push_back({std::to_string(i), CrayonBottomGarmentToString(static_cast<CrayonBottomGarment>(i))});
        if (Dropdown* dd = InspectorUI::AddDropdownRow(body, "Bottom", bottomOpts, static_cast<int>(m_Draft.BottomGarment), "Lower-body garment."))
        {
            dd->SetOnValueChanged([this](const std::string& val) {
                const auto v = static_cast<std::uint8_t>(std::clamp(ParseIntSafe(val, 0), 0, static_cast<int>(kCrayonBottomGarmentCount) - 1));
                ApplyParamEdit("Change Bottom Garment", [v](Comp& c) { c.BottomGarment = v; }, true);
            });
        }

        std::vector<Dropdown::Option> shoeOpts;
        for (std::size_t i = 0; i < kCrayonFootwearCount; ++i)
            shoeOpts.push_back({std::to_string(i), CrayonFootwearToString(static_cast<CrayonFootwear>(i))});
        if (Dropdown* dd = InspectorUI::AddDropdownRow(body, "Footwear", shoeOpts, static_cast<int>(m_Draft.Footwear), "Footwear style."))
        {
            dd->SetOnValueChanged([this](const std::string& val) {
                const auto v = static_cast<std::uint8_t>(std::clamp(ParseIntSafe(val, 0), 0, static_cast<int>(kCrayonFootwearCount) - 1));
                ApplyParamEdit("Change Footwear", [v](Comp& c) { c.Footwear = v; }, true);
            });
        }

        std::vector<Dropdown::Option> fabricOpts;
        for (std::size_t i = 0; i < kCrayonFabricTypeCount; ++i)
            fabricOpts.push_back({std::to_string(i), CrayonFabricTypeToString(static_cast<CrayonFabricType>(i))});
        if (Dropdown* dd = InspectorUI::AddDropdownRow(body, "Fabric", fabricOpts, static_cast<int>(m_Draft.FabricType),
                                                       "Garment material preset (also updates cloth physics defaults)."))
        {
            dd->SetOnValueChanged([this](const std::string& val) {
                const auto f = static_cast<CrayonFabricType>(
                    std::clamp(ParseIntSafe(val, 0), 0, static_cast<int>(kCrayonFabricTypeCount) - 1));
                ApplyParamEdit("Change Fabric", [f](Comp& c) { ApplyCrayonFabricPhysicsToComponent(c, f); }, true);
                ScheduleRebuildControls();
            });
        }

        AddFloatSlider(body, "Fit / Ease", m_Draft.GarmentFit, 0.0f, 1.0f, 0.50f, "",
                       "Garment tailoring from fitted (0) to relaxed (1).",
                       [](Comp& c, float v) { c.GarmentFit = v; });
    }

    if (Foldout* sec = AddSectionFoldout(host, "clothes_physics", "Cloth Physics & Wind", true))
    {
        UIElement* body = sec->GetContentContainer();
        InspectorDrag::AddToggleRow(
            body, "Moving Cloth", m_Draft.MovingCloth,
            [this](bool v) { ApplyParamEdit("Toggle Moving Cloth", [v](Comp& c) { c.MovingCloth = v; }, true); },
            "Enable dynamic cloth drape and wind response.");
        AddFloatSlider(body, "Cloth Stiffness", m_Draft.ClothStiffness, 0.0f, 1.0f, 0.48f, "", "Garment stretch resistance.", [](Comp& c, float v) { c.ClothStiffness = v; });
        AddFloatSlider(body, "Cloth Drape", m_Draft.ClothDrape, 0.0f, 1.0f, 0.62f, "", "Garment drape looseness.", [](Comp& c, float v) { c.ClothDrape = v; });
        AddFloatSlider(body, "Cloth Damping", m_Draft.ClothDamping, 0.0f, 1.0f, 0.35f, "", "Garment velocity damping.", [](Comp& c, float v) { c.ClothDamping = v; });
        AddFloatSlider(body, "Wind Strength", m_Draft.ClothWindStrength, 0.0f, 2.0f, 0.25f, "m/s", "Cloth wind velocity (shown by Scene View gizmo arrow).", [](Comp& c, float v) { c.ClothWindStrength = v; });
        AddFloatSlider(body, "Wind Direction", m_Draft.ClothWindDirectionDeg, -180.0f, 180.0f, 45.0f, "deg", "Horizontal cloth wind yaw angle.", [](Comp& c, float v) { c.ClothWindDirectionDeg = v; });
    }
}

void CrayonHumansPanel::BuildAnimateTab(UIElement* host)
{
    const auto clips = GetBuiltInCrayonMotionClips();
    const auto& currentClip = clips[std::min<std::size_t>(m_Draft.PreviewPose, clips.size() - 1u)];

    if (Foldout* sec = AddSectionFoldout(host, "animate_transport", "Playback & Transport", true))
    {
        UIElement* body = sec->GetContentContainer();
        InspectorUI::AddReadoutRow(
            body, "Active Motion", nullptr,
            std::string(currentClip.DisplayName) + " (" +
                CrayonMotionCategoryToString(currentClip.Category) + ")",
            nullptr);

        if (UIElement* cell = InspectorUI::AddActionRowButtons(body, "crayon-action-row", {
            {m_Draft.AnimatePreview ? "Pause" : "Play", "Play or pause procedural motion preview.", [this] {
                const bool next = !m_Draft.AnimatePreview;
                ApplyParamEdit(next ? "Play Motion" : "Pause Motion", [next](Comp& c) { c.AnimatePreview = next; }, true);
                ScheduleRebuildControls();
            }},
            {"Reset Pose", "Return to Idle Relaxed and reset scrub time.", [this] {
                ApplyParamEdit("Reset Motion Pose", [](Comp& c) {
                    c.PreviewPose = 0u;
                    c.ScrubTime = 0.0f;
                    c.MirrorPose = false;
                }, true);
                SetStatus("Reset motion to Idle Relaxed.");
                ScheduleRebuildControls();
            }},
        }))
            cell->AddClass("crayon-button-group");

        InspectorDrag::AddToggleRow(
            body, "Loop", m_Draft.LoopAnimation,
            [this](bool v) { ApplyParamEdit("Toggle Motion Loop", [v](Comp& c) { c.LoopAnimation = v; }, true); },
            "Loop the active motion clip continuously.");
        InspectorDrag::AddToggleRow(
            body, "Mirror Pose", m_Draft.MirrorPose,
            [this](bool v) { ApplyParamEdit("Toggle Mirror Pose", [v](Comp& c) { c.MirrorPose = v; }, true); },
            "Mirror left and right limbs across the sagittal plane.");

        AddFloatSlider(body, "Speed", m_Draft.PreviewSpeed, 0.0f, 3.0f, 1.0f, "x",
                       "Playback speed multiplier.", [](Comp& c, float v) { c.PreviewSpeed = v; });
        AddFloatSlider(body, "Scrub Time", m_Draft.ScrubTime, 0.0f, 1.0f, 0.0f, "",
                       "Normalized clip cycle time (pauses playback while scrubbing).",
                       [](Comp& c, float v) {
                           c.AnimatePreview = false;
                           c.ScrubTime = v;
                       });
    }

    const auto matches = SearchCrayonMotionClips(m_SearchQuery, m_MotionCategoryFilter);
    if (matches.empty())
    {
        if (Foldout* sec = AddSectionFoldout(host, "animate_empty", "Motion Library (0)", true))
        {
            InspectorUI::AddReadoutRow(sec->GetContentContainer(), "Results", nullptr,
                                       "No motions match the current search and category filter.", nullptr);
        }
        return;
    }

    // Group matching motions by their 14 upstream categories.
    for (std::size_t catIdx = 0; catIdx < kCrayonMotionCategoryCount; ++catIdx)
    {
        const auto cat = static_cast<CrayonMotionCategory>(catIdx);
        std::vector<const CrayonMotionClipInfo*> catClips;
        bool containsActive = false;
        for (const CrayonMotionClipInfo* clip : matches)
        {
            if (clip->Category == cat)
            {
                catClips.push_back(clip);
                if (clip->Index == m_Draft.PreviewPose)
                    containsActive = true;
            }
        }
        if (catClips.empty())
            continue;

        const bool defaultOpen = containsActive || !TrimWhitespaceView(m_SearchQuery).empty() ||
                                 m_MotionCategoryFilter >= 0 || catIdx < 3u;
        const std::string catTitle = std::string(CrayonMotionCategoryToString(cat)) +
                                     " (" + std::to_string(catClips.size()) + ")";
        Foldout* sec = AddSectionFoldout(host, "moves_cat_" + std::to_string(catIdx), catTitle, defaultOpen);
        if (!sec)
            continue;

        auto grid = std::make_unique<UIElement>();
        grid->AddClass("crayon-clip-grid");
        UIElement* gridRaw = grid.get();
        for (const CrayonMotionClipInfo* clip : catClips)
        {
            auto btn = std::make_unique<Button>();
            btn->AddClass("small");
            btn->AddClass("secondary");
            btn->AddClass("crayon-clip-btn");
            if (clip->Index == m_Draft.PreviewPose)
                btn->AddClass("crayon-clip-btn-active");
            btn->SetText(clip->DisplayName);
            btn->SetTooltip(std::string("Play ") + clip->DisplayName + " (" +
                            CrayonMotionCategoryToString(clip->Category) + ")");
            btn->SetOnClick([this, idx = clip->Index, name = clip->DisplayName](UIEvent&) {
                ApplyParamEdit("Select Motion Clip", [idx](Comp& c) {
                    c.PreviewPose = idx;
                    c.AnimatePreview = true;
                }, true);
                SetStatus(std::string("Playing motion: ") + name + ".");
                ScheduleRebuildControls();
            });
            gridRaw->AddChild(std::move(btn));
        }
        sec->GetContentContainer()->AddChild(std::move(grid));
    }
}

void CrayonHumansPanel::BuildExportTab(UIElement* host)
{
    const auto format = static_cast<CrayonExportFormat>(
        std::clamp<int>(m_Draft.ExportFormat, 0, static_cast<int>(kCrayonExportFormatCount) - 1));
    const auto lod = static_cast<CrayonLodQuality>(std::clamp<int>(m_Draft.LodQuality, 0, 4));

    if (Foldout* sec = AddSectionFoldout(host, "export_target", "Export Format & Detail", true))
    {
        UIElement* body = sec->GetContentContainer();
        std::vector<Dropdown::Option> fmtOpts;
        fmtOpts.reserve(kCrayonExportFormatCount);
        for (std::size_t i = 0; i < kCrayonExportFormatCount; ++i)
        {
            const auto f = static_cast<CrayonExportFormat>(i);
            fmtOpts.push_back({std::to_string(i),
                               std::string(CrayonExportFormatToString(f)) + " (" +
                                   CrayonExportFormatExtension(f) + ")"});
        }
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Target Format", fmtOpts, static_cast<int>(m_Draft.ExportFormat),
                "Choose the target export format (GLB, VRM, FBX, glTF, BVH, or OBJ)."))
        {
            dd->SetOnValueChanged([this](const std::string& val) {
                const auto f = static_cast<std::uint8_t>(
                    std::clamp(ParseIntSafe(val, 0), 0, static_cast<int>(kCrayonExportFormatCount) - 1));
                ApplyParamEdit("Change Export Format", [f](Comp& c) { c.ExportFormat = f; }, true);
                ScheduleRebuildControls();
            });
        }

        const std::vector<Dropdown::Option> lodOpts = {
            {"0", "LOD 0 (Close-ups)"},
            {"1", "LOD 1 (Normal play)"},
            {"2", "LOD 2 (Middle distance)"},
            {"3", "LOD 3 (Crowds)"},
            {"4", "Source (Original)"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Detail Level", lodOpts, static_cast<int>(m_Draft.LodQuality),
                "Target LOD for character export."))
        {
            dd->SetOnValueChanged([this](const std::string& val) {
                const auto l = static_cast<std::uint8_t>(std::clamp(ParseIntSafe(val, 1), 0, 4));
                ApplyParamEdit("Change Export LOD", [l](Comp& c) { c.LodQuality = l; }, true);
                ScheduleRebuildControls();
            });
        }

        InspectorUI::AddReadoutRow(
            body, "Format Notes", nullptr,
            std::string(CrayonExportFormatNotes(format)) + " (~" +
                FormatGroupedInteger(CrayonLodEstimatedTriangles(lod)) + " triangles)",
            nullptr);
        InspectorUI::AddReadoutRow(body, "Output Folder", nullptr, "Assets/Exports/CrayonHumans/", nullptr);
    }

    if (Foldout* sec = AddSectionFoldout(host, "export_attribution", "CC BY 4.0 Attribution Credits", true))
    {
        UIElement* body = sec->GetContentContainer();
        if (TextField* tf = InspectorUI::AddTextRow(body, "Title", m_Attribution.Title, "Character title stored in the attribution sidecar."))
        {
            tf->SetOnValueChanged([this](const std::string& v) {
                m_Attribution.Title = v;
                ScheduleRebuildControls();
            });
        }
        if (TextField* tf = InspectorUI::AddTextRow(body, "Author", m_Attribution.Author, "Creator or studio credit."))
        {
            tf->SetOnValueChanged([this](const std::string& v) {
                m_Attribution.Author = v;
                ScheduleRebuildControls();
            });
        }
        if (TextField* tf = InspectorUI::AddTextRow(body, "License", m_Attribution.License, "Attribution license string (CC BY 4.0)."))
        {
            tf->SetOnValueChanged([this](const std::string& v) {
                m_Attribution.License = v;
                ScheduleRebuildControls();
            });
        }
        if (TextField* tf = InspectorUI::AddTextRow(body, "Source URL", m_Attribution.SourceUrl, "Attribution reference URL."))
        {
            tf->SetOnValueChanged([this](const std::string& v) { m_Attribution.SourceUrl = v; });
        }
        if (TextField* tf = InspectorUI::AddTextRow(body, "Credit Note", m_Attribution.Notes, "Required credit line (e.g. Made with Crayon Humans)."))
        {
            tf->SetOnValueChanged([this](const std::string& v) { m_Attribution.Notes = v; });
        }
        InspectorDrag::AddToggleRow(
            body, "Modified Flag", m_Attribution.Modified,
            [this](bool v) {
                m_Attribution.Modified = v;
                ScheduleRebuildControls();
            },
            "Mark whether the character was modified from its source preset.");

        InspectorUI::AddReadoutRow(
            body, "Credit Preview", nullptr,
            FormatAttributionNotice(m_Attribution) + " — " + m_Attribution.Notes, nullptr);

        if (UIElement* cell = InspectorUI::AddActionRowButtons(body, "crayon-action-row", {
            {"Export CC BY 4.0 Sidecar",
             "Write the CC BY 4.0 attribution JSON sidecar to Assets/Exports/CrayonHumans/.",
             [this] { ExportAttributionSidecar(); }},
            {std::string("Export ") + CrayonExportFormatToString(format),
             "Export the selected format along with its CC BY 4.0 attribution sidecar.",
             [this] { ExportSelectedAsset(); }},
        }))
            cell->AddClass("crayon-button-group");
    }
}

void CrayonHumansPanel::RebuildControls()
{
    auto* host = FindById<UIElement>("CrayonControlsHost"_sid).Get();
    if (!host)
        return;
    SyncDraftFromWorld();
    UpdateFramingButtonStates();

    InspectorDrag::FinalizeAndClearLabelDragState();
    host->RemoveAllChildren();

    BuildSearchResultsSection(host);

    switch (m_ActiveTab)
    {
    case Tab::Body:    BuildBodyTab(host); break;
    case Tab::Face:    BuildFaceTab(host); break;
    case Tab::Skin:    BuildSkinTab(host); break;
    case Tab::Hair:    BuildHairTab(host); break;
    case Tab::Clothes: BuildClothesTab(host); break;
    case Tab::Animate: BuildAnimateTab(host); break;
    case Tab::Export:  BuildExportTab(host); break;
    }
}

} // namespace GameEngine::CrayonHumans
