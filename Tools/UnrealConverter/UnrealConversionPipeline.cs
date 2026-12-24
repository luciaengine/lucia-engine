using System.Text.Json;
using GameEngine.UnrealConverter.Parsers;

namespace GameEngine.UnrealConverter;

public sealed class ConversionCancelledException : Exception;

/// <summary>
/// Unified entry pipeline shared by both the standalone CLI (Program.Main) and the
/// in-editor CoreCLR host (EditorHost.Run). Auto-detects cooked (.pak/.utoc/.ucas/cooked .uasset)
/// vs uncooked (.uasset/.umap editor source trees) and streams NDJSON progress/summary lines.
/// </summary>
public static class UnrealConversionPipeline
{
    public static int Execute(
        string[] args,
        Action<string> writeStdoutLine,
        Action<string> writeStderrLine,
        Func<bool> isCancelled)
    {
        try
        {
            var options = ConversionOptions.Parse(args);
            if (string.IsNullOrWhiteSpace(options.InputPath))
            {
                writeStderrLine("Usage: UnrealConverter [--list <path>] [--input <path> --project <dir> [--scene <umap>] [--asset <uasset>] [--ue-version UE5_4] [--aes <hex>] [--usmap <file>] [--oodle <lib>] [--json]]");
                return 2;
            }

            if (!File.Exists(options.InputPath) && !Directory.Exists(options.InputPath))
            {
                writeStderrLine($"Input path does not exist: {options.InputPath}");
                return 1;
            }

            bool isCooked = DetectCookedInput(options.InputPath);

            if (options.ListOnly)
            {
                var inv = isCooked
                    ? BuildCookedInventory(options)
                    : BuildUncookedInventory(options);
                EmitInventoryJson(inv, writeStdoutLine);
                return 0;
            }

            if (string.IsNullOrWhiteSpace(options.OutputProjectDir))
            {
                writeStderrLine("Missing required --project <outputDir> argument.");
                return 2;
            }

            string stageAssetsDir = Path.Combine(options.OutputProjectDir, "assets");
            Directory.CreateDirectory(stageAssetsDir);

            var summary = new ConversionSummary
            {
                SourceMode = isCooked ? "cooked" : "uncooked"
            };

            void EmitProgress(string phase, string detail, long step, long total)
            {
                if (isCancelled())
                    throw new ConversionCancelledException();
                if (!options.JsonOutput)
                    return;
                var payload = new Dictionary<string, object>
                {
                    ["phase"] = phase,
                    ["detail"] = detail,
                    ["step"] = step,
                    ["total"] = total
                };
                writeStdoutLine(JsonSerializer.Serialize(payload));
            }

            if (isCooked)
            {
                using var cooked = new CookedPakReader(options.InputPath, options);
                cooked.ConvertAll(options, stageAssetsDir, summary, EmitProgress, isCancelled);
            }
            else
            {
                ConvertUncookedTree(options, stageAssetsDir, summary, EmitProgress, isCancelled);
            }

            if (isCancelled())
                return EditorHost.ExitCancelled;

            summary.Ok = true;
            EmitSummaryJson(summary, options.JsonOutput, writeStdoutLine);
            return 0;
        }
        catch (ConversionCancelledException)
        {
            return EditorHost.ExitCancelled;
        }
        catch (Exception ex)
        {
            writeStderrLine(ex.Message);
            return 1;
        }
    }

    public static bool DetectCookedInput(string inputPath)
    {
        if (File.Exists(inputPath))
        {
            string ext = Path.GetExtension(inputPath).ToLowerInvariant();
            if (ext is ".pak" or ".utoc" or ".ucas")
                return true;
            if (ext is ".uasset" or ".umap")
            {
                string uexp = Path.ChangeExtension(inputPath, ".uexp");
                return File.Exists(uexp);
            }
            return false;
        }

        if (Directory.Exists(inputPath))
        {
            bool hasPak = Directory.EnumerateFiles(inputPath, "*.pak", SearchOption.AllDirectories).Any() ||
                          Directory.EnumerateFiles(inputPath, "*.utoc", SearchOption.AllDirectories).Any();
            if (hasPak)
                return true;
            bool hasUexp = Directory.EnumerateFiles(inputPath, "*.uexp", SearchOption.AllDirectories).Any();
            return hasUexp;
        }
        return false;
    }

    private static InventoryResult BuildCookedInventory(ConversionOptions options)
    {
        using var reader = new CookedPakReader(options.InputPath, options);
        return reader.BuildInventory();
    }

