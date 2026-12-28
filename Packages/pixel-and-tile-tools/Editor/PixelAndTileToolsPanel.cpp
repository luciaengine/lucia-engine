#include "PixelAndTileToolsPanel.h"
#include "PixelToolsExporter.h"

#include "AssetCore/AssetTypes.h"
#include "Assets/AssetManager.h"
#include "Components/HierarchyQueries.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/Toggle.h"
#include "UI/InspectorSection.h"
#include "UI/StyleProperties.h"
#include "UndoRedo/History/EditChangeKind.h"
#include "UndoRedo/IEditorCommand.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

namespace GameEngine::PixelAndTileTools
{
namespace
{

static_assert(std::is_trivially_copyable_v<PixelAndTileToolSettings>,
              "PixelAndTileToolSettings snapshots rely on trivial byte-copying for undo/redo.");

std::uint32_t PackRgba8Argb(Rgba8 color)
{
    return (static_cast<std::uint32_t>(color.A) << 24u) |
           (static_cast<std::uint32_t>(color.R) << 16u) |
           (static_cast<std::uint32_t>(color.G) << 8u) |
           static_cast<std::uint32_t>(color.B);
}

void MountScrollContent(ScrollView* scroll, UIElement* content)
{
    if (!scroll)
        return;
    scroll->AddClass("inspector-scrollview");
    if (auto* hbar = scroll->GetHorizontalScrollbar())
        hbar->AddClass("inspector-scroll-horizontal-bar");
    if (content && content->GetParent() == scroll)
    {
        if (auto owned = scroll->TakeChild(content))
            scroll->AddContent(std::move(owned));
    }
}

UIElement& AddSection(UIElement& parent, const std::string& title)
{
    auto section = std::make_unique<InspectorSection>(title);
    section->SetShowEnabledToggle(false);
    section->HideOptions();
    UIElement* body = section->GetContentRoot();
    parent.AddChild(std::move(section));
    return *body;
}

void AddHintLine(UIElement& parent, const std::string& text)
{
    auto label = std::make_unique<Label>();
    label->AddClass("ptt-note");
    label->SetText(text);
    parent.AddChild(std::move(label));
}

PixelAndTileSpawnReport ExecuteTilemapSpawn(const PixelAndTileToolSettings& settings,
                                            const PixelAndTileSceneOverrides& overrides,
                                            const Components::Transform& rootTransform)
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    if (!world)
        return {};
    auto& am = EngineCore::GetInstance().GetAssetManager();
    const std::filesystem::path outDir = am.GetAssetRoot() / "Generated" / "PixelAndTileTools";
    const auto registerAssets = [](const std::vector<std::filesystem::path>& files) {
        Editor::EditorSceneCommands::Get().RegisterImportedAssets(files);
    };
    const PixelAndTileSpawnReport report = SpawnTilemapInWorld(
        *world, settings, overrides, outDir, registerAssets, &am.GetRegistry(), rootTransform);
    Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
    if (report.RootEntity.IsValid())
        Editor::EditorSceneCommands::Get().SelectEntity(report.RootEntity);
    return report;
}

PixelAndTileSpawnReport ExecuteSpriteSpawn(const PixelCanvas& canvas,
                                           const PixelAndTileToolSettings& settings,
                                           const PixelAndTileSceneOverrides& overrides,
                                           const Components::Transform& rootTransform)
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    if (!world)
        return {};
    auto& am = EngineCore::GetInstance().GetAssetManager();
    const std::filesystem::path outDir = am.GetAssetRoot() / "Generated" / "PixelAndTileTools";
    const auto registerAssets = [](const std::vector<std::filesystem::path>& files) {
        Editor::EditorSceneCommands::Get().RegisterImportedAssets(files);
    };
    const PixelAndTileSpawnReport report = ExportAndSpawnSpriteAutoMesh(
        *world, canvas, settings, overrides, outDir, registerAssets, &am.GetRegistry(), rootTransform);
    Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
    if (report.RootEntity.IsValid())
        Editor::EditorSceneCommands::Get().SelectEntity(report.RootEntity);
    return report;
}

void DestroyRoot(ECS::World* world, ECS::EntityHandle root)
{
    if (!world || !root.IsValid() || !world->IsValid(root))
        return;
    Components::DestroySubtree(*world, root);
    Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
}

} // namespace

struct PixelAndTileToolsPanel::SettingsSnapshotState
{
    std::weak_ptr<PixelAndTileToolSettings> Target;
    std::weak_ptr<bool> Alive;
    PixelAndTileToolsPanel* Panel = nullptr;

    static bool Capture(const SettingsSnapshotState& state,
                        Editor::UndoRedoService::SnapshotTarget::Snapshot& outBytes)
    {
        const auto settings = state.Target.lock();
        if (!settings)
            return false;
        outBytes.resize(sizeof(PixelAndTileToolSettings));
        std::memcpy(outBytes.data(), settings.get(), sizeof(PixelAndTileToolSettings));
        return true;
    }

    static bool Apply(const SettingsSnapshotState& state,
                      const Editor::UndoRedoService::SnapshotTarget::Snapshot& bytes)
    {
        const auto settings = state.Target.lock();
        if (!settings || bytes.size() != sizeof(PixelAndTileToolSettings))
            return false;
        std::memcpy(settings.get(), bytes.data(), sizeof(PixelAndTileToolSettings));
        settings->Sanitize();
        return true;
    }

    static void Notify(const SettingsSnapshotState& state, Editor::EditChangeKind kind)
    {
        if (!state.Alive.lock() || !state.Panel)
            return;
        state.Panel->RefreshMetrics();
        if (kind == Editor::EditChangeKind::UndoRedo)
            state.Panel->PostSafeAction([alive = state.Alive, panel = state.Panel] {
                if (alive.lock())
                    panel->RebuildControls();
            });
    }
};

