#include "Inspectors/BuiltInInspectorRegistration.h"

#include "Assets/AssetManager.h"
#include "Components/ProceduralGraphRef.h"
#include "Core/Engine.h"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Engine/World/ProceduralGraphSystem.h"
#include "Graph/GraphModel.h"
#include "InspectorRegistry.h"
#include "Panels/ProceduralGraphPanel.h"
#include "Inspectors/DefaultComponentInspector.h"
#include "Inspectors/InspectorComponent/InspectorComponentRowHelpers.h"
#include "Inspectors/InspectorComponent/InspectorComponentSection.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/Label.h"

#include <array>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>

namespace GameEngine
{
namespace
{

constexpr std::array<std::string_view, 4> kProceduralFields = {
    "graphGuid",
    "seed",
    "boundsExtent",
    "autoRebuild",
};

void BuildProceduralGraphInspector(const InspectorContext& ctx)
{
    if (!ctx.Parent || !ctx.World || !ctx.Entity.IsValid())
        return;

    const auto* ref = ctx.World->GetComponent<Components::ProceduralGraphRef>(ctx.Entity);
    if (!ref)
        return;

    RenderReflectedFieldRows(ctx, ECS::GetComponentTypeId<Components::ProceduralGraphRef>(), kProceduralFields);

    Foldout* section = InspectorUI::AddComponentSection(
        ctx.Parent, "ProceduralGraph/Actions", "Procedural Scatter", true);
    UIElement* body = section ? section->GetContentContainer() : ctx.Parent;

    const uint64 worldId = ctx.World->GetWorldId();
    const ECS::EntityHandle entity = ctx.Entity;
    const auto stats = Engine::WorldSystems::ProceduralGraphSystem::GetEntityStats(worldId, entity);
    if (stats.HasRun)
    {
        const std::string summary = "Instances: " + std::to_string(stats.InstanceCount) +
                                    "  |  Meshes: " + std::to_string(stats.MeshPartCount) +
                                    "  |  Eval: " + FormatFixed(stats.LastEvalMs, 2) + " ms";
        auto label = std::make_unique<Label>();
        label->SetText(summary);
        body->AddChild(std::move(label));
        for (const std::string& diag : stats.Diagnostics)
            InspectorUI::AddNotice(body, diag, EditorUI::InspectorNotice::Kind::Warning);
    }

    InspectorUI::AddActionButtonRow(
        body, "Actions",
        {
            {
                "Rebuild Now",
                "Re-evaluate this procedural graph immediately against the current terrain and scene footprints.",
                [worldId, entity]()
                {
                    Engine::WorldSystems::ProceduralGraphSystem::RequestRebuild(worldId, entity);
                },
            },
            {
                "Create Mushroom Graph",
                "Write Graphs/ForestMushroomClusters.graph into the project Assets folder and bind it.",
                [ctx]()
                {
                    if (!ctx.World || !ctx.Entity.IsValid())
                        return;
                    AssetManager* assets = EngineCore::GetInstance().TryGetAssetManager();
                    const std::filesystem::path assetRoot = EngineCore::GetInstance().GetResolvedAssetRoot();
                    if (assetRoot.empty())
                        return;
                    const std::filesystem::path graphsDir = assetRoot / "Graphs";
                    std::error_code ec;
                    std::filesystem::create_directories(graphsDir, ec);
                    const std::filesystem::path target = graphsDir / "ForestMushroomClusters.graph";
                    if (!std::filesystem::exists(target))
                    {
                        Graph::Model model;
                        if (ProceduralGraphPanel::BuildSampleGraph(model))
                        {
                            std::ofstream out(target, std::ios::binary);
                            if (out)
                                out << Graph::ToJson(model);
                        }
                    }
                    if (assets)
                    {
                        const GUID guid = assets->ResolveAssetGuid(
                            std::filesystem::path("Graphs/ForestMushroomClusters.graph"));
                        if (!guid.IsNull())
                        {
                            if (auto* write = ctx.World->GetComponentForWrite<Components::ProceduralGraphRef>(ctx.Entity))
                                write->graphGuid.Set(guid);
                            Engine::WorldSystems::ProceduralGraphSystem::RequestRebuild(
                                ctx.World->GetWorldId(), ctx.Entity);
                        }
                    }
                },
            },
        });
}

} // namespace

void RegisterProceduralGraphInspector()
{
    InspectorRegistry::Get().RegisterComponentInspector<Components::ProceduralGraphRef>(
        [](const InspectorContext& ctx) { BuildProceduralGraphInspector(ctx); });
}

} // namespace GameEngine
