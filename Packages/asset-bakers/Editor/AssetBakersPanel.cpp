#include "AssetBakersPanel.h"
#include "AssetBakerExporter.h"

#include "AssetCore/AssetTypes.h"
#include "Assets/AssetManager.h"
#include "Assets/ModelAsset.h"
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
#include "UndoRedo/History/EditChangeKind.h"
#include "UndoRedo/IEditorCommand.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

namespace GameEngine::AssetBakers
{
namespace
{

static_assert(std::is_trivially_copyable_v<AssetBakersSettings>,
              "AssetBakersSettings snapshots rely on trivial byte-copying for undo/redo.");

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
    label->AddClass("asset-bakers-note");
    label->SetText(text);
    parent.AddChild(std::move(label));
}

bool TryExtractMeshDataFromLoadedModel(const GUID& modelGuid, MeshData& outMesh)
{
    if (modelGuid.IsNull())
        return false;
    auto& am = EngineCore::GetInstance().GetAssetManager();
    auto model = std::dynamic_pointer_cast<ModelAsset>(am.GetAsset(modelGuid));
    if (!model || model->GetMeshCount() == 0u)
        return false;

    MeshData merged;
    for (const Mesh& mesh : model->GetMeshes())
    {
        const std::uint32_t base = static_cast<std::uint32_t>(merged.Positions.size());
        for (const Vertex& v : mesh.Vertices)
        {
            merged.Positions.emplace_back(v.Position[0], v.Position[1], v.Position[2]);
            merged.Normals.emplace_back(v.Normal[0], v.Normal[1], v.Normal[2]);
            merged.TexCoords.emplace_back(v.TexCoords[0], v.TexCoords[1]);
        }
        for (const std::uint32_t idx : mesh.Indices)
            merged.Indices.push_back(base + idx);
    }
    if (!merged.IsValid())
        return false;
    merged.ComputeVertexNormalsIfMissing();
    merged.Sanitize();
    outMesh = std::move(merged);
    return true;
}

AssetBakerExportReport ExecuteBakeAndExport(const AssetBakersSettings& settings,
                                            const AssetBakerIoSettings& io,
                                            const Components::Transform& rootTransform)
{
    ECS::World* world = io.SpawnInScene ? EngineCore::GetInstance().EnsurePrimaryWorld() : nullptr;
    auto& am = EngineCore::GetInstance().GetAssetManager();
    const std::filesystem::path outDir = am.GetAssetRoot() / "Generated" / "AssetBakers";
    const auto registerAssets = [](const std::vector<std::filesystem::path>& files) {
        Editor::EditorSceneCommands::Get().RegisterImportedAssets(files);
    };

    MeshData loadedModelMesh;
    const MeshData* explicitMesh = nullptr;
    if (!io.SourceModelAsset.IsNull() && TryExtractMeshDataFromLoadedModel(io.SourceModelAsset, loadedModelMesh))
        explicitMesh = &loadedModelMesh;

    const AssetBakerExportReport report = RunAssetBakerAndExport(
        world, settings, io, outDir, registerAssets, &am.GetRegistry(), explicitMesh, rootTransform);
    if (world && report.RootEntity.IsValid())
    {
        Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
        Editor::EditorSceneCommands::Get().SelectEntity(report.RootEntity);
    }
    return report;
}

void DestroyBakeRoot(ECS::World* world, ECS::EntityHandle root)
{
    if (!world || !root.IsValid() || !world->IsValid(root))
        return;
    Components::DestroySubtree(*world, root);
    Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
}

} // namespace

struct AssetBakersPanel::SettingsSnapshotState
{
    std::weak_ptr<AssetBakersSettings> Target;
    std::weak_ptr<bool> Alive;
    AssetBakersPanel* Panel = nullptr;

    static bool Capture(const SettingsSnapshotState& state,
                        Editor::UndoRedoService::SnapshotTarget::Snapshot& outBytes)
    {
        const auto settings = state.Target.lock();
        if (!settings)
            return false;
        outBytes.resize(sizeof(AssetBakersSettings));
        std::memcpy(outBytes.data(), settings.get(), sizeof(AssetBakersSettings));
        return true;
    }