struct PixelAndTileToolsPanel::SpawnTilemapCommand final : public Editor::IEditorCommand
{
    std::weak_ptr<bool> Alive;
    PixelAndTileToolsPanel* Panel = nullptr;
    ECS::EntityHandle OldRoot{};
    Components::Transform RootTransform{};
    PixelAndTileToolSettings OldSettings{};
    PixelAndTileSceneOverrides OldOverrides{};
    bool OldWasSprite = false;
    bool HadOld = false;
    PixelAndTileToolSettings NewSettings{};
    PixelAndTileSceneOverrides NewOverrides{};
    ECS::EntityHandle SpawnedRoot{};

    const char* GetName() const override { return "Spawn Tilemap"; }
    std::string GetDescription() const override { return "Spawn Tilemap"; }

    void Do() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        if (OldRoot.IsValid() && world && world->IsValid(OldRoot))
            DestroyRoot(world, OldRoot);
        const PixelAndTileSpawnReport report = ExecuteTilemapSpawn(NewSettings, NewOverrides, RootTransform);
        SpawnedRoot = report.RootEntity;
        if (Alive.lock() && Panel)
        {
            Panel->m_LastGeneratedRoot = SpawnedRoot;
            Panel->m_LastGeneratedSettings = NewSettings;
            Panel->m_LastGeneratedOverrides = NewOverrides;
            Panel->m_LastGeneratedWasSprite = false;
            Panel->m_HasLastGeneratedSnapshot = SpawnedRoot.IsValid();
            Panel->SetStatus(report.Summary);
        }
    }

    void Undo() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        DestroyRoot(world, SpawnedRoot);
        SpawnedRoot = {};
        if (HadOld && Alive.lock() && Panel)
        {
            const PixelAndTileSpawnReport report = OldWasSprite
                ? ExecuteSpriteSpawn(Panel->m_PreviewCanvas, OldSettings, OldOverrides, RootTransform)
                : ExecuteTilemapSpawn(OldSettings, OldOverrides, RootTransform);
            OldRoot = report.RootEntity;
            Panel->m_LastGeneratedRoot = OldRoot;
            Panel->m_LastGeneratedSettings = OldSettings;
            Panel->m_LastGeneratedOverrides = OldOverrides;
            Panel->m_LastGeneratedWasSprite = OldWasSprite;
            Panel->m_HasLastGeneratedSnapshot = OldRoot.IsValid();
            Panel->SetStatus("Restored previous pixel/tile output.");
        }
        else if (Alive.lock() && Panel)
        {
            Panel->m_LastGeneratedRoot = {};
            Panel->m_HasLastGeneratedSnapshot = false;
            Panel->SetStatus("Removed spawned tilemap.");
        }
    }
};

struct PixelAndTileToolsPanel::SpawnSpriteCommand final : public Editor::IEditorCommand
{
    std::weak_ptr<bool> Alive;
    PixelAndTileToolsPanel* Panel = nullptr;
    ECS::EntityHandle OldRoot{};
    Components::Transform RootTransform{};
    PixelAndTileToolSettings OldSettings{};
    PixelAndTileSceneOverrides OldOverrides{};
    bool OldWasSprite = false;
    bool HadOld = false;
    PixelAndTileToolSettings NewSettings{};
    PixelAndTileSceneOverrides NewOverrides{};
    ECS::EntityHandle SpawnedRoot{};

    const char* GetName() const override { return "Export & Spawn Sprite"; }
    std::string GetDescription() const override { return "Export & Spawn Sprite"; }

    void Do() override
    {
        if (!Alive.lock() || !Panel)
            return;
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        if (OldRoot.IsValid() && world && world->IsValid(OldRoot))
            DestroyRoot(world, OldRoot);
        const PixelAndTileSpawnReport report = ExecuteSpriteSpawn(
            Panel->m_PreviewCanvas, NewSettings, NewOverrides, RootTransform);
        SpawnedRoot = report.RootEntity;
        Panel->m_LastGeneratedRoot = SpawnedRoot;
        Panel->m_LastGeneratedSettings = NewSettings;
        Panel->m_LastGeneratedOverrides = NewOverrides;
        Panel->m_LastGeneratedWasSprite = true;
        Panel->m_HasLastGeneratedSnapshot = SpawnedRoot.IsValid();
        Panel->SetStatus(report.Summary);
    }

    void Undo() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        DestroyRoot(world, SpawnedRoot);
        SpawnedRoot = {};
        if (HadOld && Alive.lock() && Panel)
        {
            const PixelAndTileSpawnReport report = OldWasSprite
                ? ExecuteSpriteSpawn(Panel->m_PreviewCanvas, OldSettings, OldOverrides, RootTransform)
                : ExecuteTilemapSpawn(OldSettings, OldOverrides, RootTransform);
            OldRoot = report.RootEntity;
            Panel->m_LastGeneratedRoot = OldRoot;
            Panel->m_LastGeneratedSettings = OldSettings;
            Panel->m_LastGeneratedOverrides = OldOverrides;
            Panel->m_LastGeneratedWasSprite = OldWasSprite;
            Panel->m_HasLastGeneratedSnapshot = OldRoot.IsValid();
            Panel->SetStatus("Restored previous pixel/tile output.");
        }
        else if (Alive.lock() && Panel)
        {
            Panel->m_LastGeneratedRoot = {};
            Panel->m_HasLastGeneratedSnapshot = false;
            Panel->SetStatus("Removed spawned sprite auto-mesh.");
        }
    }
};

struct PixelAndTileToolsPanel::ClearPixelTileCommand final : public Editor::IEditorCommand
{
    std::weak_ptr<bool> Alive;
    PixelAndTileToolsPanel* Panel = nullptr;
    ECS::EntityHandle TargetRoot{};
    Components::Transform RootTransform{};
    PixelAndTileToolSettings SavedSettings{};
    PixelAndTileSceneOverrides SavedOverrides{};
    bool WasSprite = false;
    bool CanRegenerate = false;

    const char* GetName() const override { return "Clear Pixel/Tile Output"; }
    std::string GetDescription() const override { return "Clear Pixel/Tile Output"; }

