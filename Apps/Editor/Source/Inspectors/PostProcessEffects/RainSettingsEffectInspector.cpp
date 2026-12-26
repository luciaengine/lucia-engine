#include "Inspectors/PostProcessEffects/RainSettingsEffectInspector.h"
#include "Mathematics/Interpolation.h"
#include "InspectorRegistry.h"
#include "Components/Rendering/PostProcessEffects/RainSettingsEffect.h"
#include "Editor/Entities/EditorECSHelpers.h"
#include "Inspectors/InspectorComponent/InspectorComponentRowHelpers.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include <algorithm>
#include <vector>

namespace GameEngine
{
void RegisterRainSettingsEffectInspector()
{
    using Rain = Components::RainSettingsEffect;
    using namespace InspectorDrag;
    InspectorRegistry::Get().RegisterComponentInspector<Rain>([](const InspectorContext& ctx)
    {
        if (!ctx.Parent || !ctx.World || !ctx.Entity.IsValid()) return;
        const auto* rain = ctx.World->GetComponent<Rain>(ctx.Entity);
        if (!rain) return;
        auto* w = ctx.World;
        const auto e = ctx.Entity;
        auto* n = ctx.ChangeNotifications;
        auto* undo = ctx.Undo;
        // Apply only the selected group. Keep lens effects and the volume's enabled state independent.
        const auto presets = [&](const char* label, const char* tooltip, const std::vector<Dropdown::Option>& options,
                                 auto apply)
        {
            auto* row = InspectorUI::AddDropdownRow(ctx.Parent, label, options, 0, tooltip);
            row->SetOnValueChanged([w, e, n, undo, label, apply](const std::string& value)
            {
                if (value.empty())
                    return;
                CommitComponentWithUndo<Rain>(w, e, n, undo, label, [apply, value](Rain& target)
                {
                    apply(target, value);
                });
                if (n)
                {
                    Editor::EditorChangeNotifications::ComponentChangedEvent event{};
                    event.world = w;
                    event.entity = e;
                    event.componentType = ECS::GetComponentTypeId<Rain>();
                    event.kind = Editor::EditorChangeNotifications::ChangeKind::InspectorRebuild;
                    n->NotifyComponentChanged(event);
                }
            });
        };
        presets("Rain Preset", "Set falling rain, drop scale and ripple speed. Lens and surface beads stay independent.",
            {{"Apply preset…", ""}, {"Fine Drizzle", "drizzle"}, {"Steady Rain", "steady"},
             {"Downpour", "heavy"}, {"After Rain", "after"}},
            [](Rain& target, const std::string& value)
            {
                const auto set = [&](float intensity, float scale, float offset, float speed)
                {
                    target.RainIntensity = intensity;
                    target.WaterDropSize = scale;
                    target.FallingRainSizeOffset = offset;
                    target.WaterRippleSpeed = speed;
                };
                if (value == "drizzle") set(0.23f, 0.65f, -0.22f, 0.55f);
                if (value == "steady") set(0.56f, 1.0f, 0.0f, 1.0f);
                if (value == "heavy") set(0.94f, 1.28f, 0.24f, 1.38f);
                if (value == "after") set(0.0f, 1.0f, 0.0f, 0.24f);
            });
        presets("Drop Preset", "Set bead size and sharpness on exposed wet surfaces.",
            {{"Apply preset…", ""}, {"Fine Mist", "mist"}, {"Round Beads", "beads"}, {"Heavy Drops", "drops"}},
            [](Rain& target, const std::string& value)
            {
                target.SurfaceDropSize = value == "mist" ? 0.55f : value == "beads" ? 1.25f : 2.45f;
                target.SurfaceDropSharpness = value == "mist" ? 0.32f : value == "beads" ? 0.76f : 0.88f;
            });
        AddComponentFloatRowWithDrag<Rain>(ctx.Parent, "Rain", rain->RainIntensity, w, e, n, undo,
            "Change Rain",
            [](Rain& u, float v) { u.RainIntensity = Math::Clamp01(v); },
            0.0f, "Intensity of falling rain streaks, drips, and splashes in the scene (independent of camera lens droplets).", {}, 0.0f, 1.0f);
        AddComponentFloatRowWithDrag<Rain>(ctx.Parent, "Lens Rain", rain->LensRainIntensity, w, e, n, undo,
            "Change Lens Rain",
            [](Rain& u, float v) { u.LensRainIntensity = Math::Clamp01(v); },
            0.0f, "Coverage of rain droplets on the camera lens (independent of falling scene rain).", {}, 0.0f, 1.0f);
        AddComponentFloatRowWithDrag<Rain>(ctx.Parent, "Water Drop Size", rain->WaterDropSize, w, e, n, undo,
            "Change Water Drop Size",
            [](Rain& u, float v) { u.WaterDropSize = std::clamp(v, 0.25f, 2.0f); },
            1.0f, "Shared size multiplier for rain, splashes and water beads. Each material can add its own size offset.",
            {}, 0.25f, 2.0f);
        AddComponentFloatRowWithDrag<Rain>(ctx.Parent, "Surface Drop Size", rain->SurfaceDropSize, w, e, n, undo,
            "Change Surface Drop Size",
            [](Rain& u, float v) { u.SurfaceDropSize = std::clamp(v, 0.25f, 6.0f); },
            1.0f, "Size multiplier for water droplets beading on exposed wet surfaces.", {}, 0.25f, 6.0f);
        AddComponentFloatRowWithDrag<Rain>(ctx.Parent, "Surface Drop Sharpness", rain->SurfaceDropSharpness, w, e, n, undo,
            "Change Surface Drop Sharpness",
            [](Rain& u, float v) { u.SurfaceDropSharpness = Math::Clamp01(v); },
            0.6f, "Edge crispness and optical contrast of water droplets beading on wet surfaces.", {}, 0.0f, 1.0f);
        AddToggleRow(ctx.Parent, "Scale with Camera Lens", rain->LensRainScaleWithCamera,
            [w, e, n, undo](bool value)
            {
                CommitComponentWithUndo<Rain>(w, e, n, undo, "Change Rain Scale with Camera Lens",
                    [value](Rain& u) { u.LensRainScaleWithCamera = value; });
            },
            "Scale lens raindrop size relative to the camera's focal length and film/sensor height. Turn off to ignore camera optics.");
        AddComponentFloatRowWithDrag<Rain>(ctx.Parent, "Falling Rain Size Offset", rain->FallingRainSizeOffset, w, e, n, undo,
            "Change Falling Rain Size Offset",
            [](Rain& u, float v) { u.FallingRainSizeOffset = std::clamp(v, -1.75f, 1.75f); },
            0.0f, "Added to the global size for falling rain streaks. The final multiplier is limited to 0.25–2.",
            {}, -1.75f, 1.75f);
        AddComponentFloatRowWithDrag<Rain>(ctx.Parent, "Water Ripple Speed", rain->WaterRippleSpeed, w, e, n, undo,
            "Change Water Ripple Speed",
            [](Rain& u, float v) { u.WaterRippleSpeed = std::clamp(v, 0.0f, 4.0f); },
            1.0f, "Animation speed of the water normals on puddles, windows and wet objects. Zero freezes these waves.",
            {}, 0.0f, 4.0f);
    });
}
}
