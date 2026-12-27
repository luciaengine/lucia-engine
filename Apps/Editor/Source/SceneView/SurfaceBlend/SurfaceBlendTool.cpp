#include "SceneView/SurfaceBlend/SurfaceBlendTool.h"

#include "Components/Name.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/SurfaceBlend.h"
#include "Components/Rendering/SurfaceBlendBridge.h"
#include "Components/Terrain/Terrain.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECSModules/Rendering/Systems/SurfaceBlendBridgeSystem.h"
#include "Editor/Settings/Render/RenderProjectSettings.h"
#include "Editor/Settings/Render/SurfaceBlendSettingsPage.h"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/SurfaceBlendFeature.h"
#include "Logger/Logger.h"
#include "Mathematics/Interpolation.h"
#include "SceneView/SceneViewController.h"
#include "SceneView/SceneViewToolStripRegistry.h"
#include "SceneView/SceneViewTools.h"
#include "UI/ControlLayoutLoader.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Checkbox.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Slider.h"
#include "UndoRedo/CompoundScope.h"
#include "UndoRedo/EntityComponentsEdit.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <format>
#include <memory>
#include <string>
#include <vector>

namespace GameEngine::Editor
{
namespace
{

constexpr const char* kPanelLayout = "UI/controls/SurfaceBlend/SurfaceBlendPanel.uxml";
constexpr const char* kPanelStyle = "UI/controls/SurfaceBlend/SurfaceBlendPanel.css";
constexpr const char* kToolId = "surfaceBlend";

Engine::Renderer::SurfaceBlendFeature* FindSurfaceBlendFeature(SceneViewController& view)
{
    if (auto* rs = EngineCore::GetInstance().GetRenderServices())
        return &rs->EnsureFeature<Engine::Renderer::SurfaceBlendFeature>();
    (void)view;
    return nullptr;
}

Engine::Renderer::SurfaceBlendSettings ReadCurrentSettings(Engine::Renderer::SurfaceBlendFeature& feature)
{
    if (feature.HasEditorOverrideSettings())
        return feature.ResolveEffectiveSettings({});
    return feature.GetProjectSettings();
}

const char* PresetLabel(Components::SurfaceBlendPreset preset)
{
    switch (preset)
    {
    case Components::SurfaceBlendPreset::Small: return "Small";
    case Components::SurfaceBlendPreset::Medium: return "Medium";
    case Components::SurfaceBlendPreset::Large: return "Large";
    case Components::SurfaceBlendPreset::ExtraLarge: return "Extra Large";
    case Components::SurfaceBlendPreset::None:
    default: return "None";
    }
}

struct ToolUiState
{
    int TunePresetIndex = 2; // 1=Small, 2=Medium, 3=Large, 4=ExtraLarge
    bool Syncing = false;
    std::string LastBakeNote;
};

class SurfaceBlendSceneTool final : public SceneTools::ISceneTool
{
public:
    SurfaceBlendSceneTool(SceneViewController& /*view*/, std::shared_ptr<ToolUiState> state)
        : m_State(std::move(state))
    {
    }

    const char* GetName() const override { return "SurfaceBlendTool"; }
    void OnPointerEvent(const SceneTools::ScenePointerEvent&) override {}
    bool OnKeyEvent(const SceneTools::SceneKeyEvent&) override { return false; }
    void GatherGizmos(SceneTools::GizmoCollector&) override {}

    std::string_view StatusText() const override
    {
        return "Surface Blend: select meshes or terrain and assign presets, tune seam noise, or toggle debug views.";
    }

