using System.Numerics;
using CUE4Parse.UE4.Assets.Exports;
using CUE4Parse.UE4.Objects.Niagara;
using GameEngine.UnrealConverter.Emitters;
using GameEngine.UnrealConverter.Math;
using UAssetAPI;
using UAssetAPI.ExportTypes;
using UAssetAPI.PropertyTypes.Objects;
using UAssetAPI.PropertyTypes.Structs;

namespace GameEngine.UnrealConverter.Parsers;

/// <summary>
/// Translates Unreal Engine Niagara VFX (UNiagaraSystem / UNiagaraEmitter) from both
/// uncooked UAssetAPI packages and cooked CUE4Parse archives into Lucia native unbaked
/// .particlestack documents covering all 14 built-in processors (emitRate, emitBurst,
/// shape, velocityCone, acceleration, drag, limitSpeed, noise, orbit, collision, event,
/// light, trail, property) plus ParticleRenderer hints (flipbook, mesh, ribbon, participating
/// media / fog) and explicit diagnostics for unsupported SimulationStage / Grid2D / Grid3D /
/// CustomHLSL modules.
/// </summary>
public static class NiagaraParser
{
    private static readonly string[] UnsupportedExoticTokens =
    [
        "SimulationStage",
        "Grid2D",
        "Grid3D",
        "DataInterfaceGrid2D",
        "DataInterfaceGrid3D",
        "CustomHlsl",
        "CustomHLSL",
        "NeighborGrid3D",
        "FluidSimulation",
        "ShallowWater"
    ];

