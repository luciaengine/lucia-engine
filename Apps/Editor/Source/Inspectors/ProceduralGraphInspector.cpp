#include "Inspectors/BuiltInInspectorRegistration.h"

#include "Assets/AssetManager.h"
#include "Components/ProceduralGraphRef.h"
#include "Core/Engine.h"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Engine/World/ProceduralGraphSystem.h"
#include "InspectorRegistry.h"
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

constexpr const char* kMushroomClusterTemplateJson = R"({
  "version": 1,
  "kind": "procedural_geometry",
  "nodes": [
    {
      "id": "canopy",
      "typeId": "CanopySampler",
      "positionX": 40,
      "positionY": 120,
      "parameters": {
        "nameFilter": "Oak,Pine",
        "categoryFilter": "tree",
        "pointsPerCanopy": 18,
        "innerRadiusFraction": 0.2,
        "outerRadiusFraction": 0.95,
        "outputTag": "under_canopy"
      }
    },
    {
      "id": "thin",
      "typeId": "RandomFilter",
      "positionX": 300,
      "positionY": 120,
      "parameters": { "keepProbability": 0.45 }
    },
    {
      "id": "slope",
      "typeId": "TerrainRuleFilter",
      "positionX": 540,
      "positionY": 120,
      "parameters": { "maxSlopeDeg": 32.0 }
    },
    {
      "id": "species",
      "typeId": "AssignMeshAttribute",
      "positionX": 790,
      "positionY": 120,
      "parameters": {
        "meshes": ["Primitive:Sphere", "Primitive:Cone", "Primitive:Cylinder"],
        "weights": [1.0, 1.0, 0.7]
      }
    },
    {
      "id": "clusters",
      "typeId": "DuplicatePoints",
      "positionX": 1060,
      "positionY": 120,
      "parameters": {
        "minCount": 3,
        "maxCount": 7,
        "minRadius": 0.18,
        "maxRadius": 0.85,
        "scaleMin": 0.16,
        "scaleMax": 0.30,
        "keepOriginal": true,
        "snapToSurface": true
      }
    },
    {
      "id": "repel",
      "typeId": "RepelPoints",
      "positionX": 1320,
      "positionY": 120,
      "parameters": {
        "minDistance": 0.26,
        "iterations": 10,
        "strength": 0.6,
        "sameClusterOnly": true,
        "snapToSurface": true
      }
    },
    {
      "id": "spawn",
      "typeId": "MeshInstanceSpawner",
      "positionX": 1580,
      "positionY": 120,
      "parameters": {}
    },
    {
      "id": "out",
      "typeId": "GeometryOutput",
      "positionX": 1840,
      "positionY": 120,
      "parameters": {}
    }
  ],
  "links": [
    { "id": "l1", "sourceNodeId": "canopy", "sourcePortId": "points", "targetNodeId": "thin", "targetPortId": "points" },
    { "id": "l2", "sourceNodeId": "thin", "sourcePortId": "points", "targetNodeId": "slope", "targetPortId": "points" },
    { "id": "l3", "sourceNodeId": "slope", "sourcePortId": "points", "targetNodeId": "species", "targetPortId": "points" },
    { "id": "l4", "sourceNodeId": "species", "sourcePortId": "points", "targetNodeId": "clusters", "targetPortId": "points" },
    { "id": "l5", "sourceNodeId": "clusters", "sourcePortId": "points", "targetNodeId": "repel", "targetPortId": "points" },
    { "id": "l6", "sourceNodeId": "repel", "sourcePortId": "points", "targetNodeId": "spawn", "targetPortId": "points" },
    { "id": "l7", "sourceNodeId": "spawn", "sourcePortId": "instances", "targetNodeId": "out", "targetPortId": "in" }
  ]
}
)";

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
                        std::ofstream out(target, std::ios::binary);
                        if (out)
                            out << kMushroomClusterTemplateJson;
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
