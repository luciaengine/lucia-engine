using System.Numerics;
using CUE4Parse.Compression;
using CUE4Parse.Encryption.Aes;
using CUE4Parse.FileProvider;
using CUE4Parse.MappingsProvider;
using CUE4Parse.MappingsProvider.Usmap;
using CUE4Parse.UE4.Assets.Exports;
using CUE4Parse.UE4.Assets.Exports.Animation;
using CUE4Parse.UE4.Assets.Exports.HairStrands;
using CUE4Parse.UE4.Assets.Exports.LevelSequence;
using CUE4Parse.UE4.Assets.Exports.Material;
using CUE4Parse.UE4.Assets.Exports.MetaSound;
using CUE4Parse.UE4.Assets.Exports.Rig;
using CUE4Parse.UE4.Assets.Exports.SkeletalMesh;
using CUE4Parse.UE4.Assets.Exports.Sound;
using CUE4Parse.UE4.Assets.Exports.StaticMesh;
using CUE4Parse.UE4.Assets.Exports.Texture;
using CUE4Parse.UE4.Objects.Niagara;
using CUE4Parse.UE4.Objects.Core.Misc;
using CUE4Parse.UE4.Versions;
using GameEngine.UnrealConverter.Emitters;
using GameEngine.UnrealConverter.Math;

namespace GameEngine.UnrealConverter.Parsers;

/// <summary>
/// Cooked Unreal Engine (.pak / .utoc+.ucas IoStore / loose cooked .uasset+.uexp) reader
/// built on Apache-2.0 CUE4Parse (core ONLY — zero GPL, zero CUE4Parse-Conversion, zero
/// SixLabors.ImageSharp) + MIT SharpGLTF + MIT/Unlicense BCnEncoder.Net.
/// Proprietary Oodle libraries are never bundled; users may pass --oodle or GE_OODLE_LIB.
/// </summary>
public sealed class CookedPakReader : IDisposable
{
    private readonly DefaultFileProvider _provider;

    public CookedPakReader(string inputPath, ConversionOptions options)
    {
        string? oodlePath = options.OodleLibraryPath ?? Environment.GetEnvironmentVariable("GE_OODLE_LIB");
        if (!string.IsNullOrWhiteSpace(oodlePath) && File.Exists(oodlePath))
            OodleHelper.Initialize(oodlePath);

        string rootDir = Directory.Exists(inputPath)
            ? inputPath
            : (Path.GetDirectoryName(Path.GetFullPath(inputPath)) ?? ".");

        var gameVer = ParseEGame(options.UeVersion);
        _provider = new DefaultFileProvider(rootDir, SearchOption.AllDirectories,
            new VersionContainer(gameVer), StringComparer.OrdinalIgnoreCase);

        if (!string.IsNullOrWhiteSpace(options.UsmapPath) && File.Exists(options.UsmapPath))
            _provider.MappingsContainer = new FileUsmapTypeMappingsProvider(options.UsmapPath);

        _provider.Initialize();

        var aesKey = !string.IsNullOrWhiteSpace(options.AesKeyHex)
            ? new FAesKey(options.AesKeyHex)
            : new FAesKey("0x0000000000000000000000000000000000000000000000000000000000000000");
        _provider.SubmitKey(new FGuid(), aesKey);
        _provider.Mount();
    }

    public static EGame ParseEGame(string ver) => ver.Trim().ToUpperInvariant() switch
    {
        "UE4_25" or "4.25" => EGame.GAME_UE4_25,
        "UE4_26" or "4.26" => EGame.GAME_UE4_26,
        "UE4_27" or "4.27" => EGame.GAME_UE4_27,
        "UE5_0" or "5.0" => EGame.GAME_UE5_0,
        "UE5_1" or "5.1" => EGame.GAME_UE5_1,
        "UE5_2" or "5.2" => EGame.GAME_UE5_2,
        "UE5_3" or "5.3" => EGame.GAME_UE5_3,
        "UE5_4" or "5.4" => EGame.GAME_UE5_4,
        "UE5_5" or "5.5" => EGame.GAME_UE5_5,
        "UE5_6" or "5.6" => EGame.GAME_UE5_6,
        _ => EGame.GAME_UE5_4
    };