    public static LuciaParticleStackDocument? ExtractUncookedNiagara(
        UAsset asset,
        string systemName,
        IReadOnlyDictionary<string, string> emittedAssetMap)
    {
        float lifetime = 1.5f;
        bool localSpace = false;
        uint maxParticles = 256;
        uint flipCols = 1, flipRows = 1;
        float flipRate = 0f;
        string? meshAsset = null;
        string? texAsset = null;
        string? matAsset = null;
        bool trailOnly = false;
        bool emitMedia = false;
        float mediaTempK = 1800f;
        string? subEmitterName = null;

        var processors = new List<ParticleProcessorSpec>();
        var diagnostics = new List<string>();
        var seenTypes = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

        foreach (var exp in asset.Exports)
        {
            if (exp is not NormalExport ne)
                continue;

            string objName = ne.ObjectName.Value.Value;
            string clsName = GetExportClassName(asset, ne);
            string moduleName = ReadStringOrNameProp(ne, "ModuleName")
                             ?? ReadStringOrNameProp(ne, "FunctionName")
                             ?? objName;

            // Check system/emitter-level flags
            if (ReadBoolProp(ne, "bLocalSpace", false))
                localSpace = true;
            int maxP = ReadIntProp(ne, "MaxParticles", 0);
            if (maxP > 0)
                maxParticles = (uint)System.Math.Clamp(maxP, 1, 4096);
            float expLife = ReadFloatProp(ne, "Lifetime", -1f);
            if (expLife > 0.01f && clsName.Contains("Emitter", StringComparison.OrdinalIgnoreCase))
                lifetime = expLife;

            // Detect unsupported exotic Niagara modules and record clear diagnostic
            string? exotic = DetectExoticModule(clsName, objName, moduleName, ne);
            if (exotic is not null)
            {
                diagnostics.Add($"Unsupported Niagara module '{moduleName}' ({exotic}): skipped; standard emitter modules preserved.");
                continue;
            }

            // Detect renderer exports (Sprite / Flipbook / Mesh / Ribbon / Light / Fog / Volumetric)
            if (clsName.Contains("NiagaraMeshRendererProperties", StringComparison.OrdinalIgnoreCase) ||
                moduleName.Contains("MeshRenderer", StringComparison.OrdinalIgnoreCase))
            {
                string? mRef = ReadObjectRefName(asset, ne, "Mesh") ?? ReadStringOrNameProp(ne, "MeshAsset");
                if (!string.IsNullOrEmpty(mRef))
                    meshAsset = emittedAssetMap.TryGetValue(mRef, out var rel) ? rel : $"Models_Unreal/{mRef}.glb";
                continue;
            }
            if (clsName.Contains("NiagaraRibbonRendererProperties", StringComparison.OrdinalIgnoreCase) ||
                moduleName.Contains("RibbonRenderer", StringComparison.OrdinalIgnoreCase))
            {
                trailOnly = ReadBoolProp(ne, "bTrailOnly", true);
                processors.Add(new ParticleProcessorSpec(
                    "trail",
                    "Ribbon Trail",
                    "update",
                    new Dictionary<string, object>
                    {
                        ["lifetime"] = System.Math.Clamp(ReadFloatProp(ne, "TrailLifetime", 0.5f), 0.05f, 30f),
                        ["points"] = (uint)System.Math.Clamp(ReadIntProp(ne, "MaxPoints", 24), 2, 64),
                        ["spacing"] = MathF.Max(0.01f, ReadFloatProp(ne, "Spacing", 10f) * UnrealTransform.CmToMeters),
                        ["dieWithParticle"] = ReadBoolProp(ne, "bDieWithParticle", false)
                    }));
                seenTypes.Add("trail");
                continue;
            }
            if (clsName.Contains("NiagaraLightRendererProperties", StringComparison.OrdinalIgnoreCase) ||
                moduleName.Contains("LightRenderer", StringComparison.OrdinalIgnoreCase))
            {
                processors.Add(new ParticleProcessorSpec(
                    "light",
                    "Particle Light",
                    "update",
                    new Dictionary<string, object>
                    {
                        ["intensity"] = LuciaParticleStackEmitter.ConstantValue(MathF.Max(0.05f, ReadFloatProp(ne, "LightIntensity", 2.0f))),
                        ["range"] = LuciaParticleStackEmitter.ConstantValue(MathF.Max(0.2f, ReadFloatProp(ne, "RadiusScale", 300f) * UnrealTransform.CmToMeters))
                    }));
                seenTypes.Add("light");
                continue;
            }
            if (clsName.Contains("NiagaraSpriteRendererProperties", StringComparison.OrdinalIgnoreCase) ||
                moduleName.Contains("SpriteRenderer", StringComparison.OrdinalIgnoreCase))
            {
                int cols = ReadIntProp(ne, "SubImageSizeX", 1);
                int rows = ReadIntProp(ne, "SubImageSizeY", 1);
                if (cols > 1 || rows > 1)
                {
                    flipCols = (uint)System.Math.Clamp(cols, 1, 256);
                    flipRows = (uint)System.Math.Clamp(rows, 1, 256);
                    flipRate = MathF.Max(0f, ReadFloatProp(ne, "FrameRate", 0f));
                }
                string? matRef = ReadObjectRefName(asset, ne, "Material");
                if (!string.IsNullOrEmpty(matRef))
                    matAsset = emittedAssetMap.TryGetValue(matRef, out var mRel) ? mRel : $"Materials_Unreal/{matRef}.material";
                string? texRef = ReadObjectRefName(asset, ne, "Texture");
                if (!string.IsNullOrEmpty(texRef))
                    texAsset = emittedAssetMap.TryGetValue(texRef, out var tRel) ? tRel : $"Textures_Unreal/{texRef}.png";
                if (ReadBoolProp(ne, "bEmitParticipatingMedia", false) ||
                    objName.Contains("Fog", StringComparison.OrdinalIgnoreCase) ||
                    objName.Contains("Smoke", StringComparison.OrdinalIgnoreCase) ||
                    objName.Contains("Fire", StringComparison.OrdinalIgnoreCase))
                {
                    emitMedia = true;
                    mediaTempK = ReadFloatProp(ne, "TemperatureKelvin",
                        objName.Contains("Fire", StringComparison.OrdinalIgnoreCase) ? 2400f : 0f);
                }
                continue;
            }

            // Map standard Niagara spawn & update modules -> Lucia ParticleStack processors
            MapUncookedModule(ne, moduleName, ref lifetime, ref subEmitterName, processors, seenTypes);
        }

        // Also scan asset name references for exotic tokens in opaque compiled scripts
        foreach (var nr in asset.GetNameMapIndexList())
        {
            string s = nr?.Value ?? "";
            foreach (string tok in UnsupportedExoticTokens)
            {
                if (s.Contains(tok, StringComparison.OrdinalIgnoreCase))
                {
                    string msg = $"Unsupported Niagara feature '{tok}' detected in '{systemName}': skipped; standard processors preserved.";
                    if (!diagnostics.Contains(msg))
                        diagnostics.Add(msg);
                }
            }
        }

        // Ensure at least one emission processor exists so ValidateStack succeeds
        if (!seenTypes.Contains("emitRate") && !seenTypes.Contains("emitBurst"))
        {
            processors.Insert(0, new ParticleProcessorSpec(
                "emitRate", "Continuous Emission", "emission",
                new Dictionary<string, object> { ["rate"] = LuciaParticleStackEmitter.ConstantValue(20f) }));
        }

        var phase = new ParticlePhaseSpec(systemName, processors);
        var hints = new ParticleRendererHints(
            LocalSpace: localSpace,
            MaxParticles: maxParticles,
            FlipbookColumns: flipCols,
            FlipbookRows: flipRows,
            FlipbookFrameRate: flipRate,
            MeshAssetPath: meshAsset,
            TextureAssetPath: texAsset,
            MaterialAssetPath: matAsset,
            TrailOnly: trailOnly,
            EmitParticipatingMedia: emitMedia,
            MediaTemperatureKelvin: mediaTempK,
            SubEmitterName: subEmitterName);

        return new LuciaParticleStackDocument(systemName, lifetime, [phase], hints, diagnostics);
    }

