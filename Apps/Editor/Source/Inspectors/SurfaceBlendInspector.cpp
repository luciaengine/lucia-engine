#include "Inspectors/SurfaceBlendInspector.h"

#include "Components/Name.h"
#include "Components/Rendering/PostProcessEffects/SurfaceBlendEffect.h"
#include "Components/Rendering/SurfaceBlend.h"
#include "Components/Rendering/SurfaceBlendBridge.h"
#include "Core/Engine.h"
#include "ECSModules/Rendering/Systems/SurfaceBlendBridgeSystem.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorComponent/InspectorComponentRowHelpers.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Logger/Logger.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cctype>
#include <filesystem>

namespace GameEngine
{
namespace
{

constexpr EnumEntry<Components::SurfaceBlendPreset> kSurfaceBlendPresetEntries[] = {
    {Components::SurfaceBlendPreset::None, "None (Off)"},
    {Components::SurfaceBlendPreset::Small, "Small"},
    {Components::SurfaceBlendPreset::Medium, "Medium"},
    {Components::SurfaceBlendPreset::Large, "Large"},
    {Components::SurfaceBlendPreset::ExtraLarge, "Extra Large"},
};

constexpr EnumEntry<int32> kPresetIntEntries[] = {
    {0, "None"},
    {1, "Small"},
    {2, "Medium"},
    {3, "Large"},
    {4, "Extra Large"},
};

constexpr EnumEntry<int32> kQualityIntEntries[] = {
    {0, "Low"},
    {1, "Medium"},
    {2, "High"},
    {3, "Ultra"},
};

constexpr EnumEntry<int32> kDebugModeIntEntries[] = {
    {0, "Off"},
    {1, "Preset + Seam Map"},
    {2, "Seam Weight Heatmap"},
    {3, "Split Compare (ON / OFF)"},
};

constexpr EnumEntry<Components::SurfaceBlendBridgeProfile> kBridgeProfileEntries[] = {
    {Components::SurfaceBlendBridgeProfile::ConcaveFillet, "Concave Fillet"},
    {Components::SurfaceBlendBridgeProfile::SoilMound, "Soil Mound"},
    {Components::SurfaceBlendBridgeProfile::RootCollar, "Root Collar"},
    {Components::SurfaceBlendBridgeProfile::RubbleSkirt, "Rubble Skirt"},
};

template <typename TComponent, typename SetterFn>
void AddComponentBoolRow(UIElement* parent, const char* label, bool value, ECS::World* w, ECS::EntityHandle e,
                         Editor::EditorChangeNotifications* n, Editor::UndoRedoService* undo, const char* undoTitle,
                         SetterFn&& setter, const char* tooltip)
{
    InspectorDrag::AddToggleRow(
        parent, label, value,
        [w, e, n, undo, undoTitle, setter = std::forward<SetterFn>(setter)](bool enabled) {
            InspectorDrag::CommitComponentWithUndo<TComponent>(
                w, e, n, undo, undoTitle, [enabled, &setter](TComponent& comp) { setter(comp, enabled); });
        },
        tooltip);
}

} // namespace

void RegisterSurfaceBlendInspector()
{
    using namespace InspectorDrag;
    using SB = Components::SurfaceBlend;

    InspectorRegistry::Get().RegisterComponentInspector<SB>([](const InspectorContext& ctx) {
        if (!ctx.Parent || !ctx.World || !ctx.Entity.IsValid())
            return;
        const auto* comp = ctx.World->GetComponent<SB>(ctx.Entity);
        if (!comp)
        {
            InspectorUI::AddLine(ctx.Parent, "(SurfaceBlend missing)");
            return;
        }

        ECS::World* w = ctx.World;
        ECS::EntityHandle e = ctx.Entity;
        Editor::EditorChangeNotifications* n = ctx.ChangeNotifications;
        Editor::UndoRedoService* undo = ctx.Undo;
        auto refresh = ctx.RequestInspectorRefresh;

        AddComponentBoolRow<SB>(
            ctx.Parent, "Enabled", comp->Enabled, w, e, n, undo, "Toggle Surface Blend",
            [](SB& u, bool v) { u.Enabled = v; },
            "Enable screen-space seam blending for this entity.");

        if (auto* presetField = InspectorUI::AddEnumRow(
                ctx.Parent, "Blend Size", kSurfaceBlendPresetEntries, comp->Preset,
                "World-space seam blend preset. Smaller preset wins symmetrically across intersecting seams."))
        {
            presetField->SetOnValueChanged([w, e, n, undo, refresh](Components::SurfaceBlendPreset preset) {
                CommitComponentWithUndo<SB>(w, e, n, undo, "Change Surface Blend Preset",
                                            [preset](SB& u) {
                                                u.Preset = preset;
                                                u.Enabled = (preset != Components::SurfaceBlendPreset::None);
                                            });
                if (refresh)
                    refresh();
            });
        }

        AddComponentFloatRowWithDrag<SB>(
            ctx.Parent, "Custom Radius (m)", comp->CustomRadius, w, e, n, undo,
            "Change Surface Blend Custom Radius",
            [](SB& u, float v) {
                u.CustomRadius = std::clamp(v, SB::kMinCustomRadiusMeters, SB::kMaxCustomRadiusMeters);
            },
            0.0f,
            "Optional world-space blend radius override in meters (0 uses the active Blend Size preset).",
            {}, SB::kMinCustomRadiusMeters, SB::kMaxCustomRadiusMeters);

        AddComponentIntRowWithDrag<SB>(
            ctx.Parent, "Blend Group Mask", static_cast<int>(comp->BlendGroupMask), w, e, n, undo,
            "Change Surface Blend Group Mask",
            [](SB& u, int v) { u.BlendGroupMask = static_cast<uint8_t>(std::clamp(v, 0, 255)); },
            static_cast<int>(SB::kDefaultGroupMask),
            "8-bit group mask (1 = terrain/environment, 2 = dynamic actors). Intersecting surfaces blend when masks overlap.")->SetRange(0, 255);

        AddComponentIntRowWithDrag<SB>(
            ctx.Parent, "Exclude Group Mask", static_cast<int>(comp->ExcludeGroupMask), w, e, n, undo,
            "Change Surface Blend Exclude Mask",
            [](SB& u, int v) { u.ExcludeGroupMask = static_cast<uint8_t>(std::clamp(v, 0, 255)); },
            0,
            "8-bit exclusion mask cleared from Blend Group Mask before matching neighbors.")->SetRange(0, 255);

        AddComponentBoolRow<SB>(
            ctx.Parent, "Exclude Auto-Blend", comp->ExcludeFromAutoBlend, w, e, n, undo,
            "Toggle Exclude From Auto-Blend",
            [](SB& u, bool v) { u.ExcludeFromAutoBlend = v; },
            "Prevent automatic placed-asset terrain blending rules from applying to this entity.");

        const char* resetTip = "Restore SurfaceBlend preset, custom radius, and group masks to defaults.";
        InspectorUI::AddActionButtonRow(
            ctx.Parent, "Quick Actions",
            {{
                "Opt Out (None)",
                "Set this entity to None so it never blends into floors or terrain.",
                [w, e, n, undo, refresh]() {
                    CommitComponentWithUndo<SB>(w, e, n, undo, "Opt Out Surface Blend", [](SB& u) {
                        u.Preset = Components::SurfaceBlendPreset::None;
                        u.Enabled = false;
                        u.ExcludeFromAutoBlend = true;
                    });
                    if (refresh)
                        refresh();
                },
            },
             {
                 "Reset Defaults",
                 resetTip,
                 [w, e, n, undo, refresh]() {
                     CommitComponentWithUndo<SB>(w, e, n, undo, "Reset Surface Blend", [](SB& u) { u = SB{}; });
                     if (refresh)
                         refresh();
                 },
             }},
            resetTip);
    });
}

void RegisterSurfaceBlendEffectInspector()
{
    using namespace InspectorDrag;
    using E = Components::SurfaceBlendEffect;

    InspectorRegistry::Get().RegisterComponentInspector<E>([](const InspectorContext& ctx) {
        if (!ctx.Parent || !ctx.World || !ctx.Entity.IsValid())
            return;
        const auto* effect = ctx.World->GetComponent<E>(ctx.Entity);
        if (!effect)
            return;

        ECS::World* w = ctx.World;
        ECS::EntityHandle e = ctx.Entity;
        Editor::EditorChangeNotifications* n = ctx.ChangeNotifications;
        Editor::UndoRedoService* undo = ctx.Undo;
        auto refresh = ctx.RequestInspectorRefresh;

        AddComponentFloatRowWithDrag<E>(
            ctx.Parent, "Blend Strength", effect->BlendStrength, w, e, n, undo,
            "Change Surface Blend Strength",
            [](E& u, float v) { u.BlendStrength = Math::Clamp01(v); }, 1.0f,
            "Master seam blend opacity [0..1].", {}, 0.0f, 1.0f);

        AddComponentBoolRow<E>(
            ctx.Parent, "Auto-Blend on Terrain", effect->AutoBlendPlacedAssetsOnTerrain, w, e, n, undo,
            "Toggle Auto-Blend Placed Assets on Terrain",
            [](E& u, bool v) { u.AutoBlendPlacedAssetsOnTerrain = v; },
            "Automatically blend placed trees, rocks, boulders, cliffs, and static props on terrain.");

        AddComponentBoolRow<E>(
            ctx.Parent, "Auto Terrain", effect->AutoBlendTerrain, w, e, n, undo,
            "Toggle Auto-Blend Terrain",
            [](E& u, bool v) { u.AutoBlendTerrain = v; },
            "Include Terrain and CBTTerrain surfaces in automatic terrain blending.");

        AddComponentBoolRow<E>(
            ctx.Parent, "Auto Trees & Foliage", effect->AutoBlendTreesAndFoliage, w, e, n, undo,
            "Toggle Auto-Blend Trees and Foliage",
            [](E& u, bool v) { u.AutoBlendTreesAndFoliage = v; },
            "Include placed trees and forest stands in automatic terrain blending.");

        AddComponentBoolRow<E>(
            ctx.Parent, "Auto Rocks & Props", effect->AutoBlendRocksAndStaticProps, w, e, n, undo,
            "Toggle Auto-Blend Rocks and Static Props",
            [](E& u, bool v) { u.AutoBlendRocksAndStaticProps = v; },
            "Include rocks, boulders, cliffs, and static props in automatic terrain blending.");

        AddComponentBoolRow<E>(
            ctx.Parent, "Exclude Characters", effect->ExcludeCharactersAndDynamicActors, w, e, n, undo,
            "Toggle Exclude Characters and Dynamic Actors",
            [](E& u, bool v) { u.ExcludeCharactersAndDynamicActors = v; },
            "Exclude skinned characters and dynamic physics actors from automatic terrain blending.");

        AddComponentBoolRow<E>(
            ctx.Parent, "Blend All Meshes", effect->BlendAllMeshesByDefault, w, e, n, undo,
            "Toggle Blend All Meshes By Default",
            [](E& u, bool v) { u.BlendAllMeshesByDefault = v; },
            "Blend all opaque meshes globally without adding per-entity SurfaceBlend components.");

        if (auto* qualityRow = InspectorUI::AddEnumRow(
                ctx.Parent, "Quality Preset", kQualityIntEntries, effect->Quality,
                "Hardware quality tier scaling sample count, search radius, and bilateral anti-halo filtering."))
        {
            qualityRow->SetOnValueChanged([w, e, n, undo](int32 v) {
                CommitComponentWithUndo<E>(w, e, n, undo, "Change Surface Blend Quality",
                                           [v](E& u) { u.Quality = std::clamp(v, 0, E::kQualityMax); });
            });
        }

        if (auto* debugRow = InspectorUI::AddEnumRow(
                ctx.Parent, "Debug View", kDebugModeIntEntries, effect->DebugMode,
                "Inspect color-coded preset zones + active seams, seam heatmap, or live ON/OFF split comparison."))
        {
            debugRow->SetOnValueChanged([w, e, n, undo, refresh](int32 v) {
                CommitComponentWithUndo<E>(w, e, n, undo, "Change Surface Blend Debug View",
                                           [v](E& u) { u.DebugMode = std::clamp(v, 0, E::kDebugModeMax); });
                if (refresh)
                    refresh();
            });
        }

        if (effect->DebugMode == 3)
        {
            AddComponentFloatRowWithDrag<E>(
                ctx.Parent, "Split Position", effect->SplitPosition, w, e, n, undo,
                "Change Surface Blend Split Position",
                [](E& u, float v) { u.SplitPosition = Math::Clamp01(v); }, 0.5f,
                "Horizontal divider position [0..1] for live ON/OFF split comparison.", {}, 0.0f, 1.0f);
        }

        AddComponentFloatRowWithDrag<E>(
            ctx.Parent, "Small Radius (m)", effect->SmallRadiusMeters, w, e, n, undo,
            "Change Small Blend Radius",
            [](E& u, float v) { u.SmallRadiusMeters = std::clamp(v, E::kMinRadiusMeters, E::kMaxRadiusMeters); },
            0.12f, "World-space seam radius for the Small preset.", {}, E::kMinRadiusMeters, E::kMaxRadiusMeters);

        AddComponentFloatRowWithDrag<E>(
            ctx.Parent, "Medium Radius (m)", effect->MediumRadiusMeters, w, e, n, undo,
            "Change Medium Blend Radius",
            [](E& u, float v) { u.MediumRadiusMeters = std::clamp(v, E::kMinRadiusMeters, E::kMaxRadiusMeters); },
            0.28f, "World-space seam radius for the Medium preset.", {}, E::kMinRadiusMeters, E::kMaxRadiusMeters);

        AddComponentFloatRowWithDrag<E>(
            ctx.Parent, "Large Radius (m)", effect->LargeRadiusMeters, w, e, n, undo,
            "Change Large Blend Radius",
            [](E& u, float v) { u.LargeRadiusMeters = std::clamp(v, E::kMinRadiusMeters, E::kMaxRadiusMeters); },
            0.55f, "World-space seam radius for the Large preset.", {}, E::kMinRadiusMeters, E::kMaxRadiusMeters);

        AddComponentFloatRowWithDrag<E>(
            ctx.Parent, "XL Radius (m)", effect->ExtraLargeRadiusMeters, w, e, n, undo,
            "Change Extra Large Blend Radius",
            [](E& u, float v) { u.ExtraLargeRadiusMeters = std::clamp(v, E::kMinRadiusMeters, E::kMaxRadiusMeters); },
            1.00f, "World-space seam radius for the Extra Large preset.", {}, E::kMinRadiusMeters, E::kMaxRadiusMeters);

        AddComponentFloatRowWithDrag<E>(
            ctx.Parent, "Noise Amplitude", effect->NoiseAmplitude, w, e, n, undo,
            "Change Seam Noise Amplitude",
            [](E& u, float v) { u.NoiseAmplitude = Math::Clamp01(v); }, 0.35f,
            "Organic seam edge breakup strength [0..1].", {}, 0.0f, 1.0f);

        AddComponentFloatRowWithDrag<E>(
            ctx.Parent, "Noise Scale", effect->NoiseScale, w, e, n, undo,
            "Change Seam Noise Scale",
            [](E& u, float v) { u.NoiseScale = std::clamp(v, E::kMinNoiseScale, E::kMaxNoiseScale); }, 4.0f,
            "Organic noise spatial frequency (cycles per meter in world space).", {},
            E::kMinNoiseScale, E::kMaxNoiseScale);

        AddComponentBoolRow<E>(
            ctx.Parent, "World-Space Noise", effect->UseWorldSpaceNoise, w, e, n, undo,
            "Toggle World-Space Seam Noise",
            [](E& u, bool v) { u.UseWorldSpaceNoise = v; },
            "Lock organic seam breakup to 3D world coordinates so seams stay stable under camera motion.");

        AddComponentBoolRow<E>(
            ctx.Parent, "Dithered Blend", effect->DitheredBlend, w, e, n, undo,
            "Toggle Dithered Surface Blend",
            [](E& u, bool v) { u.DitheredBlend = v; },
            "Use stochastic interleaved-gradient dithering instead of smooth blending to preserve crisp micro-detail.");

        if (auto* largePresetRow = InspectorUI::AddEnumRow(
                ctx.Parent, "Auto Large Asset", kPresetIntEntries, effect->AutoLargeAssetPreset,
                "Default automatic blend preset for placed trees, rocks, boulders, and cliffs."))
        {
            largePresetRow->SetOnValueChanged([w, e, n, undo](int32 v) {
                CommitComponentWithUndo<E>(w, e, n, undo, "Change Auto Large Asset Preset",
                                           [v](E& u) { u.AutoLargeAssetPreset = std::clamp(v, 0, E::kPresetMax); });
            });
        }

        if (auto* smallPresetRow = InspectorUI::AddEnumRow(
                ctx.Parent, "Auto Small Prop", kPresetIntEntries, effect->AutoSmallPropPreset,
                "Default automatic blend preset for smaller static props placed on terrain."))
        {
            smallPresetRow->SetOnValueChanged([w, e, n, undo](int32 v) {
                CommitComponentWithUndo<E>(w, e, n, undo, "Change Auto Small Prop Preset",
                                           [v](E& u) { u.AutoSmallPropPreset = std::clamp(v, 0, E::kPresetMax); });
            });
        }
    });
}

void RegisterSurfaceBlendBridgeInspector()
{
    using namespace InspectorDrag;
    using B = Components::SurfaceBlendBridge;

    InspectorRegistry::Get().RegisterComponentInspector<B>([](const InspectorContext& ctx) {
        if (!ctx.Parent || !ctx.World || !ctx.Entity.IsValid())
            return;
        const auto* comp = ctx.World->GetComponent<B>(ctx.Entity);
        if (!comp)
            return;

        ECS::World* w = ctx.World;
        ECS::EntityHandle e = ctx.Entity;
        Editor::EditorChangeNotifications* n = ctx.ChangeNotifications;
        Editor::UndoRedoService* undo = ctx.Undo;
        auto refresh = ctx.RequestInspectorRefresh;

        AddComponentBoolRow<B>(
            ctx.Parent, "Enabled", comp->Enabled, w, e, n, undo, "Toggle Surface Blend Bridge",
            [](B& u, bool v) { u.Enabled = v; },
            "Enable non-destructive procedural 3D blend-zone transition geometry along the intersection contour.");

        if (auto* profileRow = InspectorUI::AddEnumRow(
                ctx.Parent, "Profile", kBridgeProfileEntries, comp->Profile,
                "3D silhouette profile: Concave Fillet, Soil Mound, flared Root Collar, or clumped Rubble Skirt."))
        {
            profileRow->SetOnValueChanged([w, e, n, undo](Components::SurfaceBlendBridgeProfile p) {
                CommitComponentWithUndo<B>(w, e, n, undo, "Change Blend Bridge Profile", [p](B& u) { u.Profile = p; });
            });
        }

        AddComponentFloatRowWithDrag<B>(
            ctx.Parent, "Width (m)", comp->Width, w, e, n, undo, "Change Blend Bridge Width",
            [](B& u, float v) { u.Width = std::clamp(v, B::kMinWidthMeters, B::kMaxWidthMeters); }, 0.70f,
            "Outward skirt width along the terrain from the traced contour in meters.", {}, B::kMinWidthMeters,
            B::kMaxWidthMeters);

        AddComponentFloatRowWithDrag<B>(
            ctx.Parent, "Rise Height (m)", comp->RiseHeight, w, e, n, undo, "Change Blend Bridge Rise",
            [](B& u, float v) { u.RiseHeight = std::clamp(v, B::kMinRiseMeters, B::kMaxRiseMeters); }, 0.38f,
            "Vertical climb of the inner bridge ring up the placed mesh surface in meters.", {}, B::kMinRiseMeters,
            B::kMaxRiseMeters);

        AddComponentFloatRowWithDrag<B>(
            ctx.Parent, "Fillet Curve", comp->FilletCurve, w, e, n, undo, "Change Blend Bridge Curve",
            [](B& u, float v) { u.FilletCurve = std::clamp(v, B::kMinFilletCurve, B::kMaxFilletCurve); }, 0.55f,
            "Cross-section concavity / fullness [0.05..1.0].", {}, B::kMinFilletCurve, B::kMaxFilletCurve);

        AddComponentIntRowWithDrag<B>(
            ctx.Parent, "Radial Segments", comp->RadialSegments, w, e, n, undo, "Change Bridge Radial Segments",
            [](B& u, int v) { u.RadialSegments = std::clamp(v, B::kMinRadialSegments, B::kMaxRadialSegments); }, 48,
            "Angular subdivision density around the traced intersection contour.")->SetRange(B::kMinRadialSegments, B::kMaxRadialSegments);

        AddComponentIntRowWithDrag<B>(
            ctx.Parent, "Profile Rings", comp->ProfileRings, w, e, n, undo, "Change Bridge Profile Rings",
            [](B& u, int v) { u.ProfileRings = std::clamp(v, B::kMinProfileRings, B::kMaxProfileRings); }, 8,
            "Cross-sectional subdivision rings between inner mesh and outer terrain.")->SetRange(B::kMinProfileRings, B::kMaxProfileRings);

        AddComponentFloatRowWithDrag<B>(
            ctx.Parent, "Noise Amplitude", comp->NoiseAmplitude, w, e, n, undo, "Change Bridge Noise Amplitude",
            [](B& u, float v) { u.NoiseAmplitude = std::clamp(v, B::kMinNoiseAmplitude, B::kMaxNoiseAmplitude); },
            0.14f, "Organic world-space height and radial contour breakup in meters.", {}, B::kMinNoiseAmplitude,
            B::kMaxNoiseAmplitude);

        AddComponentFloatRowWithDrag<B>(
            ctx.Parent, "Noise Scale", comp->NoiseScale, w, e, n, undo, "Change Bridge Noise Scale",
            [](B& u, float v) { u.NoiseScale = std::clamp(v, B::kMinNoiseScale, B::kMaxNoiseScale); }, 2.6f,
            "Spatial frequency of organic height breakup and rubble clumping.", {}, B::kMinNoiseScale,
            B::kMaxNoiseScale);

        AddComponentIntRowWithDrag<B>(
            ctx.Parent, "Clump Lobes", comp->ClumpLobes, w, e, n, undo, "Change Bridge Clump Lobes",
            [](B& u, int v) { u.ClumpLobes = std::clamp(v, B::kMinClumpLobes, B::kMaxClumpLobes); }, 5,
            "Number of organic buttress/clump lobes for Root Collar and Rubble Skirt profiles.")->SetRange(B::kMinClumpLobes, B::kMaxClumpLobes);

        AddComponentFloatRowWithDrag<B>(
            ctx.Parent, "Terrain Sink (m)", comp->TerrainSink, w, e, n, undo, "Change Bridge Terrain Sink",
            [](B& u, float v) { u.TerrainSink = std::clamp(v, 0.0f, 0.3f); }, 0.03f,
            "Downward tuck of the outer lip under steep curved terrain to avoid hairline gaps.", {}, 0.0f, 0.3f);

        AddComponentFloatRowWithDrag<B>(
            ctx.Parent, "Mesh Inset (m)", comp->MeshInset, w, e, n, undo, "Change Bridge Mesh Inset",
            [](B& u, float v) { u.MeshInset = std::clamp(v, 0.0f, 0.3f); }, 0.02f,
            "Inward tuck of the inner collar into the source mesh surface.", {}, 0.0f, 0.3f);

        AddComponentFloatRowWithDrag<B>(
            ctx.Parent, "UV Tiling", comp->UvTiling, w, e, n, undo, "Change Bridge UV Tiling",
            [](B& u, float v) { u.UvTiling = std::clamp(v, B::kMinUvTiling, B::kMaxUvTiling); }, 1.0f,
            "World-space UV tiling multiplier across the bridge skirt.", {}, B::kMinUvTiling, B::kMaxUvTiling);

        AddComponentBoolRow<B>(
            ctx.Parent, "Inherit Surface Blend", comp->InheritSurfaceBlend, w, e, n, undo,
            "Toggle Bridge Inherit Surface Blend",
            [](B& u, bool v) { u.InheritSurfaceBlend = v; },
            "Attach SurfaceBlend to the generated bridge mesh so screen-space blending softens both its inner and outer seams.");

        AddComponentBoolRow<B>(
            ctx.Parent, "Cast Shadows", comp->CastShadows, w, e, n, undo, "Toggle Bridge Cast Shadows",
            [](B& u, bool v) { u.CastShadows = v; },
            "Allow the generated blend-zone bridge mesh to cast shadows.");

        AddComponentBoolRow<B>(
            ctx.Parent, "Receive Shadows", comp->ReceiveShadows, w, e, n, undo, "Toggle Bridge Receive Shadows",
            [](B& u, bool v) { u.ReceiveShadows = v; },
            "Allow the generated blend-zone bridge mesh to receive shadows.");

        InspectorUI::AddActionButtonRow(
            ctx.Parent, "Bridge Actions",
            {{
                "Rebuild Now",
                "Force non-destructive regeneration of the procedural blend-zone bridge mesh.",
                [e]() { Engine::Renderer::SurfaceBlendBridgeSystem::RequestRebuild(e); },
            },
             {
                 "Bake GLB",
                 "Export the current procedural bridge mesh as a binary .glb under Assets/Models/Baked/.",
                 [w, e]() {
                     if (!w || !e.IsValid() || !w->IsValid(e))
                         return;
                     std::filesystem::path dir = EngineCore::GetInstance().GetWorkspaceRoot();
                     dir = dir.empty() ? (std::filesystem::temp_directory_path() / "LuciaBakedBridges")
                                       : (dir / "Assets" / "Models" / "Baked");
                     std::string name = "Entity_" + std::to_string(e.Bits());
                     if (const auto* nc = w->GetComponent<Components::Name>(e); nc && !nc->View().empty())
                     {
                         name.clear();
                         for (char ch : nc->View())
                         {
                             if (std::isalnum(static_cast<unsigned char>(ch)) || ch == '_' || ch == '-')
                                 name.push_back(ch);
                             else if (ch == ' ')
                                 name.push_back('_');
                         }
                         if (name.empty())
                             name = "Entity_" + std::to_string(e.Bits());
                     }
                     const std::filesystem::path outPath = dir / (name + "_BlendBridge.glb");
                     std::string err;
                     if (Engine::Renderer::SurfaceBlendBridgeSystem::BakeBridgeForEntityToGlb(*w, e, outPath, &err))
                         Logger::Log::Info("SurfaceBlendBridgeInspector: baked bridge mesh to '{}'", outPath.string());
                     else
                         Logger::Log::Warning("SurfaceBlendBridgeInspector: bake failed: {}", err);
                 },
             },
             {
                 "Reset",
                 "Restore procedural blend-zone bridge parameters to defaults.",
                 [w, e, n, undo, refresh]() {
                     CommitComponentWithUndo<B>(w, e, n, undo, "Reset Surface Blend Bridge", [](B& u) { u = B{}; });
                     if (refresh)
                         refresh();
                 },
             }},
            "Rebuild, bake to .glb, or reset procedural blend-zone bridge geometry.");
    });
}

} // namespace GameEngine