    public InventoryResult BuildInventory()
    {
        var inv = new InventoryResult { SourceMode = "cooked" };
        foreach (var kv in _provider.Files)
        {
            string p = kv.Key;
            if (p.EndsWith(".umap", StringComparison.OrdinalIgnoreCase))
            {
                inv.Scenes.Add(new InventorySceneItem(Path.GetFileNameWithoutExtension(p), p, "cooked_umap"));
            }
            else if (p.EndsWith(".dna", StringComparison.OrdinalIgnoreCase))
            {
                inv.Assets.Add(new InventoryAssetItem(Path.GetFileNameWithoutExtension(p), p, "humanoid", true));
                inv.AssetCounts["humanoid"] = inv.AssetCounts.GetValueOrDefault("humanoid") + 1;
            }
            else if (p.EndsWith(".uasset", StringComparison.OrdinalIgnoreCase))
            {
                string cat = GuessCategoryFromPath(p);
                inv.Assets.Add(new InventoryAssetItem(Path.GetFileNameWithoutExtension(p), p, cat, cat is "procedural_graph" or "humanoid"));
                inv.AssetCounts[cat] = inv.AssetCounts.GetValueOrDefault(cat) + 1;
            }
        }
        return inv;
    }

    public void ConvertAll(
        ConversionOptions options,
        string stageAssetsDir,
        ConversionSummary summary,
        Action<string, string, long, long> emitProgress,
        Func<bool> isCancelled)
    {
        var emittedAssetMap = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        var skeletonCache = new Dictionary<string, SkeletonBoneData[]>(StringComparer.OrdinalIgnoreCase);
        var collectedGrooms = new List<GroomStrandGroup>();
        var collectedFaceClips = new List<LuciaFaceClipDocument>();
        var collectedDnas = new List<(string RelKey, MetaHumanDnaData Dna)>();

        var assetFiles = _provider.Files.Keys
            .Where(k => k.EndsWith(".uasset", StringComparison.OrdinalIgnoreCase) ||
                        k.EndsWith(".dna", StringComparison.OrdinalIgnoreCase))
            .OrderBy(k => k, StringComparer.OrdinalIgnoreCase)
            .ToList();

        if (options.SelectedAssets.Count > 0)
        {
            var selected = new HashSet<string>(options.SelectedAssets, StringComparer.OrdinalIgnoreCase);
            assetFiles = assetFiles.Where(f => selected.Contains(f) || selected.Contains(Path.GetFileName(f))).ToList();
        }

        // Convert textures, skeletons, meshes, grooms, animations, materials, and collect DNA
        long step = 0;
        long total = assetFiles.Count;
        foreach (string pkgPath in assetFiles)
        {
            if (isCancelled()) return;
            step++;
            emitProgress("assets", Path.GetFileNameWithoutExtension(pkgPath), step, total);

            try
            {
                string relKey = StripExtension(pkgPath);
                if (pkgPath.EndsWith(".dna", StringComparison.OrdinalIgnoreCase))
                {
                    if (_provider.TrySaveAsset(pkgPath, out byte[]? dnaBytes) && dnaBytes is { Length: > 32 })
                    {
                        var dna = MetaHumanDnaReader.ReadBinary(dnaBytes, Path.GetFileNameWithoutExtension(pkgPath));
                        if (dna is not null)
                            collectedDnas.Add((relKey, dna));
                    }
                    continue;
                }

                var pkg = _provider.LoadPackage(pkgPath);
                foreach (var obj in pkg.GetExports())
                {
                    if (obj is UTexture2D tex)
                        ExportCookedTexture(tex, relKey, stageAssetsDir, summary, emittedAssetMap);
                    else if (obj is USkeleton skel)
                    {
                        var bones = SkeletalAnimParser.ExtractCookedSkeleton(skel.ReferenceSkeleton);
                        if (bones.Length > 0)
                            skeletonCache[skel.Name] = bones;
                    }
                    else if (obj is UStaticMesh sm)
                        ExportCookedStaticMesh(sm, relKey, stageAssetsDir, summary, emittedAssetMap);
                    else if (obj is USkeletalMesh skm)
                        ExportCookedSkeletalMesh(skm, relKey, stageAssetsDir, summary, emittedAssetMap, skeletonCache, collectedGrooms, collectedFaceClips);
                    else if (obj is UAnimSequence anim)
                        ExportCookedAnimSequence(anim, relKey, stageAssetsDir, summary, emittedAssetMap, skeletonCache, collectedFaceClips);
                    else if (obj is UGroomAsset groom)
                        ExportCookedGroom(groom, relKey, stageAssetsDir, summary, emittedAssetMap, collectedGrooms);
                    else if (obj is UDNAAsset dnaAsset)
                    {
                        var dna = MetaHumanDnaReader.FromCue4ParseDnaAsset(dnaAsset, Path.GetFileNameWithoutExtension(pkgPath));
                        if (dna is not null)
                            collectedDnas.Add((relKey, dna));
                    }
                    else if (obj is UNiagaraSystem niagara)
                        ExportCookedNiagara(niagara, relKey, stageAssetsDir, summary, emittedAssetMap);
                    else if (obj is ULevelSequence levelSeq)
                        ExportCookedLevelSequence(levelSeq, relKey, stageAssetsDir, summary, emittedAssetMap);
                    else if (obj is UMetaSoundSource metaSound)
                        ExportCookedMetaSound(metaSound, relKey, stageAssetsDir, summary, emittedAssetMap);
                    else if (obj is USoundWave soundWave)
                        ExportCookedSoundWave(soundWave, relKey, stageAssetsDir, summary, emittedAssetMap);
                    else if (obj is UMaterialInterface mat)
                        ExportCookedMaterial(mat, relKey, stageAssetsDir, summary, emittedAssetMap);
                    else if (obj.ExportType == "GeometryCache" ||
                             obj.ExportType.Contains("GeometryCacheTrack", StringComparison.OrdinalIgnoreCase))
                        ReportCookedGeometryCache(obj, summary);
                }
            }
            catch
            {
                // Keep converting remaining entries if one cooked package needs a missing .usmap
            }
        }

        // Emit collected MetaHuman DNA documents with paired grooms and face animation clips
        foreach (var (relKey, dna) in collectedDnas)
        {
            if (isCancelled()) return;
            string outDir = Path.Combine(stageAssetsDir, "Humanoids_Unreal", Path.GetDirectoryName(relKey) ?? "");
            var mhRes = LuciaHumanoidEmitter.EmitFromDna(
                dna,
                outDir,
                Path.GetFileName(relKey),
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

        // Convert selected .umap levels
        var mapFiles = _provider.Files.Keys
            .Where(k => k.EndsWith(".umap", StringComparison.OrdinalIgnoreCase))
            .OrderBy(k => k, StringComparer.OrdinalIgnoreCase)
            .ToList();

        if (options.SelectedScenes.Count > 0)
        {
            var selected = new HashSet<string>(options.SelectedScenes, StringComparer.OrdinalIgnoreCase);
            mapFiles = mapFiles.Where(f => selected.Contains(f) || selected.Contains(Path.GetFileNameWithoutExtension(f))).ToList();
        }

        long mapStep = 0;
        foreach (string mapPath in mapFiles)
        {
            if (isCancelled()) return;
            mapStep++;
            emitProgress("scenes", Path.GetFileNameWithoutExtension(mapPath), mapStep, mapFiles.Count);
            var report = ConvertCookedLevel(mapPath, stageAssetsDir, summary, emittedAssetMap);
            summary.Scenes.Add(report);
        }
    }

    private static void ExportCookedTexture(
        UTexture2D tex,
        string relKey,
        string stageAssetsDir,
        ConversionSummary summary,
        Dictionary<string, string> emittedAssetMap)
    {
        var mip = tex.GetFirstMip();
        if (mip?.BulkData?.Data is not { Length: > 0 } data)
            return;

        bool isNormal = tex.IsNormalMap ||
                        tex.Name.EndsWith("_N", StringComparison.OrdinalIgnoreCase) ||
                        tex.Name.Contains("Normal", StringComparison.OrdinalIgnoreCase);

        var decoded = TextureDecoder.DecodePixels(tex.Format.ToString(), mip.SizeX, mip.SizeY, data, isNormal);
        if (decoded is null)
            return;

        string relBase = $"Textures_Unreal/{relKey}";
        string absBase = Path.Combine(stageAssetsDir, relBase);
        string written = TextureDecoder.WriteDecodedTexture(absBase, decoded);
        summary.Outputs.Add(new OutputFileRecord(written, "texture"));
        summary.TexturesCopied++;
        emittedAssetMap[tex.Name] = relBase + Path.GetExtension(written);
    }

    private static void ExportCookedStaticMesh(
        UStaticMesh sm,
        string relKey,
        string stageAssetsDir,
        ConversionSummary summary,
        Dictionary<string, string> emittedAssetMap)
    {
        if (sm.RenderData?.LODs is not { Length: > 0 })
            return;

        var lod = sm.RenderData.LODs[0];
        var posVerts = lod.PositionVertexBuffer?.Verts;
        var uvItems = lod.VertexBuffer?.UV;
        var indexBuf = lod.IndexBuffer;
        if (posVerts is null || posVerts.Length == 0 || indexBuf is null || indexBuf.Length < 3)
            return;

        var pos = new Vector3[posVerts.Length];
        var nrm = new Vector3[posVerts.Length];
        var tan = new Vector4[posVerts.Length];
        var uv = new Vector2[posVerts.Length];

        for (int i = 0; i < posVerts.Length; i++)
        {
            var vp = posVerts[i];
            pos[i] = UnrealTransform.PositionToGltf(vp.X, vp.Y, vp.Z);
            if (uvItems is not null && i < uvItems.Length)
            {
                var item = uvItems[i];
                if (item.Normal is { Length: > 2 })
                {
                    var nz = item.Normal[2];
                    nrm[i] = UnrealTransform.NormalToGltf(nz.X, nz.Y, nz.Z);
                    var tx = item.Normal[0];
                    tan[i] = UnrealTransform.TangentToGltf(tx.X, tx.Y, tx.Z, nz.W);
                }
                else
                {
                    nrm[i] = Vector3.UnitY;
                    tan[i] = new Vector4(1f, 0f, 0f, 1f);
                }
                if (item.UV is { Length: > 0 })
                    uv[i] = new Vector2(item.UV[0].U, item.UV[0].V);
            }
            else
            {
                nrm[i] = Vector3.UnitY;
                tan[i] = new Vector4(1f, 0f, 0f, 1f);
            }
        }

        var sections = new List<MeshSectionData>();
        if (lod.Sections is { Length: > 0 })
        {
            foreach (var sec in lod.Sections)
            {
                int start = sec.FirstIndex;
                int triCount = sec.NumTriangles;
                var secIdx = new List<int>(triCount * 3);
                for (int t = 0; t < triCount; t++)
                {
                    int b = start + t * 3;
                    if (b + 2 >= indexBuf.Length) break;
                    // Preserve (i0, i1, i2): PositionToGltf (det = -1) turns UE LH CW into glTF RH CCW
                    secIdx.Add(indexBuf[b]);
                    secIdx.Add(indexBuf[b + 1]);
                    secIdx.Add(indexBuf[b + 2]);
                }
                string matName = sm.StaticMaterials is not null && sec.MaterialIndex >= 0 && sec.MaterialIndex < sm.StaticMaterials.Length
                    ? (sm.StaticMaterials[sec.MaterialIndex].MaterialSlotName?.Text ?? $"Slot_{sec.MaterialIndex}")
                    : $"Slot_{sec.MaterialIndex}";
                if (secIdx.Count >= 3)
                    sections.Add(new MeshSectionData(matName, secIdx.ToArray()));
            }
        }
        else
        {
            var allIdx = new int[indexBuf.Length];
            for (int t = 0; t + 2 < indexBuf.Length; t += 3)
            {
                allIdx[t] = indexBuf[t];
                allIdx[t + 1] = indexBuf[t + 1];
                allIdx[t + 2] = indexBuf[t + 2];
            }
            sections.Add(new MeshSectionData("Default", allIdx));
        }

        if (sections.Count == 0)
            return;

        string relOut = $"Models_Unreal/{relKey}.glb";
        string absOut = Path.Combine(stageAssetsDir, relOut);
        GltfEmitter.WriteStaticMeshGlb(absOut, new StaticMeshGeometry(sm.Name, pos, nrm, uv, sections.ToArray(), tan));
        summary.Outputs.Add(new OutputFileRecord(absOut, "model"));
        summary.ModelsSeeded++;
        emittedAssetMap[sm.Name] = relOut;
    }

    private static void ExportCookedSkeletalMesh(
        USkeletalMesh skm,
        string relKey,
        string stageAssetsDir,
        ConversionSummary summary,
        Dictionary<string, string> emittedAssetMap,
        Dictionary<string, SkeletonBoneData[]> skeletonCache,
        List<GroomStrandGroup> collectedGrooms,
        List<LuciaFaceClipDocument> collectedFaceClips)
    {
        var doc = SkeletalAnimParser.ExtractCookedSkeletalMesh(skm, skm.Name);
        if (doc is null)
            return;

        if (doc.Bones.Length > 0)
            skeletonCache[skm.Name] = doc.Bones;

        string relOut = $"Models_Unreal/{relKey}.glb";
        string absOut = Path.Combine(stageAssetsDir, relOut);
        GltfEmitter.WriteSkeletalMeshGlb(absOut, doc);
        summary.Outputs.Add(new OutputFileRecord(absOut, "skeletal_mesh"));
        summary.ModelsSeeded++;
        summary.SkeletalMeshesConverted++;
        int morphCount = doc.Parts.Sum(p => p.MorphTargets?.Length ?? 0);
        summary.MorphTargetsPreserved += morphCount;
        emittedAssetMap[skm.Name] = relOut;

        string rigAbs = Path.ChangeExtension(absOut, ".humanoidrig");
        if (LuciaAnimationEmitter.TryWriteHumanoidRig(rigAbs, doc.Bones))
            summary.Outputs.Add(new OutputFileRecord(rigAbs, "humanoidrig"));

        if (LuciaHumanoidEmitter.LooksLikeMetaHumanSkeleton(skm.Name, doc.Bones, morphCount))
        {
            string mhDir = Path.Combine(stageAssetsDir, "Humanoids_Unreal", Path.GetDirectoryName(relKey) ?? "");
            var mhRes = LuciaHumanoidEmitter.EmitFromSkeletalMesh(
                doc, mhDir,
                collectedGrooms.Count > 0 ? collectedGrooms : null,
                collectedFaceClips.Count > 0 ? collectedFaceClips : null);
            summary.Outputs.Add(new OutputFileRecord(mhRes.HumanoidProjectPath, "humanoid"));
            summary.HumanoidDocumentsGenerated++;
        }
    }

    private static void ExportCookedAnimSequence(
        UAnimSequence anim,
        string relKey,
        string stageAssetsDir,
        ConversionSummary summary,
        Dictionary<string, string> emittedAssetMap,
        Dictionary<string, SkeletonBoneData[]> skeletonCache,
        List<LuciaFaceClipDocument> collectedFaceClips)
    {
        SkeletonBoneData[]? skel = null;
        if (anim.Skeleton is not null && !anim.Skeleton.IsNull)
        {
            if (!skeletonCache.TryGetValue(anim.Skeleton.Name, out skel))
            {
                try
                {
                    if (anim.Skeleton.Load() is USkeleton loadedSkel)
                    {
                        skel = SkeletalAnimParser.ExtractCookedSkeleton(loadedSkel.ReferenceSkeleton);
                        if (skel.Length > 0) skeletonCache[loadedSkel.Name] = skel;
                    }
                }
                catch { }
            }
        }
        skel ??= skeletonCache.Values.FirstOrDefault();

        var (clip, faceClip) = SkeletalAnimParser.ExtractCookedAnimSequence(anim, skel, anim.Name);
        if (clip is not null)
        {
            string relOut = $"Animations_Unreal/{relKey}.anim";
            string absOut = Path.Combine(stageAssetsDir, relOut);
            LuciaAnimationEmitter.WriteAnimClip(absOut, clip);
            summary.Outputs.Add(new OutputFileRecord(absOut, "animation"));
            summary.AnimationsConverted++;
            emittedAssetMap[anim.Name] = relOut;
        }
        if (faceClip is not null)
        {
            collectedFaceClips.Add(faceClip);
            string faceRel = $"Animations_Unreal/{relKey}.faceanim.json";
            string faceAbs = Path.Combine(stageAssetsDir, faceRel);
            LuciaAnimationEmitter.WriteFaceAnimLibrary(faceAbs, [faceClip]);
            summary.Outputs.Add(new OutputFileRecord(faceAbs, "faceanim"));
        }
    }

    private static void ExportCookedGroom(
        UGroomAsset groom,
        string relKey,
        string stageAssetsDir,
        ConversionSummary summary,
        Dictionary<string, string> emittedAssetMap,
        List<GroomStrandGroup> collectedGrooms)
    {
        var groups = GroomParser.ExtractCookedGroom(groom, groom.Name);
        for (int i = 0; i < groups.Count; i++)
        {
            var g = groups[i];
            collectedGrooms.Add(g);
            string suffix = groups.Count == 1 ? "" : $"_Group{i}";
            string relBase = $"Grooms_Unreal/{relKey}{suffix}";
            string absBase = Path.Combine(stageAssetsDir, relBase);
            var (strandsPath, metaPath, _, _) = LuciaGroomEmitter.WriteGroom(absBase, g);
            summary.Outputs.Add(new OutputFileRecord(strandsPath, "groom"));
            summary.Outputs.Add(new OutputFileRecord(metaPath, "groom_meta"));
            summary.GroomsConverted++;
            emittedAssetMap[g.Name] = Path.GetRelativePath(stageAssetsDir, strandsPath).Replace('\\', '/');
        }
    }

    private static void ExportCookedNiagara(
        UNiagaraSystem niagara,
        string relKey,
        string stageAssetsDir,
        ConversionSummary summary,
        Dictionary<string, string> emittedAssetMap)
    {
        var doc = NiagaraParser.ExtractCookedNiagara(niagara, niagara.Name);
        string relBase = $"Particles_Unreal/{relKey}";
        string absBase = Path.Combine(stageAssetsDir, relBase);
        var (stackPath, metaPath) = LuciaParticleStackEmitter.WriteParticleStack(absBase, doc);
        summary.Outputs.Add(new OutputFileRecord(stackPath, "particlestack"));
        summary.Outputs.Add(new OutputFileRecord(metaPath, "particlestack_meta"));
        summary.ParticleStacksGenerated++;
        foreach (string diag in doc.Diagnostics)
            summary.Diagnostics.Add((niagara.Name, "Niagara", diag));
        emittedAssetMap[niagara.Name] = relBase + ".particlestack";
    }

    private static void ExportCookedLevelSequence(
        ULevelSequence seq,
        string relKey,
        string stageAssetsDir,
        ConversionSummary summary,
        Dictionary<string, string> emittedAssetMap)
    {
        var doc = SequencerParser.ExtractCookedLevelSequence(seq, seq.Name, emittedAssetMap);
        string relOut = $"Timelines_Unreal/{relKey}.timeline";
        string absOut = Path.Combine(stageAssetsDir, relOut);
        LuciaTimelineEmitter.WriteTimeline(absOut, doc);
        summary.Outputs.Add(new OutputFileRecord(absOut, "timeline"));
        summary.TimelinesGenerated++;
        emittedAssetMap[seq.Name] = relOut;
    }

    private static void ExportCookedSoundWave(
        USoundWave sw,
        string relKey,
        string stageAssetsDir,
        ConversionSummary summary,
        Dictionary<string, string> emittedAssetMap)
    {
        var decoded = AudioParser.ExtractCookedSoundWave(sw);
        if (decoded is null) return;
        if (decoded.Diagnostic is not null)
            summary.Diagnostics.Add((sw.Name, "Audio", decoded.Diagnostic));
        if (decoded.FileBytes.Length == 0) return;

        string relOut = $"Audio_Unreal/{relKey}{decoded.Extension}";
        string absOut = Path.Combine(stageAssetsDir, relOut);
        Directory.CreateDirectory(Path.GetDirectoryName(absOut) ?? ".");
        File.WriteAllBytes(absOut, decoded.FileBytes);
        summary.Outputs.Add(new OutputFileRecord(absOut, "audio"));
        summary.AudioClipsGenerated++;
        emittedAssetMap[sw.Name] = relOut;
    }

    private static void ExportCookedMetaSound(
        UMetaSoundSource ms,
        string relKey,
        string stageAssetsDir,
        ConversionSummary summary,
        Dictionary<string, string> emittedAssetMap)
    {
        var graph = AudioParser.ExtractCookedMetaSound(ms, ms.Name);
        if (graph is null) return;

        string relBase = $"Audio_Unreal/{relKey}";
        string absBase = Path.Combine(stageAssetsDir, relBase);
        var (wavPath, graphPath) = LuciaAudioEmitter.EmitMetaSound(absBase, graph);
        summary.Outputs.Add(new OutputFileRecord(wavPath, "audio"));
        summary.Outputs.Add(new OutputFileRecord(graphPath, "metasound"));
        summary.AudioClipsGenerated++;
        summary.MetaSoundsSynthesized++;
        foreach (string diag in graph.Diagnostics)
            summary.Diagnostics.Add((ms.Name, "MetaSound", diag));
        emittedAssetMap[ms.Name] = relBase + ".wav";
    }

    private static void ExportCookedMaterial(
        UMaterialInterface mat,
        string relKey,
        string stageAssetsDir,
        ConversionSummary summary,
        Dictionary<string, string> emittedAssetMap)
    {
        var desc = new LuciaMaterialDescriptor { Name = mat.Name };
        if (mat is UMaterialInstanceConstant mic)
        {
            if (mic.ScalarParameterValues is not null)
            {
                foreach (var sp in mic.ScalarParameterValues)
                {
                    string n = sp.Name;
                    if (n.Contains("Rough", StringComparison.OrdinalIgnoreCase)) desc.Roughness = sp.ParameterValue;
                    else if (n.Contains("Metal", StringComparison.OrdinalIgnoreCase)) desc.Metallic = sp.ParameterValue;
                    else if (n.Contains("Opacity", StringComparison.OrdinalIgnoreCase)) desc.Opacity = sp.ParameterValue;
                }
            }
            if (mic.VectorParameterValues is not null)
            {
                foreach (var vp in mic.VectorParameterValues)
                {
                    if (vp.ParameterValue is null) continue;
                    string n = vp.Name;
                    var c = vp.ParameterValue.Value;
                    if (n.Contains("BaseColor", StringComparison.OrdinalIgnoreCase) ||
                        n.Contains("Albedo", StringComparison.OrdinalIgnoreCase))
                        desc.BaseColor = [c.R, c.G, c.B, c.A];
                    else if (n.Contains("Emissive", StringComparison.OrdinalIgnoreCase))
                    {
                        desc.Emissive = [c.R, c.G, c.B];
                        desc.EmissionLuminance = 203f;
                    }
                }
            }
            if (mic.TextureParameterValues is not null)
            {
                foreach (var tp in mic.TextureParameterValues)
                {
                    string? texName = tp.ParameterValue?.Name;
                    if (string.IsNullOrEmpty(texName)) continue;
                    string texPath = emittedAssetMap.TryGetValue(texName, out var p) ? p : $"Textures_Unreal/{texName}.png";
                    string lower = tp.Name.ToLowerInvariant();
                    string slot = (lower.Contains("normal") || lower.EndsWith("_n") || lower.EndsWith("- n")) ? "normalMap"
                        : lower.Contains("emissive") ? "emissiveMap"
                        : (lower.Contains("orm") || lower.Contains("ord") || lower.Contains("orh") ||
                           lower.Contains("rough") || lower.Contains("metal")) ? "metallicRoughnessMap"
                        : lower.Contains("ao") ? "aoMap"
                        : "albedoMap";
                    desc.Textures[slot] = texPath;
                }
            }
        }

        string relOut = $"Materials_Unreal/{relKey}.material";
        string absOut = Path.Combine(stageAssetsDir, relOut);
        LuciaMaterialEmitter.WriteMaterial(absOut, desc);
        summary.Outputs.Add(new OutputFileRecord(absOut, "material"));
        summary.MaterialsGenerated++;
        emittedAssetMap[mat.Name] = relOut;
    }

    private SceneConversionReport ConvertCookedLevel(
        string mapPath,
        string stageAssetsDir,
        ConversionSummary summary,
        Dictionary<string, string> emittedAssetMap)
    {
        string sceneName = Path.GetFileNameWithoutExtension(mapPath);
        var sceneDoc = new LuciaSceneDocument { SceneName = sceneName };
        var report = new SceneConversionReport { Scene = sceneName };

        try
        {
            var pkg = _provider.LoadPackage(mapPath);
            int counter = 0;
            foreach (var exp in pkg.GetExports())
            {
                string cls = exp.ExportType;
                if (cls.Contains("StaticMeshComponent", StringComparison.OrdinalIgnoreCase) ||
                    cls.Contains("SkeletalMeshComponent", StringComparison.OrdinalIgnoreCase))
                {
                    var e = new LuciaSceneEntity
                    {
                        Id = $"ue_c_{++counter:D4}",
                        Name = exp.Name
                    };
                    if (exp.TryGetValue<CUE4Parse.UE4.Objects.Core.Math.FVector>(out var loc, "RelativeLocation"))
                        e.Position = UnrealTransform.PositionToLucia(loc.X, loc.Y, loc.Z);
                    if (exp.TryGetValue<CUE4Parse.UE4.Objects.Core.Math.FRotator>(out var rot, "RelativeRotation"))
                        e.Rotation = UnrealTransform.RotatorToLucia(rot.Pitch, rot.Yaw, rot.Roll);
                    if (exp.TryGetValue<CUE4Parse.UE4.Objects.Core.Math.FVector>(out var scl, "RelativeScale3D"))
                        e.Scale = UnrealTransform.ScaleToLucia(scl.X, scl.Y, scl.Z);

                    CUE4Parse.UE4.Objects.UObject.FPackageIndex? meshIdx = null;
                    if (!exp.TryGetValue(out meshIdx, "StaticMesh") || meshIdx is null || meshIdx.IsNull)
                        exp.TryGetValue(out meshIdx, "SkeletalMesh");
                    if ((meshIdx is null || meshIdx.IsNull) && exp.TryGetValue(out CUE4Parse.UE4.Objects.UObject.FPackageIndex? skAsset, "SkinnedAsset"))
                        meshIdx = skAsset;

                    if (meshIdx is not null && !meshIdx.IsNull)
                    {
                        string smName = meshIdx.Name;
                        e.MeshAssetPath = emittedAssetMap.TryGetValue(smName, out var rel)
                            ? rel
                            : $"Models_Unreal/{smName}.glb";
                        if (emittedAssetMap.ContainsKey(smName))
                        {
                            report.ResolvedMeshes++;
                            report.SeededMeshes++;
                        }
                        else
                        {
                            report.UnresolvedMeshes++;
                        }
                        sceneDoc.Entities.Add(e);
                    }
                }
            }
        }
        catch (Exception ex)
        {
            report.Dropped.Add(("CookedLevelParse", ex.Message));
        }

        string outAbs = Path.Combine(stageAssetsDir, $"{sceneName}_unreal.scene");
        LuciaSceneEmitter.WriteScene(outAbs, sceneDoc);
        report.Output = outAbs;
        report.Entities = sceneDoc.Entities.Count;
        summary.Outputs.Add(new OutputFileRecord(outAbs, "scene"));
        return report;
    }

    private static void ReportCookedGeometryCache(UObject obj, ConversionSummary summary)
    {
        string codecName = "unknown";
        if (obj.TryGetValue(out CUE4Parse.UE4.Objects.UObject.FPackageIndex? codecIdx, "Codec") &&
            codecIdx is not null && !codecIdx.IsNull && !string.IsNullOrWhiteSpace(codecIdx.Name))
        {
            codecName = codecIdx.Name;
        }
        if (VertexAnimParser.IsUnsupportedCodecName(codecName))
        {
            summary.Diagnostics.Add((obj.Name, "unsupported_vertex_anim_codec",
                $"Cooked GeometryCache '{obj.Name}' uses unsupported compressed codec '{codecName}'; only uncompressed raw vertex frames are decodable."));
        }
        else
        {
            summary.Diagnostics.Add((obj.Name, "geometry_cache_empty_or_unsupported",
                $"Cooked GeometryCache '{obj.Name}' (codec '{codecName}') contains no decodable raw uncompressed vertex frames."));
        }
    }

    private static string GuessCategoryFromPath(string path)
    {
        string file = Path.GetFileNameWithoutExtension(path);
        if (file.StartsWith("SM_", StringComparison.OrdinalIgnoreCase)) return "model";
        if (file.StartsWith("GC_", StringComparison.OrdinalIgnoreCase) || file.Contains("GeometryCache", StringComparison.OrdinalIgnoreCase)) return "geometry_cache";
        if (file.StartsWith("SK_", StringComparison.OrdinalIgnoreCase) || file.StartsWith("SKM_", StringComparison.OrdinalIgnoreCase)) return "skeletal_mesh";
        if (file.StartsWith("AS_", StringComparison.OrdinalIgnoreCase) || file.StartsWith("A_", StringComparison.OrdinalIgnoreCase) || file.StartsWith("Anim_", StringComparison.OrdinalIgnoreCase)) return "animation";
        if (file.StartsWith("Groom_", StringComparison.OrdinalIgnoreCase) || file.StartsWith("Hair_", StringComparison.OrdinalIgnoreCase) || file.Contains("Eyebrows", StringComparison.OrdinalIgnoreCase)) return "groom";
        if (file.StartsWith("MH_", StringComparison.OrdinalIgnoreCase) || file.Contains("MetaHuman", StringComparison.OrdinalIgnoreCase) || file.StartsWith("DNA_", StringComparison.OrdinalIgnoreCase)) return "humanoid";
        if (file.StartsWith("T_", StringComparison.OrdinalIgnoreCase)) return "texture";
        if (file.StartsWith("MI_", StringComparison.OrdinalIgnoreCase)) return "material";
        if (file.StartsWith("M_", StringComparison.OrdinalIgnoreCase)) return "material_graph";
        if (file.StartsWith("PCG_", StringComparison.OrdinalIgnoreCase)) return "procedural_graph";
        if (file.StartsWith("NS_", StringComparison.OrdinalIgnoreCase) || file.StartsWith("NE_", StringComparison.OrdinalIgnoreCase) || file.Contains("Niagara", StringComparison.OrdinalIgnoreCase)) return "particlestack";
        if (file.StartsWith("LS_", StringComparison.OrdinalIgnoreCase) || file.Contains("Sequence", StringComparison.OrdinalIgnoreCase)) return "timeline";
        if (file.StartsWith("MS_", StringComparison.OrdinalIgnoreCase) || file.Contains("MetaSound", StringComparison.OrdinalIgnoreCase)) return "metasound";
        if (file.StartsWith("SW_", StringComparison.OrdinalIgnoreCase) || file.StartsWith("S_", StringComparison.OrdinalIgnoreCase) || file.StartsWith("SFX_", StringComparison.OrdinalIgnoreCase)) return "audio";
        return "other";
    }

    private static string StripExtension(string p)
    {
        p = p.Replace('\\', '/').TrimStart('/');
        int dot = p.LastIndexOf('.');
        return dot > 0 ? p[..dot] : p;
    }

    public void Dispose() => _provider.Dispose();
}