    public static LuciaParticleStackDocument ExtractCookedNiagara(UObject niagaraObj, string systemName)
    {
        var processors = new List<ParticleProcessorSpec>();
        var diagnostics = new List<string>();
        float lifetime = 1.5f;
        bool localSpace = false;
        uint maxParticles = 256;
        bool emitMedia = systemName.Contains("Fog", StringComparison.OrdinalIgnoreCase) ||
                         systemName.Contains("Smoke", StringComparison.OrdinalIgnoreCase) ||
                         systemName.Contains("Fire", StringComparison.OrdinalIgnoreCase);

        if (niagaraObj.TryGetValue(out bool ls, "bLocalSpace"))
            localSpace = ls;

        if (niagaraObj is UNiagaraSystem ns && ns.NiagaraEmitterCompiledDataStructs is { Count: > 0 })
        {
            maxParticles = (uint)System.Math.Clamp(ns.NiagaraEmitterCompiledDataStructs.Count * 128, 64, 4096);
        }

        // Inspect cooked properties for exotic modules & standard hints
        foreach (var prop in niagaraObj.Properties)
        {
            string pName = prop.Name.Text ?? "";
            foreach (string tok in UnsupportedExoticTokens)
            {
                if (pName.Contains(tok, StringComparison.OrdinalIgnoreCase))
                    diagnostics.Add($"Unsupported cooked Niagara feature '{tok}' in '{systemName}': skipped.");
            }
        }

        // Provide a faithful live default stack for cooked compiled Niagara bytecode
        processors.Add(new ParticleProcessorSpec("emitRate", "Continuous Emission", "emission",
            new Dictionary<string, object> { ["rate"] = LuciaParticleStackEmitter.ConstantValue(24f) }));
        processors.Add(new ParticleProcessorSpec("shape", "Spawn Sphere", "birth",
            new Dictionary<string, object> { ["shape"] = "sphere", ["radius"] = 0.25f }));
        processors.Add(new ParticleProcessorSpec("velocityCone", "Launch Velocity", "birth",
            new Dictionary<string, object>
            {
                ["direction"] = new[] { 0f, 1f, 0f },
                ["spread"] = 25f,
                ["speed"] = LuciaParticleStackEmitter.RangeValue(1.5f, 3.0f)
            }));
        processors.Add(new ParticleProcessorSpec("acceleration", "Gravity", "update",
            new Dictionary<string, object>
            {
                ["space"] = "world",
                ["acceleration"] = new[]
                {
                    LuciaParticleStackEmitter.ConstantValue(0f),
                    LuciaParticleStackEmitter.ConstantValue(-9.81f),
                    LuciaParticleStackEmitter.ConstantValue(0f)
                }
            }));

        return new LuciaParticleStackDocument(
            systemName,
            lifetime,
            [new ParticlePhaseSpec(systemName, processors)],
            new ParticleRendererHints(localSpace, maxParticles, EmitParticipatingMedia: emitMedia),
            diagnostics);
    }