    static bool Apply(const SettingsSnapshotState& state,
                      const Editor::UndoRedoService::SnapshotTarget::Snapshot& bytes)
    {
        const auto settings = state.Target.lock();
        if (!settings || bytes.size() != sizeof(AssetBakersSettings))
            return false;
        std::memcpy(settings.get(), bytes.data(), sizeof(AssetBakersSettings));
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

struct AssetBakersPanel::BakeSpawnCommand final : public Editor::IEditorCommand
{
    std::weak_ptr<bool> Alive;
    AssetBakersPanel* Panel = nullptr;
    ECS::EntityHandle OldRoot{};
    Components::Transform RootTransform{};
    AssetBakersSettings OldSettings{};
    AssetBakerIoSettings OldIo{};
    bool HadOld = false;
    AssetBakersSettings NewSettings{};
    AssetBakerIoSettings NewIo{};
    ECS::EntityHandle SpawnedRoot{};

    const char* GetName() const override { return "Bake & Spawn Asset"; }
    std::string GetDescription() const override { return "Bake & Spawn Asset"; }

    void Do() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        if (OldRoot.IsValid() && world && world->IsValid(OldRoot))
            DestroyBakeRoot(world, OldRoot);
        const AssetBakerExportReport report = ExecuteBakeAndExport(NewSettings, NewIo, RootTransform);
        SpawnedRoot = report.RootEntity;
        if (Alive.lock() && Panel)
        {
            Panel->m_LastGeneratedRoot = SpawnedRoot;
            Panel->m_LastGeneratedSettings = NewSettings;
            Panel->m_LastGeneratedIo = NewIo;
            Panel->m_HasLastGeneratedSnapshot = SpawnedRoot.IsValid();
            Panel->SetStatus(report.Summary);
        }
    }

    void Undo() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        DestroyBakeRoot(world, SpawnedRoot);
        SpawnedRoot = {};
        if (HadOld)
        {
            const AssetBakerExportReport report = ExecuteBakeAndExport(OldSettings, OldIo, RootTransform);
            OldRoot = report.RootEntity;
            if (Alive.lock() && Panel)
            {
                Panel->m_LastGeneratedRoot = OldRoot;
                Panel->m_LastGeneratedSettings = OldSettings;
                Panel->m_LastGeneratedIo = OldIo;
                Panel->m_HasLastGeneratedSnapshot = OldRoot.IsValid();
                Panel->SetStatus("Restored previous baked asset.");
            }
        }
        else if (Alive.lock() && Panel)
        {
            Panel->m_LastGeneratedRoot = {};
            Panel->m_HasLastGeneratedSnapshot = false;
            Panel->SetStatus("Removed baked asset from scene.");
        }
    }
};

struct AssetBakersPanel::ClearBakeCommand final : public Editor::IEditorCommand
{
    std::weak_ptr<bool> Alive;
    AssetBakersPanel* Panel = nullptr;
    ECS::EntityHandle TargetRoot{};
    Components::Transform RootTransform{};
    AssetBakersSettings SavedSettings{};
    AssetBakerIoSettings SavedIo{};
    bool CanRegenerate = false;

    const char* GetName() const override { return "Clear Baked Asset"; }
    std::string GetDescription() const override { return "Clear Baked Asset"; }

    void Do() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        DestroyBakeRoot(world, TargetRoot);
        TargetRoot = {};
        if (Alive.lock() && Panel)
        {
            Panel->m_LastGeneratedRoot = {};
            Panel->m_HasLastGeneratedSnapshot = false;
            Panel->SetStatus("Cleared baked asset from scene.");
        }
    }

    void Undo() override
    {
        if (!CanRegenerate)
            return;
        const AssetBakerExportReport report = ExecuteBakeAndExport(SavedSettings, SavedIo, RootTransform);
        TargetRoot = report.RootEntity;
        if (Alive.lock() && Panel)
        {
            Panel->m_LastGeneratedRoot = TargetRoot;
            Panel->m_LastGeneratedSettings = SavedSettings;
            Panel->m_LastGeneratedIo = SavedIo;
            Panel->m_HasLastGeneratedSnapshot = TargetRoot.IsValid();
            Panel->SetStatus("Restored cleared baked asset.");
        }
    }
};

