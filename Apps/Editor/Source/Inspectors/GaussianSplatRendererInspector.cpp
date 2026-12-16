#include "Inspectors/GaussianSplatRendererInspector.h"

#include "Components/Rendering/GaussianSplatRenderer.h"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Entities/EditorECSHelpers.h"
#include "Engine/GaussianSplatting/SplatSurfaceBaker.h"
#include "Engine/Rendering/Systems/GaussianSplatExtractionSystem.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Logger/Logger.h"
#include "UI/Controls/Button.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <utility>

namespace GameEngine
{

void RegisterGaussianSplatRendererInspector()
{
    {
        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Gaussian Splat Renderer";
        traits.InspectorCategory = "Rendering";
        traits.InspectorIconClass = "inspector-section-icon-mesh-renderer";
        Editor::EditorComponentTraitsRegistry::Get().Register(
            ECS::GetComponentTypeId<Components::GaussianSplatRenderer>(), std::move(traits));
    }

    using namespace InspectorDrag;
    using SplatComp = Components::GaussianSplatRenderer;

    InspectorRegistry::Get().RegisterComponentInspector<SplatComp>(
        [](const InspectorContext& ctx)
        {
            if (!ctx.Parent || !ctx.World || !ctx.Entity.IsValid())
                return;

            auto* comp = ctx.World->GetComponent<SplatComp>(ctx.Entity);
            if (!comp)
            {
                InspectorUI::AddLine(ctx.Parent, "(GaussianSplatRenderer missing)");
                return;
            }

            ECS::World* w = ctx.World;
            ECS::EntityHandle e = ctx.Entity;
            Editor::EditorChangeNotifications* n = ctx.ChangeNotifications;

            auto applyEdit = [w, e, n](auto&& mutator)
            {
                if (!w)
                    return;
                auto* cur = w->GetComponent<SplatComp>(e);
                if (!cur)
                    return;
                SplatComp updated = *cur;
                mutator(updated);
                Editor::CommitComponentUpdate(w, e, n, updated);
            };

            if (auto* pathField = InspectorUI::AddTextRow(
                    ctx.Parent, "Asset Path", std::string(comp->AssetPath),
                    "Path to a .ply or .sog 3D Gaussian Splatting cloud asset."))
            {
                pathField->SetOnValueChanged(
                    [applyEdit](const std::string& v)
                    {
                        applyEdit([&v](SplatComp& u)
                                  { std::snprintf(u.AssetPath, sizeof(u.AssetPath), "%s", v.c_str()); });
                    });
            }

            AddToggleRow(
                ctx.Parent, "Visible", comp->Visible,
                [applyEdit](bool v) { applyEdit([v](SplatComp& u) { u.Visible = v; }); },
                "Toggle rendering of this Gaussian splat cloud.");

            AddFloatRowWithDrag(
                ctx.Parent, "Opacity Scale", comp->OpacityScale, [](float) {},
                [applyEdit](float v)
                { applyEdit([v](SplatComp& u) { u.OpacityScale = std::clamp(v, 0.0f, 4.0f); }); },
                1.0f, "Multiplier applied to per-splat opacity.", 0.0f, 4.0f);

            AddFloatRowWithDrag(
                ctx.Parent, "Near Z", comp->NearZ, [](float) {},
                [applyEdit](float v)
                { applyEdit([v](SplatComp& u) { u.NearZ = std::clamp(v, 0.001f, 10.0f); }); },
                0.1f, "Near clip threshold for projected Gaussians.", 0.001f, 10.0f);

            AddIntRowWithDrag(
                ctx.Parent, "Max SH Degree", static_cast<int>(comp->MaxShDegree), [](int) {},
                [applyEdit](int v)
                { applyEdit([v](SplatComp& u) { u.MaxShDegree = static_cast<uint32>(std::clamp(v, 0, 3)); }); },
                3, "Maximum spherical harmonics band evaluated per splat (0..3).");

            const auto cloud = comp->AssetPath[0] != '\0'
                                   ? Engine::Renderer::GaussianSplatExtractionSystem::LoadSplatCloudFromAssetPath(
                                         comp->AssetPath)
                                   : nullptr;
            InspectorUI::AddLine(
                ctx.Parent,
                cloud ? ("Loaded Splats: " + std::to_string(cloud->Size())) : "Loaded Splats: (none)");

            auto button = std::make_unique<Button>();
            button->SetText("Bake Splat Surface Mesh");
            button->AddClass("inspector-button");
            button->RegisterEventHandler(
                kEventButtonClick,
                [w, e](UIEvent&)
                {
                    if (!w)
                        return;
                    const auto* cur = w->GetComponent<SplatComp>(e);
                    if (!cur || cur->AssetPath[0] == '\0')
                        return;
                    std::string err;
                    const auto loaded = Engine::Renderer::GaussianSplatExtractionSystem::LoadSplatCloudFromAssetPath(
                        cur->AssetPath, &err);
                    if (!loaded || loaded->Empty())
                    {
                        LOG_WARNING("BakeSplatSurfaceMesh: {}", err.empty() ? "empty cloud" : err);
                        return;
                    }
                    const Mesh baked = BakeSplatSurfaceMesh(*loaded);
                    LOG_INFO("BakeSplatSurfaceMesh: baked {} vertices and {} indices from '{}' ({} splats)",
                             baked.Vertices.size(), baked.Indices.size(), cur->AssetPath, loaded->Size());
                });
            ctx.Parent->AddChild(std::move(button));
        });
}

} // namespace GameEngine
