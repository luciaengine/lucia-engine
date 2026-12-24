using System.Numerics;
using System.Text;
using System.Text.Json;

namespace GameEngine.UnrealConverter.Emitters;

public sealed record ParticleProcessorSpec(
    string Type,
    string Label,
    string Stage,
    Dictionary<string, object> Parameters);

public sealed record ParticlePhaseSpec(
    string Label,
    List<ParticleProcessorSpec> Processors);

public sealed record ParticleRendererHints(
    bool LocalSpace = false,
    uint MaxParticles = 256,
    uint FlipbookColumns = 1,
    uint FlipbookRows = 1,
    float FlipbookFrameRate = 0f,
    string? MeshAssetPath = null,
    string? TextureAssetPath = null,
    string? MaterialAssetPath = null,
    bool TrailOnly = false,
    bool EmitParticipatingMedia = false,
    float MediaTemperatureKelvin = 1800f,
    string? SubEmitterName = null);

public sealed record LuciaParticleStackDocument(
    string Name,
    float Lifetime,
    List<ParticlePhaseSpec> Phases,
    ParticleRendererHints RendererHints,
    List<string> Diagnostics);

/// <summary>
/// Emits strict, engine-validated Lucia native .particlestack JSON documents matching
/// Engine/Modules/Particles/Source/ParticleStack/ParticleStackAuthoring.cpp::ParseParticleStack
/// and ValidateStack (schema version 1). Also writes a companion .particlestack.meta.json
/// sidecar carrying ParticleEmitter3D/ParticleRenderer hints (flipbook, mesh, trail, volumetric media)
/// and any Niagara diagnostics for unsupported exotic modules.
/// </summary>
public static class LuciaParticleStackEmitter
{
    private static readonly JsonSerializerOptions PrettyJson = new() { WriteIndented = true };

    public static object ConstantValue(float v) => new Dictionary<string, object>
    {
        ["mode"] = "constant",
        ["value"] = v
    };

    public static object RangeValue(float min, float max) => new Dictionary<string, object>
    {
        ["mode"] = "range",
        ["minimum"] = System.Math.Min(min, max),
        ["maximum"] = System.Math.Max(min, max)
    };

    public static object CurveValue(params (float Time, float Value)[] keys)
    {
        var list = keys.OrderBy(k => k.Time).Select(k => new Dictionary<string, object>
        {
            ["time"] = System.Math.Clamp(k.Time, 0f, 1f),
            ["value"] = k.Value
        }).ToList();
        return new Dictionary<string, object>
        {
            ["mode"] = "curve",
            ["curve"] = list
        };
    }

    public static string BuildParticleStackJson(LuciaParticleStackDocument doc)
    {
        uint nextId = 1;
        var phasesOut = new List<Dictionary<string, object>>();
        uint entryPhaseId = 1;

        var phases = doc.Phases.Count > 0
            ? doc.Phases
            : [new ParticlePhaseSpec("Spawn", [
                new ParticleProcessorSpec("emitRate", "Continuous Emission", "emission",
                    new Dictionary<string, object> { ["rate"] = ConstantValue(16f) })
            ])];

        // Cap phases to engine limit (16) and total processors to engine limit (64)
        int totalProcessors = 0;
        for (int pIdx = 0; pIdx < phases.Count && pIdx < 16; pIdx++)
        {
            var phase = phases[pIdx];
            uint phaseId = nextId++;
            if (pIdx == 0)
                entryPhaseId = phaseId;

            var procsOut = new List<Dictionary<string, object>>();
            foreach (var proc in phase.Processors)
            {
                if (totalProcessors >= 64)
                    break;
                uint procId = nextId++;
                totalProcessors++;

                var pObj = new Dictionary<string, object>
                {
                    ["type"] = proc.Type,
                    ["id"] = procId,
                    ["label"] = string.IsNullOrWhiteSpace(proc.Label) ? proc.Type : proc.Label,
                    ["stage"] = proc.Stage
                };
                if (proc.Parameters.Count > 0)
                    pObj["parameters"] = proc.Parameters;
                procsOut.Add(pObj);
            }

            phasesOut.Add(new Dictionary<string, object>
            {
                ["id"] = phaseId,
                ["label"] = string.IsNullOrWhiteSpace(phase.Label) ? $"Phase_{pIdx + 1}" : phase.Label,
                ["processors"] = procsOut
            });
        }

        var root = new Dictionary<string, object>
        {
            ["version"] = 1,
            ["entryPhase"] = entryPhaseId,
            ["lifetime"] = MathF.Max(0.05f, doc.Lifetime),
            ["phases"] = phasesOut
        };

        return JsonSerializer.Serialize(root, PrettyJson);
    }

    public static (string StackPath, string MetaPath) WriteParticleStack(
        string outputBasePathWithoutExt,
        LuciaParticleStackDocument doc)
    {
        string stackPath = outputBasePathWithoutExt + ".particlestack";
        string metaPath = outputBasePathWithoutExt + ".particlestack.meta.json";
        Directory.CreateDirectory(Path.GetDirectoryName(stackPath) ?? ".");

        File.WriteAllText(stackPath, BuildParticleStackJson(doc), new UTF8Encoding(false));

        var meta = new Dictionary<string, object>
        {
            ["schemaVersion"] = 1,
            ["name"] = doc.Name,
            ["localSpace"] = doc.RendererHints.LocalSpace,
            ["maxParticles"] = doc.RendererHints.MaxParticles,
            ["flipbookColumns"] = doc.RendererHints.FlipbookColumns,
            ["flipbookRows"] = doc.RendererHints.FlipbookRows,
            ["flipbookFrameRate"] = doc.RendererHints.FlipbookFrameRate,
            ["meshAsset"] = doc.RendererHints.MeshAssetPath ?? "",
            ["textureAsset"] = doc.RendererHints.TextureAssetPath ?? "",
            ["materialAsset"] = doc.RendererHints.MaterialAssetPath ?? "",
            ["trailOnly"] = doc.RendererHints.TrailOnly,
            ["emitParticipatingMedia"] = doc.RendererHints.EmitParticipatingMedia,
            ["mediaTemperatureKelvin"] = doc.RendererHints.MediaTemperatureKelvin,
            ["subEmitter"] = doc.RendererHints.SubEmitterName ?? "",
            ["diagnostics"] = doc.Diagnostics
        };
        File.WriteAllText(metaPath, JsonSerializer.Serialize(meta, PrettyJson), new UTF8Encoding(false));
        return (stackPath, metaPath);
    }
}
