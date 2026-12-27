#include "Inspectors/PostProcessEffects/AmbientOcclusionEffectInspector.h"

#include "InspectorRegistry.h"

#include "Components/Rendering/PostProcessEffects/AmbientOcclusionEffect.h"
#include "Editor/Entities/EditorECSHelpers.h"

#include "Inspectors/InspectorComponent/InspectorComponentRowHelpers.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Mathematics/Interpolation.h"
#include "UI/Controls/EnumField.h"

#include <algorithm>

namespace GameEngine
{
namespace
{
constexpr EnumEntry<Components::AOMode> kAoModes[] = {
    {Components::AOMode::GTAO, "GTAO"},
    {Components::AOMode::RayTraced, "Ray Traced"},
};
} // namespace

void RegisterAmbientOcclusionEffectInspector()
{
    using namespace InspectorDrag;
    using AmbientOcclusion = Components::AmbientOcclusionEffect;

    InspectorFn fn = [](const InspectorContext& ctx)
    {
        if (!ctx.Parent || !ctx.World || !ctx.Entity.IsValid())
            return;

        auto* effect = ctx.World->GetComponent<AmbientOcclusion>(ctx.Entity);
        if (!effect)
            return;

        ECS::World* w = ctx.World;
        ECS::EntityHandle e = ctx.Entity;
        Editor::EditorChangeNotifications* n = ctx.ChangeNotifications;
        Editor::UndoRedoService* undo = ctx.Undo;

        AddComponentFloatRowWithDrag<AmbientOcclusion>(ctx.Parent, "Intensity", effect->Intensity, w, e, n,
            undo, "Change Ambient Occlusion Intensity",
            [](AmbientOcclusion& u, float v) { u.Intensity = std::max(0.0f, v); },
            1.0f, "AO strength (pow on visibility); 1 = physical, >1 darker, 0 = off", {}, 0.0f);

        AddComponentFloatRowWithDrag<AmbientOcclusion>(ctx.Parent, "Radius", effect->Radius, w, e, n,
            undo, "Change Ambient Occlusion Radius",
            [](AmbientOcclusion& u, float v) { u.Radius = std::max(0.0f, v); },
            1.5f, "Sampling radius in world units (absolute - does not scale with the object; smaller hugs contacts)", {}, 0.0f);

        AddComponentFloatRowWithDrag<AmbientOcclusion>(ctx.Parent, "Thickness", effect->Thickness, w, e, n,
            undo, "Change Ambient Occlusion Thickness",
            [](AmbientOcclusion& u, float v) { u.Thickness = std::max(0.0f, v); },
            1.0f, "Occluder thickness for the visibility bitmask", {}, 0.0f);

        AddToggleRow(
            ctx.Parent, "Multi Bounce", effect->MultiBounce,
            [w, e, n, undo](bool v)
            {
                CommitComponentWithUndo<AmbientOcclusion>(
                    w, e, n, undo, "Change Ambient Occlusion Multi Bounce",
                    [v](AmbientOcclusion& u) { u.MultiBounce = v; });
            },
            "Recover albedo-tinted multi-bounce diffuse light inside occluded crevices (applies to GTAO, DFAO, RTAO, and material AO).");

        AddComponentFloatRowWithDrag<AmbientOcclusion>(ctx.Parent, "Multi-Bounce Strength",
            effect->MultiBounceStrength, w, e, n, undo, "Change Ambient Occlusion Multi-Bounce Strength",
            [](AmbientOcclusion& u, float v) { u.MultiBounceStrength = Math::Clamp01(v); },
            1.0f, "Blend from single-bounce scalar occlusion (0) to full diffuse-albedo multi-bounce recovery (1).",
            {}, 0.0f, 1.0f);

        auto* modeField = InspectorUI::AddEnumRow(
            ctx.Parent, "Mode", kAoModes, effect->Mode,
            "GTAO screen-space trace or hardware Ray Traced ambient occlusion (falls back to GTAO on non-RT GPUs).");
        modeField->SetOnValueChanged(
            [w, e, n, undo](Components::AOMode v)
            {
                CommitComponentWithUndo<AmbientOcclusion>(
                    w, e, n, undo, "Change Ambient Occlusion Mode",
                    [v](AmbientOcclusion& u) { u.Mode = v; });
            });

        AddComponentIntRowWithDrag<AmbientOcclusion>(ctx.Parent, "RT Samples",
            static_cast<int>(effect->RtSamplesPerPixel), w, e, n, undo,
            "Change RTAO Samples Per Pixel",
            [](AmbientOcclusion& u, int v) { u.RtSamplesPerPixel = static_cast<uint32>(std::clamp(v, 1, 16)); },
            2, "Hemisphere cosine samples per pixel in Ray Traced mode (1..16).")->SetRange(1, 16);

        AddComponentFloatRowWithDrag<AmbientOcclusion>(ctx.Parent, "RT Ray Bias",
            effect->RtRayBias, w, e, n, undo,
            "Change RTAO Ray Bias",
            [](AmbientOcclusion& u, float v) { u.RtRayBias = std::clamp(v, 0.0001f, 0.2f); },
            0.01f, "Surface normal offset along the ray origin to prevent self-occlusion.",
            {}, 0.0001f, 0.2f);
    };

    InspectorRegistry::Get().RegisterComponentInspector<AmbientOcclusion>(std::move(fn));
}

} // namespace GameEngine
