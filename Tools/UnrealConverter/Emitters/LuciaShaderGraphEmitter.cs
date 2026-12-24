using System.Globalization;
using System.Text;

namespace GameEngine.UnrealConverter.Emitters;

public sealed record ShaderGraphPropertyDef(
    string Name,
    string GlslType,
    string DefaultValue);

public sealed record ShaderGraphTextureDef(
    string Name,
    string AssetPath,
    string Hint = "color");

public sealed record ShaderGraphNodeDef(
    string Id,
    string TypeId,
    float PosX,
    float PosY,
    Dictionary<string, string> Params);

public sealed record ShaderGraphEdgeDef(
    string SourceNodeId,
    string SourcePort,
    string TargetNodeId,
    string TargetPort);

public sealed class LuciaShaderGraphDocument
{
    public string GraphName { get; set; } = "UnrealMaterialGraph";
    public string LightingModel { get; set; } = "StandardPBR";
    public List<ShaderGraphPropertyDef> Properties { get; } = [];
    public List<ShaderGraphTextureDef> Textures { get; } = [];
    public List<ShaderGraphNodeDef> Nodes { get; } = [];
    public List<ShaderGraphEdgeDef> Edges { get; } = [];
    public List<string> DroppedExpressions { get; } = [];
}

/// <summary>
/// Emits live unbaked Lucia @sg-graph .glsl shader graphs from Unreal UMaterial
/// expression graphs (UMaterialExpression* nodes + MaterialInput links).
/// The @sg-* tag block is authoritative for Lucia's ShaderGraph compiler and editor.
/// </summary>
public static class LuciaShaderGraphEmitter
{
    public static string Serialize(LuciaShaderGraphDocument doc)
    {
        var sb = new StringBuilder();
        sb.AppendLine("// Auto-generated from Unreal Engine UMaterial graph (unbaked live ShaderGraph).");
        sb.AppendLine("// The @sg-* tag block is authoritative.");
        sb.AppendLine("//");
        sb.AppendLine($"// @sg-graph     {SanitizeIdent(doc.GraphName)}");
        sb.AppendLine("// @sg-version   1");
        sb.AppendLine("// @sg-stage     surface");
        sb.AppendLine($"// @sg-lighting  {doc.LightingModel}");

        foreach (var prop in doc.Properties)
            sb.AppendLine($"// @sg-property  {SanitizeIdent(prop.Name)} {prop.GlslType} default={prop.DefaultValue}");

        foreach (var tex in doc.Textures)
            sb.AppendLine($"// @sg-texture   {SanitizeIdent(tex.Name)} path={tex.AssetPath} hint={tex.Hint}");

        if (doc.Nodes.Count > 0)
            sb.AppendLine("//");

        foreach (var node in doc.Nodes)
        {
            sb.Append($"// @sg-node      {node.Id,-18} type={node.TypeId,-18} pos=({Fmt(node.PosX)},{Fmt(node.PosY)})");
            foreach (var kv in node.Params)
                sb.Append($" {kv.Key}={kv.Value}");
            sb.AppendLine();
        }

        if (doc.Edges.Count > 0)
            sb.AppendLine("//");

        foreach (var edge in doc.Edges)
            sb.AppendLine($"// @sg-edge      {edge.SourceNodeId}.{edge.SourcePort} -> {edge.TargetNodeId}.{edge.TargetPort}");

        if (doc.DroppedExpressions.Count > 0)
        {
            sb.AppendLine("//");
            sb.AppendLine($"// Note: {doc.DroppedExpressions.Count} unsupported Unreal expression(s) omitted: " +
                          string.Join(", ", doc.DroppedExpressions.Distinct().Take(8)));
        }

        sb.AppendLine();
        sb.AppendLine("SurfaceOutput EvaluateSurface(SurfaceInput sIn)");
        sb.AppendLine("{");
        sb.AppendLine("    SurfaceOutput o = DefaultSurfaceOutput();");
        sb.AppendLine("    return o;");
        sb.AppendLine("}");
        return sb.ToString();
    }

    public static void WriteGraph(string outputPath, LuciaShaderGraphDocument doc)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(outputPath) ?? ".");
        File.WriteAllText(outputPath, Serialize(doc));
    }

    /// <summary>
    /// Maps an Unreal UMaterialExpression class name to the corresponding Lucia @sgnode TypeId.
    /// Returns null if the expression has no direct Lucia ShaderGraph node equivalent yet.
    /// </summary>
    public static string? MapUnrealExpressionType(string ueClassName) => ueClassName switch
    {
        "MaterialExpressionConstant" => "FloatConstant",
        "MaterialExpressionConstant2Vector" => "Vec2Constant",
        "MaterialExpressionConstant3Vector" => "ColorConstant",
        "MaterialExpressionConstant4Vector" => "Vec4Constant",
        "MaterialExpressionScalarParameter" => "FloatParameter",
        "MaterialExpressionVectorParameter" => "Vec3Parameter",
        "MaterialExpressionTextureSample" or "MaterialExpressionTextureSampleParameter2D" => "SampleTexture2D",
        "MaterialExpressionTextureCoordinate" => "EngineInput",
        "MaterialExpressionWorldPosition" => "EngineInput",
        "MaterialExpressionVertexNormalWS" or "MaterialExpressionPixelNormalWS" => "EngineInput",
        "MaterialExpressionCameraVectorWS" => "EngineInput",
        "MaterialExpressionAdd" => "Add",
        "MaterialExpressionSubtract" => "Subtract",
        "MaterialExpressionMultiply" => "Multiply",
        "MaterialExpressionDivide" => "Divide",
        "MaterialExpressionOneMinus" => "OneMinus",
        "MaterialExpressionLinearInterpolate" => "Lerp",
        "MaterialExpressionPower" => "Power",
        "MaterialExpressionClamp" => "Clamp",
        "MaterialExpressionSaturate" => "Saturate",
        "MaterialExpressionAbs" => "Abs",
        "MaterialExpressionSine" => "Sin",
        "MaterialExpressionCosine" => "Cos",
        "MaterialExpressionSquareRoot" => "Sqrt",
        "MaterialExpressionMin" => "Min",
        "MaterialExpressionMax" => "Max",
        "MaterialExpressionFloor" => "Floor",
        "MaterialExpressionCeil" => "Ceil",
        "MaterialExpressionFrac" => "Fract",
        "MaterialExpressionFresnel" => "Fresnel",
        "MaterialExpressionDotProduct" => "DotProduct",
        "MaterialExpressionCrossProduct" => "Cross",
        "MaterialExpressionNormalize" => "Normalize",
        "MaterialExpressionAppendVector" => "VectorCompose",
        "MaterialExpressionComponentMask" => "VectorDecompose",
        "MaterialExpressionDesaturation" => "Grayscale",
        "MaterialExpressionIf" => "If",
        "MaterialExpressionReroute" => "Reroute",
        _ => null
    };

    private static string Fmt(float v) => v.ToString("0.##", CultureInfo.InvariantCulture);

    public static string SanitizeIdent(string raw)
    {
        if (string.IsNullOrWhiteSpace(raw))
            return "UnrealGraph";
        var sb = new StringBuilder(raw.Length);
        foreach (char c in raw)
            sb.Append(char.IsLetterOrDigit(c) || c == '_' ? c : '_');
        if (sb.Length == 0 || char.IsDigit(sb[0]))
            sb.Insert(0, '_');
        return sb.ToString();
    }
}