    private static InventoryResult BuildUncookedInventory(ConversionOptions options)
    {
        var inv = new InventoryResult { SourceMode = "uncooked" };
        var reader = new UncookedUAssetReader(options.UeVersion, options.UsmapPath);

        string rootDir = Directory.Exists(options.InputPath)
            ? options.InputPath
            : (Path.GetDirectoryName(Path.GetFullPath(options.InputPath)) ?? ".");

        var files = Directory.Exists(options.InputPath)
            ? Directory.EnumerateFiles(options.InputPath, "*.*", SearchOption.AllDirectories)
                .Where(f => f.EndsWith(".uasset", StringComparison.OrdinalIgnoreCase) ||
                            f.EndsWith(".umap", StringComparison.OrdinalIgnoreCase) ||
                            f.EndsWith(".dna", StringComparison.OrdinalIgnoreCase))
                .OrderBy(f => f, StringComparer.OrdinalIgnoreCase)
                .ToList()
            : [Path.GetFullPath(options.InputPath)];

        foreach (string f in files)
        {
            string rel = Path.GetRelativePath(rootDir, f).Replace('\\', '/');
            if (f.EndsWith(".umap", StringComparison.OrdinalIgnoreCase))
            {
                inv.Scenes.Add(new InventorySceneItem(Path.GetFileNameWithoutExtension(f), rel, "uncooked_umap"));
                continue;
            }
            if (f.EndsWith(".dna", StringComparison.OrdinalIgnoreCase))
            {
                inv.Assets.Add(new InventoryAssetItem(Path.GetFileNameWithoutExtension(f), rel, "humanoid", true));
                inv.AssetCounts["humanoid"] = inv.AssetCounts.GetValueOrDefault("humanoid") + 1;
                continue;
            }

            string cat = "other";
            try
            {
                var u = reader.LoadAsset(f);
                cat = reader.ClassifyPrimaryExport(u);
            }
            catch
            {
                // Keep listing even if a single asset fails header probing
            }

            if (cat == "scene")
            {
                inv.Scenes.Add(new InventorySceneItem(Path.GetFileNameWithoutExtension(f), rel, "uncooked_umap"));
            }
            else
            {
                bool isProc = cat is "procedural_graph" or "material_graph" or "humanoid" or "particlestack" or "metasound";
                inv.Assets.Add(new InventoryAssetItem(Path.GetFileNameWithoutExtension(f), rel, cat, isProc));
                inv.AssetCounts[cat] = inv.AssetCounts.GetValueOrDefault(cat) + 1;
            }
        }
        return inv;
    }