    void Do() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        DestroyRoot(world, TargetRoot);
        TargetRoot = {};
        if (Alive.lock() && Panel)
        {
            Panel->m_LastGeneratedRoot = {};
            Panel->m_HasLastGeneratedSnapshot = false;
            Panel->SetStatus("Cleared generated pixel/tile entities from scene.");
        }
    }

    void Undo() override
    {
        if (!CanRegenerate || !Alive.lock() || !Panel)
            return;
        const PixelAndTileSpawnReport report = WasSprite
            ? ExecuteSpriteSpawn(Panel->m_PreviewCanvas, SavedSettings, SavedOverrides, RootTransform)
            : ExecuteTilemapSpawn(SavedSettings, SavedOverrides, RootTransform);
        TargetRoot = report.RootEntity;
        Panel->m_LastGeneratedRoot = TargetRoot;
        Panel->m_LastGeneratedSettings = SavedSettings;
        Panel->m_LastGeneratedOverrides = SavedOverrides;
        Panel->m_LastGeneratedWasSprite = WasSprite;
        Panel->m_HasLastGeneratedSnapshot = TargetRoot.IsValid();
        Panel->SetStatus("Restored cleared pixel/tile output.");
    }
};

PixelAndTileToolsPanel::PixelAndTileToolsPanel()
    : AssetBoundDockPanel("Pixel & Tile Tools", kAssetSourceAlias, kLayoutAssetPath, kStyleAssetPath),
      m_Settings(std::make_shared<PixelAndTileToolSettings>()),
      m_Alive(std::make_shared<bool>(true)),
      m_PreviewCanvas(16, 16, PixelColorMode::Rgba, 1)
{
    m_Settings->Sanitize();
    m_Overrides.Sanitize();
    SeedSampleCanvas();
}

PixelAndTileToolsPanel::~PixelAndTileToolsPanel()
{
    if (m_ActiveEdit)
        m_ActiveEdit.Commit();
    if (m_Alive)
        *m_Alive = false;
}

void PixelAndTileToolsPanel::SeedSampleCanvas()
{
    m_PreviewCanvas.SetSymmetry(m_Settings->Symmetry);
    const Rgba8 outline{24, 28, 40, 255};
    const Rgba8 accent{92, 225, 230, 255};
    m_PreviewCanvas.DrawLineStroke({3, 3}, {12, 3}, outline, true);
    m_PreviewCanvas.DrawLineStroke({3, 3}, {3, 12}, outline, true);
    m_PreviewCanvas.DrawLineStroke({3, 12}, {12, 12}, outline, true);
    m_PreviewCanvas.DrawLineStroke({12, 3}, {12, 12}, outline, true);
    m_PreviewCanvas.FloodFill({7, 7}, accent, 0, false);
    m_PreviewCanvas.ClearHistory();
}

void PixelAndTileToolsPanel::OnLayoutBound()
{
    MountScrollContent(FindById<ScrollView>("PttScroll"_sid).Get(),
                       FindById<UIElement>("PttFields"_sid).Get());

    if (auto* spawnMapBtn = FindById<Button>("PttSpawnTilemapButton"_sid).Get())
        spawnMapBtn->SetOnClick([this](UIEvent&) { SpawnTilemap(); });

    if (auto* exportSpriteBtn = FindById<Button>("PttExportSpriteButton"_sid).Get())
        exportSpriteBtn->SetOnClick([this](UIEvent&) { ExportAndSpawnSprite(); });

    if (auto* exportSpritePngBtn = FindById<Button>("PttExportSpritePngButton"_sid).Get())
        exportSpritePngBtn->SetOnClick([this](UIEvent&) { ExportSpritePngToAssets(); });

    if (auto* clearBtn = FindById<Button>("PttClearButton"_sid).Get())
        clearBtn->SetOnClick([this](UIEvent&) { ClearGenerated(); });

    if (auto* resetButton = FindById<Button>("PttResetButton"_sid).Get())
    {
        resetButton->SetOnClick([this](UIEvent&) {
            PixelAndTileToolSettings defaults;
            defaults.Sanitize();
            m_Overrides = {};
            m_Overrides.Sanitize();
            ApplyImmediateEdit("Reset Pixel & Tile Tool Defaults", defaults);
            PostSafeAction([alive = m_Alive, this] {
                if (alive && *alive)
                    RebuildControls();
            });
        });
    }

    if (auto* addFrameButton = FindById<Button>("PttAddFrameButton"_sid).Get())
    {
        addFrameButton->SetOnClick([this](UIEvent&) {
            m_PreviewCanvas.AddFrame(false);
            RefreshMetrics();
        });
    }

    if (auto* dupFrameButton = FindById<Button>("PttDuplicateFrameButton"_sid).Get())
    {
        dupFrameButton->SetOnClick([this](UIEvent&) {
            m_PreviewCanvas.DuplicateFrame(m_PreviewCanvas.ActiveFrameIndex());
            RefreshMetrics();
        });
    }

    if (auto* stepFrameButton = FindById<Button>("PttStepFrameButton"_sid).Get())
    {
        stepFrameButton->SetOnClick([this](UIEvent&) {
            m_PreviewCanvas.StepFrame(1, true);
            RefreshMetrics();
        });
    }

    if (auto* rerunAutomapButton = FindById<Button>("PttRerunAutomapButton"_sid).Get())
        rerunAutomapButton->SetOnClick([this](UIEvent&) { RefreshMetrics(); });

    RebuildControls();
}

void PixelAndTileToolsPanel::OnLayoutReconciled()
{
    OnLayoutBound();
}

void PixelAndTileToolsPanel::SetStatus(const std::string& message)
{
    if (auto* statusLabel = FindById<Label>("PttSceneStatus"_sid).Get())
        statusLabel->SetText(message);
}