AssetBakersPanel::AssetBakersPanel()
    : AssetBoundDockPanel("Asset Bakers", kAssetSourceAlias, kLayoutAssetPath, kStyleAssetPath),
      m_Settings(std::make_shared<AssetBakersSettings>()),
      m_Alive(std::make_shared<bool>(true))
{
    m_Settings->Sanitize();
    m_Io.Sanitize();
}

AssetBakersPanel::~AssetBakersPanel()
{
    if (m_ActiveEdit)
        m_ActiveEdit.Commit();
    if (m_Alive)
        *m_Alive = false;
}

void AssetBakersPanel::OnLayoutBound()
{
    MountScrollContent(FindById<ScrollView>("AssetBakersScroll"_sid).Get(),
                       FindById<UIElement>("AssetBakersFields"_sid).Get());

    if (auto* bakeSpawnButton = FindById<Button>("AssetBakersBakeSpawnButton"_sid).Get())
        bakeSpawnButton->SetOnClick([this](UIEvent&) { ExecuteBake(true); });

    if (auto* exportOnlyButton = FindById<Button>("AssetBakersExportOnlyButton"_sid).Get())
        exportOnlyButton->SetOnClick([this](UIEvent&) { ExecuteBake(false); });

    if (auto* exportBakedPngsButton = FindById<Button>("AssetBakersExportBakedPngsButton"_sid).Get())
        exportBakedPngsButton->SetOnClick([this](UIEvent&) { ExportBakedPngsToAssets(); });

    if (auto* clearButton = FindById<Button>("AssetBakersClearButton"_sid).Get())
        clearButton->SetOnClick([this](UIEvent&) { ClearGenerated(); });

    if (auto* resetButton = FindById<Button>("AssetBakersResetButton"_sid).Get())
    {
        resetButton->SetOnClick([this](UIEvent&) {
            AssetBakersSettings defaults;
            defaults.Sanitize();
            m_Io = {};
            m_Io.Sanitize();
            ApplyImmediateEdit("Reset Asset Bakers Defaults", defaults);
            PostSafeAction([alive = m_Alive, this] {
                if (alive && *alive)
                    RebuildControls();
            });
        });
    }

    RebuildControls();
}

void AssetBakersPanel::OnLayoutReconciled()
{
    OnLayoutBound();
}

void AssetBakersPanel::SetStatus(const std::string& message)
{
    if (auto* statusLabel = FindById<Label>("AssetBakersStatus"_sid).Get())
        statusLabel->SetText(message);
}

void AssetBakersPanel::ExecuteBake(bool spawnInScene)
{
    m_Settings->Sanitize();
    m_Io.Sanitize();

    AssetBakerIoSettings runIo = m_Io;
    runIo.SpawnInScene = spawnInScene;

    if (!spawnInScene)
    {
        const AssetBakerExportReport report = ExecuteBakeAndExport(*m_Settings, runIo, {});
        SetStatus(report.Summary);
        return;
    }

    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    if (!world)
    {
        SetStatus("No active scene world available.");
        return;
    }

    Components::Transform rootTransform{};
    ECS::EntityHandle oldRoot{};
    bool hadOld = false;
    if (runIo.ReplacePrevious && m_LastGeneratedRoot.IsValid() && world->IsValid(m_LastGeneratedRoot))
    {
        if (const auto* existingXf = world->GetComponent<Components::Transform>(m_LastGeneratedRoot))
            rootTransform = *existingXf;
        oldRoot = m_LastGeneratedRoot;
        hadOld = m_HasLastGeneratedSnapshot;
    }

    auto cmd = std::make_unique<BakeSpawnCommand>();
    cmd->Alive = m_Alive;
    cmd->Panel = this;
    cmd->OldRoot = oldRoot;
    cmd->RootTransform = rootTransform;
    cmd->OldSettings = m_LastGeneratedSettings;
    cmd->OldIo = m_LastGeneratedIo;
    cmd->HadOld = hadOld;
    cmd->NewSettings = *m_Settings;
    cmd->NewIo = runIo;

    if (m_Undo)
        m_Undo->Execute(std::move(cmd));
    else
        cmd->Do();
}

