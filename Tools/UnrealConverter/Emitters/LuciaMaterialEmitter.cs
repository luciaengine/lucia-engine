using System.Text.Json;
using System.Text.Json.Serialization;

namespace GameEngine.UnrealConverter.Emitters;

public sealed class TerrainLayerMaterialDef
{
    public string Name { get; set; } = "Layer";
    public string? AlbedoTexture { get; set; }
    public string? NormalTexture { get; set; }
    public string? OrmTexture { get; set; }
    public float Tiling { get; set; } = 1.0f;
    public bool HexTiling { get; set; } = true;
    public float Roughness { get; set; } = 1.0f;
    public float Ao { get; set; } = 1.0f;
    public float NormalStrength { get; set; } = 1.0f;
    public bool OrmHasMetallic { get; set; } = false;
}

public sealed class LuciaMaterialDescriptor
{
    public string Name { get; set; } = "UnrealMaterial";
    public string LightingModel { get; set; } = "StandardPBR";
    public string AlphaMode { get; set; } = "Opaque"; // Opaque | Mask | Blend
    public bool DoubleSided { get; set; }
    public string SurfaceShader { get; set; } = "Surfaces/standard_pbr.glsl";
    public string? VertexModifier { get; set; }
    public float[] BaseColor { get; set; } = [0.8f, 0.8f, 0.8f, 1.0f];
    public float Metallic { get; set; } = 0.0f;
    public float Roughness { get; set; } = 0.5f;
    public float Opacity { get; set; } = 1.0f;
    public float AlphaCutoff { get; set; } = 0.5f;
    public float[] Emissive { get; set; } = [0.0f, 0.0f, 0.0f];
    public float EmissionLuminance { get; set; } = 0.0f;
    public Dictionary<string, object> ExtraProperties { get; } = new(StringComparer.Ordinal);
    public Dictionary<string, string> Textures { get; } = new(StringComparer.Ordinal);
    public Dictionary<string, float[]> TextureTilings { get; } = new(StringComparer.Ordinal);
    public List<TerrainLayerMaterialDef> TerrainLayers { get; } = [];
}

/// <summary>
/// Writes Lucia schemaVersion 3 .material JSON documents and schemaVersion 1 .terrainmatlib documents.
/// </summary>
public static class LuciaMaterialEmitter
{
    private static readonly JsonSerializerOptions JsonOpts = new()
    {
        WriteIndented = true,
        DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull
    };

    public static void WriteMaterial(string outputPath, LuciaMaterialDescriptor desc)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(outputPath) ?? ".");

        var properties = new Dictionary<string, object>
        {
            ["baseColor"] = desc.BaseColor,
            ["metallic"] = desc.Metallic,
            ["roughness"] = desc.Roughness,
            ["opacity"] = desc.Opacity
        };
        if (desc.AlphaMode == "Mask")
            properties["alphaCutoff"] = desc.AlphaCutoff;
        if (desc.EmissionLuminance > 0f ||
            desc.Emissive[0] > 0f || desc.Emissive[1] > 0f || desc.Emissive[2] > 0f)
        {
            properties["emissive"] = desc.Emissive;
            properties["emissionLuminance"] = desc.EmissionLuminance > 0f ? desc.EmissionLuminance : 203.0f;
        }
        foreach (var kv in desc.ExtraProperties)
            properties[kv.Key] = kv.Value;

        // Lucia MaterialAsset v3 resolves path-only texture references through MaterialDocument.texturePaths,
        // which ParseTextures populates when the JSON slot is an object { "path": "...", "tiling": [u, v] }.
        var texturesObj = new Dictionary<string, object>(StringComparer.Ordinal);
        foreach (var kv in desc.Textures)
        {
            if (string.IsNullOrWhiteSpace(kv.Value))
                continue;
            var slotObj = new Dictionary<string, object> { ["path"] = kv.Value };
            if (desc.TextureTilings.TryGetValue(kv.Key, out var tiling) && tiling.Length >= 2)
                slotObj["tiling"] = new[] { tiling[0], tiling[1] };
            texturesObj[kv.Key] = slotObj;
        }

        var payload = new Dictionary<string, object>
        {
            ["schemaVersion"] = 3,
            ["materialName"] = desc.Name,
            ["lightingModel"] = desc.LightingModel,
            ["alphaMode"] = desc.AlphaMode,
            ["doubleSided"] = desc.DoubleSided,
            ["surfaceShader"] = desc.SurfaceShader
        };
        if (!string.IsNullOrWhiteSpace(desc.VertexModifier))
            payload["vertexModifier"] = desc.VertexModifier;
        payload["properties"] = properties;
        payload["textures"] = texturesObj;

        File.WriteAllText(outputPath, JsonSerializer.Serialize(payload, JsonOpts) + "\n");
    }

    public static void WriteTerrainMaterialLibrary(string outputPath, IReadOnlyList<TerrainLayerMaterialDef> layers)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(outputPath) ?? ".");

        var materials = new List<Dictionary<string, object>>();
        int count = System.Math.Min(4, layers.Count);
        for (int i = 0; i < count; i++)
        {
            var layer = layers[i];
            var entry = new Dictionary<string, object>
            {
                ["name"] = string.IsNullOrWhiteSpace(layer.Name) ? $"Layer_{i}" : layer.Name,
                ["slotId"] = i,
                ["albedo"] = new[] { 1.0f, 1.0f, 1.0f },
                ["tiling"] = layer.Tiling > 0.001f ? layer.Tiling : 1.0f,
                ["roughness"] = layer.Roughness,
                ["ao"] = layer.Ao,
                ["normalStrength"] = layer.NormalStrength,
                ["variationStrength"] = 0.0f,
                ["variationHue"] = 0.0f,
                ["variationScale"] = 0.0f
            };
            if (!string.IsNullOrWhiteSpace(layer.AlbedoTexture))
                entry["albedoTexture"] = layer.AlbedoTexture;
            if (!string.IsNullOrWhiteSpace(layer.NormalTexture))
                entry["normalTexture"] = layer.NormalTexture;
            if (!string.IsNullOrWhiteSpace(layer.OrmTexture))
                entry["ormTexture"] = layer.OrmTexture;
            if (layer.HexTiling)
                entry["hexTiling"] = true;
            if (layer.OrmHasMetallic)
                entry["ormHasMetallic"] = true;
            materials.Add(entry);
        }

        var doc = new Dictionary<string, object>
        {
            ["schemaVersion"] = 1,
            ["assetType"] = "TerrainMaterialLibrary",
            ["materials"] = materials
        };

        File.WriteAllText(outputPath, JsonSerializer.Serialize(doc, JsonOpts) + "\n");
    }
}