void PixelAndTileToolsPanel::SpawnTilemap()
{
    m_Settings->Sanitize();
    m_Overrides.Sanitize();
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    if (!world)
    {
        SetStatus("No active scene world available.");
        return;
    }

    Components::Transform rootTransform{};
    ECS::EntityHandle oldRoot{};
    bool hadOld = false;
    if (m_Overrides.ReplacePrevious && m_LastGeneratedRoot.IsValid() && world->IsValid(m_LastGeneratedRoot))
    {
        if (const auto* existingXf = world->GetComponent<Components::Transform>(m_LastGeneratedRoot))
            rootTransform = *existingXf;
        oldRoot = m_LastGeneratedRoot;
        hadOld = m_HasLastGeneratedSnapshot;
    }

    auto cmd = std::make_unique<SpawnTilemapCommand>();
    cmd->Alive = m_Alive;
    cmd->Panel = this;
    cmd->OldRoot = oldRoot;
    cmd->RootTransform = rootTransform;
    cmd->OldSettings = m_LastGeneratedSettings;
    cmd->OldOverrides = m_LastGeneratedOverrides;
    cmd->OldWasSprite = m_LastGeneratedWasSprite;
    cmd->HadOld = hadOld;
    cmd->NewSettings = *m_Settings;
    cmd->NewOverrides = m_Overrides;

    if (m_Undo)
        m_Undo->Execute(std::move(cmd));
    else
        cmd->Do();
}

void PixelAndTileToolsPanel::ExportAndSpawnSprite()
{
    m_Settings->Sanitize();
    m_Overrides.Sanitize();
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    if (!world)
    {
        SetStatus("No active scene world available.");
        return;
    }

    Components::Transform rootTransform{};
    ECS::EntityHandle oldRoot{};
    bool hadOld = false;
    if (m_Overrides.ReplacePrevious && m_LastGeneratedRoot.IsValid() && world->IsValid(m_LastGeneratedRoot))
    {
        if (const auto* existingXf = world->GetComponent<Components::Transform>(m_LastGeneratedRoot))
            rootTransform = *existingXf;
        oldRoot = m_LastGeneratedRoot;
        hadOld = m_HasLastGeneratedSnapshot;
    }

    auto cmd = std::make_unique<SpawnSpriteCommand>();
    cmd->Alive = m_Alive;
    cmd->Panel = this;
    cmd->OldRoot = oldRoot;
    cmd->RootTransform = rootTransform;
    cmd->OldSettings = m_LastGeneratedSettings;
    cmd->OldOverrides = m_LastGeneratedOverrides;
    cmd->OldWasSprite = m_LastGeneratedWasSprite;
    cmd->HadOld = hadOld;
    cmd->NewSettings = *m_Settings;
    cmd->NewOverrides = m_Overrides;

    if (m_Undo)
        m_Undo->Execute(std::move(cmd));
    else
        cmd->Do();
}

void PixelAndTileToolsPanel::ExportSpritePngToAssets()
{
    const std::filesystem::path assetsRoot = EngineCore::GetInstance().GetAssetManager().GetSourceRoot("assets");
    if (assetsRoot.empty())
    {
        SetStatus("Project assets source root is unavailable.");
        return;
    }

    const std::filesystem::path outputPath = assetsRoot / "Sprites" / "pixel_sprite_sheet.png";
    std::uint32_t outW = 0u;
    std::uint32_t outH = 0u;
    std::string error;
    if (!ExportCanvasSpriteSheetToPng(m_PreviewCanvas, outputPath, 1u, &outW, &outH, &error))
    {
        SetStatus("Sprite PNG export failed: " + error);
        return;
    }

    Editor::EditorSceneCommands::Get().RegisterImportedAssets({outputPath});
    SetStatus("Exported " + std::to_string(outW) + "x" + std::to_string(outH) +
              " sprite PNG to Assets/Sprites/pixel_sprite_sheet.png.");
}

void PixelAndTileToolsPanel::ClearGenerated()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    if (!world || !m_LastGeneratedRoot.IsValid() || !world->IsValid(m_LastGeneratedRoot))
    {
        SetStatus("No generated pixel/tile entities to clear.");
        return;
    }

    auto cmd = std::make_unique<ClearPixelTileCommand>();
    cmd->Alive = m_Alive;
    cmd->Panel = this;
    cmd->TargetRoot = m_LastGeneratedRoot;
    if (const auto* existingXf = world->GetComponent<Components::Transform>(m_LastGeneratedRoot))
        cmd->RootTransform = *existingXf;
    cmd->SavedSettings = m_LastGeneratedSettings;
    cmd->SavedOverrides = m_LastGeneratedOverrides;
    cmd->WasSprite = m_LastGeneratedWasSprite;
    cmd->CanRegenerate = m_HasLastGeneratedSnapshot;

    if (m_Undo)
        m_Undo->Execute(std::move(cmd));
    else
        cmd->Do();
}

void PixelAndTileToolsPanel::BeginEdit(const std::string& label)
{
    if (!m_Undo || m_ActiveEdit)
        return;

    SettingsSnapshotState state{m_Settings, m_Alive, this};
    Editor::UndoRedoService::SnapshotTarget target(
        state,
        &SettingsSnapshotState::Capture,
        &SettingsSnapshotState::Apply,
        &SettingsSnapshotState::Notify);
    m_ActiveEdit = m_Undo->BeginInteractiveEdit(label, std::move(target));
}

void PixelAndTileToolsPanel::CommitEdit()
{
    if (m_ActiveEdit)
        m_ActiveEdit.Commit();
}

void PixelAndTileToolsPanel::ApplyImmediateEdit(const std::string& label,
                                                const PixelAndTileToolSettings& nextSettings)
{
    if (*m_Settings == nextSettings)
        return;

    if (m_Undo)
    {
        SettingsSnapshotState state{m_Settings, m_Alive, this};
        Editor::UndoRedoService::SnapshotTarget target(
            state,
            &SettingsSnapshotState::Capture,
            &SettingsSnapshotState::Apply,
            &SettingsSnapshotState::Notify);
        auto edit = m_Undo->BeginInteractiveEdit(label, std::move(target));
        edit.Preview([this, &nextSettings] {
            *m_Settings = nextSettings;
            m_Settings->Sanitize();
        });
        edit.Commit();
    }
    else
    {
        *m_Settings = nextSettings;
        m_Settings->Sanitize();
    }

    m_PreviewCanvas.SetSymmetry(m_Settings->Symmetry);
    RefreshMetrics();
}