    std::shared_ptr<ToolUiState> State() const { return m_State; }

private:
    std::shared_ptr<ToolUiState> m_State;
};

bool IsBlendableSceneEntity(ECS::World& world, ECS::EntityHandle entity)
{
    if (!entity.IsValid() || !world.IsValid(entity))
        return false;
    Engine::Renderer::ExternalProceduralMeshInfo extInfo{};
    return world.HasComponent<Components::MeshRenderer>(entity) ||
           world.HasComponent<Components::Terrain>(entity) ||
           world.HasComponent<Components::SurfaceBlend>(entity) ||
           Engine::Renderer::ResolveExternalCpuMesh(world, entity, extInfo);
}

} // namespace

bool ApplySurfaceBlendPresetToEntities(SceneViewController& view, std::span<const ECS::EntityHandle> entities,
                                       Components::SurfaceBlendPreset preset)
{
    ECS::World& world = view.GetWorld();
    std::vector<ECS::EntityHandle> targets;
    targets.reserve(entities.size());
    for (ECS::EntityHandle entity : entities)
    {
        if (entity.IsValid() && world.IsValid(entity))
            targets.push_back(entity);
    }
    if (targets.empty())
        return false;

    UndoRedoService* undo = view.GetUndoRedoService();
    EditorChangeNotifications* notify = view.GetChangeNotifications();
    const std::string label = std::string("Assign Surface Blend ") + PresetLabel(preset);
    CompoundScope scope(undo, label);

    bool changedAny = false;
    for (ECS::EntityHandle entity : targets)
    {
        const auto* existing = world.GetComponent<Components::SurfaceBlend>(entity);
        Components::SurfaceBlend desired = existing ? *existing : Components::SurfaceBlend{};
        desired.Preset = preset;
        desired.Enabled = (preset != Components::SurfaceBlendPreset::None);
        desired.ExcludeFromAutoBlend = (preset == Components::SurfaceBlendPreset::None);
        if (desired.Enabled && desired.BlendGroupMask == 0u)
            desired.BlendGroupMask = Components::SurfaceBlend::kDefaultGroupMask;

        if (existing &&
            existing->Preset == desired.Preset &&
            existing->Enabled == desired.Enabled &&
            existing->ExcludeFromAutoBlend == desired.ExcludeFromAutoBlend &&
            existing->BlendGroupMask == desired.BlendGroupMask)
        {
            continue;
        }

        const bool ok = CommitEntityComponentsEdit(
            world, entity, undo, notify, label,
            [&world, entity, desired]() -> bool {
                if (world.HasComponent<Components::SurfaceBlend>(entity))
                    *world.GetComponentForWrite<Components::SurfaceBlend>(entity) = desired;
                else
                    world.AddComponentImmediate(entity, desired);
                return true;
            });
        changedAny |= ok;
    }
    return changedAny;
}

bool BulkApplySurfaceBlendPresetToWorld(SceneViewController& view, Components::SurfaceBlendPreset preset)
{
    ECS::World& world = view.GetWorld();
    std::vector<ECS::EntityHandle> allTargets;
    world.Query<ECS::Read<Components::MeshRenderer>>()
        .Without<ECS::Disabled>()
        .Each([&](ECS::EntityHandle entity, const Components::MeshRenderer&) {
            allTargets.push_back(entity);
        });
    world.Query<ECS::Read<Components::Terrain>>()
        .Without<ECS::Disabled>()
        .Each([&](ECS::EntityHandle entity, const Components::Terrain&) {
            allTargets.push_back(entity);
        });
    std::vector<Engine::Renderer::ExternalSurfaceBlendInstance> extInstances;
    Engine::Renderer::CollectExternalSurfaceBlendInstances(world, extInstances);
    for (const auto& ext : extInstances)
    {
        if (ext.Entity.IsValid() && world.IsValid(ext.Entity))
            allTargets.push_back(ext.Entity);
    }
    std::sort(allTargets.begin(), allTargets.end(),
              [](ECS::EntityHandle a, ECS::EntityHandle b) { return a.Bits() < b.Bits(); });
    allTargets.erase(std::unique(allTargets.begin(), allTargets.end()), allTargets.end());
    return ApplySurfaceBlendPresetToEntities(view, allTargets, preset);
}

bool ClearSurfaceBlendFromEntities(SceneViewController& view, std::span<const ECS::EntityHandle> entities)
{
    ECS::World& world = view.GetWorld();
    std::vector<ECS::EntityHandle> targets;
    for (ECS::EntityHandle entity : entities)
    {
        if (entity.IsValid() && world.IsValid(entity) && world.HasComponent<Components::SurfaceBlend>(entity))
            targets.push_back(entity);
    }
    if (targets.empty())
        return false;

    UndoRedoService* undo = view.GetUndoRedoService();
    EditorChangeNotifications* notify = view.GetChangeNotifications();
    const std::string label = "Clear Surface Blend Override";
    CompoundScope scope(undo, label);

    bool changedAny = false;
    for (ECS::EntityHandle entity : targets)
    {
        const bool ok = CommitEntityComponentsEdit(
            world, entity, undo, notify, label,
            [&world, entity]() -> bool {
                if (!world.HasComponent<Components::SurfaceBlend>(entity))
                    return false;
                world.RemoveComponentImmediate<Components::SurfaceBlend>(entity);
                return true;
            });
        changedAny |= ok;
    }
    return changedAny;
}

bool SetSurfaceBlendBridgeEnabledOnEntities(SceneViewController& view, std::span<const ECS::EntityHandle> entities,
                                            bool enabled)
{
    ECS::World& world = view.GetWorld();
    std::vector<ECS::EntityHandle> targets;
    targets.reserve(entities.size());
    for (ECS::EntityHandle entity : entities)
    {
        if (entity.IsValid() && world.IsValid(entity))
            targets.push_back(entity);
    }
    if (targets.empty())
        return false;

    UndoRedoService* undo = view.GetUndoRedoService();
    EditorChangeNotifications* notify = view.GetChangeNotifications();
    const std::string label = enabled ? "Enable Surface Blend Bridge" : "Disable Surface Blend Bridge";
    CompoundScope scope(undo, label);

    bool changedAny = false;
    for (ECS::EntityHandle entity : targets)
    {
        const auto* existing = world.GetComponent<Components::SurfaceBlendBridge>(entity);
        Components::SurfaceBlendBridge desired = existing ? *existing : Components::SurfaceBlendBridge{};
        desired.Enabled = enabled;
        if (existing && existing->Enabled == desired.Enabled)
            continue;
        const bool ok = CommitEntityComponentsEdit(
            world, entity, undo, notify, label,
            [&world, entity, desired]() -> bool {
                if (world.HasComponent<Components::SurfaceBlendBridge>(entity))
                    *world.GetComponentForWrite<Components::SurfaceBlendBridge>(entity) = desired;
                else
                    world.AddComponentImmediate(entity, desired);
                return true;
            });
        changedAny |= ok;
    }
    return changedAny;
}

bool UpdateSurfaceBlendBridgeOnEntities(SceneViewController& view, std::span<const ECS::EntityHandle> entities,
                                        const char* undoLabel,
                                        const std::function<void(Components::SurfaceBlendBridge&)>& mutator)
{
    if (!mutator)
        return false;
    ECS::World& world = view.GetWorld();
    std::vector<ECS::EntityHandle> targets;
    for (ECS::EntityHandle entity : entities)
    {
        if (entity.IsValid() && world.IsValid(entity))
            targets.push_back(entity);
    }
    if (targets.empty())
        return false;

    UndoRedoService* undo = view.GetUndoRedoService();
    EditorChangeNotifications* notify = view.GetChangeNotifications();
    const std::string label = undoLabel ? std::string(undoLabel) : std::string("Update Surface Blend Bridge");
    CompoundScope scope(undo, label);

    bool changedAny = false;
    for (ECS::EntityHandle entity : targets)
    {
        const auto* existing = world.GetComponent<Components::SurfaceBlendBridge>(entity);
        Components::SurfaceBlendBridge desired = existing ? *existing : Components::SurfaceBlendBridge{};
        desired.Enabled = true;
        mutator(desired);
        const bool ok = CommitEntityComponentsEdit(
            world, entity, undo, notify, label,
            [&world, entity, desired]() -> bool {
                if (world.HasComponent<Components::SurfaceBlendBridge>(entity))
                    *world.GetComponentForWrite<Components::SurfaceBlendBridge>(entity) = desired;
                else
                    world.AddComponentImmediate(entity, desired);
                return true;
            });
        changedAny |= ok;
    }
    return changedAny;
}

size_t BakeSurfaceBlendBridgeForEntities(SceneViewController& view, std::span<const ECS::EntityHandle> entities,
                                         std::string* outLastBakedPath)
{
    ECS::World& world = view.GetWorld();
    std::filesystem::path bakeDir = EngineCore::GetInstance().GetWorkspaceRoot();
    if (bakeDir.empty())
        bakeDir = std::filesystem::temp_directory_path() / "LuciaBakedBridges";
    else
        bakeDir = bakeDir / "Assets" / "Models" / "Baked";

    size_t bakedCount = 0u;
    for (ECS::EntityHandle entity : entities)
    {
        if (!entity.IsValid() || !world.IsValid(entity) ||
            !world.HasComponent<Components::SurfaceBlendBridge>(entity))
        {
            continue;
        }
        std::string safeName = "Entity_" + std::to_string(entity.Bits());
        if (const auto* nameComp = world.GetComponent<Components::Name>(entity); nameComp && !nameComp->View().empty())
        {
            safeName.clear();
            for (char ch : nameComp->View())
            {
                if (std::isalnum(static_cast<unsigned char>(ch)) || ch == '_' || ch == '-')
                    safeName.push_back(ch);
                else if (ch == ' ')
                    safeName.push_back('_');
            }
            if (safeName.empty())
                safeName = "Entity_" + std::to_string(entity.Bits());
        }
        const std::filesystem::path outPath = bakeDir / (safeName + "_BlendBridge.glb");
        std::string err;
        if (Engine::Renderer::SurfaceBlendBridgeSystem::BakeBridgeForEntityToGlb(world, entity, outPath, &err))
        {
            ++bakedCount;
            if (outLastBakedPath)
                *outLastBakedPath = outPath.string();
            Logger::Log::Info("SurfaceBlendTool: baked blend bridge mesh to '{}'", outPath.string());
        }
        else
        {
            Logger::Log::Warning("SurfaceBlendTool: failed to bake blend bridge for {}: {}", entity.ToString(), err);
        }
    }
    return bakedCount;
}

void UpdateSurfaceBlendToolbar(UIElement& toolbar, SceneViewController& view)
{
    if (view.GetActiveRegisteredToolId() != kToolId)
    {
        if (!toolbar.HasClass("hidden"))
            toolbar.AddClass("hidden");
        return;
    }

    auto* tool = dynamic_cast<SurfaceBlendSceneTool*>(view.GetRegisteredTool(kToolId));
    auto* feature = FindSurfaceBlendFeature(view);
    if (!tool || !feature)
        return;

    auto state = tool->State();
    auto* panel = toolbar.FindById("SurfaceBlendPanel"_sid);
    const bool firstMount = !panel;
    if (firstMount)
    {
        panel = ControlLayoutLoader::Mount(toolbar, kPanelLayout);
        if (panel)
            panel->RequestSubtreeStyleAssetPath(kPanelStyle, "editor");
    }
    if (!panel)
        return;
    toolbar.RemoveClass("hidden");

    auto* enabledBox = dynamic_cast<Checkbox*>(panel->FindById("SurfaceBlendEnabled"_sid));
    auto* autoTerrainBox = dynamic_cast<Checkbox*>(panel->FindById("SurfaceBlendAutoTerrain"_sid));
    auto* blendAllBox = dynamic_cast<Checkbox*>(panel->FindById("SurfaceBlendAllMeshes"_sid));
    auto* worldNoiseBox = dynamic_cast<Checkbox*>(panel->FindById("SurfaceBlendWorldNoise"_sid));
    auto* ditheredBox = dynamic_cast<Checkbox*>(panel->FindById("SurfaceBlendDithered"_sid));
    auto* qualityDrop = dynamic_cast<Dropdown*>(panel->FindById("SurfaceBlendQuality"_sid));
    auto* debugDrop = dynamic_cast<Dropdown*>(panel->FindById("SurfaceBlendDebug"_sid));
    auto* splitCaption = panel->FindById("SurfaceBlendSplitCaption"_sid);
    auto* splitSlider = dynamic_cast<Slider*>(panel->FindById("SurfaceBlendSplit"_sid));
    auto* tunePresetDrop = dynamic_cast<Dropdown*>(panel->FindById("SurfaceBlendTunePreset"_sid));
    auto* radiusSlider = dynamic_cast<Slider*>(panel->FindById("SurfaceBlendRadius"_sid));
    auto* radiusValue = dynamic_cast<Label*>(panel->FindById("SurfaceBlendRadiusValue"_sid));
    auto* softnessSlider = dynamic_cast<Slider*>(panel->FindById("SurfaceBlendSoftness"_sid));
    auto* softnessValue = dynamic_cast<Label*>(panel->FindById("SurfaceBlendSoftnessValue"_sid));
    auto* noiseAmpSlider = dynamic_cast<Slider*>(panel->FindById("SurfaceBlendNoiseAmp"_sid));
    auto* noiseAmpValue = dynamic_cast<Label*>(panel->FindById("SurfaceBlendNoiseAmpValue"_sid));
    auto* noiseScaleSlider = dynamic_cast<Slider*>(panel->FindById("SurfaceBlendNoiseScale"_sid));
    auto* noiseScaleValue = dynamic_cast<Label*>(panel->FindById("SurfaceBlendNoiseScaleValue"_sid));
    auto* statusLabel = dynamic_cast<Label*>(panel->FindById("SurfaceBlendStatus"_sid));
    auto* bridgeToggle = dynamic_cast<Checkbox*>(panel->FindById("SurfaceBlendBridgeToggle"_sid));
    auto* bridgeProfileDrop = dynamic_cast<Dropdown*>(panel->FindById("SurfaceBlendBridgeProfile"_sid));
    auto* bridgeWidthSlider = dynamic_cast<Slider*>(panel->FindById("SurfaceBlendBridgeWidth"_sid));
    auto* bridgeWidthValue = dynamic_cast<Label*>(panel->FindById("SurfaceBlendBridgeWidthValue"_sid));
    auto* bridgeRiseSlider = dynamic_cast<Slider*>(panel->FindById("SurfaceBlendBridgeRise"_sid));
    auto* bridgeRiseValue = dynamic_cast<Label*>(panel->FindById("SurfaceBlendBridgeRiseValue"_sid));
    auto* bridgeCurveSlider = dynamic_cast<Slider*>(panel->FindById("SurfaceBlendBridgeCurve"_sid));
    auto* bridgeCurveValue = dynamic_cast<Label*>(panel->FindById("SurfaceBlendBridgeCurveValue"_sid));
    auto* bridgeNoiseSlider = dynamic_cast<Slider*>(panel->FindById("SurfaceBlendBridgeNoise"_sid));
    auto* bridgeNoiseValue = dynamic_cast<Label*>(panel->FindById("SurfaceBlendBridgeNoiseValue"_sid));
    auto* bridgeBakeBtn = dynamic_cast<Button*>(panel->FindById("SurfaceBlendBridgeBakeGlb"_sid));

    if (firstMount)
    {
        if (qualityDrop)
            qualityDrop->SetOptionsFromLabels({"Low", "Medium", "High", "Ultra"});
        if (debugDrop)
            debugDrop->SetOptionsFromLabels({"Off", "Preset + Seam Map", "Seam Heatmap", "Split Compare"});
        if (tunePresetDrop)
            tunePresetDrop->SetOptionsFromLabels({"Small", "Medium", "Large", "Extra Large"});

        auto mutateSettings = [state, &view](auto&& fn, bool persistToProject) {
            if (state->Syncing)
                return;
            auto* f = FindSurfaceBlendFeature(view);
            if (!f)
                return;
            auto s = ReadCurrentSettings(*f);
            fn(s);
            ApplySurfaceBlendToolSettings(*f, EngineCore::GetInstance().GetWorkspaceRoot(), s, persistToProject);
        };

        if (enabledBox)
        {
            enabledBox->SetTooltip("Toggle screen-space mesh and terrain surface blending.");
            enabledBox->SetOnValueChanged([mutateSettings](bool v) {
                mutateSettings([v](auto& s) { s.Enabled = v; }, true);
            });
        }
        if (autoTerrainBox)
        {
            autoTerrainBox->SetTooltip("Automatically blend placed trees, rocks, cliffs, and static props on terrain.");
            autoTerrainBox->SetOnValueChanged([mutateSettings](bool v) {
                mutateSettings([v](auto& s) { s.AutoBlendPlacedAssetsOnTerrain = v; }, true);
            });
        }
        if (blendAllBox)
        {
            blendAllBox->SetTooltip("Blend all opaque meshes by default without adding per-entity components.");
            blendAllBox->SetOnValueChanged([mutateSettings](bool v) {
                mutateSettings([v](auto& s) { s.BlendAllMeshesByDefault = v; }, true);
            });
        }
        if (worldNoiseBox)
        {
            worldNoiseBox->SetTooltip("Anchor seam noise breakup in 3D world space instead of screen space.");
            worldNoiseBox->SetOnValueChanged([mutateSettings](bool v) {
                mutateSettings([v](auto& s) { s.UseWorldSpaceNoise = v; }, true);
            });
        }
        if (ditheredBox)
        {
            ditheredBox->SetTooltip("Use stochastic dithered seam blending to preserve crisp PBR micro-detail.");
            ditheredBox->SetOnValueChanged([mutateSettings](bool v) {
                mutateSettings([v](auto& s) { s.DitheredBlend = v; }, true);
            });
        }
        if (qualityDrop)
        {
            qualityDrop->SetTooltip("Hardware quality preset controlling tap count and bilateral anti-halo checks.");
            qualityDrop->SetOnValueChanged([qualityDrop, mutateSettings](const std::string&) {
                const int idx = std::clamp(qualityDrop->GetSelectedIndex(), 0, 3);
                mutateSettings([idx](auto& s) { s.Quality = static_cast<Components::SurfaceBlendQuality>(idx); }, true);
            });
        }
        if (debugDrop)
        {
            debugDrop->SetTooltip("Inspect blend preset regions, seam overlap weights, or live ON/OFF split.");
            debugDrop->SetOnValueChanged([debugDrop, mutateSettings](const std::string&) {
                const int idx = std::clamp(debugDrop->GetSelectedIndex(), 0, 3);
                // Editor diagnostic view only: never persisted to ProjectSettings.json.
                mutateSettings([idx](auto& s) { s.DebugMode = static_cast<Components::SurfaceBlendDebugMode>(idx); },
                               false);
            });
        }
        if (splitSlider)
        {
            splitSlider->SetTooltip("Move the horizontal ON/OFF comparison divider.");
            auto onSplit = [mutateSettings](float v) {
                mutateSettings([v](auto& s) { s.SplitPosition = Math::Clamp01(v); }, false);
            };
            splitSlider->SetOnValueChanging(onSplit);
            splitSlider->SetOnValueChanged(onSplit);
        }
        if (tunePresetDrop)
        {
            tunePresetDrop->SetTooltip("Choose which preset's world-space radius and softness to tune live.");
            tunePresetDrop->SetOnValueChanged([tunePresetDrop, state](const std::string&) {
                state->TunePresetIndex = std::clamp(tunePresetDrop->GetSelectedIndex() + 1, 1, 4);
            });
        }
        if (radiusSlider)
        {
            radiusSlider->SetTooltip("World-space seam blend radius in meters for the selected preset.");
            auto updateRadius = [state, mutateSettings, radiusValue](float v, bool persist) {
                const int idx = std::clamp(state->TunePresetIndex, 1, 4);
                mutateSettings(
                    [idx, v](auto& s) { s.PresetRadiusMeters[static_cast<size_t>(idx)] = std::clamp(v, 0.01f, 4.0f); },
                    persist);
                if (radiusValue)
                    radiusValue->SetText(std::format("{:.2f} m", v));
            };
            radiusSlider->SetOnValueChanging([updateRadius](float v) { updateRadius(v, false); });
            radiusSlider->SetOnValueChanged([updateRadius](float v) { updateRadius(v, true); });
        }
        if (softnessSlider)
        {
            softnessSlider->SetTooltip("Seam falloff softness [0..1] for the selected preset.");
            auto updateSoft = [state, mutateSettings, softnessValue](float v, bool persist) {
                const int idx = std::clamp(state->TunePresetIndex, 1, 4);
                mutateSettings(
                    [idx, v](auto& s) { s.PresetSoftness[static_cast<size_t>(idx)] = Math::Clamp01(v); },
                    persist);
                if (softnessValue)
                    softnessValue->SetText(std::format("{:.2f}", v));
            };
            softnessSlider->SetOnValueChanging([updateSoft](float v) { updateSoft(v, false); });
            softnessSlider->SetOnValueChanged([updateSoft](float v) { updateSoft(v, true); });
        }
        if (noiseAmpSlider)
        {
            noiseAmpSlider->SetTooltip("Organic noise breakup amplitude along blended seams.");
            auto updateAmp = [mutateSettings, noiseAmpValue](float v, bool persist) {
                mutateSettings([v](auto& s) { s.NoiseAmplitude = Math::Clamp01(v); }, persist);
                if (noiseAmpValue)
                    noiseAmpValue->SetText(std::format("{:.2f}", v));
            };
            noiseAmpSlider->SetOnValueChanging([updateAmp](float v) { updateAmp(v, false); });
            noiseAmpSlider->SetOnValueChanged([updateAmp](float v) { updateAmp(v, true); });
        }
        if (noiseScaleSlider)
        {
            noiseScaleSlider->SetTooltip("Spatial frequency of organic seam breakup noise.");
            auto updateScale = [mutateSettings, noiseScaleValue](float v, bool persist) {
                mutateSettings([v](auto& s) { s.NoiseScale = std::clamp(v, 0.1f, 50.0f); }, persist);
                if (noiseScaleValue)
                    noiseScaleValue->SetText(std::format("{:.1f}", v));
            };
            noiseScaleSlider->SetOnValueChanging([updateScale](float v) { updateScale(v, false); });
            noiseScaleSlider->SetOnValueChanged([updateScale](float v) { updateScale(v, true); });
        }

        auto bindAssignBtn = [panel, &view](const char* id, Components::SurfaceBlendPreset preset, const char* tip) {
            if (auto* btn = dynamic_cast<Button*>(panel->FindById(HashStringId(id))))
            {
                btn->SetTooltip(tip);
                btn->SetOnClick([&view, preset](UIEvent&) {
                    ApplySurfaceBlendPresetToEntities(view, view.GetSelectedEntities(), preset);
                });
            }
        };
        bindAssignBtn("SurfaceBlendAssignNone", Components::SurfaceBlendPreset::None,
                      "Set selected entities to None (exclude from blending).");
        bindAssignBtn("SurfaceBlendAssignSmall", Components::SurfaceBlendPreset::Small,
                      "Assign Small seam blend preset to selected entities.");
        bindAssignBtn("SurfaceBlendAssignMedium", Components::SurfaceBlendPreset::Medium,
                      "Assign Medium seam blend preset to selected entities.");
        bindAssignBtn("SurfaceBlendAssignLarge", Components::SurfaceBlendPreset::Large,
                      "Assign Large seam blend preset to selected entities.");
        bindAssignBtn("SurfaceBlendAssignExtraLarge", Components::SurfaceBlendPreset::ExtraLarge,
                      "Assign Extra Large seam blend preset to selected entities.");

        if (auto* bulkBtn = dynamic_cast<Button*>(panel->FindById("SurfaceBlendBulkApply"_sid)))
        {
            bulkBtn->SetTooltip("Apply the active Tune Preset to every enabled mesh and terrain entity in the scene.");
            bulkBtn->SetOnClick([&view, state](UIEvent&) {
                const auto preset = static_cast<Components::SurfaceBlendPreset>(std::clamp(state->TunePresetIndex, 1, 4));
                BulkApplySurfaceBlendPresetToWorld(view, preset);
            });
        }
        if (auto* clearBtn = dynamic_cast<Button*>(panel->FindById("SurfaceBlendClearSelection"_sid)))
        {
            clearBtn->SetTooltip("Remove explicit SurfaceBlend components from selected entities.");
            clearBtn->SetOnClick([&view](UIEvent&) {
                ClearSurfaceBlendFromEntities(view, view.GetSelectedEntities());
            });
        }

        if (bridgeProfileDrop)
        {
            bridgeProfileDrop->SetOptionsFromLabels({"Concave Fillet", "Soil Mound", "Root Collar", "Rubble Skirt"});
            bridgeProfileDrop->SetTooltip("Procedural 3D blend-zone transition profile for selected entities.");
            bridgeProfileDrop->SetOnValueChanged([bridgeProfileDrop, state, &view](const std::string&) {
                if (state->Syncing)
                    return;
                const int idx = std::clamp(bridgeProfileDrop->GetSelectedIndex(), 0, 3);
                UpdateSurfaceBlendBridgeOnEntities(
                    view, view.GetSelectedEntities(), "Change Blend Bridge Profile",
                    [idx](Components::SurfaceBlendBridge& b) {
                        b.Profile = static_cast<Components::SurfaceBlendBridgeProfile>(idx);
                    });
            });
        }
        if (bridgeToggle)
        {
            bridgeToggle->SetTooltip("Generate non-destructive 3D blend-zone bridge geometry on selected entities.");
            bridgeToggle->SetOnValueChanged([state, &view](bool v) {
                if (state->Syncing)
                    return;
                SetSurfaceBlendBridgeEnabledOnEntities(view, view.GetSelectedEntities(), v);
            });
        }
        if (bridgeWidthSlider)
        {
            bridgeWidthSlider->SetTooltip("Outward procedural bridge skirt width along the terrain in meters.");
            auto onWidth = [state, &view, bridgeWidthValue](float v) {
                if (state->Syncing)
                    return;
                const float clamped = std::clamp(v, Components::SurfaceBlendBridge::kMinWidthMeters,
                                                 Components::SurfaceBlendBridge::kMaxWidthMeters);
                UpdateSurfaceBlendBridgeOnEntities(
                    view, view.GetSelectedEntities(), "Change Blend Bridge Width",
                    [clamped](Components::SurfaceBlendBridge& b) { b.Width = clamped; });
                if (bridgeWidthValue)
                    bridgeWidthValue->SetText(std::format("{:.2f} m", clamped));
            };
            bridgeWidthSlider->SetOnValueChanged(onWidth);
        }
        if (bridgeRiseSlider)
        {
            bridgeRiseSlider->SetTooltip("Vertical climb of the procedural bridge up the placed mesh surface in meters.");
            auto onRise = [state, &view, bridgeRiseValue](float v) {
                if (state->Syncing)
                    return;
                const float clamped = std::clamp(v, Components::SurfaceBlendBridge::kMinRiseMeters,
                                                 Components::SurfaceBlendBridge::kMaxRiseMeters);
                UpdateSurfaceBlendBridgeOnEntities(
                    view, view.GetSelectedEntities(), "Change Blend Bridge Rise",
                    [clamped](Components::SurfaceBlendBridge& b) { b.RiseHeight = clamped; });
                if (bridgeRiseValue)
                    bridgeRiseValue->SetText(std::format("{:.2f} m", clamped));
            };
            bridgeRiseSlider->SetOnValueChanged(onRise);
        }
        if (bridgeCurveSlider)
        {
            bridgeCurveSlider->SetTooltip("Concavity / fullness of the procedural bridge cross-section.");
            auto onCurve = [state, &view, bridgeCurveValue](float v) {
                if (state->Syncing)
                    return;
                const float clamped = std::clamp(v, Components::SurfaceBlendBridge::kMinFilletCurve,
                                                 Components::SurfaceBlendBridge::kMaxFilletCurve);
                UpdateSurfaceBlendBridgeOnEntities(
                    view, view.GetSelectedEntities(), "Change Blend Bridge Curve",
                    [clamped](Components::SurfaceBlendBridge& b) { b.FilletCurve = clamped; });
                if (bridgeCurveValue)
                    bridgeCurveValue->SetText(std::format("{:.2f}", clamped));
            };
            bridgeCurveSlider->SetOnValueChanged(onCurve);
        }
        if (bridgeNoiseSlider)
        {
            bridgeNoiseSlider->SetTooltip("Organic height and contour breakup amplitude for procedural bridge geometry.");
            auto onNoise = [state, &view, bridgeNoiseValue](float v) {
                if (state->Syncing)
                    return;
                const float clamped = std::clamp(v, Components::SurfaceBlendBridge::kMinNoiseAmplitude,
                                                 Components::SurfaceBlendBridge::kMaxNoiseAmplitude);
                UpdateSurfaceBlendBridgeOnEntities(
                    view, view.GetSelectedEntities(), "Change Blend Bridge Noise",
                    [clamped](Components::SurfaceBlendBridge& b) { b.NoiseAmplitude = clamped; });
                if (bridgeNoiseValue)
                    bridgeNoiseValue->SetText(std::format("{:.2f}", clamped));
            };
            bridgeNoiseSlider->SetOnValueChanged(onNoise);
        }
        if (bridgeBakeBtn)
        {
            bridgeBakeBtn->SetTooltip("Bake selected procedural blend-zone bridge meshes to .glb under Assets/Models/Baked/.");
            bridgeBakeBtn->SetOnClick([&view, state](UIEvent&) {
                std::string lastPath;
                const size_t count = BakeSurfaceBlendBridgeForEntities(view, view.GetSelectedEntities(), &lastPath);
                if (count > 0u)
                    state->LastBakeNote = std::format(" · baked {} GLB", count);
                else
                    state->LastBakeNote = " · enable Bridge Geo first";
            });
        }
    }

    const auto settings = ReadCurrentSettings(*feature);
    state->Syncing = true;
    if (enabledBox)
        enabledBox->SetValueWithoutNotify(settings.Enabled);
    if (autoTerrainBox)
        autoTerrainBox->SetValueWithoutNotify(settings.AutoBlendPlacedAssetsOnTerrain);
    if (blendAllBox)
        blendAllBox->SetValueWithoutNotify(settings.BlendAllMeshesByDefault);
    if (worldNoiseBox)
        worldNoiseBox->SetValueWithoutNotify(settings.UseWorldSpaceNoise);
    if (ditheredBox)
        ditheredBox->SetValueWithoutNotify(settings.DitheredBlend);
    if (qualityDrop)
        qualityDrop->SetSelectedIndexWithoutNotify(static_cast<int>(settings.Quality));
    if (debugDrop)
        debugDrop->SetSelectedIndexWithoutNotify(static_cast<int>(settings.DebugMode));

    const bool showSplit = settings.DebugMode == Components::SurfaceBlendDebugMode::SplitCompare;
    for (UIElement* el : {splitCaption, static_cast<UIElement*>(splitSlider)})
    {
        if (!el)
            continue;
        if (showSplit)
            el->RemoveClass("hidden");
        else
            el->AddClass("hidden");
    }
    if (splitSlider)
        splitSlider->SetValueWithoutNotify(settings.SplitPosition);

    const int tuneIdx = std::clamp(state->TunePresetIndex, 1, 4);
    if (tunePresetDrop)
        tunePresetDrop->SetSelectedIndexWithoutNotify(tuneIdx - 1);
    const float rad = settings.PresetRadiusMeters[static_cast<size_t>(tuneIdx)];
    const float soft = settings.PresetSoftness[static_cast<size_t>(tuneIdx)];
    if (radiusSlider)
        radiusSlider->SetValueWithoutNotify(rad);
    if (radiusValue)
        radiusValue->SetText(std::format("{:.2f} m", rad));
    if (softnessSlider)
        softnessSlider->SetValueWithoutNotify(soft);
    if (softnessValue)
        softnessValue->SetText(std::format("{:.2f}", soft));
    if (noiseAmpSlider)
        noiseAmpSlider->SetValueWithoutNotify(settings.NoiseAmplitude);
    if (noiseAmpValue)
        noiseAmpValue->SetText(std::format("{:.2f}", settings.NoiseAmplitude));
    if (noiseScaleSlider)
        noiseScaleSlider->SetValueWithoutNotify(settings.NoiseScale);
    if (noiseScaleValue)
        noiseScaleValue->SetText(std::format("{:.1f}", settings.NoiseScale));

    Components::SurfaceBlendBridge shownBridge{};
    bool anyBridgeEnabled = false;
    for (ECS::EntityHandle e : view.GetSelectedEntities())
    {
        if (e.IsValid() && view.GetWorld().IsValid(e))
        {
            if (const auto* b = view.GetWorld().GetComponent<Components::SurfaceBlendBridge>(e))
            {
                shownBridge = *b;
                anyBridgeEnabled = b->Enabled;
                break;
            }
        }
    }
    if (bridgeToggle)
        bridgeToggle->SetValueWithoutNotify(anyBridgeEnabled);
    if (bridgeProfileDrop)
        bridgeProfileDrop->SetSelectedIndexWithoutNotify(static_cast<int>(shownBridge.Profile));
    if (bridgeWidthSlider)
        bridgeWidthSlider->SetValueWithoutNotify(shownBridge.Width);
    if (bridgeWidthValue)
        bridgeWidthValue->SetText(std::format("{:.2f} m", shownBridge.Width));
    if (bridgeRiseSlider)
        bridgeRiseSlider->SetValueWithoutNotify(shownBridge.RiseHeight);
    if (bridgeRiseValue)
        bridgeRiseValue->SetText(std::format("{:.2f} m", shownBridge.RiseHeight));
    if (bridgeCurveSlider)
        bridgeCurveSlider->SetValueWithoutNotify(shownBridge.FilletCurve);
    if (bridgeCurveValue)
        bridgeCurveValue->SetText(std::format("{:.2f}", shownBridge.FilletCurve));
    if (bridgeNoiseSlider)
        bridgeNoiseSlider->SetValueWithoutNotify(shownBridge.NoiseAmplitude);
    if (bridgeNoiseValue)
        bridgeNoiseValue->SetText(std::format("{:.2f}", shownBridge.NoiseAmplitude));

    if (statusLabel)
    {
        const auto diag = feature->GetWorldDiagnostics(view.GetWorld().GetWorldId());
        size_t blendableSelected = 0u;
        for (ECS::EntityHandle e : view.GetSelectedEntities())
        {
            if (IsBlendableSceneEntity(view.GetWorld(), e))
                ++blendableSelected;
        }
        statusLabel->SetText(std::format("{} selected · {} active · {} terrain{}",
                                         blendableSelected, diag.ActiveEntityCount, diag.TerrainEntityCount,
                                         state->LastBakeNote));
    }
    state->Syncing = false;
}

void RegisterSurfaceBlendTool()
{
    SceneViewToolStripEntry entry;
    entry.Id = kToolId;
    entry.PinToToolbar = true;
    entry.Icon = "editor:Icons/surface-blend.svg";
    entry.Tooltip = "Surface Blending: assign blend presets, tune seam noise and quality, and inspect debug views.";
    entry.CreateTool = [](SceneViewController& view) {
        return std::make_unique<SurfaceBlendSceneTool>(view, std::make_shared<ToolUiState>());
    };
    SceneViewToolStripRegistry::Get().Register(std::move(entry));
}

} // namespace GameEngine::Editor
