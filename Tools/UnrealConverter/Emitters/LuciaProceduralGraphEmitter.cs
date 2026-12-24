using System.Text.Json;

namespace GameEngine.UnrealConverter.Emitters;

public sealed record ProceduralGraphPin(
    string Id,
    string Direction,
    string DataType,
    string DisplayName);

public sealed class ProceduralGraphNode
{
    public string Id { get; set; } = "";
    public string TypeId { get; set; } = "";
    public float PositionX { get; set; }
    public float PositionY { get; set; }
    public List<ProceduralGraphPin> Pins { get; } = [];
    public Dictionary<string, object> Parameters { get; } = new(StringComparer.Ordinal);
}

public sealed record ProceduralGraphLink(
    string Id,
    string SourceNodeId,
    string SourcePinId,
    string TargetNodeId,
    string TargetPinId);

public sealed class LuciaProceduralGraphDocument
{
    public string SourceKind { get; set; } = "PCG"; // PCG | GeometryScript | ConstructionScript
    public List<ProceduralGraphNode> Nodes { get; } = [];
    public List<ProceduralGraphLink> Links { get; } = [];
    public List<string> DroppedNodes { get; } = [];

    public ProceduralGraphNode AddNode(string id, string typeId, float x, float y,
        IEnumerable<ProceduralGraphPin>? pins = null)
    {
        var n = new ProceduralGraphNode
        {
            Id = id,
            TypeId = typeId,
            PositionX = x,
            PositionY = y
        };
        if (pins is not null)
            n.Pins.AddRange(pins);
        Nodes.Add(n);
        return n;
    }

    public void AddLink(string srcNode, string srcPin, string dstNode, string dstPin)
    {
        Links.Add(new ProceduralGraphLink(
            $"link_{Links.Count}", srcNode, srcPin, dstNode, dstPin));
    }
}

/// <summary>
/// Emits canonical Lucia .graph JSON files with kind == "procedural_geometry" consumed by
/// Engine/Modules/Graph (GraphAsset) and Engine/Modules/LevelDesign (ProceduralGeometryGraph).
/// Keeps PCG, Geometry Script, and Construction Script recipes 100% live and unbaked.
/// </summary>
public static class LuciaProceduralGraphEmitter
{
    private static readonly JsonSerializerOptions JsonOpts = new() { WriteIndented = true };

    public static string Serialize(LuciaProceduralGraphDocument doc)
    {
        var nodes = doc.Nodes.Select(n => new Dictionary<string, object>
        {
            ["id"] = n.Id,
            ["typeId"] = n.TypeId,
            ["positionX"] = n.PositionX,
            ["positionY"] = n.PositionY,
            ["pins"] = n.Pins.Select(p => new Dictionary<string, object>
            {
                ["id"] = p.Id,
                ["direction"] = p.Direction,
                ["dataType"] = p.DataType,
                ["displayName"] = p.DisplayName
            }).ToList(),
            ["parameters"] = n.Parameters
        }).ToList();

        var links = doc.Links.Select(l => new Dictionary<string, object>
        {
            ["id"] = l.Id,
            ["sourceNodeId"] = l.SourceNodeId,
            ["sourcePinId"] = l.SourcePinId,
            ["targetNodeId"] = l.TargetNodeId,
            ["targetPinId"] = l.TargetPinId
        }).ToList();

        var root = new Dictionary<string, object>
        {
            ["version"] = 2,
            ["kind"] = "procedural_geometry",
            ["viewport"] = new Dictionary<string, object>
            {
                ["panX"] = 0.0f,
                ["panY"] = 0.0f,
                ["zoom"] = 1.0f
            },
            ["nodes"] = nodes,
            ["links"] = links,
            ["variables"] = Array.Empty<object>(),
            ["textures"] = Array.Empty<object>(),
            ["extensions"] = new Dictionary<string, object>
            {
                ["unrealSourceKind"] = doc.SourceKind
            }
        };

        return JsonSerializer.Serialize(root, JsonOpts) + "\n";
    }

    public static void WriteGraph(string outputPath, LuciaProceduralGraphDocument doc)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(outputPath) ?? ".");
        File.WriteAllText(outputPath, Serialize(doc));
    }

    /// <summary>
    /// Maps Unreal PCG node settings classes to Lucia procedural_geometry node TypeIds.
    /// </summary>
    public static string? MapPcgNodeType(string ueClassName) => ueClassName switch
    {
        "PCGSurfaceSamplerSettings" => "SurfaceSampler",
        "PCGSplineSamplerSettings" => "SplineSampler",
        "PCGCreatePointsGridSettings" => "GridPoints",
        "PCGTransformPointsSettings" => "TransformPoints",
        "PCGDensityFilterSettings" => "DensityFilter",
        "PCGBoundsModifierSettings" or "PCGPointFilterSettings" => "BoundsFilter",
        "PCGDifferenceSettings" => "DifferencePoints",
        "PCGUnionSettings" or "PCGMergeSettings" => "MergePoints",
        "PCGCopyPointsSettings" => "CopyPoints",
        "PCGStaticMeshSpawnerSettings" => "MeshInstanceSpawner",
        _ => null
    };

    /// <summary>
    /// Maps Unreal Geometry Script function names to Lucia procedural_geometry node TypeIds.
    /// </summary>
    public static string? MapGeometryScriptFunction(string fnName) => fnName switch
    {
        "AppendBox" or "AppendSimpleBox" => "PrimitiveBox",
        "AppendRectangleXY" or "AppendPlane" => "PrimitivePlane",
        "AppendCylinder" => "PrimitiveCylinder",
        "AppendCone" => "PrimitiveCone",
        "AppendSphereLatLong" or "AppendSphereBox" => "PrimitiveSphere",
        "AppendTorus" => "PrimitiveTorus",
        "AppendLinearStairs" => "PrimitiveStairs",
        "AppendCurvedStairs" => "PrimitiveCurvedStairs",
        "ApplyMeshPolygroupExtrude" or "ApplyMeshExtrude" or "ExtrudeFaces" => "ExtrudeFaces",
        "ApplyMeshInsetOutsetFaces" or "InsetFaces" => "InsetFaces",
        "ApplyMeshPolygroupBevel" or "ApplyMeshBevel" or "BevelEdges" => "BevelEdges",
        "ApplyPNTessellation" or "ApplyUniformTessellation" or "SubdivideFaces" => "SubdivideFaces",
        "ApplyMeshBoolean" or "SdfDifference" => "SdfDifference",
        "FlipMeshNormals" or "FlipNormals" => "FlipNormals",
        "TransformMesh" => "TransformMesh",
        "AppendMesh" or "MergeMesh" => "MergeMesh",
        _ => null
    };
}
