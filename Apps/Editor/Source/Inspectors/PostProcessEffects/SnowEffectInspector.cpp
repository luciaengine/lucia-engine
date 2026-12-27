#include "Inspectors/PostProcessEffects/SnowEffectInspector.h"
#include "Mathematics/Interpolation.h"
#include "InspectorRegistry.h"
#include "Components/Rendering/PostProcessEffects/SnowEffect.h"
#include "Editor/Entities/EditorECSHelpers.h"
#include "Inspectors/InspectorComponent/InspectorComponentRowHelpers.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include <algorithm>

namespace GameEngine
{
void RegisterSnowEffectInspector()
{
    using Snow = Components::SnowEffect;
    using namespace InspectorDrag;
    InspectorRegistry::Get().RegisterComponentInspector<Snow>([](const InspectorContext& ctx)
    {
        if (!ctx.Parent || !ctx.World || !ctx.Entity.IsValid()) return;
        const auto* snow = ctx.World->GetComponent<Snow>(ctx.Entity);
        if (!snow) return;
        auto* w = ctx.World;
        const auto e = ctx.Entity;
        auto* n = ctx.ChangeNotifications;
        auto* undo = ctx.Undo;
        InspectorUI::AddInfoCard(ctx.Parent, "Use a global volume. The highest priority controls snow in every view. Warm above 0 C to thaw.");
        AddComponentFloatRowWithDrag<Snow>(ctx.Parent, "Snowfall", snow->Snowfall, w, e, n, undo,
            "Change Snowfall",
            [](Snow& u, float v) { u.Snowfall = std::clamp(v, 0.0f, 100.0f); },
            0.75f, "Zero stops falling snow. Values above 1 increase flake density without increasing accumulation.", {}, 0.0f, 100.0f);
        AddComponentFloatRowWithDrag<Snow>(ctx.Parent, "Temperature (C)", snow->Temperature, w, e, n, undo,
            "Change Snow Temperature (C)",
            [](Snow& u, float v) { u.Temperature = std::clamp(v, -35.0f, 25.0f); },
            -6.0f, "Below freezing builds frost and ice. Positive temperatures thaw water and melt the snowpack.", {}, -35.0f, 25.0f);
        AddComponentFloatRowWithDrag<Snow>(ctx.Parent, "Starting depth (m)", snow->StartDepth, w, e, n, undo,
            "Change Snow Starting depth (m)",
            [](Snow& u, float v) { u.StartDepth = std::clamp(v, 0.0f, 0.6f); },
            0.045f, "Settled depth when the volume is enabled. Change this value to reset the snowpack.", {}, 0.0f, 0.6f);
        AddComponentFloatRowWithDrag<Snow>(ctx.Parent, "Depth limit (m)", snow->MaxDepth, w, e, n, undo,
            "Change Snow Depth limit (m)",
            [](Snow& u, float v) { u.MaxDepth = std::clamp(v, 0.0f, 0.6f); },
            0.22f, "Maximum accumulated depth in meters.", {}, 0.0f, 0.6f);
        AddComponentFloatRowWithDrag<Snow>(ctx.Parent, "Fall rate (mm/s)", snow->Accumulation, w, e, n, undo,
            "Change Snow Fall rate (mm/s)",
            [](Snow& u, float v) { u.Accumulation = std::clamp(v, 0.0f, 20.0f); },
            2.0f, "Millimeters of deposited snow per second at full snowfall. Fresh snow fills tracks.", {}, 0.0f, 20.0f);
        AddComponentFloatRowWithDrag<Snow>(ctx.Parent, "Thaw rate (mm/s)", snow->MeltRate, w, e, n, undo,
            "Change Snow Thaw rate (mm/s)",
            [](Snow& u, float v) { u.MeltRate = std::clamp(v, 0.0f, 30.0f); },
            4.0f, "Snow lost per second at five degrees above freezing.", {}, 0.0f, 30.0f);
        AddComponentFloatRowWithDrag<Snow>(ctx.Parent, "Flake size (mm)", snow->FlakeSize, w, e, n, undo,
            "Change Snow Flake size (mm)",
            [](Snow& u, float v) { u.FlakeSize = std::clamp(v, 1.0f, 30.0f); },
            10.0f, "Typical diameter of a falling crystal in millimeters.", {}, 1.0f, 30.0f);
        AddComponentFloatRowWithDrag<Snow>(ctx.Parent, "Glitter", snow->Glitter, w, e, n, undo,
            "Change Snow Glitter",
            [](Snow& u, float v) { u.Glitter = std::clamp(v, 0.0f, 3.0f); },
            1.0f, "Directional reflection from small crystal facets.", {}, 0.0f, 3.0f);
        AddComponentFloatRowWithDrag<Snow>(ctx.Parent, "Window frost", snow->Frost, w, e, n, undo,
            "Change Snow Window frost",
            [](Snow& u, float v) { u.Frost = Math::Clamp01(v); },
            0.92f, "Maximum frost coverage on transmissive glass, growing from its edges.", {}, 0.0f, 1.0f);
        AddComponentFloatRowWithDrag<Snow>(ctx.Parent, "Water ice", snow->Freeze, w, e, n, undo,
            "Change Snow Water ice",
            [](Snow& u, float v) { u.Freeze = Math::Clamp01(v); },
            1.0f, "Maximum frozen fraction of shallow water. Zero keeps ponds liquid.", {}, 0.0f, 1.0f);
        AddComponentFloatRowWithDrag<Snow>(ctx.Parent, "Freeze time (s)", snow->FreezeSeconds, w, e, n, undo,
            "Change Snow Freeze time (s)",
            [](Snow& u, float v) { u.FreezeSeconds = std::clamp(v, 1.0f, 600.0f); },
            24.0f, "Time to freeze at five degrees below zero. Window frost grows faster than pond ice.", {}, 1.0f, 600.0f);
        AddComponentFloatRowWithDrag<Snow>(ctx.Parent, "Footprint depth (m)", snow->Tracks, w, e, n, undo,
            "Change Snow Footprint depth (m)",
            [](Snow& u, float v) { u.Tracks = std::clamp(v, 0.0f, 0.16f); },
            0.065f, "Compression by grounded character controllers using Jolt. Zero disables footprints.", {}, 0.0f, 0.16f);
    });
}
}