    private static void ConvertUncookedTree(
        ConversionOptions options,
        string stageAssetsDir,
        ConversionSummary summary,
        Action<string, string, long, long> emitProgress,
        Func<bool> isCancelled)
    {
        var reader = new UncookedUAssetReader(options.UeVersion, options.UsmapPath);
        string rootDir = Directory.Exists(options.InputPath)
            ? options.InputPath
            : (Path.GetDirectoryName(Path.GetFullPath(options.InputPath)) ?? ".");

        var allFiles = Directory.Exists(options.InputPath)
            ? Directory.EnumerateFiles(options.InputPath, "*.*", SearchOption.AllDirectories)
                .Where(f => f.EndsWith(".uasset", StringComparison.OrdinalIgnoreCase) ||
                            f.EndsWith(".umap", StringComparison.OrdinalIgnoreCase) ||
                            f.EndsWith(".dna", StringComparison.OrdinalIgnoreCase))
                .OrderBy(f => f, StringComparer.OrdinalIgnoreCase)
                .ToList()
            : [Path.GetFullPath(options.InputPath)];

        var uassets = allFiles.Where(f => f.EndsWith(".uasset", StringComparison.OrdinalIgnoreCase)).ToList();
        var dnaFiles = allFiles.Where(f => f.EndsWith(".dna", StringComparison.OrdinalIgnoreCase)).ToList();
        var umaps = allFiles.Where(f => f.EndsWith(".umap", StringComparison.OrdinalIgnoreCase)).ToList();

        if (options.SelectedAssets.Count > 0)
        {
            var sel = new HashSet<string>(options.SelectedAssets, StringComparer.OrdinalIgnoreCase);
            bool MatchSel(string f)
            {
                string rel = Path.GetRelativePath(rootDir, f).Replace('\\', '/');
                return sel.Contains(rel) || sel.Contains(Path.GetFileName(f)) || sel.Contains(Path.GetFileNameWithoutExtension(f));
            }
            uassets = uassets.Where(MatchSel).ToList();
            dnaFiles = dnaFiles.Where(MatchSel).ToList();
        }

        if (options.SelectedScenes.Count > 0)
        {
            var sel = new HashSet<string>(options.SelectedScenes, StringComparer.OrdinalIgnoreCase);
            umaps = umaps.Where(f =>
            {
                string rel = Path.GetRelativePath(rootDir, f).Replace('\\', '/');
                return sel.Contains(rel) || sel.Contains(Path.GetFileName(f)) || sel.Contains(Path.GetFileNameWithoutExtension(f));
            }).ToList();
        }

        // Order uncooked conversion: textures -> materials -> audio/grooms -> static/skeletal meshes -> animations -> procedural -> timelines -> DNA/humanoids
        // Converting materials before meshes lets static .glb files embed resolved per-slot PBR textures and alpha modes.
        var ordered = new List<(string Path, string Rel, int Priority)>();
        foreach (string f in uassets)
        {
            string rel = Path.GetRelativePath(rootDir, f).Replace('\\', '/');
            int prio = 5;
            try
            {
                string cat = reader.ClassifyPrimaryExport(reader.LoadAsset(f));
                prio = cat switch
                {
                    "texture" => 0,
                    "material_graph" or "material" => 1,
                    "audio" or "metasound" => 2,
                    "groom" or "skeleton" => 2,
                    "model" or "skeletal_mesh" => 3,
                    "animation" or "landscape_grass" or "geometry_cache" => 4,
                    "procedural_graph" or "particlestack" => 5,
                    "timeline" => 6,
                    "humanoid" => 7,
                    _ => 8
                };
            }
            catch { }
            ordered.Add((f, rel, prio));
        }

        var emittedAssetMap = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        var collectedGrooms = new List<Emitters.GroomStrandGroup>();
        var collectedFaceClips = new List<Emitters.LuciaFaceClipDocument>();

        long step = 0;
        long total = ordered.Count + dnaFiles.Count;
        foreach (var item in ordered.OrderBy(x => x.Priority).ThenBy(x => x.Rel, StringComparer.OrdinalIgnoreCase))
        {
            if (isCancelled()) return;
            step++;
            emitProgress("assets", Path.GetFileNameWithoutExtension(item.Path), step, total);
            reader.TryConvertAsset(item.Path, item.Rel, stageAssetsDir, summary, emittedAssetMap, collectedGrooms, collectedFaceClips);
        }

        // Synchronize foliage_wind.glsl height/motion envelopes to actual converted mesh vertical bounds
        // so small ground flora (flowers, ferns, clovers, stems) sway naturally instead of staying frozen.
        reader.SyncFoliageWindHeightsToMeshBounds(stageAssetsDir, emittedAssetMap);

        foreach (string dnaPath in dnaFiles)
        {
            if (isCancelled()) return;
            step++;
            string rel = Path.GetRelativePath(rootDir, dnaPath).Replace('\\', '/');
            emitProgress("assets", Path.GetFileNameWithoutExtension(dnaPath), step, total);
            byte[] dnaBytes = File.ReadAllBytes(dnaPath);
            var dna = MetaHumanDnaReader.ReadBinary(dnaBytes, Path.GetFileNameWithoutExtension(dnaPath));
            if (dna is null) continue;

            string outDir = Path.Combine(stageAssetsDir, "Humanoids_Unreal", Path.GetDirectoryName(rel) ?? "");
            var mhRes = Emitters.LuciaHumanoidEmitter.EmitFromDna(
                dna,
                outDir,
                Path.GetFileNameWithoutExtension(dnaPath),
                collectedGrooms.Count > 0 ? collectedGrooms : null,
                collectedFaceClips.Count > 0 ? collectedFaceClips : null);
            summary.Outputs.Add(new OutputFileRecord(mhRes.HumanoidProjectPath, "humanoid"));
            summary.HumanoidDocumentsGenerated++;
            summary.MorphTargetsPreserved += mhRes.MorphTargetCount;
            if (mhRes.HumanoidRigPath is not null)
                summary.Outputs.Add(new OutputFileRecord(mhRes.HumanoidRigPath, "humanoidrig"));
            if (mhRes.ScalpStrandsPath is not null)
                summary.Outputs.Add(new OutputFileRecord(mhRes.ScalpStrandsPath, "groom"));
            if (mhRes.BrowsStrandsPath is not null)
                summary.Outputs.Add(new OutputFileRecord(mhRes.BrowsStrandsPath, "groom"));
            if (mhRes.FaceAnimPath is not null)
                summary.Outputs.Add(new OutputFileRecord(mhRes.FaceAnimPath, "faceanim"));
            if (mhRes.RawDnaCopyPath is not null)
                summary.Outputs.Add(new OutputFileRecord(mhRes.RawDnaCopyPath, "dna"));
            emittedAssetMap[dna.Name] = Path.GetRelativePath(stageAssetsDir, mhRes.HumanoidProjectPath).Replace('\\', '/');
        }

        long mapStep = 0;
        foreach (string mapFile in umaps)
        {
            if (isCancelled()) return;
            mapStep++;
            string rel = Path.GetRelativePath(rootDir, mapFile).Replace('\\', '/');
            emitProgress("scenes", Path.GetFileNameWithoutExtension(mapFile), mapStep, umaps.Count);
            var report = reader.ConvertLevel(mapFile, rel, stageAssetsDir, summary, emittedAssetMap);
            summary.Scenes.Add(report);
        }
    }