void PixelAndTileToolsPanel::RefreshMetrics()
{
    ToolPreviewMetrics metrics;

    const HexGridLayout hexLayout{
        m_Settings->Orientation,
        {m_Settings->HexSize, m_Settings->HexSize},
        {0.0f, 0.0f}};
    const std::vector<HexCube> spiral = HexSpiral({0, 0, 0}, m_Settings->HexSpiralRadius);
    metrics.HexSpiralCells = spiral.size();
    (void)HexToPixel(HexAxial{1, -1}, hexLayout);

    const DiamondGridLayout diamondLayout{
        m_Settings->DiamondTileWidth,
        m_Settings->DiamondTileHeight,
        {0.0f, 0.0f},
        m_Settings->StaggerAxis,
        m_Settings->StaggerIndex};
    const std::vector<DiamondCell> visible =
        EnumerateVisibleDiamondCells({0.0f, 0.0f, 320.0f, 200.0f}, diamondLayout, 0, 0, 16, 16);
    metrics.VisibleDiamondCells = visible.size();

    const std::array<PixelPoint, 5> sampleStroke = {
        PixelPoint{1, 1}, PixelPoint{2, 1}, PixelPoint{2, 2}, PixelPoint{3, 2}, PixelPoint{3, 3}};
    metrics.RawStrokePoints = sampleStroke.size();
    metrics.CleanStrokePoints = m_Settings->PixelPerfectStroke
        ? RemovePixelPerfectCorners(sampleStroke).size()
        : sampleStroke.size();
    metrics.OpaquePixels = m_PreviewCanvas.CountOpaquePixels(m_PreviewCanvas.ActiveFrameIndex(),
                                                             static_cast<std::uint8_t>(m_Settings->AlphaThreshold));

    const std::vector<std::uint8_t> alphaMask =
        m_PreviewCanvas.ExtractAlphaMask(m_PreviewCanvas.ActiveFrameIndex());
    const SpriteImageView view{
        static_cast<std::uint32_t>(m_PreviewCanvas.Width()),
        static_cast<std::uint32_t>(m_PreviewCanvas.Height()),
        alphaMask};
    const AutoMeshSettings meshSettings{
        static_cast<std::uint8_t>(m_Settings->AlphaThreshold),
        m_Settings->MeshPaddingPixels,
        m_Settings->MeshSimplifyEpsilon,
        false};
    const SpriteTriangleMesh mesh = BuildSpriteAutoMesh(view, meshSettings);
    metrics.MeshContourCount = mesh.Contours.size();
    metrics.MeshVertexCount = mesh.Vertices.size();
    metrics.MeshTriangleCount = mesh.TriangleCount();

    const std::array<BoneSegment2D, 2> bones = {
        BoneSegment2D{0, {8.0f, 3.0f}, {8.0f, 8.0f}, 0.0f},
        BoneSegment2D{1, {8.0f, 8.0f}, {8.0f, 13.0f}, 0.0f},
    };
    const SkinWeightSettings weightSettings{
        2.0f, 0.25f, m_Settings->SkinPruneThreshold, m_Settings->SkinSmoothIterations, 0.35f};
    const std::vector<SkinWeightEntry> weights = ComputeBoneSkinWeights(mesh, bones, weightSettings);
    for (const SkinWeightEntry& entry : weights)
        metrics.MaxBoneInfluences = std::max(metrics.MaxBoneInfluences, entry.InfluenceCount);

    TileMapDocument map = BuildSampleTileMapDocument();
    const std::vector<AutomapRule> rules =
        BuildSampleAutomapRules(m_Settings->AutomapProbability, m_Settings->AutomapEnableScatter);
    const CompiledRuleSet compiled = CompileAutomapRules(rules, map);
    const AutomapRunSettings runSettings{
        static_cast<std::uint64_t>(std::max(0, m_Settings->AutomapSeed)),
        true,
        true,
        m_Settings->AutomapEnableScatter};
    const AutomapResult automap = ApplyAutomapRules(map, compiled, runSettings);
    metrics.AutomapRules = compiled.Rules.size();
    metrics.AutomapMatches = automap.MatchesFound;
    metrics.AutomapTilesStamped = automap.TilesStamped;

    m_LastMetrics = metrics;

    if (auto* coordsLabel = FindById<Label>("PttMetricsCoords"_sid).Get())
    {
        coordsLabel->SetText(
            "Grid: Hex spiral " + std::to_string(metrics.HexSpiralCells) +
            " cells | Diamond visible " + std::to_string(metrics.VisibleDiamondCells) + " cells");
    }

    if (auto* canvasLabel = FindById<Label>("PttMetricsCanvas"_sid).Get())
    {
        const std::size_t pruned = metrics.RawStrokePoints - metrics.CleanStrokePoints;
        canvasLabel->SetText(
            "Canvas: " + std::to_string(m_PreviewCanvas.Width()) + "x" +
            std::to_string(m_PreviewCanvas.Height()) +
            " | Frame " + std::to_string(m_PreviewCanvas.ActiveFrameIndex() + 1u) + "/" +
            std::to_string(m_PreviewCanvas.FrameCount()) +
            " | Opaque " + std::to_string(metrics.OpaquePixels) +
            " | L-corners pruned " + std::to_string(pruned));
    }

    if (auto* meshLabel = FindById<Label>("PttMetricsMesh"_sid).Get())
    {
        meshLabel->SetText(
            "Mesh: " + std::to_string(metrics.MeshContourCount) + " contours | " +
            std::to_string(metrics.MeshVertexCount) + " verts | " +
            std::to_string(metrics.MeshTriangleCount) + " tris | Max weights " +
            std::to_string(metrics.MaxBoneInfluences));
    }

    if (auto* automapLabel = FindById<Label>("PttMetricsAutomap"_sid).Get())
    {
        automapLabel->SetText(
            "Automap: " + std::to_string(metrics.AutomapRules) + " rules | " +
            std::to_string(metrics.AutomapMatches) + " matches | " +
            std::to_string(metrics.AutomapTilesStamped) + " tiles stamped");
    }
}