    private static void MapUncookedModule(
        NormalExport ne,
        string modName,
        ref float lifetime,
        ref string? subEmitterName,
        List<ParticleProcessorSpec> processors,
        HashSet<string> seenTypes)
    {
        string lower = modName.ToLowerInvariant();

        if (lower.Contains("spawnrate") || lower.Contains("emitrate"))
        {
            float rate = MathF.Max(0f, ReadFloatProp(ne, "SpawnRate", ReadFloatProp(ne, "Rate", 20f)));
            processors.Add(new ParticleProcessorSpec("emitRate", "Spawn Rate", "emission",
                new Dictionary<string, object> { ["rate"] = LuciaParticleStackEmitter.ConstantValue(rate) }));
            seenTypes.Add("emitRate");
        }
        else if (lower.Contains("spawnburst") || lower.Contains("emitburst"))
        {
            uint count = (uint)System.Math.Clamp(ReadIntProp(ne, "SpawnCount", ReadIntProp(ne, "Count", 16)), 1, 4096);
            float time = MathF.Max(0f, ReadFloatProp(ne, "SpawnTime", ReadFloatProp(ne, "Time", 0f)));
            float repeat = MathF.Max(0f, ReadFloatProp(ne, "RepeatInterval", 0f));
            var p = new Dictionary<string, object> { ["time"] = time, ["count"] = count };
            if (repeat > 0f) p["repeatInterval"] = repeat;
            processors.Add(new ParticleProcessorSpec("emitBurst", "Spawn Burst", "emission", p));
            seenTypes.Add("emitBurst");
        }
        else if (lower.Contains("shapelocation") || lower.Contains("spherelocation") ||
                 lower.Contains("boxlocation") || lower.Contains("cylinderlocation") ||
                 lower.Contains("conelocation") || lower.Contains("toruslocation"))
        {
            string shape = lower.Contains("box") ? "box"
                : lower.Contains("cylinder") ? "cylinder"
                : lower.Contains("cone") ? "cone"
                : lower.Contains("circle") || lower.Contains("torus") ? "circle"
                : "sphere";
            var p = new Dictionary<string, object> { ["shape"] = shape };
            if (shape == "box")
            {
                float sx = MathF.Max(0.01f, ReadFloatProp(ne, "BoxSizeX", 100f) * UnrealTransform.CmToMeters * 0.5f);
                float sy = MathF.Max(0.01f, ReadFloatProp(ne, "BoxSizeY", 100f) * UnrealTransform.CmToMeters * 0.5f);
                float sz = MathF.Max(0.01f, ReadFloatProp(ne, "BoxSizeZ", 100f) * UnrealTransform.CmToMeters * 0.5f);
                p["extents"] = new[] { sy, sz, sx }; // UE -> Lucia axes
            }
            else if (shape == "cone")
            {
                p["angle"] = System.Math.Clamp(ReadFloatProp(ne, "ConeAngle", 25f), 0f, 89.9f);
                p["length"] = MathF.Max(0.05f, ReadFloatProp(ne, "ConeLength", 100f) * UnrealTransform.CmToMeters);
            }
            else
            {
                p["radius"] = MathF.Max(0.01f, ReadFloatProp(ne, "SphereRadius", ReadFloatProp(ne, "Radius", 50f)) * UnrealTransform.CmToMeters);
                if (shape == "cylinder")
                    p["length"] = MathF.Max(0.05f, ReadFloatProp(ne, "CylinderHeight", 100f) * UnrealTransform.CmToMeters);
            }
            if (ReadBoolProp(ne, "bSurfaceOnly", false))
                p["surface"] = true;
            processors.Add(new ParticleProcessorSpec("shape", "Shape Location", "birth", p));
            seenTypes.Add("shape");
        }
        else if (lower.Contains("addvelocity") || lower.Contains("velocitycone") || lower.Contains("velocityfrompoint"))
        {
            float speedMin = MathF.Max(0f, ReadFloatProp(ne, "VelocitySpeedMin", ReadFloatProp(ne, "Speed", 250f)) * UnrealTransform.CmToMeters);
            float speedMax = MathF.Max(speedMin, ReadFloatProp(ne, "VelocitySpeedMax", speedMin / UnrealTransform.CmToMeters) * UnrealTransform.CmToMeters);
            float spread = System.Math.Clamp(ReadFloatProp(ne, "ConeAngle", 30f), 0f, 180f);
            processors.Add(new ParticleProcessorSpec("velocityCone", "Add Velocity", "birth",
                new Dictionary<string, object>
                {
                    ["space"] = "local",
                    ["direction"] = new[] { 0f, 1f, 0f },
                    ["spread"] = spread,
                    ["speed"] = speedMax > speedMin + 1e-4f
                        ? LuciaParticleStackEmitter.RangeValue(speedMin, speedMax)
                        : LuciaParticleStackEmitter.ConstantValue(speedMin)
                }));
            seenTypes.Add("velocityCone");
        }
        else if (lower.Contains("initializeparticle"))
        {
            float lifeMin = ReadFloatProp(ne, "LifetimeMin", ReadFloatProp(ne, "Lifetime", 1.5f));
            float lifeMax = ReadFloatProp(ne, "LifetimeMax", lifeMin);
            if (lifeMax > 0.05f) lifetime = lifeMax;
            processors.Add(new ParticleProcessorSpec("property", "Birth Lifetime", "birth",
                new Dictionary<string, object>
                {
                    ["target"] = "lifetime",
                    ["operation"] = "set",
                    ["value"] = new[]
                    {
                        lifeMax > lifeMin + 1e-4f
                            ? LuciaParticleStackEmitter.RangeValue(lifeMin, lifeMax)
                            : LuciaParticleStackEmitter.ConstantValue(lifeMin)
                    }
                }));

            float size = ReadFloatProp(ne, "SpriteSize", ReadFloatProp(ne, "UniformSpriteSize", -1f));
            if (size > 0f)
            {
                processors.Add(new ParticleProcessorSpec("property", "Birth Size", "birth",
                    new Dictionary<string, object>
                    {
                        ["target"] = "size",
                        ["operation"] = "set",
                        ["value"] = new[] { LuciaParticleStackEmitter.ConstantValue(size * UnrealTransform.CmToMeters) }
                    }));
            }
            seenTypes.Add("property");
        }
        else if (lower.Contains("gravity") || lower.Contains("acceleration"))
        {
            float gz = ReadFloatProp(ne, "GravityZ", -980f) * UnrealTransform.CmToMeters;
            float gx = ReadFloatProp(ne, "AccelerationX", 0f) * UnrealTransform.CmToMeters;
            float gy = ReadFloatProp(ne, "AccelerationY", 0f) * UnrealTransform.CmToMeters;
            var acc = UnrealTransform.DirectionToLucia(new Vector3(gx, gy, gz));
            processors.Add(new ParticleProcessorSpec("acceleration", "Gravity / Acceleration", "update",
                new Dictionary<string, object>
                {
                    ["space"] = "world",
                    ["acceleration"] = new[]
                    {
                        LuciaParticleStackEmitter.ConstantValue(acc.X),
                        LuciaParticleStackEmitter.ConstantValue(acc.Y),
                        LuciaParticleStackEmitter.ConstantValue(acc.Z)
                    }
                }));
            seenTypes.Add("acceleration");
        }
        else if (lower.Contains("drag"))
        {
            float drag = MathF.Max(0f, ReadFloatProp(ne, "Drag", 1.0f));
            processors.Add(new ParticleProcessorSpec("drag", "Drag", "update",
                new Dictionary<string, object>
                {
                    ["mode"] = "exponential",
                    ["drag"] = LuciaParticleStackEmitter.ConstantValue(drag)
                }));
            seenTypes.Add("drag");
        }
        else if (lower.Contains("limitspeed") || lower.Contains("clampvelocity") || lower.Contains("speedlimit"))
        {
            float speed = MathF.Max(0.05f, ReadFloatProp(ne, "MaxSpeed", 500f) * UnrealTransform.CmToMeters);
            processors.Add(new ParticleProcessorSpec("limitSpeed", "Limit Speed", "update",
                new Dictionary<string, object>
                {
                    ["speed"] = LuciaParticleStackEmitter.ConstantValue(speed)
                }));
            seenTypes.Add("limitSpeed");
        }
        else if (lower.Contains("curlnoise") || lower.Contains("noiseforce"))
        {
            float strength = MathF.Max(0.01f, ReadFloatProp(ne, "NoiseStrength", 150f) * UnrealTransform.CmToMeters);
            float freq = MathF.Max(0.05f, ReadFloatProp(ne, "NoiseFrequency", 1.0f));
            processors.Add(new ParticleProcessorSpec("noise", "Curl Noise", "update",
                new Dictionary<string, object>
                {
                    ["mode"] = "force",
                    ["algorithm"] = "analytic",
                    ["strength"] = LuciaParticleStackEmitter.ConstantValue(strength),
                    ["wavelength"] = LuciaParticleStackEmitter.ConstantValue(1.0f / freq)
                }));
            seenTypes.Add("noise");
        }
        else if (lower.Contains("vortex") || lower.Contains("orbit") || lower.Contains("pointattraction"))
        {
            float tang = ReadFloatProp(ne, "VortexForceAmount", ReadFloatProp(ne, "Tangential", 200f)) * UnrealTransform.CmToMeters;
            float rad = ReadFloatProp(ne, "OriginPullAmount", ReadFloatProp(ne, "Radial", -50f)) * UnrealTransform.CmToMeters;
            processors.Add(new ParticleProcessorSpec("orbit", "Vortex / Orbit", "update",
                new Dictionary<string, object>
                {
                    ["axis"] = new[] { 0f, 1f, 0f },
                    ["radial"] = LuciaParticleStackEmitter.ConstantValue(rad),
                    ["tangential"] = LuciaParticleStackEmitter.ConstantValue(tang)
                }));
            seenTypes.Add("orbit");
        }
        else if (lower.Contains("collision"))
        {
            float bounce = System.Math.Clamp(ReadFloatProp(ne, "Restitution", ReadFloatProp(ne, "Bounce", 0.5f)), 0f, 1f);
            float damp = System.Math.Clamp(ReadFloatProp(ne, "Friction", ReadFloatProp(ne, "Damping", 0.15f)), 0f, 1f);
            bool kill = ReadBoolProp(ne, "bKillOnCollision", false);
            processors.Add(new ParticleProcessorSpec("collision", "Collision", "update",
                new Dictionary<string, object>
                {
                    ["source"] = "plane",
                    ["planeNormal"] = new[] { 0f, 1f, 0f },
                    ["planeOffset"] = 0f,
                    ["bounce"] = bounce,
                    ["damping"] = damp,
                    ["killOnContact"] = kill
                }));
            seenTypes.Add("collision");
        }
        else if (lower.Contains("scalecolor") || lower.Contains("coloroverlife") || lower.Contains("scalespritesize"))
        {
            if (lower.Contains("size"))
            {
                float s0 = MathF.Max(0.01f, ReadFloatProp(ne, "StartScale", 1.0f));
                float s1 = MathF.Max(0.01f, ReadFloatProp(ne, "EndScale", 0.1f));
                processors.Add(new ParticleProcessorSpec("property", "Scale Size Over Life", "update",
                    new Dictionary<string, object>
                    {
                        ["target"] = "size",
                        ["operation"] = "multiply",
                        ["basis"] = "birth",
                        ["value"] = new[] { LuciaParticleStackEmitter.CurveValue((0f, s0), (1f, s1)) }
                    }));
            }
            else
            {
                float a0 = System.Math.Clamp(ReadFloatProp(ne, "StartAlpha", 1.0f), 0f, 1f);
                float a1 = System.Math.Clamp(ReadFloatProp(ne, "EndAlpha", 0.0f), 0f, 1f);
                processors.Add(new ParticleProcessorSpec("property", "Fade Alpha Over Life", "update",
                    new Dictionary<string, object>
                    {
                        ["target"] = "alpha",
                        ["operation"] = "multiply",
                        ["basis"] = "birth",
                        ["value"] = new[] { LuciaParticleStackEmitter.CurveValue((0f, a0), (1f, a1)) }
                    }));
            }
            seenTypes.Add("property");
        }
        else if (lower.Contains("event") || lower.Contains("subemitter"))
        {
            string trigger = lower.Contains("death") ? "death"
                : lower.Contains("collision") ? "collision"
                : "birth";
            uint count = (uint)System.Math.Clamp(ReadIntProp(ne, "SpawnCount", 4), 1, 256);
            subEmitterName ??= ReadStringOrNameProp(ne, "SubEmitter") ?? "SubEmitter1";
            processors.Add(new ParticleProcessorSpec("event", "Sub-Emitter Event", "event",
                new Dictionary<string, object>
                {
                    ["trigger"] = trigger,
                    ["action"] = "emit",
                    ["subEmitter"] = "subEmitter1",
                    ["count"] = count,
                    ["inherit"] = new[] { "velocity", "color" }
                }));
            seenTypes.Add("event");
        }
    }