    private static void EmitInventoryJson(InventoryResult inv, Action<string> writeStdoutLine)
    {
        var payload = new Dictionary<string, object>
        {
            ["sourceMode"] = inv.SourceMode,
            ["scenes"] = inv.Scenes.Select(s => new Dictionary<string, object>
            {
                ["name"] = s.Name,
                ["path"] = s.Path,
                ["kind"] = s.Kind
            }).ToList(),
            ["assets"] = inv.Assets.Select(a => new Dictionary<string, object>
            {
                ["name"] = a.Name,
                ["path"] = a.Path,
                ["category"] = a.Category,
                ["isProcedural"] = a.IsProcedural
            }).ToList(),
            ["assetCounts"] = inv.AssetCounts
        };
        writeStdoutLine(JsonSerializer.Serialize(payload));
    }

    private static void EmitSummaryJson(ConversionSummary summary, bool jsonMode, Action<string> writeStdoutLine)
    {
        var payload = new Dictionary<string, object>
        {
            ["phase"] = "summary",
            ["ok"] = summary.Ok,
            ["sourceMode"] = summary.SourceMode,
            ["outputs"] = summary.Outputs.Select(o => new Dictionary<string, object>
            {
                ["path"] = o.Path,
                ["kind"] = o.Kind
            }).ToList(),
            ["scenes"] = summary.Scenes.Select(s => new Dictionary<string, object>
            {
                ["scene"] = s.Scene,
                ["output"] = s.Output,
                ["entities"] = s.Entities,
                ["resolvedMeshes"] = s.ResolvedMeshes,
                ["unresolvedMeshes"] = s.UnresolvedMeshes,
                ["seededMeshes"] = s.SeededMeshes,
                ["unbakedProceduralEntities"] = s.UnbakedProceduralEntities,
                ["dropped"] = s.Dropped.Select(d => new Dictionary<string, object>
                {
                    ["kind"] = d.Kind,
                    ["detail"] = d.Detail
                }).ToList()
            }).ToList(),
            ["materials"] = new Dictionary<string, object>
            {
                ["generated"] = summary.MaterialsGenerated,
                ["shaderGraphs"] = summary.ShaderGraphsGenerated,
                ["texEncoded"] = 0,
                ["texCopied"] = summary.TexturesCopied,
                ["texUnresolved"] = 0
            },
            ["models"] = new Dictionary<string, object>
            {
                ["seeded"] = summary.ModelsSeeded
            },
            ["procedural"] = new Dictionary<string, object>
            {
                ["graphs"] = summary.ProceduralGraphsGenerated,
                ["splines"] = summary.SplinesPreserved,
                ["terrains"] = summary.TerrainsPreserved
            },
            ["characters"] = new Dictionary<string, object>
            {
                ["skeletalMeshes"] = summary.SkeletalMeshesConverted,
                ["animations"] = summary.AnimationsConverted,
                ["morphTargets"] = summary.MorphTargetsPreserved,
                ["grooms"] = summary.GroomsConverted,
                ["humanoids"] = summary.HumanoidDocumentsGenerated
            },
            ["media"] = new Dictionary<string, object>
            {
                ["particleStacks"] = summary.ParticleStacksGenerated,
                ["timelines"] = summary.TimelinesGenerated,
                ["audioClips"] = summary.AudioClipsGenerated,
                ["metaSounds"] = summary.MetaSoundsSynthesized
            },
            ["diagnostics"] = summary.Diagnostics.Select(d => new Dictionary<string, object>
            {
                ["asset"] = d.Asset,
                ["kind"] = d.Kind,
                ["detail"] = d.Detail
            }).ToList()
        };

        if (jsonMode)
            writeStdoutLine(JsonSerializer.Serialize(payload));
        else
            writeStdoutLine(JsonSerializer.Serialize(payload, new JsonSerializerOptions { WriteIndented = true }));
    }
}