void PixelAndTileToolsPanel::RebuildControls()
{
    auto* fields = FindById<UIElement>("PttFields"_sid).Get();
    if (!fields)
        return;

    InspectorDrag::FinalizeAndClearLabelDragState();
    fields->RemoveAllChildren();

    BuildSceneSection(*fields);
    BuildHexDiamondSection(*fields);
    BuildPixelArtSection(*fields);
    BuildSpriteMeshSection(*fields);
    BuildAutomapSection(*fields);
    RefreshMetrics();
}

void PixelAndTileToolsPanel::BuildSceneSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Scene Output & Replacements");
    AddHintLine(body, "Leave override slots empty to generate procedural tile meshes or export the built-in pixel canvas. Assign any Texture, Model, Prefab, or Material to replace outputs.");

    const std::vector<Dropdown::Option> boardOptions = {
        {"0", std::string(TileBoardModeLabel(TileBoardMode::AutomappedGrid))},
        {"1", std::string(TileBoardModeLabel(TileBoardMode::HexSpiralBoard))},
    };
    if (Dropdown* boardDrop = InspectorUI::AddDropdownRow(
            &body, "Board Mode", boardOptions, static_cast<int>(m_Overrides.BoardMode),
            "Choose between the automapped rectangular tile grid and a hexagonal spiral board."))
    {
        boardDrop->SetOnValueChanged([this](const std::string& value) {
            m_Overrides.BoardMode = (value == "1") ? TileBoardMode::HexSpiralBoard : TileBoardMode::AutomappedGrid;
        });
    }

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Replace Previous", "Replace the last spawned tilemap or sprite root instead of creating another one.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Overrides.ReplacePrevious))
            toggle->SetOnValueChanged([this](bool enabled) { m_Overrides.ReplacePrevious = enabled; });
    }

    auto sizeRow = InspectorDrag::AddFloatSliderRow(
        &body, "Tile World Size", m_Overrides.TileWorldSize, 0.25f, 8.0f,
        [this](float v) { m_Overrides.TileWorldSize = v; },
        [this](float v) { m_Overrides.TileWorldSize = v; m_Overrides.Sanitize(); },
        "World-space width/radius of spawned tiles.");
    InspectorDrag::SetupLabelDragSlider(sizeRow.Label, sizeRow.Slider, nullptr, nullptr, m_Overrides.TileWorldSize);

    auto elevRow = InspectorDrag::AddFloatSliderRow(
        &body, "Tile Elevation", m_Overrides.TileElevation, 0.05f, 4.0f,
        [this](float v) { m_Overrides.TileElevation = v; },
        [this](float v) { m_Overrides.TileElevation = v; m_Overrides.Sanitize(); },
        "Height of generated tile blocks and hex prisms.");
    InspectorDrag::SetupLabelDragSlider(elevRow.Label, elevRow.Slider, nullptr, nullptr, m_Overrides.TileElevation);

    AssetRegistry* registry = &EngineCore::GetInstance().GetAssetManager().GetRegistry();
    const std::vector<AssetType> objectTypes = {AssetType::Model, AssetType::Prefab};

    InspectorUI::AddAssetFieldRow(&body, "Source Sprite", m_Overrides.SourceSpriteTexture,
                                  {AssetType::Texture}, registry,
                                  [this](const GUID& g) { m_Overrides.SourceSpriteTexture = g; },
                                  nullptr, "Optional Texture used for sprite auto-meshing instead of the built-in canvas.");
    InspectorUI::AddAssetFieldRow(&body, "Terrain Tile", m_Overrides.TerrainTileAsset,
                                  objectTypes, registry,
                                  [this](const GUID& g) { m_Overrides.TerrainTileAsset = g; },
                                  nullptr, "Optional Model or Prefab replacing terrain or hex tiles.");
    InspectorUI::AddAssetFieldRow(&body, "Edge Trim", m_Overrides.EdgeTileAsset,
                                  objectTypes, registry,
                                  [this](const GUID& g) { m_Overrides.EdgeTileAsset = g; },
                                  nullptr, "Optional Model or Prefab replacing automapped edge trim tiles.");
    InspectorUI::AddAssetFieldRow(&body, "Scatter Prop", m_Overrides.PropTileAsset,
                                  objectTypes, registry,
                                  [this](const GUID& g) { m_Overrides.PropTileAsset = g; },
                                  nullptr, "Optional Model or Prefab replacing automapped scatter prop tiles.");
    InspectorUI::AddAssetFieldRow(&body, "Tile Material", m_Overrides.TileMaterialAsset,
                                  {AssetType::Material}, registry,
                                  [this](const GUID& g) { m_Overrides.TileMaterialAsset = g; },
                                  nullptr, "Optional Material override applied to generated tile or auto-mesh surfaces.");
}