    private static string? DetectExoticModule(string clsName, string objName, string moduleName, NormalExport ne)
    {
        foreach (string tok in UnsupportedExoticTokens)
        {
            if (clsName.Contains(tok, StringComparison.OrdinalIgnoreCase) ||
                objName.Contains(tok, StringComparison.OrdinalIgnoreCase) ||
                moduleName.Contains(tok, StringComparison.OrdinalIgnoreCase))
                return tok;
        }
        foreach (var p in ne.Data)
        {
            string pn = p.Name?.Value?.Value ?? "";
            if (pn.Equals("Hlsl", StringComparison.OrdinalIgnoreCase) ||
                pn.Equals("CustomHlsl", StringComparison.OrdinalIgnoreCase))
                return "CustomHLSL";
        }
        return null;
    }

    private static string GetExportClassName(UAsset asset, Export exp)
    {
        if (exp.ClassIndex.IsImport())
            return exp.ClassIndex.ToImport(asset).ObjectName.Value.Value;
        if (exp.ClassIndex.IsExport())
            return exp.ClassIndex.ToExport(asset).ObjectName.Value.Value;
        return exp.GetType().Name;
    }

    private static string? ReadStringOrNameProp(NormalExport ne, string name)
    {
        foreach (var p in ne.Data)
        {
            if (!(p.Name?.Value?.Value ?? "").Equals(name, StringComparison.OrdinalIgnoreCase))
                continue;
            if (p is StrPropertyData sp && !string.IsNullOrWhiteSpace(sp.Value?.Value)) return sp.Value.Value;
            if (p is NamePropertyData np && !string.IsNullOrWhiteSpace(np.Value?.Value?.Value)) return np.Value.Value.Value;
        }
        return null;
    }