void AssetBakersPanel::ExportBakedPngsToAssets()
{
    m_Io.Sanitize();
    const std::filesystem::path assetsRoot = EngineCore::GetInstance().GetAssetManager().GetSourceRoot("assets");
    if (assetsRoot.empty())
    {
        SetStatus("Project assets source root is unavailable.");
        return;
    }

    const std::filesystem::path targetDir = assetsRoot / "Baked";
    std::vector<std::filesystem::path> exportedFiles;
    std::string error;
    if (!ExportSampleBakeSetToDirectory(targetDir, "baked_sample", static_cast<std::uint32_t>(m_Io.ExportResolution),
                                        &exportedFiles, &error))
    {
        SetStatus("PNG export failed: " + error);
        return;
    }

    if (!exportedFiles.empty())
        Editor::EditorSceneCommands::Get().RegisterImportedAssets(exportedFiles);

    SetStatus("Exported " + std::to_string(exportedFiles.size()) + " baked PNG(s) to Assets/Baked.");
}

void AssetBakersPanel::ClearGenerated()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    if (!world || !m_LastGeneratedRoot.IsValid() || !world->IsValid(m_LastGeneratedRoot))
    {
        SetStatus("No spawned Asset Bakers result to clear.");
        return;
    }

    auto cmd = std::make_unique<ClearBakeCommand>();
    cmd->Alive = m_Alive;
    cmd->Panel = this;
    cmd->TargetRoot = m_LastGeneratedRoot;
    if (const auto* existingXf = world->GetComponent<Components::Transform>(m_LastGeneratedRoot))
        cmd->RootTransform = *existingXf;
    cmd->SavedSettings = m_LastGeneratedSettings;
    cmd->SavedIo = m_LastGeneratedIo;
    cmd->CanRegenerate = m_HasLastGeneratedSnapshot;

    if (m_Undo)
        m_Undo->Execute(std::move(cmd));
    else
        cmd->Do();
}

void AssetBakersPanel::BeginEdit(const std::string& label)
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

void AssetBakersPanel::CommitEdit()
{
    if (m_ActiveEdit)
        m_ActiveEdit.Commit();
}

void AssetBakersPanel::ApplyImmediateEdit(const std::string& label, const AssetBakersSettings& nextSettings)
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
    RefreshMetrics();
}

void AssetBakersPanel::RefreshMetrics()
{
    m_LastDiagnostics = EvaluatePreviewDiagnostics(*m_Settings);

    if (auto* primary = FindById<Label>("AssetBakersMetricsPrimary"_sid).Get())
        primary->SetText(m_LastDiagnostics.PrimaryLine);
    if (auto* secondary = FindById<Label>("AssetBakersMetricsSecondary"_sid).Get())
        secondary->SetText(m_LastDiagnostics.SecondaryLine);
    if (auto* summary = FindById<Label>("AssetBakersMetricsSummary"_sid).Get())
        summary->SetText(m_LastDiagnostics.SummaryLine);
}

void AssetBakersPanel::RebuildControls()
{
    auto* fields = FindById<UIElement>("AssetBakersFields"_sid).Get();
    if (!fields)
        return;

    InspectorDrag::FinalizeAndClearLabelDragState();
    fields->RemoveAllChildren();

    BuildModeSection(*fields);
    BuildIoSection(*fields);
    BuildMeshBakeSection(*fields);
    BuildMultiviewSection(*fields);
    BuildAutoRigSection(*fields);
    BuildCadFitSection(*fields);
    RefreshMetrics();
}

void AssetBakersPanel::BuildModeSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Active Pipeline");

    const std::vector<Dropdown::Option> modeOptions = {
        {"0", std::string(BakerModeLabel(BakerMode::MeshTextureBaking))},
        {"1", std::string(BakerModeLabel(BakerMode::MultiviewTextureBaking))},
        {"2", std::string(BakerModeLabel(BakerMode::LayeredArtAutoRigging))},
        {"3", std::string(BakerModeLabel(BakerMode::CadPrimitiveFitting))},
    };
    Dropdown* modeDropdown = InspectorUI::AddDropdownRow(
        &body,
        "Pipeline",
        modeOptions,
        static_cast<int>(m_Settings->Mode),
        "Select which asset baking or fitting pipeline executes on Bake & Spawn or Export Only.");
    if (modeDropdown)
    {
        modeDropdown->SetOnValueChanged([this](const std::string& value) {
            AssetBakersSettings next = *m_Settings;
            if (value == "0")
                next.Mode = BakerMode::MeshTextureBaking;
            else if (value == "1")
                next.Mode = BakerMode::MultiviewTextureBaking;
            else if (value == "2")
                next.Mode = BakerMode::LayeredArtAutoRigging;
            else if (value == "3")
                next.Mode = BakerMode::CadPrimitiveFitting;
            ApplyImmediateEdit("Change Asset Baker Pipeline", next);
        });
    }
}