void PixelAndTileToolsPanel::BuildHexDiamondSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Hex & Diamond Coordinates");
    AddHintLine(body, "Axial/cube hex picking, offset parity conversions, rings/spirals, and staggered diamond bounds.");

    const std::vector<Dropdown::Option> orientOptions = {
        {"0", "Pointy-Top"},
        {"1", "Flat-Top"},
    };
    if (Dropdown* orientDrop = InspectorUI::AddDropdownRow(
            &body, "Hex Orientation", orientOptions, static_cast<int>(m_Settings->Orientation),
            "Select pointy-top or flat-top hexagonal basis vectors."))
    {
        orientDrop->SetOnValueChanged([this](const std::string& value) {
            PixelAndTileToolSettings next = *m_Settings;
            next.Orientation = (value == "1") ? HexOrientation::FlatTop : HexOrientation::PointyTop;
            ApplyImmediateEdit("Change Hex Orientation", next);
        });
    }

    const std::vector<Dropdown::Option> offsetOptions = {
        {"0", "Odd-R"},
        {"1", "Even-R"},
        {"2", "Odd-Q"},
        {"3", "Even-Q"},
    };
    if (Dropdown* offsetDrop = InspectorUI::AddDropdownRow(
            &body, "Offset Layout", offsetOptions, static_cast<int>(m_Settings->OffsetLayout),
            "Select staggered row/column offset parity layout."))
    {
        offsetDrop->SetOnValueChanged([this](const std::string& value) {
            PixelAndTileToolSettings next = *m_Settings;
            if (value == "0")
                next.OffsetLayout = HexOffsetLayout::OddR;
            else if (value == "1")
                next.OffsetLayout = HexOffsetLayout::EvenR;
            else if (value == "2")
                next.OffsetLayout = HexOffsetLayout::OddQ;
            else if (value == "3")
                next.OffsetLayout = HexOffsetLayout::EvenQ;
            ApplyImmediateEdit("Change Hex Offset Layout", next);
        });
    }

    auto addFloatSlider = [this, &body](const std::string& label,
                                        float current,
                                        float low,
                                        float high,
                                        float* memberPtr,
                                        const char* tooltip) {
        auto onPreview = [this, label, memberPtr](float value) {
            BeginEdit("Grid: " + label);
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, value] { *memberPtr = value; });
            else
            {
                *memberPtr = value;
                RefreshMetrics();
            }
        };
        auto onCommit = [this, memberPtr](float value) {
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, value] { *memberPtr = value; });
            else
                *memberPtr = value;
            m_Settings->Sanitize();
            CommitEdit();
            RefreshMetrics();
        };
        auto row = InspectorDrag::AddFloatSliderRow(&body, label, current, low, high, onPreview, onCommit, tooltip);
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, current);
    };

    addFloatSlider("Hex Size", m_Settings->HexSize, 8.0f, 96.0f, &m_Settings->HexSize,
                   "Outer radius of hex tiles in pixels.");

    auto onRadiusPreview = [this](float value) {
        BeginEdit("Grid: Spiral Radius");
        const int radius = std::clamp(static_cast<int>(value + 0.5f), 0, 12);
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, radius] { m_Settings->HexSpiralRadius = radius; });
        else
        {
            m_Settings->HexSpiralRadius = radius;
            RefreshMetrics();
        }
    };
    auto onRadiusCommit = [this](float value) {
        const int radius = std::clamp(static_cast<int>(value + 0.5f), 0, 12);
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, radius] { m_Settings->HexSpiralRadius = radius; });
        else
            m_Settings->HexSpiralRadius = radius;
        m_Settings->Sanitize();
        CommitEdit();
        RefreshMetrics();
    };
    auto radiusRow = InspectorDrag::AddFloatSliderRow(
        &body, "Spiral Radius", static_cast<float>(m_Settings->HexSpiralRadius), 0.0f, 8.0f,
        onRadiusPreview, onRadiusCommit, "Radius used for spiral hex enumeration.");
    InspectorDrag::SetupLabelDragSlider(radiusRow.Label, radiusRow.Slider, nullptr, nullptr,
                                        static_cast<float>(m_Settings->HexSpiralRadius));

    addFloatSlider("Diamond Width", m_Settings->DiamondTileWidth, 16.0f, 160.0f, &m_Settings->DiamondTileWidth,
                   "Full diamond tile width in pixels.");
    addFloatSlider("Diamond Height", m_Settings->DiamondTileHeight, 8.0f, 96.0f, &m_Settings->DiamondTileHeight,
                   "Full diamond tile height in pixels.");
}

void PixelAndTileToolsPanel::BuildPixelArtSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Pixel-Art Canvas & Palette");
    AddHintLine(body, "Multi-frame RGBA/indexed canvas with L-corner removal, scanline flood fill, and symmetry.");

    const std::vector<Dropdown::Option> symmetryOptions = {
        {"0", "None"},
        {"1", "Horizontal"},
        {"2", "Vertical"},
        {"3", "Both"},
    };
    if (Dropdown* symDrop = InspectorUI::AddDropdownRow(
            &body, "Symmetry", symmetryOptions, static_cast<int>(m_Settings->Symmetry),
            "Mirror strokes and fills horizontally, vertically, or on both axes."))
    {
        symDrop->SetOnValueChanged([this](const std::string& value) {
            PixelAndTileToolSettings next = *m_Settings;
            if (value == "0")
                next.Symmetry = SymmetryMode::None;
            else if (value == "1")
                next.Symmetry = SymmetryMode::Horizontal;
            else if (value == "2")
                next.Symmetry = SymmetryMode::Vertical;
            else if (value == "3")
                next.Symmetry = SymmetryMode::Both;
            ApplyImmediateEdit("Change Pixel Symmetry", next);
        });
    }

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Pixel-Perfect L-Corners", "Strip redundant orthogonal L-corner pixels on diagonal strokes.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Settings->PixelPerfectStroke))
        {
            toggle->SetOnValueChanged([this](bool enabled) {
                PixelAndTileToolSettings next = *m_Settings;
                next.PixelPerfectStroke = enabled;
                ApplyImmediateEdit("Toggle Pixel-Perfect Stroke", next);
            });
        }
    }

    auto strip = std::make_unique<UIElement>();
    strip->AddClass("ptt-swatch-strip");
    for (const Rgba8& entry : m_PreviewCanvas.Palette().Colors())
    {
        auto chip = std::make_unique<UIElement>();
        chip->AddClass("ptt-swatch-chip");
        chip->Style().Set(Style::BackgroundColor, PackRgba8Argb(entry));
        strip->AddChild(std::move(chip));
    }
    body.AddChild(std::move(strip));
}

