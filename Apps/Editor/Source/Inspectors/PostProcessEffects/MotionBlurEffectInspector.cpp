#include "Inspectors/PostProcessEffects/MotionBlurEffectInspector.h"

#include "InspectorRegistry.h"

#include "Components/Rendering/PostProcessEffects/MotionBlurEffect.h"
#include "Editor/Entities/EditorECSHelpers.h"

#include "Inspectors/InspectorComponent/InspectorComponentRowHelpers.h"
#include "Inspectors/InspectorDragHelpers.h"

#include <algorithm>

namespace GameEngine
{

void RegisterMotionBlurEffectInspector()
{
    using namespace InspectorDrag;
    using MB = Components::MotionBlurEffect;

    InspectorFn fn = [](const InspectorContext& ctx)
    {
        if (!ctx.Parent || !ctx.World || !ctx.Entity.IsValid())
            return;

        auto* effect = ctx.World->GetComponent<MB>(ctx.Entity);
        if (!effect)
            return;

        ECS::World* w = ctx.World;
        ECS::EntityHandle e = ctx.Entity;
        Editor::EditorChangeNotifications* n = ctx.ChangeNotifications;
        Editor::UndoRedoService* undo = ctx.Undo;

        AddComponentFloatRowWithDrag<MB>(ctx.Parent, "Intensity", effect->Intensity, w, e, n, undo,
            "Change Motion Blur Intensity",
            [](MB& m, float v) { m.Intensity = std::clamp(v, 0.0f, MB::kIntensityMax); },
            1.0f,
            "Shutter exposure scale (0 = off, 1 = default camera/object motion streak).",
            {}, 0.0f, MB::kIntensityMax);

        AddComponentFloatRowWithDrag<MB>(ctx.Parent, "Max Velocity", effect->MaxVelocityPixels, w, e, n, undo,
            "Change Motion Blur Max Velocity",
            [](MB& m, float v) { m.MaxVelocityPixels = std::clamp(v, 0.0f, MB::kMaxVelocityMax); },
            32.0f,
            "Maximum blur length per frame in pixels.",
            {}, 0.0f, MB::kMaxVelocityMax);

        AddComponentIntRowWithDrag<MB>(ctx.Parent, "Samples", effect->SampleCount, w, e, n, undo,
            "Change Motion Blur Samples",
            [](MB& m, int v) { m.SampleCount = std::clamp(v, MB::kSampleCountMin, MB::kSampleCountMax); },
            12,
            "Number of velocity gather taps per pixel (4..32).");

        AddComponentFloatRowWithDrag<MB>(ctx.Parent, "Velocity Threshold", effect->VelocityThreshold, w, e, n, undo,
            "Change Motion Blur Velocity Threshold",
            [](MB& m, float v) { m.VelocityThreshold = std::clamp(v, 0.0f, MB::kVelocityThresholdMax); },
            0.5f,
            "Minimum pixel speed below which pixels stay unblurred.",
            {}, 0.0f, MB::kVelocityThresholdMax);

        AddComponentFloatRowWithDrag<MB>(ctx.Parent, "Depth Weight", effect->DepthWeight, w, e, n, undo,
            "Change Motion Blur Depth Weight",
            [](MB& m, float v) { m.DepthWeight = std::clamp(v, 0.0f, 1.0f); },
            1.0f,
            "Bilateral depth weighting strength to keep foreground silhouettes crisp over background blur.",
            {}, 0.0f, 1.0f);
    };

    InspectorRegistry::Get().RegisterComponentInspector<MB>(std::move(fn));
}

} // namespace GameEngine
