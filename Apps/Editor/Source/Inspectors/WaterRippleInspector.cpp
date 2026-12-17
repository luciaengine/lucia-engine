#include "Inspectors/WaterRippleInspector.h"

#include "Components/Rendering/WaterRipplePool.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Entities/EditorECSHelpers.h"
#include "Engine/Rendering/RenderServices.h"
#include "InspectorRegistry.h"
#include "Inspectors/DefaultComponentInspector.h"
#include "Inspectors/InspectorComponent/InspectorComponentRowHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Ocean/WaterRippleFeature.h"
#include "Types/FormatNumber.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace GameEngine
{
namespace
{

constexpr EnumEntry<WaterRipplePreset> kWaterRipplePresets[] = {
    {WaterRipplePreset::Custom, "Custom"},
    {WaterRipplePreset::CourtyardPuddle, "Courtyard Puddle"},
    {WaterRipplePreset::FountainBasin, "Fountain Basin"},
    {WaterRipplePreset::PondShallow, "Shallow Pond"},
};

Ocean::WaterRippleFeature* FindWaterRippleFeature()
{
    auto* services = EngineCore::GetInstance().GetRenderServices();
    return services ? services->GetFeature<Ocean::WaterRippleFeature>() : nullptr;
}

} // namespace

void ApplyWaterRipplePreset(Components::WaterRipplePool& pool, WaterRipplePreset preset)
{
    switch (preset)
    {
    case WaterRipplePreset::CourtyardPuddle:
        pool = Components::WaterRipplePool{};
        pool.HalfExtents = {0.5f, 0.5f};
        pool.Resolution = 128u;
        pool.WaveSpeed = 1.4f;
        pool.Damping = 1.6f;
        pool.MaxAmplitude = 0.16f;
        pool.NormalStrength = 2.2f;
        pool.RenderStandaloneSurface = false;
        pool.ReactToRain = true;
        pool.RainDropRate = 12.0f;
        pool.RainSplashStrength = 0.035f;
        pool.RainSplashRadius = 0.16f;
        break;
    case WaterRipplePreset::FountainBasin:
        pool = Components::WaterRipplePool{};
        pool.HalfExtents = {3.0f, 3.0f};
        pool.Resolution = 160u;
        pool.WaveSpeed = 1.8f;
        pool.Damping = 1.2f;
        pool.MaxAmplitude = 0.22f;
        pool.NormalStrength = 2.5f;
        pool.RenderStandaloneSurface = true;
        pool.ReactToRain = true;
        pool.RainDropRate = 10.0f;
        break;
    case WaterRipplePreset::PondShallow:
        pool = Components::WaterRipplePool{};
        pool.HalfExtents = {6.0f, 6.0f};
        pool.Resolution = 192u;
        pool.WaveSpeed = 1.5f;
        pool.Damping = 1.1f;
        pool.MaxAmplitude = 0.25f;
        pool.NormalStrength = 2.0f;
        pool.RenderStandaloneSurface = true;
        pool.ReactToRain = true;
        pool.RainDropRate = 8.0f;
        break;
    case WaterRipplePreset::Custom:
        break;
    }
}

void RegisterWaterRippleInspectors()
{
    using Pool = Components::WaterRipplePool;
    using Splasher = Components::WaterRippleSplasher;

    {
        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Water Ripple Pool";
        traits.InspectorCategory = "Rendering";
        traits.InspectorIconClass = "inspector-section-icon-ocean";
        Editor::EditorComponentTraitsRegistry::Get().Register(
            ECS::GetComponentTypeId<Pool>(), std::move(traits));
    }
    {
        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Water Ripple Splasher";
        traits.InspectorCategory = "Rendering";
        traits.InspectorIconClass = "inspector-section-icon-ocean";
        Editor::EditorComponentTraitsRegistry::Get().Register(
            ECS::GetComponentTypeId<Splasher>(), std::move(traits));
    }

    InspectorRegistry::Get().RegisterComponentInspector<Pool>([](const InspectorContext& ctx) {
        if (!ctx.Parent || !ctx.World || !ctx.Entity.IsValid())
            return;
        const auto* pool = ctx.World->GetComponent<Pool>(ctx.Entity);
        if (!pool)
        {
            InspectorUI::AddLine(ctx.Parent, "(WaterRipplePool missing)");
            return;
        }

        ECS::World* w = ctx.World;
        const ECS::EntityHandle e = ctx.Entity;
        Editor::EditorChangeNotifications* n = ctx.ChangeNotifications;
        Editor::UndoRedoService* undo = ctx.Undo;
        auto refresh = ctx.RequestInspectorRefresh;

        if (auto* presetField = InspectorUI::AddEnumRow(
                ctx.Parent, "Preset", kWaterRipplePresets, WaterRipplePreset::Custom,
                "Apply a curated simulation size, resolution, and weather rain response profile."))
        {
            presetField->SetOnValueChanged([w, e, n, undo, refresh](WaterRipplePreset preset) {
                if (preset == WaterRipplePreset::Custom)
                    return;
                InspectorDrag::CommitComponentWithUndo<Pool>(
                    w, e, n, undo, "Apply Water Ripple Preset",
                    [preset](Pool& u) { ApplyWaterRipplePreset(u, preset); });
                if (refresh)
                    refresh();
            });
        }

        if (const auto* xf = w->GetComponent<Components::WorldTransform>(e))
        {
            const auto& m = xf->Basis.GetGLM();
            const float sx = std::max(1e-4f, glm::length(m[0]));
            const float sz = std::max(1e-4f, glm::length(m[2]));
            const float spanX = 2.0f * std::abs(pool->HalfExtents.x) * sx;
            const float spanZ = 2.0f * std::abs(pool->HalfExtents.y) * sz;
            InspectorUI::AddLine(ctx.Parent, std::format("Grid: {}x{}  ({}m x {}m)",
                                                         pool->Resolution, pool->Resolution,
                                                         FormatFixed(spanX, 1),
                                                         FormatFixed(spanZ, 1)));
        }
        else
        {
            InspectorUI::AddLine(ctx.Parent, std::format("Grid: {}x{}", pool->Resolution, pool->Resolution));
        }

        InspectorUI::AddActionButtonRow(
            ctx.Parent, "Simulation",
            {
                {
                    "Test Splash",
                    "Inject a centered splash into this WaterRipplePool for live preview.",
                    [ctx]() {
                        ECS::World* liveWorld = InspectorDrag::LiveInspectedWorld(ctx);
                        auto* feature = FindWaterRippleFeature();
                        if (!liveWorld || !feature)
                            return;
                        const auto* xf = liveWorld->GetComponent<Components::WorldTransform>(ctx.Entity);
                        const float wx = xf ? static_cast<float>(xf->Position.X) : 0.0f;
                        const float wz = xf ? static_cast<float>(xf->Position.Z) : 0.0f;
                        feature->InjectPoolSplash(liveWorld->GetWorldId(), ctx.Entity.Bits(),
                                                  wx, wz, 0.45f, 0.16f);
                    },
                },
                {
                    "Clear Ripples",
                    "Reset this WaterRipplePool heightfield back to calm.",
                    [ctx]() {
                        ECS::World* liveWorld = InspectorDrag::LiveInspectedWorld(ctx);
                        auto* feature = FindWaterRippleFeature();
                        if (!liveWorld || !feature)
                            return;
                        feature->ClearPoolRipples(liveWorld->GetWorldId(), ctx.Entity.Bits());
                    },
                },
            },
            "Trigger or reset shallow-water ripples on this pool in the live viewport.");

        RenderDefaultComponentInspector(ctx, ECS::GetComponentTypeId<Pool>());
    });

    InspectorRegistry::Get().RegisterComponentInspector<Splasher>([](const InspectorContext& ctx) {
        if (!ctx.Parent || !ctx.World || !ctx.Entity.IsValid())
            return;
        if (!ctx.World->GetComponent<Splasher>(ctx.Entity))
        {
            InspectorUI::AddLine(ctx.Parent, "(WaterRippleSplasher missing)");
            return;
        }
        RenderDefaultComponentInspector(ctx, ECS::GetComponentTypeId<Splasher>());
    });
}

} // namespace GameEngine