void AssetBakersPanel::BuildIoSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Input, Export & Scene");
    AddHintLine(body, "Assign a Source Model to bake or CAD-fit your own asset, or choose a built-in sample mesh. Output files are saved under Assets/Generated/AssetBakers/.");

    const std::vector<Dropdown::Option> sampleOptions = {
        {"0", std::string(BakerSampleMeshLabel(BakerSampleMesh::CreaseCorner))},
        {"1", std::string(BakerSampleMeshLabel(BakerSampleMesh::Torus))},
        {"2", std::string(BakerSampleMeshLabel(BakerSampleMesh::Cylinder))},
        {"3", std::string(BakerSampleMeshLabel(BakerSampleMesh::Sphere))},
        {"4", std::string(BakerSampleMeshLabel(BakerSampleMesh::Cone))},
        {"5", std::string(BakerSampleMeshLabel(BakerSampleMesh::Box))},
    };
    if (Dropdown* sampleDrop = InspectorUI::AddDropdownRow(
            &body, "Sample Mesh", sampleOptions, static_cast<int>(m_Io.SampleMesh),
            "Synthetic mesh used when no Source Model is assigned."))
    {
        sampleDrop->SetOnValueChanged([this](const std::string& value) {
            const int idx = std::clamp(std::stoi(value), 0, 5);
            m_Io.SampleMesh = static_cast<BakerSampleMesh>(idx);
        });
    }

    int resIndex = 1;
    if (m_Io.ExportResolution <= 64) resIndex = 0;
    else if (m_Io.ExportResolution <= 128) resIndex = 1;
    else if (m_Io.ExportResolution <= 256) resIndex = 2;
    else resIndex = 3;

    const std::vector<Dropdown::Option> resOptions = {
        {"64", "64 x 64"},
        {"128", "128 x 128"},
        {"256", "256 x 256"},
        {"512", "512 x 512"},
    };
    if (Dropdown* resDrop = InspectorUI::AddDropdownRow(
            &body, "Export Resolution", resOptions, resIndex,
            "Square atlas resolution used when exporting baked PNG textures."))
    {
        resDrop->SetOnValueChanged([this](const std::string& value) {
            m_Io.ExportResolution = std::stoi(value);
            m_Io.Sanitize();
        });
    }

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Replace Previous", "Replace the last spawned Asset Bakers result in place.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Io.ReplacePrevious))
            toggle->SetOnValueChanged([this](bool enabled) { m_Io.ReplacePrevious = enabled; });
    }

    AssetRegistry* registry = &EngineCore::GetInstance().GetAssetManager().GetRegistry();
    InspectorUI::AddAssetFieldRow(&body, "Source Model", m_Io.SourceModelAsset,
                                  {AssetType::Model}, registry,
                                  [this](const GUID& g) { m_Io.SourceModelAsset = g; },
                                  nullptr, "Optional Model asset to bake or fit instead of the sample mesh.");
    InspectorUI::AddAssetFieldRow(&body, "Material Override", m_Io.MaterialOverrideAsset,
                                  {AssetType::Material}, registry,
                                  [this](const GUID& g) { m_Io.MaterialOverrideAsset = g; },
                                  nullptr, "Optional Material override applied to spawned meshes.");
    InspectorUI::AddAssetFieldRow(&body, "Object Override", m_Io.ReplacementPrimitiveAsset,
                                  {AssetType::Model, AssetType::Prefab}, registry,
                                  [this](const GUID& g) { m_Io.ReplacementPrimitiveAsset = g; },
                                  nullptr, "Optional Model or Prefab replacing fitted CAD primitives, baked mesh, or bone markers.");
}