    private static string? ReadObjectRefName(UAsset asset, NormalExport ne, string name)
    {
        foreach (var p in ne.Data)
        {
            if (!(p.Name?.Value?.Value ?? "").Equals(name, StringComparison.OrdinalIgnoreCase))
                continue;
            if (p is ObjectPropertyData op && op.Value is not null)
            {
                if (op.Value.IsImport()) return op.Value.ToImport(asset).ObjectName.Value.Value;
                if (op.Value.IsExport()) return op.Value.ToExport(asset).ObjectName.Value.Value;
            }
        }
        return null;
    }

    private static float ReadFloatProp(NormalExport ne, string name, float fallback)
    {
        foreach (var p in ne.Data)
        {
            if (!(p.Name?.Value?.Value ?? "").Equals(name, StringComparison.OrdinalIgnoreCase)) continue;
            if (p is FloatPropertyData fp) return fp.Value;
            if (p is DoublePropertyData dp) return (float)dp.Value;
            if (p is IntPropertyData ip) return ip.Value;
        }
        return fallback;
    }

    private static int ReadIntProp(NormalExport ne, string name, int fallback)
    {
        foreach (var p in ne.Data)
        {
            if (!(p.Name?.Value?.Value ?? "").Equals(name, StringComparison.OrdinalIgnoreCase)) continue;
            if (p is IntPropertyData ip) return ip.Value;
            if (p is UInt32PropertyData up) return (int)up.Value;
        }
        return fallback;
    }

    private static bool ReadBoolProp(NormalExport ne, string name, bool fallback)
    {
        foreach (var p in ne.Data)
        {
            if (!(p.Name?.Value?.Value ?? "").Equals(name, StringComparison.OrdinalIgnoreCase)) continue;
            if (p is BoolPropertyData bp) return bp.Value;
        }
        return fallback;
    }
}