void PixelAndTileToolsPanel::BuildSpriteMeshSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Sprite Auto-Meshing & Skin Weights");
    AddHintLine(body, "Alpha contour extraction, outward padding, RDP simplification, ear-clipping, and normalized bone weights.");

    auto addSlider = [this, &body](const std::string& label,
                                   float current,
                                   float low,
                                   float high,
                                   float* memberPtr,
                                   const char* tooltip) {
        auto onPreview = [this, label, memberPtr](float value) {
            BeginEdit("AutoMesh: " + label);
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, value] { *memberPtr = value; });
            else
            {
                *memberPtr = value;
                RefreshMetrics();
            }
        };
        auto onCommit = [this, memberPtr](float value) {
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, value] { *memberPtr = value; });
            else
                *memberPtr = value;
            m_Settings->Sanitize();
            CommitEdit();
            RefreshMetrics();
        };
        auto row = InspectorDrag::AddFloatSliderRow(&body, label, current, low, high, onPreview, onCommit, tooltip);
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, current);
    };

    auto onAlphaPreview = [this](float value) {
        BeginEdit("AutoMesh: Alpha Threshold");
        const int threshold = std::clamp(static_cast<int>(value + 0.5f), 1, 255);
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, threshold] { m_Settings->AlphaThreshold = threshold; });
        else
        {
            m_Settings->AlphaThreshold = threshold;
            RefreshMetrics();
        }
    };
    auto onAlphaCommit = [this](float value) {
        const int threshold = std::clamp(static_cast<int>(value + 0.5f), 1, 255);
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, threshold] { m_Settings->AlphaThreshold = threshold; });
        else
            m_Settings->AlphaThreshold = threshold;
        m_Settings->Sanitize();
        CommitEdit();
        RefreshMetrics();
    };
    auto alphaRow = InspectorDrag::AddFloatSliderRow(
        &body, "Alpha Threshold", static_cast<float>(m_Settings->AlphaThreshold), 1.0f, 255.0f,
        onAlphaPreview, onAlphaCommit, "Minimum alpha byte considered solid during contour extraction.");
    InspectorDrag::SetupLabelDragSlider(alphaRow.Label, alphaRow.Slider, nullptr, nullptr,
                                        static_cast<float>(m_Settings->AlphaThreshold));

    addSlider("Outward Padding", m_Settings->MeshPaddingPixels, 0.0f, 4.0f, &m_Settings->MeshPaddingPixels,
              "Miter-clamped outward normal expansion in pixels.");
    addSlider("RDP Epsilon", m_Settings->MeshSimplifyEpsilon, 0.0f, 4.0f, &m_Settings->MeshSimplifyEpsilon,
              "Ramer-Douglas-Peucker simplification tolerance in pixels.");

    auto onSmoothPreview = [this](float value) {
        BeginEdit("AutoMesh: Weight Smoothing");
        const int iterations = std::clamp(static_cast<int>(value + 0.5f), 0, 12);
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, iterations] { m_Settings->SkinSmoothIterations = iterations; });
        else
        {
            m_Settings->SkinSmoothIterations = iterations;
            RefreshMetrics();
        }
    };
    auto onSmoothCommit = [this](float value) {
        const int iterations = std::clamp(static_cast<int>(value + 0.5f), 0, 12);
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, iterations] { m_Settings->SkinSmoothIterations = iterations; });
        else
            m_Settings->SkinSmoothIterations = iterations;
        m_Settings->Sanitize();
        CommitEdit();
        RefreshMetrics();
    };
    auto smoothRow = InspectorDrag::AddFloatSliderRow(
        &body, "Smooth Passes", static_cast<float>(m_Settings->SkinSmoothIterations), 0.0f, 8.0f,
        onSmoothPreview, onSmoothCommit, "Laplacian neighbor smoothing passes over bone weights.");
    InspectorDrag::SetupLabelDragSlider(smoothRow.Label, smoothRow.Slider, nullptr, nullptr,
                                        static_cast<float>(m_Settings->SkinSmoothIterations));

    addSlider("Prune Threshold", m_Settings->SkinPruneThreshold, 0.0f, 0.25f, &m_Settings->SkinPruneThreshold,
              "Minimum normalized bone weight kept before re-normalizing.");
}

void PixelAndTileToolsPanel::BuildAutomapSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Rule-Based Tile Automapping");
    AddHintLine(body, "Sparse AnyOf/NoneOf multi-layer pattern matching with deterministic seeded stamping.");

    auto onSeedPreview = [this](float value) {
        BeginEdit("Automap: Seed");
        const int seed = std::clamp(static_cast<int>(value + 0.5f), 0, 99999);
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, seed] { m_Settings->AutomapSeed = seed; });
        else
        {
            m_Settings->AutomapSeed = seed;
            RefreshMetrics();
        }
    };
    auto onSeedCommit = [this](float value) {
        const int seed = std::clamp(static_cast<int>(value + 0.5f), 0, 99999);
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, seed] { m_Settings->AutomapSeed = seed; });
        else
            m_Settings->AutomapSeed = seed;
        m_Settings->Sanitize();
        CommitEdit();
        RefreshMetrics();
    };
    auto seedRow = InspectorDrag::AddFloatSliderRow(
        &body, "Random Seed", static_cast<float>(m_Settings->AutomapSeed), 0.0f, 4096.0f,
        onSeedPreview, onSeedCommit, "Deterministic seed for probability checks and scatter selection.");
    InspectorDrag::SetupLabelDragSlider(seedRow.Label, seedRow.Slider, nullptr, nullptr,
                                        static_cast<float>(m_Settings->AutomapSeed));

    auto onProbPreview = [this](float value) {
        BeginEdit("Automap: Rule Probability");
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, value] { m_Settings->AutomapProbability = value; });
        else
        {
            m_Settings->AutomapProbability = value;
            RefreshMetrics();
        }
    };
    auto onProbCommit = [this](float value) {
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, value] { m_Settings->AutomapProbability = value; });
        else
            m_Settings->AutomapProbability = value;
        m_Settings->Sanitize();
        CommitEdit();
        RefreshMetrics();
    };
    auto probRow = InspectorDrag::AddFloatSliderRow(
        &body, "Rule Probability", m_Settings->AutomapProbability, 0.0f, 1.0f,
        onProbPreview, onProbCommit, "Probability for optional scatter prop rules.");
    InspectorDrag::SetupLabelDragSlider(probRow.Label, probRow.Slider, nullptr, nullptr,
                                        m_Settings->AutomapProbability);

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Enable Scatter", "Allow weighted random selection among scatter output candidates.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Settings->AutomapEnableScatter))
        {
            toggle->SetOnValueChanged([this](bool enabled) {
                PixelAndTileToolSettings next = *m_Settings;
                next.AutomapEnableScatter = enabled;
                ApplyImmediateEdit("Toggle Automap Scatter", next);
            });
        }
    }
}

} // namespace GameEngine::PixelAndTileTools