void AssetBakersPanel::BuildMeshBakeSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Mesh Texture Baking");
    AddHintLine(body, "Software UV rasterizer with gutter dilation, hemisphere AO rays, mean curvature, and emission/albedo transfer.");

    auto addFloat = [this, &body](const std::string& label,
                                  float current,
                                  float low,
                                  float high,
                                  float* memberPtr,
                                  const char* tooltip) {
        auto onPreview = [this, label, memberPtr](float value) {
            BeginEdit("Mesh Bake: " + label);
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

    auto onSamplesPreview = [this](float value) {
        BeginEdit("Mesh Bake: AO Samples");
        const std::uint32_t samples = static_cast<std::uint32_t>(std::clamp(static_cast<int>(value + 0.5f), 4, 128));
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, samples] { m_Settings->MeshBake.AoSamples = samples; });
        else
        {
            m_Settings->MeshBake.AoSamples = samples;
            RefreshMetrics();
        }
    };
    auto onSamplesCommit = [this](float value) {
        const std::uint32_t samples = static_cast<std::uint32_t>(std::clamp(static_cast<int>(value + 0.5f), 4, 128));
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, samples] { m_Settings->MeshBake.AoSamples = samples; });
        else
            m_Settings->MeshBake.AoSamples = samples;
        m_Settings->Sanitize();
        CommitEdit();
        RefreshMetrics();
    };
    auto sampleRow = InspectorDrag::AddFloatSliderRow(
        &body, "AO Samples", static_cast<float>(m_Settings->MeshBake.AoSamples), 4.0f, 128.0f,
        onSamplesPreview, onSamplesCommit, "Cosine-weighted hemisphere rays traced per UV texel.");
    InspectorDrag::SetupLabelDragSlider(sampleRow.Label, sampleRow.Slider, nullptr, nullptr,
                                        static_cast<float>(m_Settings->MeshBake.AoSamples));

    addFloat("AO Max Distance", m_Settings->MeshBake.AoMaxDistance, 0.25f, 8.0f,
             &m_Settings->MeshBake.AoMaxDistance, "Maximum ray distance for local ambient occlusion.");
    addFloat("Curvature Scale", m_Settings->MeshBake.CurvatureScale, 0.1f, 4.0f,
             &m_Settings->MeshBake.CurvatureScale, "Sensitivity mapping signed curvature into [0, 1].");

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Conservative Raster", "Expand UV triangle edges to avoid missed thin chart slivers.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Settings->MeshBake.ConservativeRaster))
        {
            toggle->SetOnValueChanged([this](bool enabled) {
                AssetBakersSettings next = *m_Settings;
                next.MeshBake.ConservativeRaster = enabled;
                ApplyImmediateEdit("Toggle Conservative UV Raster", next);
            });
        }
    }
}

void AssetBakersPanel::BuildMultiviewSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Multiview Texture Baking");
    AddHintLine(body, "Projects multi-camera RGB/depth views with depth visibility tests, angle weighting, and hole inpainting.");

    auto addFloat = [this, &body](const std::string& label,
                                  float current,
                                  float low,
                                  float high,
                                  float* memberPtr,
                                  const char* tooltip) {
        auto onPreview = [this, label, memberPtr](float value) {
            BeginEdit("Multiview: " + label);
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

    addFloat("Angle Power", m_Settings->MultiviewBake.AngleWeightPower, 0.5f, 8.0f,
             &m_Settings->MultiviewBake.AngleWeightPower, "Exponent p in dot(N, V)^p camera blend weighting.");
    addFloat("Depth Bias", m_Settings->MultiviewBake.DepthBias, 0.001f, 0.25f,
             &m_Settings->MultiviewBake.DepthBias, "Tolerance for depth-buffer occlusion testing.");

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Inpaint Holes", "Fill unobserved UV chart texels after projection.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Settings->MultiviewBake.EnableHoleInpainting))
        {
            toggle->SetOnValueChanged([this](bool enabled) {
                AssetBakersSettings next = *m_Settings;
                next.MultiviewBake.EnableHoleInpainting = enabled;
                ApplyImmediateEdit("Toggle Multiview Hole Inpainting", next);
            });
        }
    }

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Pull-Push Pyramid", "Use hierarchical pull-push mip inpainting instead of nearest dilation.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Settings->MultiviewBake.UsePullPushInpainting))
        {
            toggle->SetOnValueChanged([this](bool enabled) {
                AssetBakersSettings next = *m_Settings;
                next.MultiviewBake.UsePullPushInpainting = enabled;
                ApplyImmediateEdit("Toggle Pull-Push Inpainting", next);
            });
        }
    }
}

