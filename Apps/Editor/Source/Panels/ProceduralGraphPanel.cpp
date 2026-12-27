#include "Panels/ProceduralGraphPanel.h"

#include "Assets/AssetManager.h"
#include "Core/Engine.h"
#include "Engine/World/ProceduralGraphSystem.h"
#include "Graph/GraphModel.h"
#include "Graph/GraphNode/GraphAutoLayout.h"
#include "Graph/GraphNode/GraphNodeMetrics.h"
#include "Graph/GraphNode/GraphNodeRegistry.h"

#include <utility>

namespace GameEngine {

namespace {

Graph::Node MakeNode(const char* typeId, const char* nodeId, float x, float y)
{
    return GraphNodeRegistry::Get().CreateNode(Graph::kKindIdProceduralGeometry, typeId, nodeId, x, y);
}

void AddLink(Graph::Model& model, const char* id,
             const char* srcNode, const char* srcPort,
             const char* dstNode, const char* dstPort)
{
    Graph::Edge edge{};
    edge.Id = id;
    edge.SourceNodeId = srcNode;
    edge.SourcePortId = srcPort;
    edge.TargetNodeId = dstNode;
    edge.TargetPortId = dstPort;
    model.Links.push_back(std::move(edge));
}

} // namespace

ProceduralGraphPanel::ProceduralGraphPanel()
    : GraphPanel(Graph::kKindIdProceduralGeometry)
{
    Init();
    SetupUI();
    SetTitle("Procedural Graph");
}

void ProceduralGraphPanel::Init()
{
    GraphKindHooks hooks;
    hooks.Sample.Label = "Forest Mushroom Clusters";
    hooks.Sample.SearchKey = "ForestMushroomClusters";
    hooks.Sample.AssetPath = [](const std::filesystem::path& assetsRoot)
    {
        return assetsRoot / "Graphs" / "ForestMushroomClusters.graph";
    };
    hooks.Sample.Build = [](Graph::Model& model) { return BuildSampleGraph(model); };
    hooks.DefaultSaveDirectory = [](const std::filesystem::path& assetsRoot)
    {
        return assetsRoot / "Graphs";
    };

    hooks.ToolbarEntries = [this]() -> std::vector<GraphToolbarEntry>
    {
        std::vector<GraphToolbarEntry> entries;
        GraphToolbarEntry rebuild{};
        rebuild.Where = GraphToolbarEntry::Place::Action;
        rebuild.Id = "ProceduralGraphRebuildScene";
        rebuild.Text = "Rebuild Scene";
        rebuild.Tooltip = "Re-evaluate all entities referencing this procedural graph in the live scene.";
        rebuild.Activate = [this]() { NotifyMatchingEntities(); };
        entries.push_back(std::move(rebuild));
        return entries;
    };

    SetKindHooks(std::move(hooks));

    Listen(GraphPanelEvent::Saved, [this]() { NotifyMatchingEntities(); });
    Listen(GraphPanelEvent::ModelChanged, [this]() { NotifyMatchingEntities(); });
}

void ProceduralGraphPanel::NotifyMatchingEntities()
{
    const std::filesystem::path path = GetCurrentGraphPath();
    if (path.empty())
        return;
    if (AssetManager* assets = EngineCore::GetInstance().TryGetAssetManager())
    {
        const GUID guid = assets->ResolveAssetGuid(path);
        if (!guid.IsNull())
            Engine::WorldSystems::ProceduralGraphSystem::RequestRebuildForGraph(guid);
    }
}

bool ProceduralGraphPanel::BuildSampleGraph(Graph::Model& model)
{
    model = Graph::Model{};
    model.KindId = std::string(Graph::kKindIdProceduralGeometry);
    model.Version = 1;

    Graph::Node canopy = MakeNode("CanopySampler", "canopy", 0.0f, 0.0f);
    canopy.Parameters["nameFilter"] = std::string("Oak,Pine");
    canopy.Parameters["categoryFilter"] = std::string("tree");
    canopy.Parameters["pointsPerCanopy"] = 18.0f;
    canopy.Parameters["innerRadiusFraction"] = 0.2f;
    canopy.Parameters["outerRadiusFraction"] = 0.95f;
    canopy.Parameters["outputTag"] = std::string("under_canopy");

    Graph::Node rand = MakeNode("RandomFilter", "thin", 0.0f, 0.0f);
    rand.Parameters["keepProbability"] = 0.45f;

    Graph::Node terrain = MakeNode("TerrainRuleFilter", "slope", 0.0f, 0.0f);
    terrain.Parameters["maxSlopeDeg"] = 32.0f;

    Graph::Node assign = MakeNode("AssignMeshAttribute", "species", 0.0f, 0.0f);
    assign.Parameters["meshes"] = std::string("Primitive:Sphere,Primitive:Cone,Primitive:Cylinder");
    assign.Parameters["materials"] = std::string(
        "Examples/Materials/OpenPBR/f82_gold.material,"
        "Examples/Materials/Ocean/shore.material,"
        "Examples/Materials/OpenPBR/f82_gold.material");
    assign.Parameters["weights"] = std::string("1.0,1.0,0.7");

    Graph::Node dup = MakeNode("DuplicatePoints", "clusters", 0.0f, 0.0f);
    dup.Parameters["minCount"] = 3.0f;
    dup.Parameters["maxCount"] = 7.0f;
    dup.Parameters["minRadius"] = 0.18f;
    dup.Parameters["maxRadius"] = 0.85f;
    dup.Parameters["scaleMin"] = 0.16f;
    dup.Parameters["scaleMax"] = 0.30f;
    dup.Parameters["keepOriginal"] = true;
    dup.Parameters["snapToSurface"] = true;
    dup.Parameters["uniformArea"] = true;

    Graph::Node repel = MakeNode("RepelPoints", "repel", 0.0f, 0.0f);
    repel.Parameters["minDistance"] = 0.26f;
    repel.Parameters["iterations"] = 10.0f;
    repel.Parameters["strength"] = 0.6f;
    repel.Parameters["sameClusterOnly"] = true;
    repel.Parameters["snapToSurface"] = true;

    Graph::Node spawner = MakeNode("MeshInstanceSpawner", "spawn", 0.0f, 0.0f);
    Graph::Node output = MakeNode("GeometryOutput", "out", 0.0f, 0.0f);

    model.Nodes.push_back(std::move(canopy));
    model.Nodes.push_back(std::move(rand));
    model.Nodes.push_back(std::move(terrain));
    model.Nodes.push_back(std::move(assign));
    model.Nodes.push_back(std::move(dup));
    model.Nodes.push_back(std::move(repel));
    model.Nodes.push_back(std::move(spawner));
    model.Nodes.push_back(std::move(output));

    AddLink(model, "l1", "canopy", "points", "thin", "points");
    AddLink(model, "l2", "thin", "points", "slope", "points");
    AddLink(model, "l3", "slope", "points", "species", "points");
    AddLink(model, "l4", "species", "points", "clusters", "points");
    AddLink(model, "l5", "clusters", "points", "repel", "points");
    AddLink(model, "l6", "repel", "points", "spawn", "points");
    AddLink(model, "l7", "spawn", "instances", "out", "in");

    GraphAutoLayout::Apply(model, [](const Graph::Node& n) {
        return std::pair<float, float>{GraphNodeMetrics::GetNodeWidth(n), GraphNodeMetrics::GetNodeBaseHeight(n)};
    });
    return true;
}

} // namespace GameEngine