void AssetBakersPanel::BuildAutoRigSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Layered Art Auto-Rigging");
    AddHintLine(body, "Non-destructive semantic classification and joint pivot/hierarchy planning from 2D RGBA layers.");

    auto onAlphaPreview = [this](float value) {
        BeginEdit("Auto-Rig: Alpha Threshold");
        const std::uint8_t threshold = static_cast<std::uint8_t>(std::clamp(static_cast<int>(value + 0.5f), 1, 250));
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, threshold] { m_Settings->AutoRig.AlphaThreshold = threshold; });
        else
        {
            m_Settings->AutoRig.AlphaThreshold = threshold;
            RefreshMetrics();
        }
    };
    auto onAlphaCommit = [this](float value) {
        const std::uint8_t threshold = static_cast<std::uint8_t>(std::clamp(static_cast<int>(value + 0.5f), 1, 250));
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, threshold] { m_Settings->AutoRig.AlphaThreshold = threshold; });
        else
            m_Settings->AutoRig.AlphaThreshold = threshold;
        m_Settings->Sanitize();
        CommitEdit();
        RefreshMetrics();
    };
    auto alphaRow = InspectorDrag::AddFloatSliderRow(
        &body, "Alpha Threshold", static_cast<float>(m_Settings->AutoRig.AlphaThreshold), 1.0f, 250.0f,
        onAlphaPreview, onAlphaCommit, "Minimum alpha byte treated as opaque when computing layer bounds.");
    InspectorDrag::SetupLabelDragSlider(alphaRow.Label, alphaRow.Slider, nullptr, nullptr,
                                        static_cast<float>(m_Settings->AutoRig.AlphaThreshold));

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Canvas Y-Up", "Interpret canvas coordinates with positive Y pointing upward.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Settings->AutoRig.CanvasYUp))
        {
            toggle->SetOnValueChanged([this](bool enabled) {
                AssetBakersSettings next = *m_Settings;
                next.AutoRig.CanvasYUp = enabled;
                ApplyImmediateEdit("Toggle Auto-Rig Canvas Orientation", next);
            });
        }
    }
}

void AssetBakersPanel::BuildCadFitSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "CAD-to-Primitive Fitting");
    AddHintLine(body, "Recovers analytic Plane, Sphere, Cylinder, Cone, and Torus primitives with RMS error and coverage metrics.");

    auto addFloat = [this, &body](const std::string& label,
                                  float current,
                                  float low,
                                  float high,
                                  float* memberPtr,
                                  const char* tooltip) {
        auto onPreview = [this, label, memberPtr](float value) {
            BeginEdit("CAD Fit: " + label);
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

    addFloat("Distance Tol", m_Settings->CadFit.DistanceTolerance, 0.002f, 0.1f,
             &m_Settings->CadFit.DistanceTolerance, "Inlier distance tolerance relative to mesh bounding diagonal.");
    addFloat("Normal Tol (deg)", m_Settings->CadFit.NormalToleranceDegrees, 2.0f, 45.0f,
             &m_Settings->CadFit.NormalToleranceDegrees, "Angular tolerance for normal-cluster RANSAC grouping.");

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Segment Compound", "Iteratively extract multiple primitives for compound CAD solids.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Settings->CadFit.SegmentMultiplePrimitives))
        {
            toggle->SetOnValueChanged([this](bool enabled) {
                AssetBakersSettings next = *m_Settings;
                next.CadFit.SegmentMultiplePrimitives = enabled;
                ApplyImmediateEdit("Toggle CAD Multi-Primitive Segmentation", next);
            });
        }
    }
}

} // namespace GameEngine::AssetBakers
