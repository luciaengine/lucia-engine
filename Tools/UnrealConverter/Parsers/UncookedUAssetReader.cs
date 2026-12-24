using System.Numerics;
using GameEngine.UnrealConverter.Emitters;
using GameEngine.UnrealConverter.Math;
using UAssetAPI;
using UAssetAPI.ExportTypes;
using UAssetAPI.PropertyTypes.Objects;
using UAssetAPI.PropertyTypes.Structs;
using UAssetAPI.UnrealTypes;
using UAssetAPI.Unversioned;

namespace GameEngine.UnrealConverter.Parsers;

/// <summary>
/// Uncooked Unreal Engine (.uasset / .umap) reader built on MIT UAssetAPI 1.1.0 plus
/// clean-room bulk decoders. Translates uncooked assets directly into unbaked Lucia
/// assets:
///   - StaticMesh -> Models_Unreal/*.glb
///   - Texture2D  -> Textures_Unreal/*.png (.hdr)
///   - Material (with expressions) -> live @sg-graph Shaders_Unreal/*.glsl + Materials_Unreal/*.material
///   - MaterialInstanceConstant -> Materials_Unreal/*.material
///   - PCGGraph / GeometryScript / ConstructionScript -> live procedural_geometry Procedural_Unreal/*.graph
///   - UWorld (.umap) -> Lucia .scene with unbaked Spline, SplinePlacement, Terrain, ProceduralGraph,
///     MeshRenderer, Light, Camera, SkyEnvironment
/// </summary>
public sealed class UncookedUAssetReader
{
    private readonly EngineVersion _engineVersion;
    private readonly Usmap? _mappings;
    private readonly Dictionary<string, LuciaMaterialDescriptor> _emittedMaterials = new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<string, (int GridW, int GridH)> _udimTextureGrids = new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<string, string> _packedHeightMaps = new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<string, string> _meshPrimaryMaterial = new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<string, string[]> _meshSectionMaterials = new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<string, int> _meshSubmeshCount = new(StringComparer.OrdinalIgnoreCase);
    private readonly HashSet<string> _meshesWithEmbeddedMaterials = new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<string, List<float>> _materialMeshHeights = new(StringComparer.OrdinalIgnoreCase);
    private readonly List<LandscapeGrassVariety> _landscapeGrassVarieties = [];
    private readonly Dictionary<string, VatMaterialMetadata> _vatMaterials = new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<string, (int Width, int Height, float[] RgbaFloat)> _vatSignedFloatTextures = new(StringComparer.OrdinalIgnoreCase);
    private long _vatSignedFloatBytes;
    private const long MaxVatSignedFloatCacheBytes = 64L * 1024 * 1024;

    public sealed record LandscapeGrassVariety(
        string GrassTypeName,
        string MeshName,
        float Density,
        float ScaleMin,
        float ScaleMax,
        float EndCullDistanceMeters,
        bool RandomRotation,
        bool AlignToSurface);

    public UncookedUAssetReader(string ueVersion, string? usmapPath)
    {
        _engineVersion = ParseEngineVersion(ueVersion);
        if (!string.IsNullOrWhiteSpace(usmapPath) && File.Exists(usmapPath))
            _mappings = new Usmap(usmapPath);
    }

    public static EngineVersion ParseEngineVersion(string ver) => ver.Trim().ToUpperInvariant() switch
    {
        "UE4_25" or "4.25" => EngineVersion.VER_UE4_25,
        "UE4_26" or "4.26" => EngineVersion.VER_UE4_26,
        "UE4_27" or "4.27" => EngineVersion.VER_UE4_27,
        "UE5_0" or "5.0" => EngineVersion.VER_UE5_0,
        "UE5_1" or "5.1" => EngineVersion.VER_UE5_1,
        "UE5_2" or "5.2" => EngineVersion.VER_UE5_2,
        "UE5_3" or "5.3" => EngineVersion.VER_UE5_3,
        "UE5_4" or "5.4" => EngineVersion.VER_UE5_4,
        "UE5_5" or "5.5" => EngineVersion.VER_UE5_5,
        "UE5_6" or "5.6" => EngineVersion.VER_UE5_6,
        _ => EngineVersion.VER_UE5_4
    };

    public UAsset LoadAsset(string filePath)
    {
        // Try user-specified or default version first, then probe common UE5/UE4 versions
        // if the header carries a different file version.
        EngineVersion[] candidates =
        [
            _engineVersion,
            EngineVersion.VER_UE5_5,
            EngineVersion.VER_UE5_4,
            EngineVersion.VER_UE5_3,
            EngineVersion.VER_UE5_1,
            EngineVersion.VER_UE5_0,
            EngineVersion.VER_UE4_27
        ];

        Exception? lastError = null;
        foreach (var ver in candidates.Distinct())
        {
            try
            {
                return new UAsset(filePath, ver, _mappings);
            }
            catch (IOException)
            {
                // Fallback for assets currently held open by a live Unreal Editor session:
                // read header + exports with FileShare.ReadWrite and restore FilePath for trailer reads.
                try
                {
                    using var fs = new FileStream(filePath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
                    var ms = new MemoryStream();
                    fs.CopyTo(ms);
                    ms.Position = 0;
                    var u = new UAsset(new AssetBinaryReader(ms), ver, _mappings) { FilePath = filePath };
                    return u;
                }
                catch (Exception ex2)
                {
                    lastError = ex2;
                }
            }
            catch (Exception ex)
            {
                lastError = ex;
            }
        }
        throw new InvalidDataException($"Could not parse '{filePath}' with UAssetAPI: {lastError?.Message}", lastError);
    }

    public string ClassifyPrimaryExport(UAsset asset)
    {
        foreach (var exp in asset.Exports)
        {
            string cls = GetExportClassName(asset, exp);
            if (cls is "World" or "Level") return "scene";
            if (cls is "PCGGraph" or "PCGGraphInterface") return "procedural_graph";
            if (cls is "StaticMesh") return "model";
            if (cls is "SkeletalMesh") return "skeletal_mesh";
            if (cls is "Skeleton") return "skeleton";
            if (cls is "AnimSequence" or "AnimSequenceBase" or "AnimStreamable") return "animation";
            if (cls is "GeometryCache" or "GeometryCacheTrack" or "GeometryCacheTrack_FlipbookAnimation" or
                "GeometryCacheTrack_TransformAnimation" or "GeometryCacheTrack_TransformGroupAnimation" or
                "GeometryCacheCodecRaw" or "GeometryCacheCodecV1") return "geometry_cache";
            if (cls is "GroomAsset") return "groom";
            if (cls is "DNAAsset") return "humanoid";
            if (cls is "NiagaraSystem" or "NiagaraEmitter") return "particlestack";
            if (cls is "LevelSequence" or "MovieScene") return "timeline";
            if (cls is "MetaSoundSource" or "MetaSoundPatch") return "metasound";
            if (cls is "SoundWave" or "SoundCue") return "audio";
            if (cls is "Texture2D") return "texture";
            if (cls is "Material") return "material_graph";
            if (cls is "MaterialInstanceConstant" or "MaterialInstance") return "material";
            if (cls is "LandscapeGrassType") return "landscape_grass";
            if (cls is "Blueprint" or "BlueprintGeneratedClass")
            {
                if (LooksLikeProceduralBlueprint(asset))
                    return "procedural_graph";
                return "blueprint";
            }
        }
        return "other";
    }

    public bool TryConvertAsset(
        string uassetPath,
        string relativeAssetKey,
        string stageAssetsDir,
        ConversionSummary summary,
        Dictionary<string, string> emittedAssetMap,
        List<GroomStrandGroup>? collectedGrooms = null,
        List<LuciaFaceClipDocument>? collectedFaceClips = null)
    {
        var asset = LoadAsset(uassetPath);
        string category = ClassifyPrimaryExport(asset);
        string safeRel = SanitizeRelativePath(relativeAssetKey);

        switch (category)
        {
            case "model":
                return ConvertStaticMesh(asset, safeRel, stageAssetsDir, summary, emittedAssetMap);
            case "skeletal_mesh":
                return ConvertSkeletalMesh(asset, safeRel, stageAssetsDir, summary, emittedAssetMap, collectedGrooms, collectedFaceClips);
            case "animation":
                return ConvertAnimSequence(asset, safeRel, stageAssetsDir, summary, emittedAssetMap, collectedFaceClips);
            case "geometry_cache":
                return ConvertGeometryCache(asset, safeRel, stageAssetsDir, summary, emittedAssetMap);
            case "groom":
                return ConvertGroomAsset(asset, safeRel, stageAssetsDir, summary, emittedAssetMap, collectedGrooms);
            case "humanoid":
                return ConvertDnaAsset(asset, safeRel, stageAssetsDir, summary, emittedAssetMap, collectedGrooms, collectedFaceClips);
            case "particlestack":
                return ConvertNiagaraAsset(asset, safeRel, stageAssetsDir, summary, emittedAssetMap);
            case "timeline":
                return ConvertLevelSequenceAsset(asset, safeRel, stageAssetsDir, summary, emittedAssetMap);
            case "audio":
                return ConvertSoundWaveAsset(asset, safeRel, stageAssetsDir, summary, emittedAssetMap);
            case "metasound":
                return ConvertMetaSoundAsset(asset, safeRel, stageAssetsDir, summary, emittedAssetMap);
            case "texture":
                return ConvertTexture2D(asset, safeRel, stageAssetsDir, summary, emittedAssetMap);
            case "material_graph":
                return ConvertMaterialGraph(asset, safeRel, stageAssetsDir, summary, emittedAssetMap);
            case "material":
                return ConvertMaterialInstance(asset, safeRel, stageAssetsDir, summary, emittedAssetMap);
            case "procedural_graph":
                return ConvertProceduralAsset(asset, safeRel, stageAssetsDir, summary, emittedAssetMap);
            case "landscape_grass":
                return CollectLandscapeGrassType(asset);
            default:
                return false;
        }
    }

    public SceneConversionReport ConvertLevel(
        string umapPath,
        string relativeMapKey,
        string stageAssetsDir,
        ConversionSummary summary,
        Dictionary<string, string> emittedAssetMap)
    {
        var asset = LoadAsset(umapPath);
        string sceneBaseName = Path.GetFileNameWithoutExtension(umapPath);
        var sceneDoc = new LuciaSceneDocument { SceneName = sceneBaseName };
        var report = new SceneConversionReport { Scene = sceneBaseName };

        // Map export index (1-based FPackageIndex) -> entity id for parent resolution
        var exportToEntityId = new Dictionary<int, string>();
        var actorComponents = new Dictionary<int, List<NormalExport>>();

        for (int i = 0; i < asset.Exports.Count; i++)
        {
            if (asset.Exports[i] is not NormalExport ne)
                continue;
            int ownerIdx = ne.OuterIndex.Index;
            if (ownerIdx > 0)
            {
                if (!actorComponents.TryGetValue(ownerIdx, out var list))
                {
                    list = [];
                    actorComponents[ownerIdx] = list;
                }
                list.Add(ne);
            }
        }

        int entityCounter = 0;
        LuciaSceneEntity? skyEnvEntity = null;
        float? skyLightIblIntensity = null;
        (LuciaSceneEntity Entity, ushort[] Heights, int ResX, int ResZ)? primaryTerrain = null;
        Ue5PackageTrailer? levelTrailer = !string.IsNullOrEmpty(asset.FilePath)
            ? Ue5PackageTrailer.TryOpen(asset.FilePath, ComputeEndOfExports(asset))
            : null;

        for (int i = 0; i < asset.Exports.Count; i++)
        {
            if (asset.Exports[i] is not NormalExport ne)
                continue;
            string cls = GetExportClassName(asset, ne);
            int exportOneBased = i + 1;

            // Skip non-actor subobjects and world/level containers; handle scene components on actors
            if (cls is "World" or "Level" or "MetaData" or "Model" or "Polys" or "BodySetup" or
                "Material" or "MaterialInstanceConstant" or "BrushComponent" or "SceneComponent" or
                "Texture2D" or "NavigationDataChunk" or "LandscapeHeightfieldCollisionComponent" or
                "LandscapeMeshCollisionComponent" or "LandscapeInfo" or "WorldSettings" or
                "InstancedFoliageActor" or "BillboardComponent" or "ArrowComponent" or
                "PostProcessVolume" or "PostProcessComponent")
                continue;

            // Check if this actor owns specialized sub-components
            actorComponents.TryGetValue(exportOneBased, out var subComps);
            subComps ??= [];

            // Avoid double-emitting both the actor wrapper and its component export
            if (cls is "StaticMeshActor" or "NiagaraActor" or "CineCameraActor" or "CameraActor" or
                "DirectionalLight" or "PointLight" or "SpotLight" or "SkyLight" or "AmbientSound" or
                "SkyAtmosphere" or "ExponentialHeightFog" or "VolumetricCloud" or "SkeletalMeshActor" or
                "WindDirectionalSource")
            {
                if (subComps.Count > 0)
                    continue;
            }

            bool isLight = cls.Contains("DirectionalLight", StringComparison.OrdinalIgnoreCase) ||
                           cls.Contains("PointLight", StringComparison.OrdinalIgnoreCase) ||
                           cls.Contains("SpotLight", StringComparison.OrdinalIgnoreCase) ||
                           cls.Contains("SkyLight", StringComparison.OrdinalIgnoreCase) ||
                           cls.Contains("SkyAtmosphere", StringComparison.OrdinalIgnoreCase);
            bool isVolCloud = cls.Contains("VolumetricCloud", StringComparison.OrdinalIgnoreCase);
            bool isHeightFog = cls.Contains("ExponentialHeightFog", StringComparison.OrdinalIgnoreCase) ||
                               cls.Contains("HeightFog", StringComparison.OrdinalIgnoreCase);
            bool isWindSource = cls.Contains("WindDirectionalSource", StringComparison.OrdinalIgnoreCase);
            bool isCamera = cls.Contains("Camera", StringComparison.OrdinalIgnoreCase);
            bool isSpline = cls.Contains("Spline", StringComparison.OrdinalIgnoreCase);
            bool isLandscape = cls == "Landscape" || cls == "LandscapeProxy" || cls == "LandscapeStreamingProxy";
            bool isPcg = cls.Contains("PCG", StringComparison.OrdinalIgnoreCase);
            bool isNiagara = cls.Contains("Niagara", StringComparison.OrdinalIgnoreCase);
            bool isSequence = cls.Contains("LevelSequence", StringComparison.OrdinalIgnoreCase);
            bool isAudio = cls.Contains("AmbientSound", StringComparison.OrdinalIgnoreCase) ||
                           cls.Contains("AudioComponent", StringComparison.OrdinalIgnoreCase);
            bool isInstancedMesh = cls.Contains("InstancedStaticMesh", StringComparison.OrdinalIgnoreCase);
            bool isStaticMesh = !isInstancedMesh &&
                                (cls.Contains("StaticMesh", StringComparison.OrdinalIgnoreCase) ||
                                 cls.Contains("SkeletalMesh", StringComparison.OrdinalIgnoreCase));

            NormalExport? rootComp = subComps.FirstOrDefault(c =>
                GetExportClassName(asset, c).EndsWith("Component", StringComparison.OrdinalIgnoreCase));

            // Prefer parent actor name when this export is a generic component (e.g., StaticMeshComponent0)
            string entityName = ne.ObjectName.Value.Value;
            if (cls.EndsWith("Component", StringComparison.OrdinalIgnoreCase) && ne.OuterIndex.IsExport())
            {
                var outerExp = ne.OuterIndex.ToExport(asset);
                string outerName = outerExp.ObjectName.Value.Value;
                if (!string.IsNullOrWhiteSpace(outerName) &&
                    !outerName.Equals("PersistentLevel", StringComparison.OrdinalIgnoreCase) &&
                    !outerName.StartsWith("InstancedFoliageActor", StringComparison.OrdinalIgnoreCase))
                {
                    entityName = outerName;
                }
            }

            var entity = new LuciaSceneEntity
            {
                Id = $"ue_{++entityCounter:D4}",
                Name = entityName
            };

            // Read transform from component itself, its root component, or its outer actor's RootComponent
            ReadUnrealTransform(ne, out var pos, out var rot, out var scl, out bool hasTransform);
            if (!hasTransform && rootComp is not null)
                ReadUnrealTransform(rootComp, out pos, out rot, out scl, out hasTransform);
            if (!hasTransform)
            {
                int rootIdx = ReadObjectIndexFromProps(ne.Data, "RootComponent");
                if (rootIdx > 0 && rootIdx <= asset.Exports.Count && asset.Exports[rootIdx - 1] is NormalExport rc)
                    ReadUnrealTransform(rc, out pos, out rot, out scl, out hasTransform);
            }
            if (!hasTransform && ne.OuterIndex.IsExport() && ne.OuterIndex.ToExport(asset) is NormalExport outerActor)
            {
                ReadUnrealTransform(outerActor, out pos, out rot, out scl, out hasTransform);
                if (!hasTransform)
                {
                    int outerRootIdx = ReadObjectIndexFromProps(outerActor.Data, "RootComponent");
                    if (outerRootIdx > 0 && outerRootIdx <= asset.Exports.Count &&
                        asset.Exports[outerRootIdx - 1] is NormalExport outerRc)
                    {
                        ReadUnrealTransform(outerRc, out pos, out rot, out scl, out hasTransform);
                    }
                }
            }
            entity.Position = pos;
            entity.Rotation = rot;
            entity.Scale = scl;

            bool emittedFeature = false;

            // 1. Unbaked Spline (+ SplineMesh / SplinePlacement)
            var splineComp = isSpline ? ne : subComps.FirstOrDefault(c =>
                GetExportClassName(asset, c).Contains("SplineComponent", StringComparison.OrdinalIgnoreCase));
            if (splineComp is not null)
            {
                var pts = ExtractSplinePoints(splineComp);
                if (pts.Count >= 2)
                {
                    entity.SplinePoints = pts;
                    entity.SplineClosed = ReadBoolProp(splineComp, "bClosedLoop", false);
                    var splineMeshComp = subComps.FirstOrDefault(c =>
                        GetExportClassName(asset, c).Contains("SplineMeshComponent", StringComparison.OrdinalIgnoreCase));
                    if (splineMeshComp is not null)
                    {
                        string? smRef = ReadObjectRefName(asset, splineMeshComp, "StaticMesh");
                        if (!string.IsNullOrEmpty(smRef))
                        {
                            entity.SplinePlacementMeshes = [ResolveModelPath(smRef, emittedAssetMap)];
                            entity.SplinePlacementSpacing = MathF.Max(0.25f, ReadFloatProp(splineMeshComp, "Spacing", 200f) * UnrealTransform.CmToMeters);
                        }
                        else
                        {
                            entity.HasSplineExtrude = true;
                            entity.SplineExtrudeWidth = 2.0f;
                        }
                    }
                    else
                    {
                        entity.HasSplineExtrude = true;
                        entity.SplineExtrudeWidth = MathF.Max(0.25f, ReadFloatProp(splineComp, "DefaultWidth", 200f) * UnrealTransform.CmToMeters);
                    }
                    summary.SplinesPreserved++;
                    report.UnbakedProceduralEntities++;
                    emittedFeature = true;
                }
            }

            // 2. Unbaked Landscape -> Lucia native Terrain (HeightmapAsset, lossless 16-bit PNG)
            if (isLandscape)
            {
                int compQuads = System.Math.Clamp(ReadIntProp(ne, "ComponentSizeQuads", 63), 7, 1023);
                // Count LandscapeComponent exports to infer grid extent (e.g., 64 -> 8x8 tiles)
                int landscapeCompCount = asset.Exports.Count(e =>
                    GetExportClassName(asset, e) == "LandscapeComponent");
                int gridSide = landscapeCompCount > 1
                    ? System.Math.Max(1, (int)MathF.Round(MathF.Sqrt(landscapeCompCount)))
                    : 1;

                int resX, resZ;
                ushort[] heights;
                if (TryExtractLandscapeHeightmapFromTrailer(asset, levelTrailer, gridSide, out int stitchedW, out int stitchedH, out var stitchedHeights))
                {
                    resX = stitchedW;
                    resZ = stitchedH;
                    heights = stitchedHeights;
                }
                else
                {
                    resX = System.Math.Clamp(compQuads + 1, 8, 4096);
                    resZ = resX;
                    heights = ExtractLandscapeHeights(ne, resX, resZ);
                }

                string hmRel = $"Terrain_Unreal/{SanitizeFileName(entity.Name)}_height.png";
                string hmAbs = Path.Combine(stageAssetsDir, hmRel);
                PngWriter.WriteGray16(hmAbs, resX, resZ, heights);
                summary.Outputs.Add(new OutputFileRecord(hmAbs, "terrain_heightmap"));
                summary.TerrainsPreserved++;

                float ueScaleX = System.Math.Max(1f, MathF.Abs(entity.Scale.Z)); // UE X -> Lucia Z
                float ueScaleY = System.Math.Max(1f, MathF.Abs(entity.Scale.X)); // UE Y -> Lucia X
                float ueScaleZ = System.Math.Max(1f, MathF.Abs(entity.Scale.Y)); // UE Z -> Lucia Y
                float totalQuads = compQuads * gridSide;
                // Unreal landscape spacing: 1 quad = scale * 1 cm -> 0.01 m; 16-bit height span = 512 * scaleZ * 0.01 m
                entity.TerrainHeightmapPath = hmRel;
                entity.TerrainMaterialTiling = 4.0f;
                string? lsMatName = ReadObjectRefName(asset, ne, "LandscapeMaterial");
                if (!string.IsNullOrEmpty(lsMatName) &&
                    _emittedMaterials.TryGetValue(lsMatName, out var lsMat))
                {
                    if (lsMat.TerrainLayers.Count > 0)
                    {
                        var roleLayers = ArrangeTerrainRoleLayers(lsMat.TerrainLayers);
                        string matLibRel = $"Terrain_Unreal/{SanitizeFileName(entity.Name)}.terrainmatlib";
                        string matLibAbs = Path.Combine(stageAssetsDir, matLibRel);
                        LuciaMaterialEmitter.WriteTerrainMaterialLibrary(matLibAbs, roleLayers);
                        summary.Outputs.Add(new OutputFileRecord(matLibAbs, "terrain_material_library"));
                        entity.TerrainMaterialLibraryPath = matLibRel;

                        for (int li = 0; li < System.Math.Min(4, roleLayers.Count); li++)
                        {
                            entity.TerrainLayerAlbedos[li] = roleLayers[li].AlbedoTexture;
                            entity.TerrainLayerTilings[li] = roleLayers[li].Tiling;
                            entity.TerrainLayerHex[li] = roleLayers[li].HexTiling;
                        }
                        if (!string.IsNullOrEmpty(roleLayers[0].AlbedoTexture))
                        {
                            entity.TerrainLayerAlbedo0 = roleLayers[0].AlbedoTexture;
                            entity.TerrainLayerTiling0 = roleLayers[0].Tiling;
                        }
                    }
                    else if (lsMat.Textures.TryGetValue("albedoMap", out var lsAlb))
                    {
                        entity.TerrainLayerAlbedo0 = lsAlb;
                        entity.TerrainLayerTiling0 = 1.0f;
                        entity.TerrainLayerAlbedos[0] = lsAlb;
                        entity.TerrainLayerTilings[0] = 1.0f;
                    }
                }
                entity.TerrainSizeX = System.Math.Max(16f, totalQuads * ueScaleY * UnrealTransform.CmToMeters);
                entity.TerrainSizeZ = System.Math.Max(16f, totalQuads * ueScaleX * UnrealTransform.CmToMeters);
                entity.TerrainHeightScale = System.Math.Max(1f, 512f * ueScaleZ * UnrealTransform.CmToMeters);
                entity.TerrainSamplesPerMeter = System.Math.Clamp(resX / entity.TerrainSizeX, 0.25f, 4.0f);
                // Lucia Terrain is centered at entity.Position whereas Unreal Landscape origin is its min corner (0..sizeX, 0..sizeZ)
                entity.Position += new Vector3(entity.TerrainSizeX * 0.5f, -entity.TerrainHeightScale * 0.5f, entity.TerrainSizeZ * 0.5f);
                entity.Scale = Vector3.One;
                primaryTerrain ??= (entity, heights, resX, resZ);
                report.UnbakedProceduralEntities++;
                emittedFeature = true;
            }

            // 3. Unbaked PCG Component -> Lucia ProceduralGraphRef
            var pcgComp = isPcg ? ne : subComps.FirstOrDefault(c =>
                GetExportClassName(asset, c).Contains("PCGComponent", StringComparison.OrdinalIgnoreCase));
            if (pcgComp is not null)
            {
                string? graphRef = ReadObjectRefName(asset, pcgComp, "Graph") ??
                                   ReadObjectRefName(asset, pcgComp, "GraphInstance");
                string graphRel;
                if (!string.IsNullOrEmpty(graphRef) && emittedAssetMap.TryGetValue(graphRef, out var mappedGraph))
                {
                    graphRel = mappedGraph;
                }
                else
                {
                    // Synthesize a live unbaked PCG scatter graph capturing this component's properties
                    var inlineDoc = BuildDefaultPcgGraphFromComponent(asset, pcgComp, emittedAssetMap);
                    graphRel = $"Procedural_Unreal/{SanitizeFileName(entity.Name)}_pcg.graph";
                    string graphAbs = Path.Combine(stageAssetsDir, graphRel);
                    LuciaProceduralGraphEmitter.WriteGraph(graphAbs, inlineDoc);
                    summary.Outputs.Add(new OutputFileRecord(graphAbs, "procedural_graph"));
                    summary.ProceduralGraphsGenerated++;
                }

                entity.ProceduralGraphPath = graphRel;
                entity.ProceduralSeed = (uint)System.Math.Max(0, ReadIntProp(pcgComp, "Seed", 1337));
                entity.ProceduralBoundsExtent = new Vector3(
                    MathF.Max(1f, entity.Scale.X * 10f),
                    MathF.Max(1f, entity.Scale.Y * 5f),
                    MathF.Max(1f, entity.Scale.Z * 10f));
                report.UnbakedProceduralEntities++;
                emittedFeature = true;
            }

            // 4a. FoliageInstancedStaticMeshComponent / InstancedStaticMeshComponent -> individual instanced MeshRenderer entities
            if (!emittedFeature && isInstancedMesh)
            {
                string? smName = ReadObjectRefName(asset, ne, "StaticMesh");
                if (!string.IsNullOrEmpty(smName))
                {
                    string resolved = ResolveModelPath(smName, emittedAssetMap);
                    bool found = emittedAssetMap.ContainsKey(smName);
                    string? matOverride = ReadFirstMaterialOverride(asset, ne);
                    string? matRel0 = ResolveSubmeshMaterialOverride(smName, 0, matOverride, emittedAssetMap);

                    // PerInstanceSMData (FMatrix44d/FMatrix44f) is already in component/world space;
                    // TranslatedInstanceSpaceOrigin is only the GPU render-buffer rebase offset and
                    // must NOT be added again or foliage instances shift off the terrain.
                    var instances = ExtractInstancedMeshTransforms(ne.Extras, Vector3.Zero);
                    if (instances.Count > 0)
                    {
                        // Cap per-component foliage layer cleanly so dense multi-submesh forests stay fast
                        int subCount = _meshSubmeshCount.GetValueOrDefault(smName, 1);
                        const int maxPerLayer = 250;
                        int stepStride = System.Math.Max(1, (instances.Count + maxPerLayer - 1) / maxPerLayer);
                        int emittedCount = 0;
                        for (int idxInst = 0; idxInst < instances.Count && emittedCount < maxPerLayer; idxInst += stepStride)
                        {
                            var (instPos, instRot, instScl) = instances[idxInst];
                            string rootId = $"ue_{++entityCounter:D4}";
                            var instEntity = new LuciaSceneEntity
                            {
                                Id = rootId,
                                Name = $"{smName}_{emittedCount:D3}",
                                Position = instPos,
                                Rotation = instRot,
                                Scale = instScl,
                                MeshAssetPath = resolved,
                                MeshId = 0,
                                MaterialAssetPath = matRel0
                            };
                            sceneDoc.Entities.Add(instEntity);
                            for (int smIdx = 1; smIdx < subCount; smIdx++)
                            {
                                string? subMatRel = ResolveSubmeshMaterialOverride(smName, smIdx, matOverride, emittedAssetMap);
                                sceneDoc.Entities.Add(new LuciaSceneEntity
                                {
                                    Id = $"ue_{++entityCounter:D4}",
                                    Name = $"{smName}_{emittedCount:D3}_sub{smIdx}",
                                    Position = instPos,
                                    Rotation = instRot,
                                    Scale = instScl,
                                    MeshAssetPath = resolved,
                                    MeshId = smIdx,
                                    MaterialAssetPath = subMatRel
                                });
                            }
                            emittedCount++;
                            if (found) { report.ResolvedMeshes++; report.SeededMeshes++; }
                            else { report.UnresolvedMeshes++; }
                        }
                        continue;
                    }
                    else
                    {
                        entity.MeshAssetPath = resolved;
                        entity.MaterialAssetPath = matRel0;
                        if (found) { report.ResolvedMeshes++; report.SeededMeshes++; }
                        else { report.UnresolvedMeshes++; }
                        emittedFeature = true;
                    }
                }
            }

            // 4b. StaticMesh / SkeletalMesh
            var meshComp = isStaticMesh ? ne : subComps.FirstOrDefault(c =>
            {
                string cn = GetExportClassName(asset, c);
                return cn.Contains("StaticMeshComponent", StringComparison.OrdinalIgnoreCase) ||
                       cn.Contains("SkeletalMeshComponent", StringComparison.OrdinalIgnoreCase);
            });
            if (!emittedFeature && meshComp is not null)
            {
                string? smName = ReadObjectRefName(asset, meshComp, "StaticMesh")
                              ?? ReadObjectRefName(asset, meshComp, "SkeletalMesh")
                              ?? ReadObjectRefName(asset, meshComp, "SkinnedAsset");
                if (!string.IsNullOrEmpty(smName))
                {
                    string? builtinPrim = MapUnrealBuiltinPrimitive(smName);
                    if (builtinPrim is not null && !emittedAssetMap.ContainsKey(smName))
                    {
                        entity.MeshPrimitive = builtinPrim;
                        report.ResolvedMeshes++;
                    }
                    else
                    {
                        string resolved = ResolveModelPath(smName, emittedAssetMap);
                        bool found = emittedAssetMap.ContainsKey(smName);
                        entity.MeshAssetPath = resolved;
                        if (found)
                        {
                            report.ResolvedMeshes++;
                            report.SeededMeshes++;
                        }
                        else
                        {
                            report.UnresolvedMeshes++;
                        }
                    }

                    string? matOverride = ReadFirstMaterialOverride(asset, meshComp);
                    entity.MaterialAssetPath = ResolveSubmeshMaterialOverride(smName, 0, matOverride, emittedAssetMap);
                    if (IsTranslucentMaterial(smName, 0, matOverride))
                        entity.CastShadows = false;

                    emittedFeature = true;

                    // Lucia MeshRenderer renders one submesh (meshId) per entity. For multi-material
                    // StaticMeshes (e.g. tree bark + branch caps + masked needles), emit sibling child
                    // entities for submeshes 1..N-1 so every material slot renders with its own .material.
                    int subCount = !string.IsNullOrEmpty(entity.MeshAssetPath)
                        ? _meshSubmeshCount.GetValueOrDefault(smName, 1)
                        : 1;
                    if (subCount > 1)
                    {
                        exportToEntityId[exportOneBased] = entity.Id;
                        sceneDoc.Entities.Add(entity);
                        for (int smIdx = 1; smIdx < subCount; smIdx++)
                        {
                            string? subMatRel = ResolveSubmeshMaterialOverride(smName, smIdx, matOverride, emittedAssetMap);
                            sceneDoc.Entities.Add(new LuciaSceneEntity
                            {
                                Id = $"ue_{++entityCounter:D4}",
                                Name = $"{entity.Name}_sub{smIdx}",
                                Position = entity.Position,
                                Rotation = entity.Rotation,
                                Scale = entity.Scale,
                                MeshAssetPath = entity.MeshAssetPath,
                                MeshId = smIdx,
                                MaterialAssetPath = subMatRel,
                                CastShadows = !IsTranslucentMaterial(smName, smIdx, matOverride)
                            });
                        }
                        continue;
                    }
                }
            }

            // 5. Lights, SkyAtmosphere, SkyLight, VolumetricCloud, ExponentialHeightFog
            var lightComp = isLight ? ne : subComps.FirstOrDefault(c =>
                GetExportClassName(asset, c).Contains("LightComponent", StringComparison.OrdinalIgnoreCase));
            if (!emittedFeature && lightComp is not null)
            {
                string lCls = GetExportClassName(asset, lightComp);
                if (lCls.Contains("SkyLight", StringComparison.OrdinalIgnoreCase))
                {
                    float ibl = System.Math.Clamp(ReadFloatProp(lightComp, "Intensity", 1.0f), 0.35f, 3.0f);
                    skyLightIblIntensity = ibl;
                    if (skyEnvEntity is null)
                    {
                        entity.HasSkyEnvironment = true;
                        entity.SkyMode = 0; // Physical atmospheric sky
                        entity.SkyIblIntensity = ibl;
                        skyEnvEntity = entity;
                        emittedFeature = true;
                    }
                    else
                    {
                        skyEnvEntity.SkyIblIntensity = ibl;
                    }
                }
                else if (lCls.Contains("SkyAtmosphere", StringComparison.OrdinalIgnoreCase))
                {
                    float rayleighScale = ReadFloatProp(lightComp, "RayleighScatteringScale", 0.0331f);
                    float mieScale = ReadFloatProp(lightComp, "MieScatteringScale", 0.003996f);
                    float aerialScale = ReadFloatProp(lightComp, "AerialPespectiveViewDistanceScale", 1.0f);
                    float haze = System.Math.Clamp(0.25f + (mieScale / 0.004f) * 0.15f + (rayleighScale / 0.033f) * 0.05f * aerialScale, 0.15f, 0.85f);
                    if (skyEnvEntity is null)
                    {
                        entity.HasSkyEnvironment = true;
                        entity.SkyMode = 0; // Physical atmospheric sky
                        entity.SkyIblIntensity = skyLightIblIntensity ?? 1.0f;
                        entity.SkyGroundHazeStrength = haze;
                        skyEnvEntity = entity;
                        emittedFeature = true;
                    }
                    else
                    {
                        skyEnvEntity.SkyMode = 0;
                        skyEnvEntity.SkyGroundHazeStrength = haze;
                    }
                }
                else
                {
                    entity.LightType = lCls.Contains("Directional", StringComparison.OrdinalIgnoreCase) ? 0
                        : lCls.Contains("Spot", StringComparison.OrdinalIgnoreCase) ? 2 : 1;
                    var color = ReadColorProp(lightComp, "LightColor", Vector3.One);
                    if (ReadBoolProp(lightComp, "bUseTemperature", false))
                    {
                        float tempK = ReadFloatProp(lightComp, "Temperature", 6500f);
                        color *= UnrealTransform.KelvinToLinearRgb(tempK);
                    }
                    entity.LightColor = color;
                    float rawIntensity = ReadFloatProp(lightComp, "Intensity", entity.LightType == 0 ? 8.0f : 5000.0f);
                    entity.LightIntensity = entity.LightType == 0
                        ? System.Math.Clamp(rawIntensity * 10000.0f, 35000.0f, 100000.0f)
                        : rawIntensity;
                    entity.LightRange = ReadFloatProp(lightComp, "AttenuationRadius", 1000.0f) * UnrealTransform.CmToMeters;
                    entity.LightOuterConeDeg = ReadFloatProp(lightComp, "OuterConeAngle", 44.0f);
                    if (entity.LightType == 0)
                    {
                        entity.LightCascadeCount = System.Math.Clamp(ReadIntProp(lightComp, "DynamicShadowCascades", 4), 1, 4);
                        entity.LightShadowAngularDiameter = System.Math.Clamp(ReadFloatProp(lightComp, "LightSourceAngle", 1.2f), 0.25f, 5.0f);
                        entity.LightVolumetricScattering = System.Math.Clamp(ReadFloatProp(lightComp, "VolumetricScatteringIntensity", 1.0f), 0.1f, 4.0f);
                        entity.LightShaftBloom = ReadBoolProp(lightComp, "bEnableLightShaftBloom", false) ||
                                                 ReadBoolProp(lightComp, "bEnableLightShaftOcclusion", false);
                        // Ensure directional sunlight shines downward into the scene (Lucia directional light forward is +Z)
                        var fwd = Vector3.Transform(Vector3.UnitZ, entity.Rotation);
                        if (fwd.Y > -0.15f)
                            entity.Rotation = Quaternion.Normalize(new Quaternion(0.3037f, 0.3576f, -0.1242f, 0.8744f));
                    }
                    emittedFeature = true;
                }
            }

            // 5b. VolumetricCloudComponent -> Lucia VolumetricClouds (with PostProcessVolume)
            var cloudComp = isVolCloud ? ne : subComps.FirstOrDefault(c =>
                GetExportClassName(asset, c).Contains("VolumetricCloudComponent", StringComparison.OrdinalIgnoreCase));
            if (!emittedFeature && cloudComp is not null)
            {
                float bottomKm = ReadFloatProp(cloudComp, "LayerBottomAltitude", 5.0f);
                float heightKm = ReadFloatProp(cloudComp, "LayerHeight", 10.0f);
                entity.HasVolumetricClouds = true;
                // Keep raymarched cumulus band comfortably inside Lucia's 12 km cloud disc horizon
                entity.CloudAltitude = System.Math.Clamp(bottomKm * 220f, 650f, 1500f);
                entity.CloudThickness = System.Math.Clamp(heightKm * 150f, 800f, 1800f);
                entity.CloudDensityMultiplier = 1.15f;
                entity.CloudDensityOffset = -5.0f;
                emittedFeature = true;
            }

            // 5c. ExponentialHeightFogComponent -> Lucia HeightFogEffect + VolumetricFogEffect (froxel fog)
            var fogComp = isHeightFog ? ne : subComps.FirstOrDefault(c =>
                GetExportClassName(asset, c).Contains("HeightFogComponent", StringComparison.OrdinalIgnoreCase));
            if (!emittedFeature && fogComp is not null)
            {
                float ueDensity = ReadFloatProp(fogComp, "FogDensity", 0.02f);
                float ueFalloff = ReadFloatProp(fogComp, "FogHeightFalloff", 0.2f);
                float ueMaxOp = ReadFloatProp(fogComp, "FogMaxOpacity", 0.45f);
                float ueStartM = ReadFloatProp(fogComp, "StartDistance", 2500f) * UnrealTransform.CmToMeters;
                float uePhase = ReadFloatProp(fogComp, "VolumetricFogScatteringDistribution", 0.55f);
                var ueColor = ReadColorProp(fogComp, "FogInscatteringColor", new Vector3(0.55f, 0.68f, 0.82f));
                bool enableVolFog = ReadBoolProp(fogComp, "bEnableVolumetricFog", false) ||
                                    FindProp<FloatPropertyData>(fogComp, "VolumetricFogScatteringDistribution") is not null ||
                                    FindProp<FloatPropertyData>(fogComp, "VolumetricFogExtinctionScale") is not null;
                float ueExtinction = ReadFloatProp(fogComp, "VolumetricFogExtinctionScale", 1.0f);
                float ueVolDistM = ReadFloatProp(fogComp, "VolumetricFogDistance", 26000f) * UnrealTransform.CmToMeters;
                var ueVolAlbedo = ReadColorProp(fogComp, "VolumetricFogAlbedo", new Vector3(0.76f, 0.82f, 0.88f));

                entity.HasHeightFog = true;
                // Map UE exponential fog density cleanly into layered alpine distance mist
                entity.FogDensity = System.Math.Clamp(ueDensity * 0.22f, 0.002f, 0.012f);
                entity.FogMaxOpacity = System.Math.Clamp(ueMaxOp, 0.20f, 0.55f);
                entity.FogBaseHeight = entity.Position.Y;
                entity.FogTransitionLength = System.Math.Clamp(20f / MathF.Max(0.05f, ueFalloff), 25f, 220f);
                entity.FogMinDistance = System.Math.Clamp(ueStartM, 12f, 200f);
                entity.FogPhase = System.Math.Clamp(uePhase, 0.0f, 0.85f);
                entity.FogLowColor = ueColor;
                entity.FogHighColor = Vector3.Lerp(ueColor, new Vector3(0.75f, 0.84f, 0.94f), 0.45f);

                if (enableVolFog)
                {
                    entity.HasVolumetricFog = true;
                    entity.VolFogDensity = System.Math.Clamp(ueDensity * ueExtinction * 0.55f, 0.008f, 0.025f);
                    entity.VolFogMaxDistance = System.Math.Clamp(ueVolDistM, 140f, 380f);
                    entity.VolFogBaseHeight = entity.Position.Y;
                    entity.VolFogHeightFalloff = System.Math.Clamp(16f / MathF.Max(0.05f, ueFalloff), 18f, 95f);
                    entity.VolFogSkyFade = 0.72f;
                    entity.VolFogAnisotropy = System.Math.Clamp(uePhase, 0.35f, 0.82f);
                    entity.VolFogAlbedo = ueVolAlbedo;
                    entity.VolFogSunScatteringTint = new Vector3(1.0f, 0.88f, 0.70f);
                    entity.VolFogAmbientScatteringTint = Vector3.Lerp(ueColor, new Vector3(0.38f, 0.48f, 0.62f), 0.5f);
                }
                emittedFeature = true;
            }

            // 5d. WindDirectionalSourceComponent -> Lucia global WindVolume
            var windComp = isWindSource ? ne : subComps.FirstOrDefault(c =>
                GetExportClassName(asset, c).Contains("WindDirectionalSource", StringComparison.OrdinalIgnoreCase));
            if (!emittedFeature && windComp is not null)
            {
                float ueSpeed = ReadFloatProp(windComp, "Speed", 1.0f);
                float ueStrength = ReadFloatProp(windComp, "Strength", 1.0f);
                float ueMaxGust = ReadFloatProp(windComp, "MaxGustAmount", 0.5f);
                var windDir = Vector3.Transform(Vector3.UnitZ, entity.Rotation);
                windDir.Y = 0f;
                windDir = windDir.LengthSquared() > 1e-6f ? Vector3.Normalize(windDir) : new Vector3(0.7071f, 0f, 0.7071f);

                entity.HasWindVolume = true;
                entity.WindIsGlobal = true;
                entity.WindDirection = windDir;
                entity.WindSpeed = System.Math.Clamp(ueSpeed * System.Math.Max(0.5f, ueStrength) * 2.0f, 0.5f, 12.0f);
                entity.WindTurbulence = System.Math.Clamp(0.25f + ueMaxGust * 0.35f, 0.15f, 1.0f);
                entity.WindGustFrequency = 0.45f;
                entity.WindGustScale = 55.0f;
                emittedFeature = true;
            }

            // 6. Camera
            var camComp = isCamera ? ne : subComps.FirstOrDefault(c =>
                GetExportClassName(asset, c).Contains("CameraComponent", StringComparison.OrdinalIgnoreCase));
            if (!emittedFeature && camComp is not null)
            {
                entity.HasCamera = true;
                float fovH = ReadFloatProp(camComp, "FieldOfView", 90.0f);
                // Convert horizontal 16:9 FOV to vertical FOV for Lucia Camera.fovY
                entity.CameraFovY = 2f * MathF.Atan(MathF.Tan(fovH * MathF.PI / 360f) / (16f / 9f)) * (180f / MathF.PI);
                emittedFeature = true;
            }

            // 7. Niagara VFX -> ParticleEmitter3D + ParticleRenderer
            var niagaraComp = isNiagara ? ne : subComps.FirstOrDefault(c =>
                GetExportClassName(asset, c).Contains("NiagaraComponent", StringComparison.OrdinalIgnoreCase));
            if (!emittedFeature && niagaraComp is not null)
            {
                string? nsName = ReadObjectRefName(asset, niagaraComp, "Asset")
                              ?? ReadObjectRefName(asset, niagaraComp, "NiagaraSystem");
                if (!string.IsNullOrEmpty(nsName))
                {
                    entity.ParticleStackPath = emittedAssetMap.TryGetValue(nsName, out var rel)
                        ? rel
                        : $"Particles_Unreal/{nsName}.particlestack";
                    entity.ParticleHints = new ParticleRendererHints(
                        LocalSpace: ReadBoolProp(niagaraComp, "bLocalSpace", false));
                    report.UnbakedProceduralEntities++;
                    emittedFeature = true;
                }
            }

            // 8. LevelSequenceActor -> Animator (source = Timeline)
            if (!emittedFeature && isSequence)
            {
                string? seqName = ReadObjectRefName(asset, ne, "LevelSequence")
                               ?? ReadObjectRefName(asset, ne, "SequencePlayer");
                if (!string.IsNullOrEmpty(seqName))
                {
                    entity.TimelineAssetPath = emittedAssetMap.TryGetValue(seqName, out var rel)
                        ? rel
                        : $"Timelines_Unreal/{seqName}.timeline";
                    emittedFeature = true;
                }
            }

            // 9. AmbientSound / AudioComponent -> AudioEmitter
            var audioComp = isAudio ? ne : subComps.FirstOrDefault(c =>
                GetExportClassName(asset, c).Contains("AudioComponent", StringComparison.OrdinalIgnoreCase));
            if (!emittedFeature && audioComp is not null)
            {
                string? sndName = ReadObjectRefName(asset, audioComp, "Sound");
                if (!string.IsNullOrEmpty(sndName))
                {
                    entity.AudioClipPath = emittedAssetMap.TryGetValue(sndName, out var rel)
                        ? rel
                        : $"Audio_Unreal/{sndName}.wav";
                    entity.AudioVolume = ReadFloatProp(audioComp, "VolumeMultiplier", 1.0f);
                    entity.AudioPitch = ReadFloatProp(audioComp, "PitchMultiplier", 1.0f);
                    entity.AudioLoop = ReadBoolProp(audioComp, "bLooping", false);
                    entity.AudioSpatialized = ReadBoolProp(audioComp, "bAllowSpatialization", true);
                    emittedFeature = true;
                }
            }

            if (emittedFeature)
            {
                exportToEntityId[exportOneBased] = entity.Id;
                sceneDoc.Entities.Add(entity);
            }
        }

        // Link SkyEnvironment.SunLight and SunDirOverride to the primary DirectionalLight
        var sunEntity = sceneDoc.Entities.FirstOrDefault(e => e.LightType == 0);
        if (sunEntity is not null)
        {
            // Light shines along +Z in Lucia; SunDirOverride points FROM ground TOWARD the sun (-fwd)
            var lightFwd = Vector3.Transform(Vector3.UnitZ, sunEntity.Rotation);
            var towardSun = -lightFwd;
            if (towardSun.Y < 0.22f)
                towardSun = Vector3.Normalize(new Vector3(0.45f, 0.62f, -0.64f));
            else
                towardSun = Vector3.Normalize(towardSun);

            foreach (var skyEnt in sceneDoc.Entities.Where(e => e.HasSkyEnvironment))
            {
                skyEnt.SkySunLightEntityId = sunEntity.Id;
                skyEnt.SkySunDirOverride = towardSun;
                skyEnt.SkySunTint = sunEntity.LightColor;
                skyEnt.SkySunSize = sunEntity.LightShadowAngularDiameter;
            }

            foreach (var fogEnt in sceneDoc.Entities.Where(e => e.HasVolumetricFog))
            {
                fogEnt.VolFogSunIntensityScale = System.Math.Clamp(sunEntity.LightVolumetricScattering * 1.45f, 0.9f, 3.0f);
                if (sunEntity.LightShaftBloom)
                {
                    fogEnt.VolFogGlowEnabled = true;
                    fogEnt.VolFogGlowIntensity = 0.25f;
                }
            }
        }

        // Populate native GPU TerrainGrass and deterministic heightmap-accurate 3D ground-cover
        // meshes from collected ULandscapeGrassType assets (ferns, clovers, wildflowers, grass, pebbles).
        if (primaryTerrain is { } pt && _landscapeGrassVarieties.Count > 0)
        {
            ScatterLandscapeGrassVarieties(
                sceneDoc,
                pt.Entity,
                pt.Heights,
                pt.ResX,
                pt.ResZ,
                emittedAssetMap,
                report,
                ref entityCounter,
                sceneBaseName);
        }

        // Ensure a global WindVolume exists whenever imported vegetation uses VertexModifiers/foliage_wind.glsl
        // and synchronize TerrainGrass wind direction/speed/gusts to the exact same WindVolume!
        var windEntity = sceneDoc.Entities.FirstOrDefault(e => e.HasWindVolume);
        bool hasWindVegetation = sceneDoc.Entities.Any(e =>
            !string.IsNullOrEmpty(e.MaterialAssetPath) &&
            _emittedMaterials.Values.Any(m =>
                !string.IsNullOrEmpty(m.VertexModifier) &&
                emittedAssetMap.TryGetValue(m.Name, out var rel) &&
                string.Equals(rel, e.MaterialAssetPath, StringComparison.OrdinalIgnoreCase)));
        if (windEntity is null && (hasWindVegetation || (primaryTerrain is { } ptWind && ptWind.Entity.HasTerrainGrass)))
        {
            windEntity = new LuciaSceneEntity
            {
                Id = $"ue_{++entityCounter:D4}",
                Name = "GlobalWindVolume",
                HasWindVolume = true,
                WindIsGlobal = true,
                WindDirection = new Vector3(0.7071f, 0.0f, 0.7071f),
                WindSpeed = 2.2f,
                WindTurbulence = 0.35f,
                WindGustFrequency = 0.45f,
                WindGustScale = 55.0f,
                WindRainAmount = 0.0f
            };
            sceneDoc.Entities.Add(windEntity);
        }

        if (primaryTerrain is { } ptSync && ptSync.Entity.HasTerrainGrass && windEntity is not null)
        {
            var wDir = windEntity.WindDirection;
            float wAngle = (wDir.X * wDir.X + wDir.Z * wDir.Z) > 1e-6f
                ? MathF.Atan2(wDir.Z, wDir.X)
                : 0.785398f;
            ptSync.Entity.TerrainGrassWindDirectionRad = wAngle;
            ptSync.Entity.TerrainGrassWindStrength = System.Math.Clamp(windEntity.WindSpeed * 0.55f, 0.4f, 2.2f);
            ptSync.Entity.TerrainGrassWindGustSpeed = System.Math.Clamp(windEntity.WindGustFrequency, 0.15f, 2.0f);
            ptSync.Entity.TerrainGrassWindGustScale = System.Math.Clamp(windEntity.WindGustScale, 10.0f, 120.0f);
        }

        // Enable smooth, gradual terrain-to-rock/prop SurfaceBlendEffect whenever a terrain is present
        bool hasTerrain = sceneDoc.Entities.Any(e => !string.IsNullOrEmpty(e.TerrainHeightmapPath));
        if (hasTerrain)
        {
            var ppHost = sceneDoc.Entities.FirstOrDefault(e => e.HasHeightFog || e.HasVolumetricFog || e.HasVolumetricClouds);
            if (ppHost is not null)
            {
                ppHost.HasSurfaceBlend = true;
            }
            else
            {
                sceneDoc.Entities.Add(new LuciaSceneEntity
                {
                    Id = $"ue_{++entityCounter:D4}",
                    Name = "TerrainSurfaceBlendVolume",
                    HasSurfaceBlend = true
                });
            }
        }

        string outSceneRel = $"{SanitizeFileName(sceneBaseName)}_unreal.scene";
        string outSceneAbs = Path.Combine(stageAssetsDir, outSceneRel);
        LuciaSceneEmitter.WriteScene(outSceneAbs, sceneDoc);

        report.Output = outSceneAbs;
        report.Entities = sceneDoc.Entities.Count;
        report.Dropped.AddRange(sceneDoc.Dropped);
        summary.Outputs.Add(new OutputFileRecord(outSceneAbs, "scene"));
        return report;
    }

    private bool ConvertSkeletalMesh(
        UAsset asset,
        string safeRel,
        string stageAssetsDir,
        ConversionSummary summary,
        Dictionary<string, string> emittedAssetMap,
        List<GroomStrandGroup>? collectedGrooms,
        List<LuciaFaceClipDocument>? collectedFaceClips)
    {
        var skelExport = asset.Exports.FirstOrDefault(e => GetExportClassName(asset, e) == "SkeletalMesh");
        if (skelExport is null)
            return false;

        string meshName = skelExport.ObjectName.Value.Value;
        SkeletalMeshDocument? doc = null;

        if (skelExport.Extras is { Length: >= 12 })
            doc = SkeletalAnimParser.TryDecodeUncookedSkeletalBulk(skelExport.Extras, meshName);

        // Also check if an embedded DNAAsset export lives inside the same SkeletalMesh package
        MetaHumanDnaData? embeddedDna = null;
        foreach (var exp in asset.Exports)
        {
            if (GetExportClassName(asset, exp) == "DNAAsset" && exp.Extras is { Length: >= 40 })
            {
                int dnaOffset = FindDnaSignature(exp.Extras);
                if (dnaOffset >= 0)
                    embeddedDna = MetaHumanDnaReader.ReadBinary(exp.Extras[dnaOffset..], meshName);
            }
        }

        if (doc is not null)
        {
            string relOut = $"Models_Unreal/{safeRel}.glb";
            string absOut = Path.Combine(stageAssetsDir, relOut);
            GltfEmitter.WriteSkeletalMeshGlb(absOut, doc);
            summary.Outputs.Add(new OutputFileRecord(absOut, "skeletal_mesh"));
            summary.ModelsSeeded++;
            summary.SkeletalMeshesConverted++;
            int morphCount = doc.Parts.Sum(p => p.MorphTargets?.Length ?? 0);
            summary.MorphTargetsPreserved += morphCount;
            emittedAssetMap[meshName] = relOut;

            string rigAbs = Path.ChangeExtension(absOut, ".humanoidrig");
            if (LuciaAnimationEmitter.TryWriteHumanoidRig(rigAbs, doc.Bones))
                summary.Outputs.Add(new OutputFileRecord(rigAbs, "humanoidrig"));

            if (embeddedDna is null && LuciaHumanoidEmitter.LooksLikeMetaHumanSkeleton(meshName, doc.Bones, morphCount))
            {
                string mhDir = Path.Combine(stageAssetsDir, "Humanoids_Unreal", Path.GetDirectoryName(safeRel) ?? "");
                var mhRes = LuciaHumanoidEmitter.EmitFromSkeletalMesh(
                    doc, mhDir,
                    collectedGrooms is { Count: > 0 } ? collectedGrooms : null,
                    collectedFaceClips is { Count: > 0 } ? collectedFaceClips : null);
                summary.Outputs.Add(new OutputFileRecord(mhRes.HumanoidProjectPath, "humanoid"));
                summary.HumanoidDocumentsGenerated++;
            }
        }

        if (embeddedDna is not null)
        {
            EmitUncookedMetaHumanDna(embeddedDna, safeRel, stageAssetsDir, summary, emittedAssetMap, collectedGrooms, collectedFaceClips);
            return true;
        }

        return doc is not null;
    }

    private bool ConvertAnimSequence(
        UAsset asset,
        string safeRel,
        string stageAssetsDir,
        ConversionSummary summary,
        Dictionary<string, string> emittedAssetMap,
        List<LuciaFaceClipDocument>? collectedFaceClips)
    {
        var animExport = asset.Exports.FirstOrDefault(e =>
        {
            string cls = GetExportClassName(asset, e);
            return cls is "AnimSequence" or "AnimSequenceBase" or "AnimStreamable";
        }) as NormalExport;
        if (animExport is null)
            return false;

        string animName = animExport.ObjectName.Value.Value;
        var (clip, faceClip) = SkeletalAnimParser.ExtractUncookedAnimSequence(asset, animExport, animName);

        bool emitted = false;
        if (clip is not null)
        {
            string relOut = $"Animations_Unreal/{safeRel}.anim";
            string absOut = Path.Combine(stageAssetsDir, relOut);
            LuciaAnimationEmitter.WriteAnimClip(absOut, clip);
            summary.Outputs.Add(new OutputFileRecord(absOut, "animation"));
            summary.AnimationsConverted++;
            emittedAssetMap[animName] = relOut;
            emitted = true;
        }
        if (faceClip is not null)
        {
            collectedFaceClips?.Add(faceClip);
            string faceRel = $"Animations_Unreal/{safeRel}.faceanim.json";
            string faceAbs = Path.Combine(stageAssetsDir, faceRel);
            LuciaAnimationEmitter.WriteFaceAnimLibrary(faceAbs, [faceClip]);
            summary.Outputs.Add(new OutputFileRecord(faceAbs, "faceanim"));
            emitted = true;
        }
        return emitted;
    }

    private bool ConvertGeometryCache(
        UAsset asset,
        string safeRel,
        string stageAssetsDir,
        ConversionSummary summary,
        Dictionary<string, string> emittedAssetMap)
    {
        var rootExport = asset.Exports.OfType<NormalExport>().FirstOrDefault(e =>
        {
            string cls = GetExportClassName(asset, e);
            return cls is "GeometryCache" or "GeometryCacheTrack" or "GeometryCacheTrack_FlipbookAnimation" or
                "GeometryCacheTrack_TransformAnimation" or "GeometryCacheTrack_TransformGroupAnimation" or
                "GeometryCacheCodecRaw" or "GeometryCacheCodecV1";
        });
        if (rootExport is null)
            return false;

        string assetName = rootExport.ObjectName.Value.Value;
        var geomAnim = VertexAnimParser.ExtractUncookedGeometryCache(asset, rootExport, assetName, summary.Diagnostics);
        if (geomAnim is null)
            return false;

        string relGlb = $"Models_Unreal/{safeRel}.glb";
        string absGlb = Path.Combine(stageAssetsDir, relGlb);
        var converted = VertexAnimParser.BuildMorphTargetsAndAnimClip(geomAnim, relGlb, summary.Diagnostics);
        if (converted is null)
            return false;

        var staticGeo = new StaticMeshGeometry(
            geomAnim.Name,
            geomAnim.BasePositionsGltf,
            geomAnim.BaseNormalsGltf,
            geomAnim.Uvs,
            geomAnim.Sections,
            MorphTargets: converted.MorphTargets);

        GltfEmitter.WriteStaticMeshGlb(absGlb, staticGeo, _emittedMaterials, stageAssetsDir);
        summary.Outputs.Add(new OutputFileRecord(absGlb, "model"));
        summary.ModelsSeeded++;
        summary.MorphTargetsPreserved += converted.MorphTargets.Length;
        emittedAssetMap[assetName] = relGlb;

        string relAnim = $"Animations_Unreal/{safeRel}.anim";
        string absAnim = Path.Combine(stageAssetsDir, relAnim);
        LuciaAnimationEmitter.WriteAnimClip(absAnim, converted.AnimClip);
        summary.Outputs.Add(new OutputFileRecord(absAnim, "animation"));
        summary.AnimationsConverted++;
        emittedAssetMap[$"{assetName}_VertexAnim"] = relAnim;
        return true;
    }

    private bool ConvertGroomAsset(
        UAsset asset,
        string safeRel,
        string stageAssetsDir,
        ConversionSummary summary,
        Dictionary<string, string> emittedAssetMap,
        List<GroomStrandGroup>? collectedGrooms)
    {
        var groomExport = asset.Exports.FirstOrDefault(e => GetExportClassName(asset, e) == "GroomAsset") as NormalExport;
        if (groomExport is null)
            return false;

        string groomName = groomExport.ObjectName.Value.Value;
        var groups = GroomParser.ExtractUncookedGroom(asset, groomExport, groomName);
        if (groups.Count == 0)
            return false;

        for (int i = 0; i < groups.Count; i++)
        {
            var g = groups[i];
            collectedGrooms?.Add(g);
            string suffix = groups.Count == 1 ? "" : $"_Group{i}";
            string relBase = $"Grooms_Unreal/{safeRel}{suffix}";
            string absBase = Path.Combine(stageAssetsDir, relBase);
            var (strandsPath, metaPath, _, _) = LuciaGroomEmitter.WriteGroom(absBase, g);
            summary.Outputs.Add(new OutputFileRecord(strandsPath, "groom"));
            summary.Outputs.Add(new OutputFileRecord(metaPath, "groom_meta"));
            summary.GroomsConverted++;
            emittedAssetMap[g.Name] = Path.GetRelativePath(stageAssetsDir, strandsPath).Replace('\\', '/');
        }
        return true;
    }

    private bool ConvertDnaAsset(
        UAsset asset,
        string safeRel,
        string stageAssetsDir,
        ConversionSummary summary,
        Dictionary<string, string> emittedAssetMap,
        List<GroomStrandGroup>? collectedGrooms,
        List<LuciaFaceClipDocument>? collectedFaceClips)
    {
        var dnaExport = asset.Exports.FirstOrDefault(e => GetExportClassName(asset, e) == "DNAAsset");
        if (dnaExport is null || dnaExport.Extras is not { Length: >= 40 })
            return false;

        int dnaOff = FindDnaSignature(dnaExport.Extras);
        if (dnaOff < 0)
            return false;

        var dna = MetaHumanDnaReader.ReadBinary(dnaExport.Extras[dnaOff..], dnaExport.ObjectName.Value.Value);
        if (dna is null)
            return false;

        EmitUncookedMetaHumanDna(dna, safeRel, stageAssetsDir, summary, emittedAssetMap, collectedGrooms, collectedFaceClips);
        return true;
    }

    private static void EmitUncookedMetaHumanDna(
        MetaHumanDnaData dna,
        string safeRel,
        string stageAssetsDir,
        ConversionSummary summary,
        Dictionary<string, string> emittedAssetMap,
        List<GroomStrandGroup>? collectedGrooms,
        List<LuciaFaceClipDocument>? collectedFaceClips)
    {
        string outDir = Path.Combine(stageAssetsDir, "Humanoids_Unreal", Path.GetDirectoryName(safeRel) ?? "");
        var mhRes = LuciaHumanoidEmitter.EmitFromDna(
            dna,
            outDir,
            Path.GetFileName(safeRel),
            collectedGrooms is { Count: > 0 } ? collectedGrooms : null,
            collectedFaceClips is { Count: > 0 } ? collectedFaceClips : null);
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

    private static int FindDnaSignature(byte[] data)
    {
        for (int i = 0; i <= data.Length - 3; i++)
            if (data[i] == (byte)'D' && data[i + 1] == (byte)'N' && data[i + 2] == (byte)'A')
                return i;
        return -1;
    }

    private bool ConvertNiagaraAsset(
        UAsset asset,
        string safeRel,
        string stageAssetsDir,
        ConversionSummary summary,
        Dictionary<string, string> emittedAssetMap)
    {
        var primary = asset.Exports.FirstOrDefault(e =>
        {
            string c = GetExportClassName(asset, e);
            return c is "NiagaraSystem" or "NiagaraEmitter";
        });
        if (primary is null) return false;

        string name = primary.ObjectName.Value.Value;
        var doc = NiagaraParser.ExtractUncookedNiagara(asset, name, emittedAssetMap);
        if (doc is null) return false;

        string relBase = $"Particles_Unreal/{safeRel}";
        string absBase = Path.Combine(stageAssetsDir, relBase);
        var (stackPath, metaPath) = LuciaParticleStackEmitter.WriteParticleStack(absBase, doc);
        summary.Outputs.Add(new OutputFileRecord(stackPath, "particlestack"));
        summary.Outputs.Add(new OutputFileRecord(metaPath, "particlestack_meta"));
        summary.ParticleStacksGenerated++;
        foreach (string diag in doc.Diagnostics)
            summary.Diagnostics.Add((name, "Niagara", diag));
        emittedAssetMap[name] = relBase + ".particlestack";
        string fileStem = Path.GetFileNameWithoutExtension(safeRel);
        if (!string.IsNullOrWhiteSpace(fileStem))
            emittedAssetMap[fileStem] = relBase + ".particlestack";
        return true;
    }

    private bool ConvertLevelSequenceAsset(
        UAsset asset,
        string safeRel,
        string stageAssetsDir,
        ConversionSummary summary,
        Dictionary<string, string> emittedAssetMap)
    {
        var primary = asset.Exports.FirstOrDefault(e =>
        {
            string c = GetExportClassName(asset, e);
            return c is "LevelSequence" or "MovieScene";
        });
        if (primary is null) return false;

        string name = primary.ObjectName.Value.Value;
        var doc = SequencerParser.ExtractUncookedLevelSequence(asset, name, emittedAssetMap);
        if (doc is null) return false;

        string relOut = $"Timelines_Unreal/{safeRel}.timeline";
        string absOut = Path.Combine(stageAssetsDir, relOut);
        LuciaTimelineEmitter.WriteTimeline(absOut, doc);
        summary.Outputs.Add(new OutputFileRecord(absOut, "timeline"));
        summary.TimelinesGenerated++;
        emittedAssetMap[name] = relOut;
        return true;
    }

    private bool ConvertSoundWaveAsset(
        UAsset asset,
        string safeRel,
        string stageAssetsDir,
        ConversionSummary summary,
        Dictionary<string, string> emittedAssetMap)
    {
        var swExp = asset.Exports.FirstOrDefault(e => GetExportClassName(asset, e) is "SoundWave" or "SoundCue") as NormalExport;
        if (swExp is null) return false;

        string name = swExp.ObjectName.Value.Value;
        var decoded = AudioParser.ExtractUncookedSoundWave(asset, swExp);
        if (decoded is null) return false;
        if (decoded.Diagnostic is not null)
            summary.Diagnostics.Add((name, "Audio", decoded.Diagnostic));
        if (decoded.FileBytes.Length == 0) return false;

        string relOut = $"Audio_Unreal/{safeRel}{decoded.Extension}";
        string absOut = Path.Combine(stageAssetsDir, relOut);
        Directory.CreateDirectory(Path.GetDirectoryName(absOut) ?? ".");
        File.WriteAllBytes(absOut, decoded.FileBytes);
        summary.Outputs.Add(new OutputFileRecord(absOut, "audio"));
        summary.AudioClipsGenerated++;
        emittedAssetMap[name] = relOut;
        return true;
    }

    private bool ConvertMetaSoundAsset(
        UAsset asset,
        string safeRel,
        string stageAssetsDir,
        ConversionSummary summary,
        Dictionary<string, string> emittedAssetMap)
    {
        var msExp = asset.Exports.FirstOrDefault(e => GetExportClassName(asset, e) is "MetaSoundSource" or "MetaSoundPatch");
        if (msExp is null) return false;

        string name = msExp.ObjectName.Value.Value;
        var graph = AudioParser.ExtractUncookedMetaSound(asset, name);
        if (graph is null) return false;

        string relBase = $"Audio_Unreal/{safeRel}";
        string absBase = Path.Combine(stageAssetsDir, relBase);
        var (wavPath, graphPath) = LuciaAudioEmitter.EmitMetaSound(absBase, graph);
        summary.Outputs.Add(new OutputFileRecord(wavPath, "audio"));
        summary.Outputs.Add(new OutputFileRecord(graphPath, "metasound"));
        summary.AudioClipsGenerated++;
        summary.MetaSoundsSynthesized++;
        foreach (string diag in graph.Diagnostics)
            summary.Diagnostics.Add((name, "MetaSound", diag));
        emittedAssetMap[name] = relBase + ".wav";
        return true;
    }

    private bool ConvertStaticMesh(
        UAsset asset,
        string safeRel,
        string stageAssetsDir,
        ConversionSummary summary,
        Dictionary<string, string> emittedAssetMap)
    {
        var meshExport = asset.Exports.FirstOrDefault(e => GetExportClassName(asset, e) == "StaticMesh");
        if (meshExport is null)
            return false;

        string meshName = meshExport.ObjectName.Value.Value;
        var (authoredSlots, slotToMaterial) = ExtractStaticMaterialSlots(asset, meshExport);

        // Collect package material imports as a semantic candidate pool ONLY (never positional,
        // because Unreal's import table is sorted alphabetically rather than by mesh section index).
        var importedMatNames = new List<string>();
        foreach (var imp in asset.Imports)
        {
            string impCls = imp.ClassName?.Value?.Value ?? "";
            if (impCls is "MaterialInstanceConstant" or "Material" or "MaterialInstance")
            {
                string impName = imp.ObjectName?.Value?.Value ?? "";
                if (!string.IsNullOrWhiteSpace(impName) &&
                    !importedMatNames.Contains(impName, StringComparer.OrdinalIgnoreCase))
                {
                    importedMatNames.Add(impName);
                }
            }
        }

        // Only pass ordered fallback names to MeshDescriptionDecoder when they come from authored
        // StaticMaterials (preserving real slot order) or when the package has a single material.
        var orderedFallbackSlots = authoredSlots.Count > 0
            ? authoredSlots
                .Select(sl => sl.MaterialInterfaceName ?? sl.MaterialSlotName ?? sl.ImportedMaterialSlotName ?? "")
                .Where(n => !string.IsNullOrWhiteSpace(n))
                .ToList()
            : (importedMatNames.Count == 1 ? importedMatNames : []);

        StaticMeshGeometry? geo = null;

        // 1. UE 5.x FPackageTrailer + FMeshDescription.
        //    Unreal does NOT guarantee that LOD 0 is the first StaticMeshDescriptionBulkData export
        //    or trailer payload index 0 (e.g. SM_Hemlock_Field_2a, SM_Fern_1a, SM_Log_LOD0 store
        //    LOD 2 / billboard ahead of LOD 0). Decode every StaticMeshDescriptionBulkData payload
        //    and select the highest-triangle-count LOD (LOD 0).
        if (!string.IsNullOrEmpty(asset.FilePath) && File.Exists(asset.FilePath))
        {
            var trailer = Ue5PackageTrailer.TryOpen(asset.FilePath, ComputeEndOfExports(asset));
            if (trailer is not null)
            {
                var bulkExps = asset.Exports
                    .Where(e =>
                        GetExportClassName(asset, e).Contains("StaticMeshDescriptionBulkData", StringComparison.OrdinalIgnoreCase) &&
                        !e.ObjectName.Value.Value.Contains("HiRes", StringComparison.OrdinalIgnoreCase))
                    .ToList();

                var candidatePayloads = new List<byte[]>();
                foreach (var be in bulkExps)
                {
                    if (be.Extras is { Length: >= 20 })
                    {
                        byte[]? raw = TryFindTrailerPayloadByEmbeddedHash(trailer, be.Extras);
                        if (raw is not null)
                            candidatePayloads.Add(raw);
                    }
                }

                if (candidatePayloads.Count == 0)
                {
                    for (int p = 0; p < trailer.Payloads.Count; p++)
                    {
                        byte[]? raw = trailer.ReadPayloadAt(p);
                        if (raw is not null)
                            candidatePayloads.Add(raw);
                    }
                }

                geo = SelectHighestDetailMeshDescription(candidatePayloads, meshName, orderedFallbackSlots);
            }
        }

        // 2. Fallback: UE 4.x / inline FRawMesh scan
        if (geo is null && meshExport.Extras is { Length: >= 48 })
            geo = UncookedBulkMeshDecoder.TryScanForFRawMesh(meshName, meshExport.Extras, orderedFallbackSlots);

        if (geo is null && !string.IsNullOrEmpty(asset.FilePath) && File.Exists(asset.FilePath))
        {
            byte[] allBytes = File.ReadAllBytes(asset.FilePath);
            geo = UncookedBulkMeshDecoder.TryScanForFRawMesh(meshName, allBytes, orderedFallbackSlots);
        }

        if (geo is null || geo.PositionsGltf.Length == 0 || geo.Sections.All(s => s.Indices.Length < 3))
            return false;

        // Resolve each section's raw PolygonGroup slot name to the authoritative MaterialInterface
        // (via StaticMaterials slot map, direct emitted match, semantic token scoring, or authored
        // slot order — never blind positional indexing into alphabetically sorted package imports).
        bool anyRebound = false;
        var resolvedSections = new MeshSectionData[geo.Sections.Length];
        for (int s = 0; s < geo.Sections.Length; s++)
        {
            var sec = geo.Sections[s];
            string resolvedMat = ResolveSectionMaterialName(
                sec.MaterialName,
                s,
                authoredSlots,
                slotToMaterial,
                importedMatNames,
                HasMatchingEmittedMaterial);
            if (!string.Equals(resolvedMat, sec.MaterialName, StringComparison.Ordinal))
            {
                anyRebound = true;
                resolvedSections[s] = new MeshSectionData(resolvedMat, sec.Indices);
            }
            else
            {
                resolvedSections[s] = sec;
            }
        }
        if (anyRebound)
            geo = geo with { Sections = resolvedSections };

        if (geo.Sections.Length > 0 && !string.IsNullOrWhiteSpace(geo.Sections[0].MaterialName))
            _meshPrimaryMaterial[meshName] = geo.Sections[0].MaterialName;
        var validSectionMats = geo.Sections
            .Where(s => s.Indices.Length >= 3)
            .Select(s => s.MaterialName)
            .ToArray();
        _meshSectionMaterials[meshName] = validSectionMats;
        _meshSubmeshCount[meshName] = validSectionMats.Length;

        // Record actual vertical extent (meters) per referenced material so foliage_wind.glsl
        // height/motion envelopes match small ground flora vs tall trees accurately.
        float minY = float.MaxValue, maxY = float.MinValue;
        for (int vi = 0; vi < geo.PositionsGltf.Length; vi++)
        {
            float py = geo.PositionsGltf[vi].Y;
            if (py < minY) minY = py;
            if (py > maxY) maxY = py;
        }
        float meshHeightM = (maxY > minY) ? MathF.Max(0.05f, maxY - minY) : 1.0f;
        foreach (string secMat in validSectionMats)
        {
            string? resolvedMat = ResolveEmittedMaterialName(secMat);
            if (resolvedMat is null) continue;
            if (!_materialMeshHeights.TryGetValue(resolvedMat, out var hList))
            {
                hList = [];
                _materialMeshHeights[resolvedMat] = hList;
            }
            hList.Add(meshHeightM);
        }

        bool hasEmbeddedMat = geo.Sections.Any(sec => HasMatchingEmittedMaterial(sec.MaterialName));

        // Sample Vertex Animation Texture (VAT) data if any section material references VAT metadata
        string relOut = $"Models_Unreal/{safeRel}.glb";
        string absOut = Path.Combine(stageAssetsDir, relOut);
        VatMaterialMetadata? vatMeta = null;
        foreach (string secMat in validSectionMats)
        {
            string? resolvedMat = ResolveEmittedMaterialName(secMat);
            if (resolvedMat is not null && _vatMaterials.TryGetValue(resolvedMat, out vatMeta))
                break;
            if (_vatMaterials.TryGetValue(secMat, out vatMeta))
                break;
        }
        if (vatMeta is not null)
        {
            var sampledVat = VertexAnimParser.TrySampleVatIntoGeometry(
                geo, vatMeta, stageAssetsDir, _vatSignedFloatTextures, summary.Diagnostics);
            if (sampledVat is not null)
            {
                var vatRes = VertexAnimParser.BuildMorphTargetsAndAnimClip(sampledVat, relOut, summary.Diagnostics);
                if (vatRes is not null)
                {
                    geo = geo with { MorphTargets = vatRes.MorphTargets };
                    summary.MorphTargetsPreserved += vatRes.MorphTargets.Length;
                    string animRel = $"Animations_Unreal/{safeRel}_VAT.anim";
                    string animAbs = Path.Combine(stageAssetsDir, animRel);
                    LuciaAnimationEmitter.WriteAnimClip(animAbs, vatRes.AnimClip);
                    summary.Outputs.Add(new OutputFileRecord(animAbs, "animation"));
                    summary.AnimationsConverted++;
                    emittedAssetMap[$"{meshName}_VAT"] = animRel;
                }
            }
        }

        GltfEmitter.WriteStaticMeshGlb(absOut, geo, _emittedMaterials, stageAssetsDir);
        if (hasEmbeddedMat)
            _meshesWithEmbeddedMaterials.Add(meshName);
        summary.Outputs.Add(new OutputFileRecord(absOut, "model"));
        summary.ModelsSeeded++;
        emittedAssetMap[meshName] = relOut;
        return true;
    }

    private bool ConvertTexture2D(
        UAsset asset,
        string safeRel,
        string stageAssetsDir,
        ConversionSummary summary,
        Dictionary<string, string> emittedAssetMap)
    {
        var texExport = asset.Exports.OfType<NormalExport>()
            .FirstOrDefault(e => GetExportClassName(asset, e) == "Texture2D");
        if (texExport is null)
            return false;

        string texName = texExport.ObjectName.Value.Value;
        bool isNormal = false;
        var compProp = FindProp<BytePropertyData>(texExport, "CompressionSettings");
        if (compProp?.EnumValue?.Value?.Value is string compStr &&
            compStr.Contains("Normalmap", StringComparison.OrdinalIgnoreCase))
        {
            isNormal = true;
        }
        bool isVatTex = VertexAnimParser.LooksLikeVatTextureName(texName);
        if (!isVatTex && (texName.EndsWith("_N", StringComparison.OrdinalIgnoreCase) ||
            texName.Contains("Normal", StringComparison.OrdinalIgnoreCase)))
        {
            isNormal = true;
        }
        if (isVatTex)
            isNormal = false;

        // Extract editor Source struct metadata (SizeX, SizeY, Format)
        int width = 0, height = 0;
        string format = "TSF_BGRA8";
        var sourceStruct = FindProp<StructPropertyData>(texExport, "Source");
        if (sourceStruct is not null)
        {
            width = ReadIntFromProps(sourceStruct.Value, "SizeX", 0);
            height = ReadIntFromProps(sourceStruct.Value, "SizeY", 0);
            var fmtProp = sourceStruct.Value.OfType<BytePropertyData>()
                .FirstOrDefault(p => p.Name.Value.Value == "Format");
            if (fmtProp?.EnumValue?.Value?.Value is string f)
                format = f;
        }
        if (width <= 0) width = ReadIntProp(texExport, "ImportedSizeX", 0);
        if (height <= 0) height = ReadIntProp(texExport, "ImportedSizeY", 0);

        byte[]? payload = null;
        // 1. UE 5.x FPackageTrailer (Oodle/Zlib FCompressedBuffer)
        if (!string.IsNullOrEmpty(asset.FilePath) && File.Exists(asset.FilePath))
        {
            var trailer = Ue5PackageTrailer.TryOpen(asset.FilePath, ComputeEndOfExports(asset));
            if (trailer is not null)
            {
                if (texExport.Extras is { Length: >= 20 })
                    payload = TryFindTrailerPayloadByEmbeddedHash(trailer, texExport.Extras);
                payload ??= trailer.ReadPayloadAt(0);
            }
        }
        // 2. Fallback: inline Extras bytes
        payload ??= texExport.Extras;
        if (payload is null || payload.Length == 0)
            return false;

        string relBase = $"Textures_Unreal/{safeRel}";
        string absBase = Path.Combine(stageAssetsDir, relBase);

        // Preserve higher resolution for terrain/hero textures (4K for terrain/ground/landscape/mountain/rock/bark/moss/road,
        // 2K for foliage/props) while recompressing uncompressed UE TSCF_PNG payloads cleanly.
        int maxExportDim = ComputeTextureMaxExportDim(texName, safeRel);

        bool isPackedHeight = IsPackedHeightTextureName(texName);

        // Multi-block UE5 UDIM Virtual Texture support (e.g., Source.Blocks + Source.BlockDataOffsets
        // for 2-tile rock scans 1001..1002 or 4-tile logs 1001..1004). Composites every UDIM block into
        // one unified atlas PNG and records its (GridW, GridH) so materials apply tiling=[1/GridW, 1/GridH].
        if (sourceStruct is not null &&
            TryCompositeUdimBlocks(
                sourceStruct, width, height, format, isNormal, payload, absBase + ".png",
                out int udimGridW, out int udimGridH))
        {
            summary.Outputs.Add(new OutputFileRecord(absBase + ".png", "texture"));
            summary.TexturesCopied++;
            emittedAssetMap[texName] = relBase + ".png";
            _udimTextureGrids[texName] = (udimGridW, udimGridH);
            if (isPackedHeight &&
                PngWriter.TryDecodePngToRgba8(File.ReadAllBytes(absBase + ".png"), out int uw, out int uh, out byte[] uRgba) &&
                PngWriter.TryExtractPackedBlueChannelHeightPng(absBase + "_Height.png", uw, uh, uRgba))
            {
                summary.Outputs.Add(new OutputFileRecord(absBase + "_Height.png", "texture"));
                _packedHeightMaps[texName] = relBase + "_Height.png";
            }
            return true;
        }

        int pngOff = FindPngSignature(payload);
        if (pngOff >= 0)
        {
            string pngOut = absBase + ".png";
            Directory.CreateDirectory(Path.GetDirectoryName(pngOut) ?? ".");
            ReadOnlySpan<byte> pngSpan = pngOff == 0 ? payload : payload.AsSpan(pngOff);
            bool isBgraSource = format.Contains("BGRA", StringComparison.OrdinalIgnoreCase);
            bool needReencode = isBgraSource || isNormal || pngSpan.Length > 8 * 1024 * 1024;
            if (!needReencode && pngSpan.Length >= 24)
            {
                int pw = System.Buffers.Binary.BinaryPrimitives.ReadInt32BigEndian(pngSpan.Slice(16, 4));
                int ph = System.Buffers.Binary.BinaryPrimitives.ReadInt32BigEndian(pngSpan.Slice(20, 4));
                if (pw > maxExportDim || ph > maxExportDim)
                    needReencode = true;
            }

            if ((needReencode || isPackedHeight) && PngWriter.TryDecodePngToRgba8(pngSpan, out int pw2, out int ph2, out byte[] rgba))
            {
                if (isBgraSource)
                    TextureDecoder.SwapRedBlueInPlace(rgba);
                if (isNormal)
                    PngWriter.FlipNormalGreenChannelInPlace(rgba);
                if (isPackedHeight &&
                    PngWriter.TryExtractPackedBlueChannelHeightPng(absBase + "_Height.png", pw2, ph2, rgba))
                {
                    summary.Outputs.Add(new OutputFileRecord(absBase + "_Height.png", "texture"));
                    _packedHeightMaps[texName] = relBase + "_Height.png";
                }
                if (needReencode)
                {
                    var down = TextureDecoder.DownsampleRgba8IfNeeded(pw2, ph2, rgba, isNormal, maxExportDim);
                    PngWriter.WriteRgba8(pngOut, down.Width, down.Height, down.Rgba8!);
                }
                else
                {
                    File.WriteAllBytes(pngOut, pngOff == 0 ? payload : payload[pngOff..]);
                }
            }
            else
            {
                File.WriteAllBytes(pngOut, pngOff == 0 ? payload : payload[pngOff..]);
            }
            summary.Outputs.Add(new OutputFileRecord(pngOut, "texture"));
            summary.TexturesCopied++;
            emittedAssetMap[texName] = relBase + ".png";
            return true;
        }

        if (width > 0 && height > 0)
        {
            // Keep explicit UE Source.Format (TSF_BGRA8 may have multiple slices/mips so
            // payload.Length >= w*h*4 with slice 0 / mip 0 starting at offset 0). Only downgrade
            // to G16/G8 when payload is strictly smaller than 4 bytes per pixel.
            long pixelCount = (long)width * height;
            string effectiveFormat = format;
            if (pixelCount > 0 && payload.Length < pixelCount * 4 && effectiveFormat is "TSF_BGRA8" or "TSF_RGBA8")
            {
                if (payload.Length >= pixelCount * 2) effectiveFormat = "TSF_G16";
                else if (payload.Length >= pixelCount) effectiveFormat = "TSF_G8";
            }

            if ((isVatTex || ((long)width * height <= 262_144)) &&
                _vatSignedFloatBytes < MaxVatSignedFloatCacheBytes &&
                VertexAnimParser.TryDecodeSignedFloatPixels(effectiveFormat, width, height, payload, out float[] vatFloats))
            {
                long byteLen = (long)vatFloats.Length * sizeof(float);
                if (_vatSignedFloatBytes + byteLen <= MaxVatSignedFloatCacheBytes)
                {
                    _vatSignedFloatTextures[texName] = (width, height, vatFloats);
                    _vatSignedFloatBytes += byteLen;
                }
            }

            var decoded = TextureDecoder.DecodePixels(effectiveFormat, width, height, payload, isNormal);
            if (decoded is not null && decoded.Rgba8 is not null && isPackedHeight &&
                PngWriter.TryExtractPackedBlueChannelHeightPng(absBase + "_Height.png", decoded.Width, decoded.Height, decoded.Rgba8))
            {
                summary.Outputs.Add(new OutputFileRecord(absBase + "_Height.png", "texture"));
                _packedHeightMaps[texName] = relBase + "_Height.png";
            }
            if (decoded is not null && decoded.Rgba8 is not null && (decoded.Width > maxExportDim || decoded.Height > maxExportDim))
                decoded = TextureDecoder.DownsampleRgba8IfNeeded(decoded.Width, decoded.Height, decoded.Rgba8, isNormal, maxExportDim);
            if (decoded is not null)
            {
                string written = TextureDecoder.WriteDecodedTexture(absBase, decoded);
                string ext = Path.GetExtension(written);
                summary.Outputs.Add(new OutputFileRecord(written, "texture"));
                summary.TexturesCopied++;
                emittedAssetMap[texName] = relBase + ext;
                return true;
            }
        }
        return false;
    }

    private bool ConvertMaterialGraph(
        UAsset asset,
        string safeRel,
        string stageAssetsDir,
        ConversionSummary summary,
        Dictionary<string, string> emittedAssetMap)
    {
        var matExport = asset.Exports.OfType<NormalExport>()
            .FirstOrDefault(e => GetExportClassName(asset, e) == "Material");
        if (matExport is null)
            return false;

        string matName = matExport.ObjectName.Value.Value;
        var graphDoc = new LuciaShaderGraphDocument { GraphName = matName };
        var matDesc = new LuciaMaterialDescriptor
        {
            Name = matName,
            DoubleSided = ReadBoolProp(matExport, "TwoSided", false)
        };

        var blendProp = FindProp<BytePropertyData>(matExport, "BlendMode");
        if (blendProp?.EnumValue?.Value?.Value is string bm)
        {
            if (bm.Contains("Masked", StringComparison.OrdinalIgnoreCase)) matDesc.AlphaMode = "Mask";
            else if (bm.Contains("Translucent", StringComparison.OrdinalIgnoreCase)) matDesc.AlphaMode = "Blend";
        }

        var exprToNodeId = new Dictionary<int, string>();
        int nodeIdx = 0;
        bool needEngineInput = false;

        // First pass: translate all UMaterialExpression* exports into @sg-node entries
        for (int i = 0; i < asset.Exports.Count; i++)
        {
            if (asset.Exports[i] is not NormalExport ne)
                continue;
            string cls = GetExportClassName(asset, ne);
            if (!cls.StartsWith("MaterialExpression", StringComparison.Ordinal))
                continue;

            string? sgType = LuciaShaderGraphEmitter.MapUnrealExpressionType(cls);
            if (sgType is null)
            {
                graphDoc.DroppedExpressions.Add(cls);
                continue;
            }

            if (sgType == "EngineInput")
            {
                needEngineInput = true;
                exprToNodeId[i + 1] = "ein";
                continue;
            }

            string nodeId = $"n_{nodeIdx++}";
            exprToNodeId[i + 1] = nodeId;
            float px = ReadIntProp(ne, "MaterialExpressionEditorX", nodeIdx * 180);
            float py = ReadIntProp(ne, "MaterialExpressionEditorY", 120);
            var nParams = new Dictionary<string, string>();

            switch (cls)
            {
                case "MaterialExpressionConstant":
                    nParams["value"] = ReadFloatProp(ne, "R", 0f).ToString("0.####", System.Globalization.CultureInfo.InvariantCulture);
                    break;
                case "MaterialExpressionConstant3Vector":
                {
                    var c = ReadColorProp(ne, "Constant", new Vector3(0.8f, 0.8f, 0.8f));
                    nParams["r"] = c.X.ToString("0.####", System.Globalization.CultureInfo.InvariantCulture);
                    nParams["g"] = c.Y.ToString("0.####", System.Globalization.CultureInfo.InvariantCulture);
                    nParams["b"] = c.Z.ToString("0.####", System.Globalization.CultureInfo.InvariantCulture);
                    break;
                }
                case "MaterialExpressionScalarParameter":
                {
                    string pName = LuciaShaderGraphEmitter.SanitizeIdent(ReadNameOrStringProp(ne, "ParameterName", $"uScalar{nodeIdx}"));
                    float defVal = ReadFloatProp(ne, "DefaultValue", 0.5f);
                    graphDoc.Properties.Add(new ShaderGraphPropertyDef(pName, "float", defVal.ToString("0.####", System.Globalization.CultureInfo.InvariantCulture)));
                    nParams["variableName"] = pName;
                    matDesc.ExtraProperties[pName] = defVal;
                    break;
                }
                case "MaterialExpressionVectorParameter":
                {
                    string pName = LuciaShaderGraphEmitter.SanitizeIdent(ReadNameOrStringProp(ne, "ParameterName", $"uVec{nodeIdx}"));
                    var defCol = ReadColorProp(ne, "DefaultValue", Vector3.One);
                    string defStr = $"{defCol.X:0.####}, {defCol.Y:0.####}, {defCol.Z:0.####}";
                    graphDoc.Properties.Add(new ShaderGraphPropertyDef(pName, "vec3", defStr));
                    nParams["variableName"] = pName;
                    matDesc.ExtraProperties[pName] = new[] { defCol.X, defCol.Y, defCol.Z };
                    break;
                }
                case "MaterialExpressionTextureSample":
                case "MaterialExpressionTextureSampleParameter2D":
                {
                    string? texRef = ReadObjectRefName(asset, ne, "Texture");
                    string slotName = LuciaShaderGraphEmitter.SanitizeIdent(
                        ReadNameOrStringProp(ne, "ParameterName", $"tex_{nodeIdx}"));
                    string texPath = !string.IsNullOrEmpty(texRef) && emittedAssetMap.TryGetValue(texRef, out var p)
                        ? p
                        : (!string.IsNullOrEmpty(texRef) ? $"Textures_Unreal/{texRef}.png" : "");
                    graphDoc.Textures.Add(new ShaderGraphTextureDef(slotName, texPath));
                    nParams["tex"] = slotName;
                    matDesc.Textures[slotName] = texPath;
                    break;
                }
                case "MaterialExpressionFresnel":
                    nParams["power"] = ReadFloatProp(ne, "Exponent", 5f).ToString("0.####", System.Globalization.CultureInfo.InvariantCulture);
                    break;
            }

            graphDoc.Nodes.Add(new ShaderGraphNodeDef(nodeId, sgType, px, py, nParams));
        }

        if (needEngineInput)
            graphDoc.Nodes.Insert(0, new ShaderGraphNodeDef("ein", "EngineInput", 0, 80, new()));

        // Wire internal expression inputs -> Lucia @sg-edge
        for (int i = 0; i < asset.Exports.Count; i++)
        {
            if (asset.Exports[i] is not NormalExport ne || !exprToNodeId.TryGetValue(i + 1, out var dstId))
                continue;
            if (dstId == "ein")
                continue;

            foreach (var prop in ne.Data)
            {
                if (prop is StructPropertyData sd && sd.StructType?.Value?.Value is "ExpressionInput" or "ColorMaterialInput" or "ScalarMaterialInput")
                {
                    int srcExpIdx = ReadIntFromProps(sd.Value, "Expression", 0);
                    if (srcExpIdx == 0)
                        srcExpIdx = ReadObjectIndexFromProps(sd.Value, "Expression");
                    if (srcExpIdx > 0 && exprToNodeId.TryGetValue(srcExpIdx, out var srcId))
                    {
                        string dstPin = MapExpressionInputPin(prop.Name.Value.Value);
                        string srcPin = srcId == "ein" ? "UV0" : "out";
                        graphDoc.Edges.Add(new ShaderGraphEdgeDef(srcId, srcPin, dstId, dstPin));
                    }
                }
            }
        }

        // Add SurfaceOutput sink and wire Material inputs (BaseColor, Metallic, Roughness, Normal, EmissiveColor, Opacity)
        graphDoc.Nodes.Add(new ShaderGraphNodeDef("node_output", "SurfaceOutput", 900, 160, new()));
        (string ueInput, string sgPin)[] rootInputs =
        [
            ("BaseColor", "BaseColor"),
            ("Metallic", "Metallic"),
            ("Roughness", "Roughness"),
            ("Normal", "Normal"),
            ("EmissiveColor", "Emissive"),
            ("AmbientOcclusion", "AmbientOcclusion"),
            ("Opacity", "Opacity")
        ];
        foreach (var (ueIn, sgPin) in rootInputs)
        {
            var sd = FindProp<StructPropertyData>(matExport, ueIn);
            if (sd is null) continue;
            int srcExpIdx = ReadObjectIndexFromProps(sd.Value, "Expression");
            if (srcExpIdx > 0 && exprToNodeId.TryGetValue(srcExpIdx, out var srcId))
            {
                string srcPin = srcId == "ein" ? "WorldNormal" : DefaultOutputPinForNode(graphDoc, srcId);
                graphDoc.Edges.Add(new ShaderGraphEdgeDef(srcId, srcPin, "node_output", sgPin));
            }
        }

        // Emit live unbaked ShaderGraph .glsl when expressions were present
        if (graphDoc.Nodes.Count > 1)
        {
            string sgRel = $"Shaders_Unreal/{safeRel}.glsl";
            string sgAbs = Path.Combine(stageAssetsDir, sgRel);
            LuciaShaderGraphEmitter.WriteGraph(sgAbs, graphDoc);
            summary.Outputs.Add(new OutputFileRecord(sgAbs, "shader_graph"));
            summary.ShaderGraphsGenerated++;
            matDesc.SurfaceShader = sgRel;
        }

        bool hasGraphWind = AssetReferencesWind(asset) ||
            FindProp<StructPropertyData>(matExport, "WorldPositionOffset") is not null;
        if (ShouldAttachVegetationWind(matName, null, hasGraphWind, matDesc.AlphaMode == "Mask"))
            ApplyVegetationWindProperties(matDesc, matName, null);

        string matRel = $"Materials_Unreal/{safeRel}.material";
        string matAbs = Path.Combine(stageAssetsDir, matRel);
        LuciaMaterialEmitter.WriteMaterial(matAbs, matDesc);
        summary.Outputs.Add(new OutputFileRecord(matAbs, "material"));
        summary.MaterialsGenerated++;
        emittedAssetMap[matName] = matRel;
        _emittedMaterials[matName] = matDesc;
        var graphVat = VertexAnimParser.TryExtractVatMetadata(asset, matExport, matName, emittedAssetMap, summary.Diagnostics);
        if (graphVat is not null)
            _vatMaterials[matName] = graphVat;
        return true;
    }

    private bool ConvertMaterialInstance(
        UAsset asset,
        string safeRel,
        string stageAssetsDir,
        ConversionSummary summary,
        Dictionary<string, string> emittedAssetMap)
    {
        var miExport = asset.Exports.OfType<NormalExport>()
            .FirstOrDefault(e => GetExportClassName(asset, e) is "MaterialInstanceConstant" or "MaterialInstance");
        if (miExport is null)
            return false;

        string matName = miExport.ObjectName.Value.Value;
        var desc = new LuciaMaterialDescriptor
        {
            Name = matName,
            BaseColor = [1.0f, 1.0f, 1.0f, 1.0f]
        };

        // Read BasePropertyOverrides (BlendMode, TwoSided, OpacityMaskClipValue)
        var overrides = FindProp<StructPropertyData>(miExport, "BasePropertyOverrides");
        if (overrides is not null)
        {
            var twoSided = overrides.Value.OfType<BoolPropertyData>()
                .FirstOrDefault(p => p.Name.Value.Value == "TwoSided");
            if (twoSided is not null && twoSided.Value)
                desc.DoubleSided = true;
            var blendProp = overrides.Value.OfType<BytePropertyData>()
                .FirstOrDefault(p => p.Name.Value.Value == "BlendMode");
            if (blendProp?.EnumValue?.Value?.Value is string bm)
            {
                if (bm.Contains("Masked", StringComparison.OrdinalIgnoreCase)) desc.AlphaMode = "Mask";
                else if (bm.Contains("Translucent", StringComparison.OrdinalIgnoreCase)) desc.AlphaMode = "Blend";
            }
            float clipVal = ReadFloatFromProps(overrides.Value, "OpacityMaskClipValue", -1f);
            if (clipVal > 0f && clipVal < 1f)
                desc.AlphaCutoff = clipVal;
        }

        string? parentName = ReadObjectRefName(asset, miExport, "Parent");
        bool isSolidOpaqueProp = IsSolidOpaquePropMaterial(matName);
        bool isMaskedFoliage = !isSolidOpaqueProp && LooksLikeMaskedFoliageMaterial(matName, parentName);
        if (isSolidOpaqueProp)
        {
            // Solid structural props (logs, stumps, rocks, ground slabs, stems/twigs) must stay Opaque
            // even when their Unreal parent shader declares BLEND_Masked for dithered LOD transitions or
            // optional moss/skirt masks — otherwise alpha testing punches holes through solid geometry.
            desc.AlphaMode = "Opaque";
            desc.DoubleSided = false;
        }
        else if (isMaskedFoliage)
        {
            desc.AlphaMode = "Mask";
            desc.AlphaCutoff = desc.AlphaCutoff > 0.05f && desc.AlphaCutoff < 0.45f ? desc.AlphaCutoff : 0.25f;
            desc.DoubleSided = true;
        }

        bool explicitMetallic = false;
        float? explicitReliefDepth = null;
        bool hasExplicitWindParam = AssetReferencesWind(asset);
        var layerTilings = new Dictionary<string, float>(StringComparer.OrdinalIgnoreCase);
        if (FindProp<ArrayPropertyData>(miExport, "ScalarParameterValues")?.Value is { } scalars)
        {
            foreach (var entry in scalars.OfType<StructPropertyData>())
            {
                string pName = ReadParamInfoName(entry);
                float val = ReadFloatFromProps(entry.Value, "ParameterValue", 0f);
                if (pName.Contains("Wind", StringComparison.OrdinalIgnoreCase) ||
                    pName.Contains("Sway", StringComparison.OrdinalIgnoreCase))
                    hasExplicitWindParam = true;

                if (pName.Contains("HeightRatio", StringComparison.OrdinalIgnoreCase) ||
                    pName.Contains("ParallaxHeight", StringComparison.OrdinalIgnoreCase) ||
                    pName.Contains("ParallaxScale", StringComparison.OrdinalIgnoreCase) ||
                    pName.Contains("DisplacementScale", StringComparison.OrdinalIgnoreCase) ||
                    pName.Contains("POM_Height", StringComparison.OrdinalIgnoreCase) ||
                    pName.Equals("ReliefDepth", StringComparison.OrdinalIgnoreCase))
                {
                    if (val > 0.0005f)
                        explicitReliefDepth = System.Math.Clamp(val, 0.005f, 0.05f);
                }

                if (TryExtractLayerSuffix(pName, out string tLayerKey) &&
                    (pName.Contains("Til", StringComparison.OrdinalIgnoreCase) ||
                     pName.Contains("Scale", StringComparison.OrdinalIgnoreCase)) &&
                    val > 0.0001f)
                {
                    layerTilings[tLayerKey] = val;
                }

                if (pName.Contains("Rough", StringComparison.OrdinalIgnoreCase) &&
                    !pName.Contains("Min", StringComparison.OrdinalIgnoreCase) &&
                    !pName.Contains("Max", StringComparison.OrdinalIgnoreCase) &&
                    !pName.Contains("Contrast", StringComparison.OrdinalIgnoreCase))
                {
                    desc.Roughness = System.Math.Clamp(val, 0.04f, 1.0f);
                }
                else if (pName.Contains("Metal", StringComparison.OrdinalIgnoreCase))
                {
                    desc.Metallic = System.Math.Clamp(val, 0.0f, 1.0f);
                    explicitMetallic = true;
                }
                else if (pName.Equals("Opacity", StringComparison.OrdinalIgnoreCase))
                {
                    desc.Opacity = System.Math.Clamp(val, 0.0f, 1.0f);
                }
                else if (!string.IsNullOrEmpty(pName))
                {
                    desc.ExtraProperties[pName] = val;
                }
            }
        }

        if (FindProp<ArrayPropertyData>(miExport, "VectorParameterValues")?.Value is { } vectors)
        {
            foreach (var entry in vectors.OfType<StructPropertyData>())
            {
                string pName = ReadParamInfoName(entry);
                if (pName.Contains("Control", StringComparison.OrdinalIgnoreCase) ||
                    pName.Contains("Contrast", StringComparison.OrdinalIgnoreCase) ||
                    pName.Contains("Brightness", StringComparison.OrdinalIgnoreCase) ||
                    pName.Contains("Desaturat", StringComparison.OrdinalIgnoreCase) ||
                    pName.Contains("Subsurface", StringComparison.OrdinalIgnoreCase) ||
                    pName.Contains("SSS", StringComparison.OrdinalIgnoreCase) ||
                    pName.Contains("Mask", StringComparison.OrdinalIgnoreCase) ||
                    pName.Contains("Wind", StringComparison.OrdinalIgnoreCase))
                    continue;

                var col = ReadColorFromProps(entry.Value, "ParameterValue", Vector3.One);
                if (pName.Contains("BaseColor", StringComparison.OrdinalIgnoreCase) ||
                    pName.Contains("Albedo", StringComparison.OrdinalIgnoreCase))
                {
                    if (col.X + col.Y + col.Z > 0.02f)
                        desc.BaseColor = [col.X, col.Y, col.Z, 1f];
                }
                else if (pName.Contains("Emissive", StringComparison.OrdinalIgnoreCase))
                {
                    desc.Emissive = [col.X, col.Y, col.Z];
                    desc.EmissionLuminance = 203f;
                }
            }
        }

        bool usesNonMetallicPackedMap = false;
        string? primaryOrmTexRef = null;
        var terrainLayerMap = new Dictionary<string, TerrainLayerMaterialDef>(StringComparer.OrdinalIgnoreCase);
        var terrainLayerOrder = new List<string>();
        if (FindProp<ArrayPropertyData>(miExport, "TextureParameterValues")?.Value is { } textures)
        {
            foreach (var entry in textures.OfType<StructPropertyData>())
            {
                string pName = ReadParamInfoName(entry);
                string? texRef = ReadObjectRefNameFromProps(asset, entry.Value, "ParameterValue");
                if (string.IsNullOrEmpty(texRef)) continue;
                string texPath = emittedAssetMap.TryGetValue(texRef, out var p) ? p : $"Textures_Unreal/{texRef}.png";
                string? slot = MapTextureSlotName(pName, texRef);
                if (slot is null) continue;
                if (slot == "heightMap" && !emittedAssetMap.ContainsKey(texRef))
                    continue;
                if (pName.Contains("ORH", StringComparison.OrdinalIgnoreCase) ||
                    pName.Contains("ORD", StringComparison.OrdinalIgnoreCase) ||
                    texRef.Contains("_ORH", StringComparison.OrdinalIgnoreCase) ||
                    texRef.Contains("_ORD", StringComparison.OrdinalIgnoreCase))
                    usesNonMetallicPackedMap = true;

                // Collect multi-layer texture sets (e.g., Base Color_A..E, Normal_A..E, ORM_A..E)
                if (TryExtractLayerSuffix(pName, out string layerKey))
                {
                    if (!terrainLayerMap.TryGetValue(layerKey, out var lDef))
                    {
                        lDef = new TerrainLayerMaterialDef { Name = $"Layer_{layerKey}" };
                        terrainLayerMap[layerKey] = lDef;
                        terrainLayerOrder.Add(layerKey);
                    }
                    if (slot == "albedoMap" && string.IsNullOrEmpty(lDef.AlbedoTexture))
                    {
                        lDef.AlbedoTexture = texPath;
                        lDef.Name = Path.GetFileNameWithoutExtension(texPath);
                    }
                    else if (slot == "normalMap" && string.IsNullOrEmpty(lDef.NormalTexture))
                    {
                        lDef.NormalTexture = texPath;
                    }
                    else if (slot == "metallicRoughnessMap" && string.IsNullOrEmpty(lDef.OrmTexture))
                    {
                        lDef.OrmTexture = texPath;
                    }
                }

                // Keep first valid primary map per slot (preferring 00_ / primary / ZL - / Layer A)
                bool isPrimary = pName.StartsWith("00_", StringComparison.Ordinal) ||
                                 pName.StartsWith("ZL", StringComparison.OrdinalIgnoreCase) ||
                                 pName.EndsWith("_A", StringComparison.OrdinalIgnoreCase);
                if (!desc.Textures.ContainsKey(slot) || isPrimary)
                {
                    desc.Textures[slot] = texPath;
                    if (slot == "metallicRoughnessMap")
                        primaryOrmTexRef = texRef;
                    if (_udimTextureGrids.TryGetValue(texRef, out var udimGrid) &&
                        (udimGrid.GridW > 1 || udimGrid.GridH > 1))
                    {
                        desc.TextureTilings[slot] = [1.0f / udimGrid.GridW, 1.0f / udimGrid.GridH];
                    }
                    else
                    {
                        desc.TextureTilings.Remove(slot);
                    }
                }
            }
        }

        // Populate structured multi-layer terrain materials with relative authored tiling multipliers
        if (terrainLayerOrder.Count > 0)
        {
            float refTiling = layerTilings.Values.Where(v => v > 0.0001f).DefaultIfEmpty(1.0f).Max();
            foreach (string key in terrainLayerOrder)
            {
                var lDef = terrainLayerMap[key];
                if (string.IsNullOrEmpty(lDef.AlbedoTexture))
                    continue;
                if (layerTilings.TryGetValue(key, out float rawT) && rawT > 0.0001f && refTiling > 0.0001f)
                    lDef.Tiling = System.Math.Clamp(rawT / refTiling, 0.25f, 4.0f);
                else
                    lDef.Tiling = 1.0f;
                lDef.HexTiling = true;
                lDef.OrmHasMetallic = false;
                desc.TerrainLayers.Add(lDef);
            }
        }

        if (usesNonMetallicPackedMap && !explicitMetallic)
            desc.Metallic = 0.0f; // B channel of ORH/ORD/ORDF is Height/Displacement, not Metallic
        if (desc.Textures.ContainsKey("metallicRoughnessMap"))
            desc.Roughness = 1.0f;
        // When an authored albedoMap is bound, keep baseColor neutral white so dark shader-graph
        // tint parameters (e.g., subsurface/overlay tints) do not crush the albedo texture.
        if (desc.Textures.ContainsKey("albedoMap"))
            desc.BaseColor = [1.0f, 1.0f, 1.0f, 1.0f];
        else if (matName.Contains("Twig", StringComparison.OrdinalIgnoreCase) ||
                 matName.Contains("Stem", StringComparison.OrdinalIgnoreCase) ||
                 matName.Contains("Stalk", StringComparison.OrdinalIgnoreCase))
        {
            // Procedural stem/twig materials whose only texture was a gradient/tint mask should
            // render as natural woodland stems rather than flat white or mask-RGB noise.
            if (desc.BaseColor[0] > 0.85f && desc.BaseColor[1] > 0.85f && desc.BaseColor[2] > 0.85f)
                desc.BaseColor = [0.16f, 0.24f, 0.11f, 1.0f];
            desc.Roughness = 0.78f;
        }

        // Attach Lucia's native foliage wind vertex modifier automatically to vegetation materials
        bool hasWindModifier = ShouldAttachVegetationWind(matName, parentName, hasExplicitWindParam, isMaskedFoliage);
        if (hasWindModifier)
            ApplyVegetationWindProperties(desc, matName, parentName);

        // Wire Lucia native Parallax Occlusion Mapping (standard_pbr.glsl `heightMap` + `reliefDepth`)
        // from standalone height/displacement maps or the extracted Blue channel of packed ORD/ORDF/ORH maps.
        // Never combine POM with vertex-animated foliage_wind.glsl or curved tree bark cylinders (where
        // grazing-angle relief depth rejection punches vertical silhouette holes), thin masked foliage, or Blend.
        bool isCurvedBark = matName.Contains("Bark", StringComparison.OrdinalIgnoreCase) ||
                            matName.Contains("Trunk", StringComparison.OrdinalIgnoreCase);
        bool allowParallax = !isMaskedFoliage &&
                             !hasWindModifier &&
                             !isCurvedBark &&
                             !desc.AlphaMode.Equals("Blend", StringComparison.OrdinalIgnoreCase) &&
                             desc.SurfaceShader.Equals("Surfaces/standard_pbr.glsl", StringComparison.OrdinalIgnoreCase);
        if (!allowParallax)
        {
            desc.Textures.Remove("heightMap");
            desc.TextureTilings.Remove("heightMap");
        }
        else
        {
            if (!desc.Textures.ContainsKey("heightMap") &&
                !string.IsNullOrEmpty(primaryOrmTexRef) &&
                _packedHeightMaps.TryGetValue(primaryOrmTexRef, out string? packedHeightRel))
            {
                desc.Textures["heightMap"] = packedHeightRel;
                if (desc.TextureTilings.TryGetValue("metallicRoughnessMap", out var ormTiling))
                    desc.TextureTilings["heightMap"] = ormTiling;
            }
            if (desc.Textures.ContainsKey("heightMap"))
                desc.ExtraProperties["reliefDepth"] = explicitReliefDepth ?? 0.025f;
        }

        // Translucent water materials without explicit opacity should render as reflective
        // semi-transparent water rather than opaque solid slabs.
        if (desc.AlphaMode.Equals("Blend", StringComparison.OrdinalIgnoreCase) &&
            matName.Contains("Water", StringComparison.OrdinalIgnoreCase) &&
            !desc.Textures.ContainsKey("albedoMap"))
        {
            if (desc.Opacity >= 0.95f)
                desc.Opacity = 0.35f;
            desc.Roughness = 0.08f;
            desc.DoubleSided = true;
            desc.BaseColor = [0.16f, 0.30f, 0.36f, desc.Opacity];
        }

        string matRel = $"Materials_Unreal/{safeRel}.material";
        string matAbs = Path.Combine(stageAssetsDir, matRel);
        LuciaMaterialEmitter.WriteMaterial(matAbs, desc);
        summary.Outputs.Add(new OutputFileRecord(matAbs, "material"));
        summary.MaterialsGenerated++;
        emittedAssetMap[matName] = matRel;
        _emittedMaterials[matName] = desc;
        var instVat = VertexAnimParser.TryExtractVatMetadata(asset, miExport, matName, emittedAssetMap, summary.Diagnostics);
        if (instVat is not null)
            _vatMaterials[matName] = instVat;
        return true;
    }

    private bool ConvertProceduralAsset(
        UAsset asset,
        string safeRel,
        string stageAssetsDir,
        ConversionSummary summary,
        Dictionary<string, string> emittedAssetMap)
    {
        var doc = new LuciaProceduralGraphDocument();
        string primaryName = Path.GetFileNameWithoutExtension(safeRel);
        var exportToNodeId = new Dictionary<int, string>();
        int idx = 0;

        bool hasPcg = asset.Exports.Any(e => GetExportClassName(asset, e).StartsWith("PCG", StringComparison.Ordinal));
        doc.SourceKind = hasPcg ? "PCG" : "GeometryScript";

        if (hasPcg)
        {
            // Map PCG settings exports to Lucia procedural_geometry nodes
            for (int i = 0; i < asset.Exports.Count; i++)
            {
                if (asset.Exports[i] is not NormalExport ne)
                    continue;
                string cls = GetExportClassName(asset, ne);
                if (cls == "PCGGraph")
                    primaryName = ne.ObjectName.Value.Value;

                string? mapped = LuciaProceduralGraphEmitter.MapPcgNodeType(cls);
                if (mapped is null)
                    continue;

                string nodeId = $"pcg_{idx++}";
                exportToNodeId[i + 1] = nodeId;
                var node = doc.AddNode(nodeId, mapped, idx * 220f, 100f, DefaultPinsForProceduralNode(mapped));

                switch (mapped)
                {
                    case "SurfaceSampler":
                        node.Parameters["pointsPerSquareMeter"] = ReadFloatProp(ne, "PointsPerSquaredMeter", 0.1f);
                        node.Parameters["looseness"] = ReadFloatProp(ne, "Looseness", 1.0f);
                        break;
                    case "SplineSampler":
                        node.Parameters["spacing"] = MathF.Max(0.1f, ReadFloatProp(ne, "DimensionOnSpline", 200f) * UnrealTransform.CmToMeters);
                        break;
                    case "DensityFilter":
                        node.Parameters["lowerBound"] = ReadFloatProp(ne, "LowerBound", 0.5f);
                        node.Parameters["upperBound"] = ReadFloatProp(ne, "UpperBound", 1.0f);
                        node.Parameters["invert"] = ReadBoolProp(ne, "bInvertFilter", false);
                        break;
                    case "TransformPoints":
                    {
                        var rotMin = ReadVec3Prop(ne, "RotationMin", Vector3.Zero);
                        var rotMax = ReadVec3Prop(ne, "RotationMax", new Vector3(0, 360, 0));
                        var sclMin = ReadVec3Prop(ne, "ScaleMin", Vector3.One);
                        var sclMax = ReadVec3Prop(ne, "ScaleMax", Vector3.One);
                        node.Parameters["rotationMinY"] = rotMin.Z;
                        node.Parameters["rotationMaxY"] = rotMax.Z;
                        node.Parameters["scaleMinX"] = sclMin.X;
                        node.Parameters["scaleMaxX"] = sclMax.X;
                        node.Parameters["uniformScale"] = ReadBoolProp(ne, "bUniformScale", true);
                        break;
                    }
                    case "MeshInstanceSpawner":
                    {
                        var meshList = ExtractPcgSpawnerMeshes(asset, ne, emittedAssetMap);
                        if (meshList.Count > 0)
                            node.Parameters["meshes"] = meshList;
                        break;
                    }
                }
            }

            // Chain PCG nodes cleanly if explicit PCGEdge objects weren't serialized
            if (doc.Nodes.Count > 0)
            {
                for (int n = 0; n + 1 < doc.Nodes.Count; n++)
                    doc.AddLink(doc.Nodes[n].Id, "out", doc.Nodes[n + 1].Id, "points");

                var outNode = doc.AddNode("out_0", "GeometryOutput", (doc.Nodes.Count + 1) * 220f, 100f,
                    [new ProceduralGraphPin("in", "in", "any", "In")]);
                doc.AddLink(doc.Nodes[^2].Id, "out", outNode.Id, "in");
            }
        }
        else
        {
            // Geometry Script / Construction Script blueprint: scan K2Node_CallFunction / properties
            for (int i = 0; i < asset.Exports.Count; i++)
            {
                if (asset.Exports[i] is not NormalExport ne)
                    continue;
                string cls = GetExportClassName(asset, ne);
                if (cls is "Blueprint" or "BlueprintGeneratedClass")
                    primaryName = ne.ObjectName.Value.Value;

                string fnName = ReadNameOrStringProp(ne, "FunctionName", "");
                if (string.IsNullOrEmpty(fnName))
                {
                    var fnRef = FindProp<StructPropertyData>(ne, "FunctionReference");
                    if (fnRef is not null)
                        fnName = ReadNameOrStringFromProps(fnRef.Value, "MemberName", "");
                }
                if (string.IsNullOrEmpty(fnName))
                    continue;

                string? mapped = LuciaProceduralGraphEmitter.MapGeometryScriptFunction(fnName);
                if (mapped is null)
                    continue;

                string nodeId = $"gs_{idx++}";
                var node = doc.AddNode(nodeId, mapped, idx * 220f, 100f, DefaultPinsForProceduralNode(mapped));
                if (mapped == "PrimitiveBox")
                {
                    node.Parameters["sizeX"] = ReadFloatProp(ne, "DimensionX", 100f) * UnrealTransform.CmToMeters;
                    node.Parameters["sizeY"] = ReadFloatProp(ne, "DimensionZ", 100f) * UnrealTransform.CmToMeters;
                    node.Parameters["sizeZ"] = ReadFloatProp(ne, "DimensionY", 100f) * UnrealTransform.CmToMeters;
                }
                else if (mapped == "ExtrudeFaces")
                {
                    node.Parameters["distance"] = ReadFloatProp(ne, "Distance", 50f) * UnrealTransform.CmToMeters;
                }
                else if (mapped == "BevelEdges")
                {
                    node.Parameters["width"] = ReadFloatProp(ne, "BevelDistance", 5f) * UnrealTransform.CmToMeters;
                }
            }

            if (doc.Nodes.Count > 0)
            {
                for (int n = 0; n + 1 < doc.Nodes.Count; n++)
                    doc.AddLink(doc.Nodes[n].Id, "out", doc.Nodes[n + 1].Id, "mesh");

                var outNode = doc.AddNode("out_0", "GeometryOutput", (doc.Nodes.Count + 1) * 220f, 100f,
                    [new ProceduralGraphPin("in", "in", "any", "In")]);
                doc.AddLink(doc.Nodes[^2].Id, "out", outNode.Id, "in");
            }
        }

        if (doc.Nodes.Count == 0)
            return false;

        string relOut = $"Procedural_Unreal/{safeRel}.graph";
        string absOut = Path.Combine(stageAssetsDir, relOut);
        LuciaProceduralGraphEmitter.WriteGraph(absOut, doc);
        summary.Outputs.Add(new OutputFileRecord(absOut, "procedural_graph"));
        summary.ProceduralGraphsGenerated++;
        emittedAssetMap[primaryName] = relOut;
        return true;
    }

    private static LuciaProceduralGraphDocument BuildDefaultPcgGraphFromComponent(
        UAsset asset,
        NormalExport pcgComp,
        Dictionary<string, string> emittedAssetMap)
    {
        var doc = new LuciaProceduralGraphDocument { SourceKind = "PCG" };
        var sampler = doc.AddNode("pcg_sampler", "SurfaceSampler", 0, 100, DefaultPinsForProceduralNode("SurfaceSampler"));
        sampler.Parameters["pointsPerSquareMeter"] = ReadFloatProp(pcgComp, "PointsPerSquaredMeter", 0.1f);
        var filter = doc.AddNode("pcg_filter", "DensityFilter", 240, 100, DefaultPinsForProceduralNode("DensityFilter"));
        filter.Parameters["lowerBound"] = 0.4f;
        var spawner = doc.AddNode("pcg_spawn", "MeshInstanceSpawner", 480, 100, DefaultPinsForProceduralNode("MeshInstanceSpawner"));
        var meshes = ExtractPcgSpawnerMeshes(asset, pcgComp, emittedAssetMap);
        if (meshes.Count > 0)
            spawner.Parameters["meshes"] = meshes;
        var output = doc.AddNode("out_0", "GeometryOutput", 720, 100, [new ProceduralGraphPin("in", "in", "any", "In")]);
        doc.AddLink("pcg_sampler", "out", "pcg_filter", "points");
        doc.AddLink("pcg_filter", "out", "pcg_spawn", "points");
        doc.AddLink("pcg_spawn", "out", "out_0", "in");
        return doc;
    }

    private static List<string> ExtractPcgSpawnerMeshes(
        UAsset asset,
        NormalExport ne,
        Dictionary<string, string> emittedAssetMap)
    {
        var meshes = new List<string>();
        string? direct = ReadObjectRefName(asset, ne, "StaticMesh");
        if (!string.IsNullOrEmpty(direct))
            meshes.Add(ResolveModelPath(direct, emittedAssetMap));

        if (FindProp<ArrayPropertyData>(ne, "MeshEntries")?.Value is { } entries)
        {
            foreach (var entry in entries.OfType<StructPropertyData>())
            {
                string? m = ReadObjectRefNameFromProps(asset, entry.Value, "StaticMesh");
                if (!string.IsNullOrEmpty(m))
                    meshes.Add(ResolveModelPath(m, emittedAssetMap));
            }
        }
        return meshes;
    }

    private static bool LooksLikeProceduralBlueprint(UAsset asset)
    {
        foreach (var exp in asset.Exports)
        {
            if (exp is not NormalExport ne) continue;
            string cls = GetExportClassName(asset, ne);
            if (cls.Contains("PCG", StringComparison.OrdinalIgnoreCase) ||
                cls.Contains("DynamicMesh", StringComparison.OrdinalIgnoreCase) ||
                cls.Contains("GeometryScript", StringComparison.OrdinalIgnoreCase))
                return true;
            string fn = ReadNameOrStringProp(ne, "FunctionName", "");
            if (!string.IsNullOrEmpty(fn) && LuciaProceduralGraphEmitter.MapGeometryScriptFunction(fn) is not null)
                return true;
            var fnRef = FindProp<StructPropertyData>(ne, "FunctionReference");
            if (fnRef is not null)
            {
                string member = ReadNameOrStringFromProps(fnRef.Value, "MemberName", "");
                if (!string.IsNullOrEmpty(member) && LuciaProceduralGraphEmitter.MapGeometryScriptFunction(member) is not null)
                    return true;
            }
        }
        return false;
    }

    private static List<Vector3> ExtractSplinePoints(NormalExport splineComp)
    {
        var pts = new List<Vector3>();
        var curves = FindProp<StructPropertyData>(splineComp, "SplineCurves");
        var posCurve = curves is not null
            ? curves.Value.OfType<StructPropertyData>().FirstOrDefault(p => p.Name.Value.Value == "Position")
            : FindProp<StructPropertyData>(splineComp, "Position");

        var pointsArr = posCurve?.Value.OfType<ArrayPropertyData>()
            .FirstOrDefault(p => p.Name.Value.Value == "Points")
            ?? FindProp<ArrayPropertyData>(splineComp, "SplinePoints");

        if (pointsArr?.Value is null)
            return pts;

        foreach (var item in pointsArr.Value)
        {
            if (item is StructPropertyData sd)
            {
                var outVal = sd.Value.OfType<StructPropertyData>()
                    .FirstOrDefault(p => p.Name.Value.Value is "OutVal" or "Position");
                if (outVal is not null && TryExtractVector3(outVal, out var uePos))
                    pts.Add(UnrealTransform.PositionToLucia(uePos));
                else if (TryExtractVector3(sd, out var directPos))
                    pts.Add(UnrealTransform.PositionToLucia(directPos));
            }
        }
        return pts;
    }

    private static ushort[] ExtractLandscapeHeights(NormalExport landscapeExp, int w, int h)
    {
        var heights = new ushort[w * h];
        Array.Fill(heights, (ushort)32768); // Unreal landscape neutral mid-height = 32768
        if (landscapeExp.Extras is { Length: >= 2 })
        {
            int count = System.Math.Min(heights.Length, landscapeExp.Extras.Length / 2);
            for (int i = 0; i < count; i++)
                heights[i] = (ushort)(landscapeExp.Extras[i * 2] | (landscapeExp.Extras[i * 2 + 1] << 8));
        }
        return heights;
    }

    private static void ReadUnrealTransform(
        NormalExport ne,
        out Vector3 pos,
        out Quaternion rot,
        out Vector3 scale,
        out bool foundAny)
    {
        pos = Vector3.Zero;
        rot = Quaternion.Identity;
        scale = Vector3.One;
        foundAny = false;

        var locProp = FindProp<StructPropertyData>(ne, "RelativeLocation");
        if (locProp is not null && TryExtractVector3(locProp, out var ueLoc))
        {
            pos = UnrealTransform.PositionToLucia(ueLoc);
            foundAny = true;
        }

        var rotProp = FindProp<StructPropertyData>(ne, "RelativeRotation");
        if (rotProp is not null && TryExtractRotator(rotProp, out float pitch, out float yaw, out float roll))
        {
            rot = UnrealTransform.RotatorToLucia(pitch, yaw, roll);
            foundAny = true;
        }

        var sclProp = FindProp<StructPropertyData>(ne, "RelativeScale3D");
        if (sclProp is not null && TryExtractVector3(sclProp, out var ueScl))
        {
            scale = UnrealTransform.ScaleToLucia(ueScl);
            foundAny = true;
        }
    }

    private static bool TryExtractVector3(StructPropertyData sd, out Vector3 vec)
    {
        vec = Vector3.Zero;
        foreach (var child in sd.Value)
        {
            if (child is VectorPropertyData vp)
            {
                vec = new Vector3((float)vp.Value.X, (float)vp.Value.Y, (float)vp.Value.Z);
                return true;
            }
        }
        float? x = null, y = null, z = null;
        foreach (var child in sd.Value)
        {
            string n = child.Name.Value.Value;
            float? f = child switch
            {
                FloatPropertyData fp => fp.Value,
                DoublePropertyData dp => (float)dp.Value,
                _ => null
            };
            if (!f.HasValue) continue;
            if (n == "X") x = f;
            else if (n == "Y") y = f;
            else if (n == "Z") z = f;
        }
        if (x.HasValue || y.HasValue || z.HasValue)
        {
            vec = new Vector3(x ?? 0f, y ?? 0f, z ?? 0f);
            return true;
        }
        return false;
    }

    private static bool TryExtractRotator(StructPropertyData sd, out float pitch, out float yaw, out float roll)
    {
        pitch = yaw = roll = 0f;
        foreach (var child in sd.Value)
        {
            if (child is RotatorPropertyData rp)
            {
                pitch = (float)rp.Value.Pitch;
                yaw = (float)rp.Value.Yaw;
                roll = (float)rp.Value.Roll;
                return true;
            }
        }
        bool found = false;
        foreach (var child in sd.Value)
        {
            string n = child.Name.Value.Value;
            float? f = child switch
            {
                FloatPropertyData fp => fp.Value,
                DoublePropertyData dp => (float)dp.Value,
                _ => null
            };
            if (!f.HasValue) continue;
            if (n == "Pitch") { pitch = f.Value; found = true; }
            else if (n == "Yaw") { yaw = f.Value; found = true; }
            else if (n == "Roll") { roll = f.Value; found = true; }
        }
        return found;
    }

    private static string GetExportClassName(UAsset asset, Export exp)
    {
        if (exp.ClassIndex.IsImport())
            return exp.ClassIndex.ToImport(asset).ObjectName.Value.Value;
        if (exp.ClassIndex.IsExport())
            return exp.ClassIndex.ToExport(asset).ObjectName.Value.Value;
        return "";
    }

    private static T? FindProp<T>(NormalExport ne, string name) where T : PropertyData =>
        ne.Data.OfType<T>().FirstOrDefault(p => p.Name.Value.Value.Equals(name, StringComparison.OrdinalIgnoreCase));

    private static float ReadFloatProp(NormalExport ne, string name, float fallback) =>
        ReadFloatFromProps(ne.Data, name, fallback);

    private static float ReadFloatFromProps(IEnumerable<PropertyData> props, string name, float fallback)
    {
        foreach (var p in props)
        {
            if (!p.Name.Value.Value.Equals(name, StringComparison.OrdinalIgnoreCase)) continue;
            if (p is FloatPropertyData fp) return fp.Value;
            if (p is DoublePropertyData dp) return (float)dp.Value;
            if (p is IntPropertyData ip) return ip.Value;
        }
        return fallback;
    }

    private static int ReadIntProp(NormalExport ne, string name, int fallback) =>
        ReadIntFromProps(ne.Data, name, fallback);

    private static int ReadIntFromProps(IEnumerable<PropertyData> props, string name, int fallback)
    {
        foreach (var p in props)
        {
            if (!p.Name.Value.Value.Equals(name, StringComparison.OrdinalIgnoreCase)) continue;
            if (p is IntPropertyData ip) return ip.Value;
            if (p is UInt32PropertyData up) return (int)up.Value;
        }
        return fallback;
    }

    private static bool ReadBoolProp(NormalExport ne, string name, bool fallback)
    {
        var bp = FindProp<BoolPropertyData>(ne, name);
        return bp is not null ? bp.Value : fallback;
    }

    private static string ReadNameOrStringProp(NormalExport ne, string name, string fallback) =>
        ReadNameOrStringFromProps(ne.Data, name, fallback);

    private static string ReadNameOrStringFromProps(IEnumerable<PropertyData> props, string name, string fallback)
    {
        foreach (var p in props)
        {
            if (!p.Name.Value.Value.Equals(name, StringComparison.OrdinalIgnoreCase)) continue;
            if (p is NamePropertyData np && np.Value?.Value?.Value is string ns) return ns;
            if (p is StrPropertyData sp && sp.Value?.Value is string ss) return ss;
        }
        return fallback;
    }

    private static Vector3 ReadVec3Prop(NormalExport ne, string name, Vector3 fallback)
    {
        var sd = FindProp<StructPropertyData>(ne, name);
        return sd is not null && TryExtractVector3(sd, out var v) ? v : fallback;
    }

    private static Vector3 ReadColorProp(NormalExport ne, string name, Vector3 fallback) =>
        ReadColorFromProps(ne.Data, name, fallback);

    private static Vector3 ReadColorFromProps(IEnumerable<PropertyData> props, string name, Vector3 fallback)
    {
        var sd = props.OfType<StructPropertyData>()
            .FirstOrDefault(p => p.Name.Value.Value.Equals(name, StringComparison.OrdinalIgnoreCase));
        if (sd is null) return fallback;
        foreach (var child in sd.Value)
        {
            if (child is LinearColorPropertyData lc)
                return new Vector3(lc.Value.R, lc.Value.G, lc.Value.B);
            if (child is ColorPropertyData col)
                return new Vector3(col.Value.R / 255f, col.Value.G / 255f, col.Value.B / 255f);
        }
        return fallback;
    }

    private static int ReadObjectIndexFromProps(IEnumerable<PropertyData> props, string name)
    {
        var op = props.OfType<ObjectPropertyData>()
            .FirstOrDefault(p => p.Name.Value.Value.Equals(name, StringComparison.OrdinalIgnoreCase));
        return op?.Value?.Index ?? 0;
    }

    private static string? ReadObjectRefName(UAsset asset, NormalExport ne, string propName) =>
        ReadObjectRefNameFromProps(asset, ne.Data, propName);

    private static string? ReadObjectRefNameFromProps(UAsset asset, IEnumerable<PropertyData> props, string propName)
    {
        var op = props.OfType<ObjectPropertyData>()
            .FirstOrDefault(p => p.Name.Value.Value.Equals(propName, StringComparison.OrdinalIgnoreCase));
        if (op is null || op.Value.IsNull())
            return null;
        if (op.Value.IsImport())
            return op.Value.ToImport(asset).ObjectName.Value.Value;
        if (op.Value.IsExport())
            return op.Value.ToExport(asset).ObjectName.Value.Value;
        return null;
    }

    private static string? ReadFirstMaterialOverride(UAsset asset, NormalExport meshComp)
    {
        var arr = FindProp<ArrayPropertyData>(meshComp, "OverrideMaterials");
        if (arr?.Value is null) return null;
        foreach (var op in arr.Value.OfType<ObjectPropertyData>())
        {
            if (op.Value.IsImport()) return op.Value.ToImport(asset).ObjectName.Value.Value;
            if (op.Value.IsExport()) return op.Value.ToExport(asset).ObjectName.Value.Value;
        }
        return null;
    }

    private static string ReadParamInfoName(StructPropertyData entry)
    {
        var info = entry.Value.OfType<StructPropertyData>()
            .FirstOrDefault(p => p.Name.Value.Value == "ParameterInfo");
        if (info is not null)
            return ReadNameOrStringFromProps(info.Value, "Name", "");
        return ReadNameOrStringFromProps(entry.Value, "ParameterName", "");
    }

    private static string? MapUnrealBuiltinPrimitive(string ueMeshName) => ueMeshName.Trim() switch
    {
        "Plane" or "Shape_Plane" => "Plane",
        "Cube" or "Shape_Cube" => "Cube",
        "Sphere" or "Shape_Sphere" => "Sphere",
        "Cylinder" or "Shape_Cylinder" => "Cylinder",
        "Cone" or "Shape_Cone" => "Cone",
        _ => null
    };

    private static string ResolveModelPath(string ueMeshName, Dictionary<string, string> emittedAssetMap) =>
        emittedAssetMap.TryGetValue(ueMeshName, out var rel) ? rel : $"Models_Unreal/{SanitizeFileName(ueMeshName)}.glb";

    private static bool TryCompositeUdimBlocks(
        StructPropertyData sourceStruct,
        int baseWidth,
        int baseHeight,
        string format,
        bool isNormal,
        byte[] payload,
        string pngOutPath,
        out int gridW,
        out int gridH)
    {
        gridW = 1;
        gridH = 1;

        var offsetsProp = sourceStruct.Value.OfType<ArrayPropertyData>()
            .FirstOrDefault(p => p.Name.Value.Value == "BlockDataOffsets");
        var blocksProp = sourceStruct.Value.OfType<ArrayPropertyData>()
            .FirstOrDefault(p => p.Name.Value.Value == "Blocks");
        if (offsetsProp?.Value is null || offsetsProp.Value.Length <= 1)
            return false;

        var offsets = new List<long>(offsetsProp.Value.Length);
        foreach (var item in offsetsProp.Value)
        {
            long off = item switch
            {
                Int64PropertyData i64 => i64.Value,
                UInt64PropertyData u64 => (long)u64.Value,
                IntPropertyData i32 => i32.Value,
                _ => -1L
            };
            if (off < 0 || off >= payload.Length)
                return false;
            offsets.Add(off);
        }

        var rawBlocks = new List<(int Bx, int By, int Sw, int Sh)>();
        if (blocksProp?.Value is not null)
        {
            foreach (var st in blocksProp.Value.OfType<StructPropertyData>())
            {
                int bx = ReadIntFromProps(st.Value, "BlockX", 0);
                int by = ReadIntFromProps(st.Value, "BlockY", 0);
                int sw = ReadIntFromProps(st.Value, "SizeX", baseWidth);
                int sh = ReadIntFromProps(st.Value, "SizeY", baseHeight);
                if (bx >= 0 && by >= 0 && bx < 16 && by < 16 && sw > 0 && sh > 0)
                    rawBlocks.Add((bx, by, sw, sh));
            }
        }

        // UE5 omits block (0, 0) from Source.Blocks when BlockDataOffsets has Blocks.Length + 1 entries.
        var allBlocks = new List<(int Bx, int By, int Sw, int Sh)>(offsets.Count);
        if (offsets.Count == rawBlocks.Count + 1 && baseWidth > 0 && baseHeight > 0)
            allBlocks.Add((0, 0, baseWidth, baseHeight));
        allBlocks.AddRange(rawBlocks);

        if (allBlocks.Count != offsets.Count || allBlocks.Count <= 1)
            return false;

        gridW = allBlocks.Max(b => b.Bx) + 1;
        gridH = allBlocks.Max(b => b.By) + 1;
        if (gridW <= 1 && gridH <= 1)
            return false;
        if (gridW > 8 || gridH > 8)
            return false;

        // Keep composite UDIM atlas crisp (up to 4096px wide: 2048px per tile for 2x1 rocks,
        // 1024px per tile for 4x1 logs) without overflowing GPU texture limits.
        const int maxAtlasDim = 4096;
        int tileCapW = maxAtlasDim / gridW;
        int tileCapH = maxAtlasDim / gridH;
        int srcTileW = allBlocks[0].Sw;
        int srcTileH = allBlocks[0].Sh;
        int tileW = System.Math.Min(srcTileW, tileCapW);
        int tileH = System.Math.Min(srcTileH, tileCapH);
        if (srcTileW == srcTileH)
        {
            int sq = System.Math.Min(tileW, tileH);
            tileW = sq;
            tileH = sq;
        }
        if (tileW <= 0 || tileH <= 0)
            return false;

        int atlasW = gridW * tileW;
        int atlasH = gridH * tileH;
        byte[] atlas = new byte[atlasW * atlasH * 4];
        byte defR = (byte)(isNormal ? 128 : 128);
        byte defG = (byte)(isNormal ? 128 : 128);
        byte defB = (byte)(isNormal ? 255 : 128);
        for (int i = 0; i < atlas.Length; i += 4)
        {
            atlas[i] = defR;
            atlas[i + 1] = defG;
            atlas[i + 2] = defB;
            atlas[i + 3] = 255;
        }

        bool isBgraSource = format.Contains("BGRA", StringComparison.OrdinalIgnoreCase);
        int decodedCount = 0;

        // UE5 Source.BlockDataOffsets is NOT guaranteed to be sorted monotonically
        // (e.g. T_Log_Mossy_8K_BC stores [536870912, 268435456, 0, 805306368]).
        // Compute each block's slice end as the next strictly larger offset in the sorted table.
        long[] sortedOffsets = offsets.OrderBy(o => o).Distinct().ToArray();

        for (int bi = 0; bi < allBlocks.Count; bi++)
        {
            var blk = allBlocks[bi];
            long startOff = offsets[bi];
            long endOff = payload.Length;
            for (int si = 0; si < sortedOffsets.Length; si++)
            {
                if (sortedOffsets[si] > startOff)
                {
                    endOff = sortedOffsets[si];
                    break;
                }
            }
            if (startOff < 0 || endOff <= startOff || endOff > payload.Length)
                continue;

            int sliceLen = (int)(endOff - startOff);
            ReadOnlySpan<byte> slice = payload.AsSpan((int)startOff, sliceLen);

            int dw = 0, dh = 0;
            byte[]? rgba = null;

            int pngOff = FindPngSignature(slice);
            if (pngOff >= 0 && PngWriter.TryDecodePngToRgba8(slice[pngOff..], out int pw, out int ph, out byte[] pngRgba))
            {
                if (isBgraSource)
                    TextureDecoder.SwapRedBlueInPlace(pngRgba);
                if (isNormal)
                    PngWriter.FlipNormalGreenChannelInPlace(pngRgba);
                dw = pw;
                dh = ph;
                rgba = pngRgba;
            }
            else
            {
                long pixelCount = (long)blk.Sw * blk.Sh;
                string effFmt = format;
                if (pixelCount > 0 && sliceLen < pixelCount * 4 && effFmt is "TSF_BGRA8" or "TSF_RGBA8")
                {
                    if (sliceLen >= pixelCount * 2) effFmt = "TSF_G16";
                    else if (sliceLen >= pixelCount) effFmt = "TSF_G8";
                }
                var dec = TextureDecoder.DecodePixels(effFmt, blk.Sw, blk.Sh, slice, isNormal);
                if (dec?.Rgba8 is not null)
                {
                    dw = dec.Width;
                    dh = dec.Height;
                    rgba = dec.Rgba8;
                }
            }

            if (rgba is null || dw <= 0 || dh <= 0)
                continue;

            if (dw > tileW || dh > tileH)
            {
                var down = TextureDecoder.DownsampleRgba8IfNeeded(dw, dh, rgba, isNormal, System.Math.Max(tileW, tileH));
                dw = down.Width;
                dh = down.Height;
                rgba = down.Rgba8!;
            }

            int dstX0 = blk.Bx * tileW;
            int dstY0 = blk.By * tileH;
            for (int y = 0; y < tileH; y++)
            {
                int sy = (int)((long)y * dh / tileH);
                int dstRow = ((dstY0 + y) * atlasW + dstX0) * 4;
                if (dw == tileW)
                {
                    Buffer.BlockCopy(rgba, sy * dw * 4, atlas, dstRow, tileW * 4);
                }
                else
                {
                    for (int x = 0; x < tileW; x++)
                    {
                        int sx = (int)((long)x * dw / tileW);
                        int sp = (sy * dw + sx) * 4;
                        int dp = dstRow + x * 4;
                        atlas[dp] = rgba[sp];
                        atlas[dp + 1] = rgba[sp + 1];
                        atlas[dp + 2] = rgba[sp + 2];
                        atlas[dp + 3] = rgba[sp + 3];
                    }
                }
            }
            decodedCount++;
        }

        if (decodedCount < 2)
            return false;

        Directory.CreateDirectory(Path.GetDirectoryName(pngOutPath) ?? ".");
        PngWriter.WriteRgba8(pngOutPath, atlasW, atlasH, atlas);
        return true;
    }

    private static int ComputeTextureMaxExportDim(string texName, string safeRel)
    {
        string combined = $"{texName} {safeRel}";
        string[] highResTokens = ["Ground", "Terrain", "Landscape", "Mountain", "Road", "Cliff", "Rock", "Moss", "Bark", "Log", "Pebble", "Dirt", "Grass_BC", "Snow"];
        foreach (string tok in highResTokens)
        {
            if (combined.Contains(tok, StringComparison.OrdinalIgnoreCase))
                return 4096;
        }
        return 2048;
    }

    private static bool TryExtractLayerSuffix(string paramName, out string layerKey)
    {
        layerKey = "";
        if (string.IsNullOrWhiteSpace(paramName))
            return false;
        string trimmed = paramName.Trim();
        // Match "..._A".."..._E" or "..._0".."..._9" or "Layer0".."Layer9"
        int us = trimmed.LastIndexOf('_');
        if (us >= 0 && us + 1 < trimmed.Length)
        {
            string tail = trimmed[(us + 1)..];
            if (tail.Length == 1 && (char.IsLetter(tail[0]) || char.IsDigit(tail[0])))
            {
                layerKey = tail.ToUpperInvariant();
                return true;
            }
            if (tail.Equals("Snow", StringComparison.OrdinalIgnoreCase) ||
                tail.Equals("Rock", StringComparison.OrdinalIgnoreCase) ||
                tail.Equals("Dirt", StringComparison.OrdinalIgnoreCase) ||
                tail.Equals("Grass", StringComparison.OrdinalIgnoreCase))
            {
                layerKey = tail;
                return true;
            }
        }
        return false;
    }

    private static List<TerrainLayerMaterialDef> ArrangeTerrainRoleLayers(IReadOnlyList<TerrainLayerMaterialDef> sourceLayers)
    {
        // Lucia's 4 terrain roles: 0=Grass/PrimaryGround, 1=Rock/Cliff, 2=Dirt/GroundVar, 3=Snow/Pebbles
        var ordered = new TerrainLayerMaterialDef?[4];
        var used = new HashSet<int>();

        int FindMatching(params string[] keywords)
        {
            for (int i = 0; i < sourceLayers.Count; i++)
            {
                if (used.Contains(i)) continue;
                string n = $"{sourceLayers[i].Name} {sourceLayers[i].AlbedoTexture ?? ""}";
                if (keywords.Any(k => n.Contains(k, StringComparison.OrdinalIgnoreCase)))
                    return i;
            }
            return -1;
        }

        int rockIdx = FindMatching("Rock", "Cliff", "Stone");
        if (rockIdx >= 0) { ordered[1] = sourceLayers[rockIdx]; used.Add(rockIdx); }

        int snowIdx = FindMatching("Snow", "Ice", "Pebble", "Gravel");
        if (snowIdx >= 0) { ordered[3] = sourceLayers[snowIdx]; used.Add(snowIdx); }

        int groundIdx = FindMatching("MainGround_BC", "Grass", "Ground", "Moss", "Forest");
        if (groundIdx >= 0) { ordered[0] = sourceLayers[groundIdx]; used.Add(groundIdx); }

        int dirtIdx = FindMatching("Var1", "Dirt", "Mud", "Soil", "Var2", "Ground");
        if (dirtIdx >= 0) { ordered[2] = sourceLayers[dirtIdx]; used.Add(dirtIdx); }

        // Fill any remaining empty roles with leftover layers (or duplicate primary ground)
        for (int slot = 0; slot < 4; slot++)
        {
            if (ordered[slot] is not null) continue;
            for (int i = 0; i < sourceLayers.Count; i++)
            {
                if (!used.Contains(i))
                {
                    ordered[slot] = sourceLayers[i];
                    used.Add(i);
                    break;
                }
            }
            ordered[slot] ??= ordered[0] ?? sourceLayers[0];
        }

        string[] roleNames = ["Grass", "Rock", "Dirt", "Snow"];
        var result = new List<TerrainLayerMaterialDef>(4);
        for (int slot = 0; slot < 4; slot++)
        {
            var src = ordered[slot]!;
            result.Add(new TerrainLayerMaterialDef
            {
                Name = string.IsNullOrWhiteSpace(src.Name) ? roleNames[slot] : src.Name,
                AlbedoTexture = src.AlbedoTexture,
                NormalTexture = src.NormalTexture,
                OrmTexture = src.OrmTexture,
                Tiling = src.Tiling > 0.001f ? src.Tiling : 1.0f,
                HexTiling = src.HexTiling,
                Roughness = src.Roughness,
                Ao = src.Ao,
                NormalStrength = src.NormalStrength,
                OrmHasMetallic = src.OrmHasMetallic
            });
        }
        return result;
    }

    private static bool AssetReferencesWind(UAsset asset)
    {
        try
        {
            var names = asset.GetNameMapIndexList();
            for (int i = 0; i < names.Count; i++)
            {
                string n = names[i]?.Value ?? "";
                if (n.Contains("SimpleGrassWind", StringComparison.OrdinalIgnoreCase) ||
                    n.Contains("EnableWPOWind", StringComparison.OrdinalIgnoreCase) ||
                    n.Contains("EnableWindSway", StringComparison.OrdinalIgnoreCase) ||
                    n.Contains("WindSwayControls", StringComparison.OrdinalIgnoreCase) ||
                    n.Contains("WindWiggleControls", StringComparison.OrdinalIgnoreCase) ||
                    n.Contains("SpeedTree", StringComparison.OrdinalIgnoreCase))
                    return true;
            }
        }
        catch { }
        return false;
    }

    private static bool ShouldAttachVegetationWind(
        string matName,
        string? parentName,
        bool hasExplicitWindParam,
        bool isMaskedFoliage)
    {
        // Never attach wind sway to rigid terrain, rock, road, ground, or water surfaces
        string[] rigidExclusions =
        [
            "Ground", "Road", "Rock", "Cliff", "Terrain", "Landscape", "Mountain",
            "Water", "Stone", "Pebble", "Boulder", "Log", "Stump", "Dirt", "Mud",
            "Snow", "Sand", "Dust", "Foam", "River", "Bridge", "Wall", "Floor"
        ];
        foreach (string ex in rigidExclusions)
        {
            if (matName.Contains(ex, StringComparison.OrdinalIgnoreCase))
                return false;
        }

        if (isMaskedFoliage || hasExplicitWindParam)
            return true;

        string combined = $"{matName} {parentName ?? ""}";
        string[] vegTokens =
        [
            "Vegetation", "Foliage", "Tree", "Hemlock", "Pine", "Bark", "Fern", "Grass", "Clover",
            "Plant", "Leaf", "Leaves", "Bush", "Shrub", "Dandelion", "Nettle", "Poppy", "Vibirnum",
            "Violet", "Elden", "Twig", "Stem", "Seedling", "WaterLily"
        ];
        foreach (string tok in vegTokens)
        {
            if (combined.Contains(tok, StringComparison.OrdinalIgnoreCase))
                return true;
        }
        return false;
    }

    private static bool IsSolidOpaquePropMaterial(string matName)
    {
        if (string.IsNullOrWhiteSpace(matName))
            return false;
        string[] opaquePropTokens =
        [
            "Log", "Stump", "Rock", "Boulder", "Cliff", "Road", "Ground", "Terrain", "Landscape",
            "Bark", "Caps", "Wall", "Bridge", "Mountain", "Twig", "Stem", "Stalk"
        ];
        foreach (string tok in opaquePropTokens)
        {
            if (matName.Contains(tok, StringComparison.OrdinalIgnoreCase))
                return true;
        }
        return false;
    }

    private static void ApplyVegetationWindProperties(LuciaMaterialDescriptor desc, string matName, string? parentName)
    {
        desc.VertexModifier = "VertexModifiers/foliage_wind.glsl";
        bool isGroundPlant = matName.Contains("Fern", StringComparison.OrdinalIgnoreCase) ||
                             matName.Contains("Grass", StringComparison.OrdinalIgnoreCase) ||
                             matName.Contains("Clover", StringComparison.OrdinalIgnoreCase) ||
                             matName.Contains("Plant", StringComparison.OrdinalIgnoreCase) ||
                             matName.Contains("Weed", StringComparison.OrdinalIgnoreCase) ||
                             matName.Contains("Seedling", StringComparison.OrdinalIgnoreCase) ||
                             matName.Contains("Violet", StringComparison.OrdinalIgnoreCase) ||
                             matName.Contains("Dandelion", StringComparison.OrdinalIgnoreCase) ||
                             matName.Contains("Nettle", StringComparison.OrdinalIgnoreCase) ||
                             matName.Contains("Poppy", StringComparison.OrdinalIgnoreCase) ||
                             matName.Contains("Vibirnum", StringComparison.OrdinalIgnoreCase) ||
                             matName.Contains("Elden", StringComparison.OrdinalIgnoreCase) ||
                             matName.Contains("Twig", StringComparison.OrdinalIgnoreCase) ||
                             matName.Contains("WaterLily", StringComparison.OrdinalIgnoreCase) ||
                             matName.Contains("PinesNeedles", StringComparison.OrdinalIgnoreCase) ||
                             (parentName?.Contains("GroundFoliage", StringComparison.OrdinalIgnoreCase) ?? false);
        bool isTrunkOrBark = matName.Contains("Bark", StringComparison.OrdinalIgnoreCase) ||
                             matName.Contains("Trunk", StringComparison.OrdinalIgnoreCase) ||
                             matName.Contains("Caps", StringComparison.OrdinalIgnoreCase);

        if (matName.Contains("PinesNeedles", StringComparison.OrdinalIgnoreCase))
        {
            desc.ExtraProperties["foliageWindHeight"] = new[] { 0.01f, 0.14f };
            desc.ExtraProperties["foliageWindMotion"] = new[] { 0.015f, 0.005f };
        }
        else if (matName.Contains("WaterLily", StringComparison.OrdinalIgnoreCase))
        {
            desc.ExtraProperties["foliageWindHeight"] = new[] { 0.0f, 0.25f };
            desc.ExtraProperties["foliageWindMotion"] = new[] { 0.03f, 0.01f };
        }
        else if (isGroundPlant)
        {
            desc.ExtraProperties["foliageWindHeight"] = new[] { 0.02f, 0.55f };
            desc.ExtraProperties["foliageWindMotion"] = new[] { 0.085f, 0.028f };
        }
        else if (isTrunkOrBark)
        {
            desc.ExtraProperties["foliageWindHeight"] = new[] { 0.5f, 6.0f };
            desc.ExtraProperties["foliageWindMotion"] = new[] { 0.08f, 0.0f };
        }
        else
        {
            desc.ExtraProperties["foliageWindHeight"] = new[] { 0.5f, 6.0f };
            desc.ExtraProperties["foliageWindMotion"] = new[] { 0.16f, 0.04f };
        }
    }

    /// <summary>
    /// Updates foliage_wind.glsl height and motion parameters from actual converted StaticMesh
    /// vertical bounds so small ground flora (flowers, clovers, ferns, shrubs, stems) sway
    /// naturally with their roots pinned at the soil and shared stems move in lockstep with blossoms.
    /// </summary>
    public void SyncFoliageWindHeightsToMeshBounds(
        string stageAssetsDir,
        Dictionary<string, string> emittedAssetMap)
    {
        foreach (var (matName, heights) in _materialMeshHeights)
        {
            if (heights.Count == 0) continue;
            if (!_emittedMaterials.TryGetValue(matName, out var desc)) continue;
            if (string.IsNullOrEmpty(desc.VertexModifier)) continue;
            if (!emittedAssetMap.TryGetValue(matName, out string? matRel)) continue;
            if (matName.Contains("PinesNeedles", StringComparison.OrdinalIgnoreCase) ||
                matName.Contains("WaterLily", StringComparison.OrdinalIgnoreCase))
                continue;

            var sorted = heights.OrderBy(h => h).ToList();
            float medianH = sorted[sorted.Count / 2];

            // Small / medium ground vegetation (<= 2.5 m tall): pin root at 2 cm and ramp to actual height
            if (medianH <= 2.5f)
            {
                float span = System.Math.Clamp(medianH, 0.16f, 2.2f);
                float sway = System.Math.Clamp(span * 0.16f, 0.045f, 0.14f);
                float flutter = System.Math.Clamp(span * 0.045f, 0.015f, 0.04f);
                desc.ExtraProperties["foliageWindHeight"] = new[] { 0.02f, span };
                desc.ExtraProperties["foliageWindMotion"] = new[] { sway, flutter };
                string absPath = Path.Combine(stageAssetsDir, matRel);
                if (File.Exists(absPath))
                    LuciaMaterialEmitter.WriteMaterial(absPath, desc);
            }
        }

        // For multi-submesh ground flora sharing a stem/twig material (e.g. MI_Twig_01 + MI_Nettle/MI_Vibirnum),
        // align the paired blossom/leaf material's wind envelope when heights closely match so stems stay attached.
        foreach (var (meshName, secMats) in _meshSectionMaterials)
        {
            if (secMats.Length < 2) continue;
            var resolved = secMats.Select(ResolveEmittedMaterialName).Where(n => n is not null).Cast<string>().Distinct(StringComparer.OrdinalIgnoreCase).ToList();
            if (resolved.Count < 2) continue;
            string? stemMat = resolved.FirstOrDefault(n =>
                n.Contains("Twig", StringComparison.OrdinalIgnoreCase) ||
                n.Contains("Stem", StringComparison.OrdinalIgnoreCase));
            if (stemMat is null || !_emittedMaterials.TryGetValue(stemMat, out var stemDesc)) continue;
            if (!stemDesc.ExtraProperties.TryGetValue("foliageWindHeight", out var stemH) ||
                !stemDesc.ExtraProperties.TryGetValue("foliageWindMotion", out var stemM))
                continue;

            foreach (string other in resolved)
            {
                if (other.Equals(stemMat, StringComparison.OrdinalIgnoreCase)) continue;
                if (!_emittedMaterials.TryGetValue(other, out var otherDesc) || string.IsNullOrEmpty(otherDesc.VertexModifier)) continue;
                if (!emittedAssetMap.TryGetValue(other, out string? otherRel)) continue;
                otherDesc.ExtraProperties["foliageWindHeight"] = stemH;
                otherDesc.ExtraProperties["foliageWindMotion"] = stemM;
                string absPath = Path.Combine(stageAssetsDir, otherRel);
                if (File.Exists(absPath))
                    LuciaMaterialEmitter.WriteMaterial(absPath, otherDesc);
            }
        }
    }

    private static bool IsPackedHeightTextureName(string texName)
    {
        if (string.IsNullOrWhiteSpace(texName))
            return false;
        string tl = texName.Trim().ToLowerInvariant();
        return tl.EndsWith("_ord") || tl.EndsWith("_ordf") || tl.EndsWith("_ordp") ||
               tl.EndsWith("_orh") || tl.EndsWith("_ormh") || tl.EndsWith("_ard") ||
               tl.EndsWith("_arh");
    }

    private static string? MapTextureSlotName(string paramName, string? texRefName = null)
    {
        // Reject non-color utility textures (masks, gradient masks, noise, grunge, SSS) by asset
        // name FIRST so parameters like "00_BaseColor => T_Gradient_Twig_Mask" never corrupt albedo/normal.
        if (!string.IsNullOrWhiteSpace(texRefName))
        {
            string tlPre = texRefName.Trim().ToLowerInvariant();
            if (tlPre.EndsWith("_mask") || tlPre.Contains("_mask_") || tlPre.Contains("gradient") ||
                tlPre.Contains("sss") || tlPre.Contains("subsurface") || tlPre.Contains("noise") ||
                tlPre.Contains("grunge"))
                return null;
        }

        string lower = paramName.Trim().ToLowerInvariant();
        if (lower.Contains("subsurface") || lower.Contains("sss") || lower.Contains("mask") ||
            lower.Contains("noise") || lower.Contains("detail") || lower.Contains("wind") ||
            lower.Contains("cavity") || lower.Contains("tint") || lower.Contains("spec") ||
            lower.Contains("grunge") || lower.Contains("variation"))
            return null;

        if (lower.Contains("height") || lower.Contains("displace") || lower.Contains("parallax") ||
            lower.Contains("bumpoffset") || lower.EndsWith("_h") || lower.EndsWith("_disp"))
            return "heightMap";
        if (lower.Contains("normal") || lower.EndsWith("_n") || lower.EndsWith("- n") ||
            lower.EndsWith(" n") || lower is "n" or "nrm" or "bump")
            return "normalMap";
        if (lower.Contains("emissive") || lower.Contains("emission"))
            return "emissiveMap";
        if (lower.Contains("orh") || lower.Contains("orm") || lower.Contains("ord") ||
            lower.Contains("arm") || lower.Contains("mra") || lower.Contains("rma") ||
            lower.Contains("rough") || lower.Contains("metal"))
            return "metallicRoughnessMap";
        if (lower.Contains("ao") || lower.Contains("occlusion"))
            return "aoMap";
        if (lower.Contains("basecolor") || lower.Contains("base color") || lower.Contains("albedo") ||
            lower.Contains("diffuse") || lower.Contains("color") ||
            lower.EndsWith("_bc") || lower.EndsWith("- bc") || lower.EndsWith(" bc") ||
            lower.EndsWith("_d") || lower is "base" or "bc" or "diff" or "col")
            return "albedoMap";

        // Fallback: classify by referenced texture asset suffix (e.g., T_Road_BC, T_Rock_B_N, T_Rock_B_ORM, T_Stone_Height)
        if (!string.IsNullOrWhiteSpace(texRefName))
        {
            string tl = texRefName.Trim().ToLowerInvariant();
            if (tl.Contains("sss") || tl.Contains("mask") || tl.Contains("noise") || tl.Contains("grunge") ||
                tl.Contains("variation"))
                return null;
            if (tl.EndsWith("_height") || tl.EndsWith("_disp") || tl.EndsWith("_displacement") || tl.EndsWith("_h"))
                return "heightMap";
            if (tl.EndsWith("_n") || tl.Contains("_normal") || tl.EndsWith("_nrm"))
                return "normalMap";
            if (tl.EndsWith("_orm") || tl.EndsWith("_ord") || tl.EndsWith("_orh") ||
                tl.EndsWith("_ordf") || tl.EndsWith("_ordp") || tl.EndsWith("_arm") ||
                tl.Contains("_rough"))
                return "metallicRoughnessMap";
            if (tl.EndsWith("_ao"))
                return "aoMap";
            if (tl.EndsWith("_e") || tl.Contains("_emissive"))
                return "emissiveMap";
            if (tl.EndsWith("_bc") || tl.EndsWith("_d") || tl.Contains("_albedo") ||
                tl.Contains("_basecolor") || tl.Contains("_diffuse") || tl.Contains("_color"))
                return "albedoMap";
        }
        return null;
    }

    private static bool LooksLikeMaskedFoliageMaterial(string matName, string? parentName)
    {
        if (matName.Contains("Ground", StringComparison.OrdinalIgnoreCase) ||
            matName.Contains("Road", StringComparison.OrdinalIgnoreCase) ||
            matName.Contains("Rock", StringComparison.OrdinalIgnoreCase) ||
            matName.Contains("Terrain", StringComparison.OrdinalIgnoreCase) ||
            matName.Contains("Bark", StringComparison.OrdinalIgnoreCase) ||
            matName.Contains("Caps", StringComparison.OrdinalIgnoreCase) ||
            matName.Contains("Log", StringComparison.OrdinalIgnoreCase))
            return false;

        string combined = $"{matName} {parentName ?? ""}";
        string[] tokens =
        [
            "Foliage", "Leaf", "Leaves", "Needle", "Clover", "Fern", "Grass", "Plant",
            "Dandelion", "Nettle", "Poppy", "Vibirnum", "Violet", "Elden",
            "Sapling", "Bush", "Weed", "Atlas", "Canopy", "Branch", "Twig", "Masked", "WaterLily"
        ];
        foreach (string tok in tokens)
        {
            if (combined.Contains(tok, StringComparison.OrdinalIgnoreCase))
                return true;
        }
        return false;
    }

    private string? ResolveEmittedMaterialName(string matName)
    {
        if (string.IsNullOrWhiteSpace(matName))
            return null;
        if (_emittedMaterials.ContainsKey(matName))
            return matName;
        int i = matName.Length - 1;
        while (i >= 0 && char.IsDigit(matName[i])) i--;
        string stripped = (i < matName.Length - 1 && i > 0 && (matName[i] == '_' || matName[i] == '.'))
            ? matName[..i]
            : matName;
        if (_emittedMaterials.ContainsKey(stripped)) return stripped;
        if (_emittedMaterials.ContainsKey("MI_" + stripped)) return "MI_" + stripped;
        if (stripped.StartsWith("M_", StringComparison.OrdinalIgnoreCase) &&
            _emittedMaterials.ContainsKey("MI_" + stripped[2..]))
            return "MI_" + stripped[2..];
        return null;
    }

    private bool HasMatchingEmittedMaterial(string matName) => ResolveEmittedMaterialName(matName) is not null;

    private string? ResolveSubmeshMaterialOverride(
        string smName,
        int submeshIdx,
        string? explicitOverrideMat,
        Dictionary<string, string> emittedAssetMap)
    {
        if (submeshIdx == 0 && !string.IsNullOrEmpty(explicitOverrideMat) &&
            emittedAssetMap.TryGetValue(explicitOverrideMat, out var ovRel))
            return ovRel;

        // Resolve the exact per-submesh .material so foliage wind VertexModifiers,
        // Mask alpha-coverage preservation (TextureCook), and full PBR maps activate natively.
        string? slotMatRaw = null;
        if (_meshSectionMaterials.TryGetValue(smName, out var secMats) &&
            submeshIdx >= 0 && submeshIdx < secMats.Length)
        {
            slotMatRaw = secMats[submeshIdx];
        }
        else if (submeshIdx == 0 && _meshPrimaryMaterial.TryGetValue(smName, out var primaryMat))
        {
            slotMatRaw = primaryMat;
        }

        string? resolvedName = slotMatRaw is not null ? ResolveEmittedMaterialName(slotMatRaw) : null;
        if (resolvedName is not null &&
            _emittedMaterials.TryGetValue(resolvedName, out var matDesc) &&
            emittedAssetMap.TryGetValue(resolvedName, out var matRel) &&
            matDesc.SurfaceShader.Equals("Surfaces/standard_pbr.glsl", StringComparison.OrdinalIgnoreCase) &&
            (!string.IsNullOrEmpty(matDesc.VertexModifier) ||
             matDesc.AlphaMode.Equals("Mask", StringComparison.OrdinalIgnoreCase) ||
             matDesc.AlphaMode.Equals("Blend", StringComparison.OrdinalIgnoreCase) ||
             matDesc.Textures.ContainsKey("albedoMap")))
        {
            return matRel;
        }

        if (_meshesWithEmbeddedMaterials.Contains(smName))
            return null;

        if (resolvedName is not null && emittedAssetMap.TryGetValue(resolvedName, out var fallbackRel))
            return fallbackRel;
        return null;
    }

    private bool IsTranslucentMaterial(string smName, int submeshIdx, string? explicitOverrideMat)
    {
        string? candidate = (submeshIdx == 0 && !string.IsNullOrEmpty(explicitOverrideMat))
            ? explicitOverrideMat
            : (_meshSectionMaterials.TryGetValue(smName, out var secMats) && submeshIdx < secMats.Length
                ? secMats[submeshIdx]
                : _meshPrimaryMaterial.GetValueOrDefault(smName));
        string? resolved = candidate is not null ? ResolveEmittedMaterialName(candidate) : null;
        return resolved is not null &&
               _emittedMaterials.TryGetValue(resolved, out var desc) &&
               desc.AlphaMode.Equals("Blend", StringComparison.OrdinalIgnoreCase);
    }

    private static long ComputeEndOfExports(UAsset asset)
    {
        long maxEnd = 0;
        foreach (var exp in asset.Exports)
        {
            long end = exp.SerialOffset + exp.SerialSize;
            if (end > maxEnd) maxEnd = end;
        }
        return maxEnd;
    }

    private static byte[]? TryFindTrailerPayloadByEmbeddedHash(Ue5PackageTrailer trailer, byte[] extras)
    {
        // Fast check at canonical UE 5.3 offsets (20 for StaticMeshDescriptionBulkData, 24 for Texture2D)
        foreach (int off in new[] { 20, 24, 16, 28, 32 })
        {
            if (off + 20 <= extras.Length)
            {
                byte[]? hit = trailer.ReadPayloadByHash(extras.AsSpan(off, 20));
                if (hit is not null)
                    return hit;
            }
        }
        // Fallback linear scan in Extras for any 20-byte FIoHash matching a trailer entry
        int maxOff = System.Math.Min(extras.Length - 20, 256);
        for (int off = 0; off <= maxOff; off++)
        {
            byte[]? hit = trailer.ReadPayloadByHash(extras.AsSpan(off, 20));
            if (hit is not null)
                return hit;
        }
        return null;
    }

    public static List<(Vector3 Position, Quaternion Rotation, Vector3 Scale)> ExtractInstancedMeshTransforms(
        byte[]? extras,
        Vector3 originUeCm)
    {
        var result = new List<(Vector3, Quaternion, Vector3)>();
        if (extras is null || extras.Length < 24)
            return result;

        // Locate PerInstanceSMData: int32 elemSize (128 = FMatrix44d, 64 = FMatrix44f), int32 count, matrices[count]
        int headerOff = -1;
        int elemSize = 0;
        int count = 0;
        int[] candidateOffsets = [12, 8, 16, 4, 0, 20, 24];
        foreach (int off in candidateOffsets)
        {
            if (off + 8 > extras.Length) continue;
            int es = System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(extras.AsSpan(off, 4));
            int cnt = System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(extras.AsSpan(off + 4, 4));
            if ((es == 128 || es == 64) && cnt > 0 && cnt <= 500_000 && (long)off + 8 + (long)cnt * es <= extras.Length)
            {
                headerOff = off;
                elemSize = es;
                count = cnt;
                break;
            }
        }
        if (headerOff < 0)
            return result;

        Span<double> m16 = stackalloc double[16];
        int dataOff = headerOff + 8;
        for (int i = 0; i < count; i++)
        {
            int o = dataOff + i * elemSize;
            if (elemSize == 128)
            {
                for (int k = 0; k < 16; k++)
                    m16[k] = System.Buffers.Binary.BinaryPrimitives.ReadDoubleLittleEndian(extras.AsSpan(o + k * 8, 8));
            }
            else
            {
                for (int k = 0; k < 16; k++)
                    m16[k] = System.Buffers.Binary.BinaryPrimitives.ReadSingleLittleEndian(extras.AsSpan(o + k * 4, 4));
            }

            UnrealTransform.DecomposeUeMatrixToLucia(m16, originUeCm, out var pos, out var rot, out var scl);
            // Sanity check against corrupted/NaN matrices
            if (float.IsFinite(pos.X) && float.IsFinite(pos.Y) && float.IsFinite(pos.Z) &&
                float.IsFinite(scl.X) && MathF.Abs(scl.X) < 1000f && MathF.Abs(scl.Y) < 1000f && MathF.Abs(scl.Z) < 1000f)
            {
                result.Add((pos, rot, scl));
            }
        }
        return result;
    }

    private static bool TryExtractLandscapeHeightmapFromTrailer(
        UAsset asset,
        Ue5PackageTrailer? trailer,
        int gridSide,
        out int outW,
        out int outH,
        out ushort[] outHeights)
    {
        outW = 0;
        outH = 0;
        outHeights = [];
        if (trailer is null || gridSide <= 0)
            return false;

        // 1. Preferred exact path: parse SectionBaseX, SectionBaseY, HeightmapTexture, and
        //    HeightmapScaleBias from every LandscapeComponent RawExport so each 256x256
        //    component quadrant is sampled from its exact 512x512 HeightmapTexture atlas
        //    without mixing in weightmaps or scrambling tile order.
        int idxSBX = asset.SearchNameReference(new FString("SectionBaseX"));
        int idxSBY = asset.SearchNameReference(new FString("SectionBaseY"));
        int idxHMT = asset.SearchNameReference(new FString("HeightmapTexture"));
        int idxHSB = asset.SearchNameReference(new FString("HeightmapScaleBias"));

        var components = new List<(int Sbx, int Sby, int HmtExportIdx, double BiasU, double BiasV)>();
        foreach (var exp in asset.Exports)
        {
            if (GetExportClassName(asset, exp) != "LandscapeComponent")
                continue;
            if (exp is RawExport re && re.Data is { Length: > 64 })
            {
                int sbx = ScanRawExportIntProp(re.Data, idxSBX, 0);
                int sby = ScanRawExportIntProp(re.Data, idxSBY, 0);
                int hmt = ScanRawExportIntProp(re.Data, idxHMT, 0);
                var (bu, bv) = ScanRawExportVec4Bias(re.Data, idxHSB);
                if (hmt > 0 && hmt <= asset.Exports.Count)
                    components.Add((sbx, sby, hmt, bu, bv));
            }
            else if (exp is NormalExport lne)
            {
                int sbx = ReadIntProp(lne, "SectionBaseX", 0);
                int sby = ReadIntProp(lne, "SectionBaseY", 0);
                int hmt = ReadObjectIndexFromProps(lne.Data, "HeightmapTexture");
                double bu = 0, bv = 0;
                var hsb = FindProp<StructPropertyData>(lne, "HeightmapScaleBias");
                if (hsb is not null)
                {
                    bu = ReadFloatFromProps(hsb.Value, "Z", 0f);
                    bv = ReadFloatFromProps(hsb.Value, "W", 0f);
                }
                if (hmt > 0 && hmt <= asset.Exports.Count)
                    components.Add((sbx, sby, hmt, bu, bv));
            }
        }

        if (components.Count > 0)
        {
            int minX = components.Min(c => c.Sbx);
            int minY = components.Min(c => c.Sby);
            int maxX = components.Max(c => c.Sbx);
            int maxY = components.Max(c => c.Sby);

            // Infer component quad stride from sorted unique SectionBase coordinates (typically 255 or 127 or 63)
            var uniqueX = components.Select(c => c.Sbx).Distinct().OrderBy(v => v).ToArray();
            int compQuads = uniqueX.Length >= 2 ? System.Math.Max(7, uniqueX[1] - uniqueX[0]) : 255;
            int totalQuadsX = (maxX - minX) + compQuads;
            int totalQuadsY = (maxY - minY) + compQuads;
            int fullW = totalQuadsY + 1; // Lucia +X maps to Unreal +Y (SectionBaseY)
            int fullH = totalQuadsX + 1; // Lucia +Z maps to Unreal +X (SectionBaseX)

            int downsample = System.Math.Max(fullW, fullH) > 2048
                ? System.Math.Max(1, (int)MathF.Ceiling(System.Math.Max(fullW, fullH) / 2048f))
                : 1;
            outW = System.Math.Max(8, (fullW + downsample - 1) / downsample);
            outH = System.Math.Max(8, (fullH + downsample - 1) / downsample);
            outHeights = new ushort[outW * outH];
            Array.Fill(outHeights, (ushort)32768);

            // Cache decoded HeightmapTexture payloads by export index
            var texCache = new Dictionary<int, (int W, int H, byte[] Raw)>();
            foreach (var c in components)
            {
                if (!texCache.TryGetValue(c.HmtExportIdx, out var tex))
                {
                    if (asset.Exports[c.HmtExportIdx - 1] is NormalExport texExp)
                    {
                        var src = FindProp<StructPropertyData>(texExp, "Source");
                        int tw = src is not null ? ReadIntFromProps(src.Value, "SizeX", 512) : 512;
                        int th = src is not null ? ReadIntFromProps(src.Value, "SizeY", 512) : 512;
                        byte[]? raw = texExp.Extras is { Length: >= 20 }
                            ? TryFindTrailerPayloadByEmbeddedHash(trailer, texExp.Extras)
                            : null;
                        if (raw is not null && raw.Length >= tw * th * 4)
                            tex = (tw, th, raw);
                    }
                    texCache[c.HmtExportIdx] = tex;
                }
                if (tex.Raw is null) continue;

                int subSize = compQuads + 1;
                int srcOffX = System.Math.Clamp((int)MathF.Round((float)(c.BiasU * tex.W)), 0, System.Math.Max(0, tex.W - subSize));
                int srcOffY = System.Math.Clamp((int)MathF.Round((float)(c.BiasV * tex.H)), 0, System.Math.Max(0, tex.H - subSize));

                for (int ly = 0; ly < subSize; ly++)
                {
                    int ueY = (c.Sby - minY) + ly;
                    int gx = ueY / downsample; // Lucia +X = Unreal +Y
                    if ((uint)gx >= (uint)outW) continue;

                    for (int lx = 0; lx < subSize; lx++)
                    {
                        int ueX = (c.Sbx - minX) + lx;
                        int gz = ueX / downsample; // Lucia +Z = Unreal +X
                        if ((uint)gz >= (uint)outH) continue;

                        int sx = srcOffX + lx;
                        int sy = srcOffY + ly;
                        if ((uint)sx >= (uint)tex.W || (uint)sy >= (uint)tex.H) continue;
                        int p = (sy * tex.W + sx) * 4;
                        // Unreal Landscape heightmap BGRA8: R = high byte (p+2), G = low byte (p+1)
                        ushort height16 = (ushort)((tex.Raw[p + 2] << 8) | tex.Raw[p + 1]);
                        outHeights[gz * outW + gx] = height16;
                    }
                }
            }
            return true;
        }

        // 2. Fallback: collect embedded Heightmap Texture2D exports by name if LandscapeComponent
        //    metadata was unavailable.
        var tiles = new List<(int Size, byte[] Bgra)>();
        foreach (var exp in asset.Exports.OfType<NormalExport>())
        {
            if (GetExportClassName(asset, exp) != "Texture2D")
                continue;
            if (!exp.ObjectName.Value.Value.Contains("Heightmap", StringComparison.OrdinalIgnoreCase))
                continue;
            var srcStruct = FindProp<StructPropertyData>(exp, "Source");
            if (srcStruct is null) continue;
            int w = ReadIntFromProps(srcStruct.Value, "SizeX", 0);
            int h = ReadIntFromProps(srcStruct.Value, "SizeY", 0);
            if (w != h || w < 32 || w > 1024)
                continue;
            byte[]? raw = exp.Extras is { Length: >= 20 }
                ? TryFindTrailerPayloadByEmbeddedHash(trailer, exp.Extras)
                : null;
            if (raw is null || raw.Length < w * h * 4)
                continue;
            tiles.Add((w, raw));
        }

        if (tiles.Count == 0)
            return false;

        int tileSize = tiles[0].Size;
        int tilesPerSide = System.Math.Max(1, (int)MathF.Floor(MathF.Sqrt(tiles.Count)));
        int fullSize = tilesPerSide * tileSize;
        int ds = fullSize > 2048 ? System.Math.Max(1, fullSize / 2048) : 1;
        outW = fullSize / ds;
        outH = fullSize / ds;
        outHeights = new ushort[outW * outH];
        Array.Fill(outHeights, (ushort)32768);

        for (int ty = 0; ty < tilesPerSide; ty++)
        {
            for (int tx = 0; tx < tilesPerSide; tx++)
            {
                int tileIdx = ty * tilesPerSide + tx;
                if (tileIdx >= tiles.Count || tiles[tileIdx].Size != tileSize) continue;
                byte[] bgra = tiles[tileIdx].Bgra;
                for (int y = 0; y < tileSize; y += ds)
                {
                    int gy = (ty * tileSize + y) / ds;
                    if (gy >= outH) continue;
                    for (int x = 0; x < tileSize; x += ds)
                    {
                        int gx = (tx * tileSize + x) / ds;
                        if (gx >= outW) continue;
                        int p = (y * tileSize + x) * 4;
                        outHeights[gy * outW + gx] = (ushort)((bgra[p + 2] << 8) | bgra[p + 1]);
                    }
                }
            }
        }
        return true;
    }

    private static int ScanRawExportIntProp(byte[] data, int nameIdx, int fallback)
    {
        if (nameIdx < 0 || data.Length < 29)
            return fallback;
        for (int i = 0; i <= data.Length - 29; i++)
        {
            if (System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(data.AsSpan(i, 4)) == nameIdx &&
                System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(data.AsSpan(i + 4, 4)) == 0 &&
                System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(data.AsSpan(i + 16, 4)) == 4)
            {
                return System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(data.AsSpan(i + 25, 4));
            }
        }
        return fallback;
    }

    private static (double BiasU, double BiasV) ScanRawExportVec4Bias(byte[] data, int nameIdx)
    {
        if (nameIdx < 0 || data.Length < 65)
            return (0, 0);
        for (int i = 0; i <= data.Length - 65; i++)
        {
            if (System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(data.AsSpan(i, 4)) == nameIdx &&
                System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(data.AsSpan(i + 4, 4)) == 0)
            {
                int sz = System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(data.AsSpan(i + 16, 4));
                if (sz == 32 && i + 49 + 32 <= data.Length)
                {
                    return (
                        System.Buffers.Binary.BinaryPrimitives.ReadDoubleLittleEndian(data.AsSpan(i + 65, 8)),
                        System.Buffers.Binary.BinaryPrimitives.ReadDoubleLittleEndian(data.AsSpan(i + 73, 8)));
                }
                if (sz == 16 && i + 49 + 16 <= data.Length)
                {
                    return (
                        System.Buffers.Binary.BinaryPrimitives.ReadSingleLittleEndian(data.AsSpan(i + 57, 4)),
                        System.Buffers.Binary.BinaryPrimitives.ReadSingleLittleEndian(data.AsSpan(i + 61, 4)));
                }
            }
        }
        return (0, 0);
    }

    private static string MapExpressionInputPin(string uePin) => uePin.ToLowerInvariant() switch
    {
        "a" => "a",
        "b" => "b",
        "alpha" => "weight",
        "base" => "base",
        "exp" or "exponent" => "exp",
        "coordinates" => "uv",
        "input" => "value",
        "min" => "minVal",
        "max" => "maxVal",
        _ => "a"
    };

    private static string DefaultOutputPinForNode(LuciaShaderGraphDocument doc, string nodeId)
    {
        var node = doc.Nodes.FirstOrDefault(n => n.Id == nodeId);
        if (node is null) return "out";
        return node.TypeId switch
        {
            "FloatConstant" or "Vec2Constant" or "Vec3Constant" or "Vec4Constant" or "ColorConstant"
                or "FloatParameter" or "Vec3Parameter" => "value",
            "SampleTexture2D" => "rgb",
            _ => "out"
        };
    }

    private static IEnumerable<ProceduralGraphPin> DefaultPinsForProceduralNode(string typeId) => typeId switch
    {
        "SurfaceSampler" or "SplineSampler" or "GridPoints" or "LinearPoints" or "RadialPoints" =>
            [new("out", "out", "points", "Points")],
        "TransformPoints" or "DensityFilter" or "BoundsFilter" =>
            [new("points", "in", "points", "Points"), new("out", "out", "points", "Points")],
        "MeshInstanceSpawner" =>
            [new("points", "in", "points", "Points"), new("out", "out", "instances", "Instances")],
        "PrimitiveBox" or "PrimitivePlane" or "PrimitiveCylinder" or "PrimitiveCone" or "PrimitiveSphere"
            or "PrimitiveTorus" or "PrimitiveStairs" or "PrimitiveCurvedStairs" =>
            [new("out", "out", "mesh", "Mesh")],
        _ =>
            [new("mesh", "in", "mesh", "Mesh"), new("out", "out", "mesh", "Mesh")]
    };

    public sealed record StaticMaterialSlot(
        string? MaterialSlotName,
        string? ImportedMaterialSlotName,
        string? MaterialInterfaceName);

    internal static (List<StaticMaterialSlot> Slots, Dictionary<string, string> SlotToMaterial) ExtractStaticMaterialSlots(
        UAsset asset,
        Export meshExport)
    {
        var slots = new List<StaticMaterialSlot>();

        if (meshExport is NormalExport ne)
        {
            var matsProp = FindProp<ArrayPropertyData>(ne, "StaticMaterials");
            if (matsProp?.Value is not null)
            {
                foreach (var entry in matsProp.Value)
                {
                    if (entry is not StructPropertyData sd || sd.Value is null) continue;
                    string? slotName = sd.Value.OfType<NamePropertyData>()
                        .FirstOrDefault(p => p.Name.Value.Value == "MaterialSlotName")?.Value?.Value?.Value;
                    string? impSlotName = sd.Value.OfType<NamePropertyData>()
                        .FirstOrDefault(p => p.Name.Value.Value == "ImportedMaterialSlotName")?.Value?.Value?.Value;
                    string? matName = null;
                    var matProp = sd.Value.OfType<ObjectPropertyData>()
                        .FirstOrDefault(p => p.Name.Value.Value == "MaterialInterface");
                    if (matProp?.Value is not null)
                        matName = ResolvePackageIndexName(asset, matProp.Value.Index);

                    if (!string.IsNullOrWhiteSpace(slotName) || !string.IsNullOrWhiteSpace(impSlotName) || !string.IsNullOrWhiteSpace(matName))
                        slots.Add(new StaticMaterialSlot(slotName, impSlotName, matName));
                }
            }
        }
        else if (meshExport is RawExport rawSm && rawSm.Data is { Length: >= 32 })
        {
            ExtractStaticMaterialSlotsFromRawExport(asset, rawSm.Data, slots);
        }

        var map = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        foreach (var sl in slots)
        {
            string? target = !string.IsNullOrWhiteSpace(sl.MaterialInterfaceName)
                ? sl.MaterialInterfaceName
                : (!string.IsNullOrWhiteSpace(sl.MaterialSlotName) ? sl.MaterialSlotName : sl.ImportedMaterialSlotName);
            if (string.IsNullOrWhiteSpace(target)) continue;

            if (!string.IsNullOrWhiteSpace(sl.MaterialSlotName))
                map.TryAdd(sl.MaterialSlotName, target);
            if (!string.IsNullOrWhiteSpace(sl.ImportedMaterialSlotName))
                map.TryAdd(sl.ImportedMaterialSlotName, target);
        }

        return (slots, map);
    }

    private static void ExtractStaticMaterialSlotsFromRawExport(
        UAsset asset,
        byte[] data,
        List<StaticMaterialSlot> slots)
    {
        int idxMI = asset.SearchNameReference(new FString("MaterialInterface"));
        int idxMSN = asset.SearchNameReference(new FString("MaterialSlotName"));
        int idxIMSN = asset.SearchNameReference(new FString("ImportedMaterialSlotName"));
        int idxObjProp = asset.SearchNameReference(new FString("ObjectProperty"));
        int idxNameProp = asset.SearchNameReference(new FString("NameProperty"));
        if (idxMI < 0 && idxMSN < 0 && idxIMSN < 0)
            return;

        var names = asset.GetNameMapIndexList();
        var tags = new List<(int Offset, int Kind, string Value)>();

        for (int i = 0; i <= data.Length - 29; i++)
        {
            int nameIdx = System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(data.AsSpan(i, 4));
            if (nameIdx != idxMI && nameIdx != idxMSN && nameIdx != idxIMSN)
                continue;
            int nameNum = System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(data.AsSpan(i + 4, 4));
            if (nameNum != 0) continue;

            int typeIdx = System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(data.AsSpan(i + 8, 4));
            int typeNum = System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(data.AsSpan(i + 12, 4));
            if (typeNum != 0) continue;

            int size = System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(data.AsSpan(i + 16, 4));
            int arrIdx = System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(data.AsSpan(i + 20, 4));
            byte hasGuid = data[i + 24];
            if (arrIdx != 0 || (hasGuid != 0 && hasGuid != 1)) continue;
            int valOff = i + 25 + (hasGuid != 0 ? 16 : 0);

            if (nameIdx == idxMI && typeIdx == idxObjProp && size == 4 && valOff + 4 <= data.Length)
            {
                int pkgIdx = System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(data.AsSpan(valOff, 4));
                string? matName = ResolvePackageIndexName(asset, pkgIdx);
                if (!string.IsNullOrWhiteSpace(matName))
                    tags.Add((i, 0, matName));
            }
            else if ((nameIdx == idxMSN || nameIdx == idxIMSN) && typeIdx == idxNameProp && size == 8 && valOff + 8 <= data.Length)
            {
                int vIdx = System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(data.AsSpan(valOff, 4));
                int vNum = System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(data.AsSpan(valOff + 4, 4));
                if (vIdx >= 0 && vIdx < names.Count && vNum >= 0 && vNum < 10000)
                {
                    string baseStr = names[vIdx]?.Value ?? "";
                    if (!string.IsNullOrWhiteSpace(baseStr))
                    {
                        string fullStr = vNum > 0 ? $"{baseStr}_{vNum - 1}" : baseStr;
                        tags.Add((i, nameIdx == idxMSN ? 1 : 2, fullStr));
                    }
                }
            }
        }

        string? curMI = null, curMSN = null, curIMSN = null;
        int lastOff = -1;
        void Flush()
        {
            if (curMI is not null || curMSN is not null || curIMSN is not null)
                slots.Add(new StaticMaterialSlot(curMSN, curIMSN, curMI));
            curMI = curMSN = curIMSN = null;
        }

        foreach (var (off, kind, val) in tags)
        {
            bool repeats = (kind == 0 && curMI is not null)
                        || (kind == 1 && curMSN is not null)
                        || (kind == 2 && curIMSN is not null);
            bool farApart = lastOff >= 0 && (off - lastOff) > 512;
            if (repeats || farApart)
                Flush();

            if (kind == 0) curMI = val;
            else if (kind == 1) curMSN = val;
            else curIMSN = val;
            lastOff = off;
        }
        Flush();
    }

    private static string? ResolvePackageIndexName(UAsset asset, int pkgIdx)
    {
        if (pkgIdx < 0)
        {
            int impIdx = -pkgIdx - 1;
            if (impIdx >= 0 && impIdx < asset.Imports.Count)
                return asset.Imports[impIdx].ObjectName?.Value?.Value;
        }
        else if (pkgIdx > 0)
        {
            int expIdx = pkgIdx - 1;
            if (expIdx >= 0 && expIdx < asset.Exports.Count)
                return asset.Exports[expIdx].ObjectName?.Value?.Value;
        }
        return null;
    }

    public static StaticMeshGeometry? SelectHighestDetailMeshDescription(
        IReadOnlyList<byte[]> candidatePayloads,
        string meshName,
        IReadOnlyList<string>? fallbackSlotNames = null)
    {
        StaticMeshGeometry? best = null;
        int bestTriCount = -1;
        foreach (byte[] raw in candidatePayloads)
        {
            var decoded = MeshDescriptionDecoder.TryDecode(raw, meshName, fallbackSlotNames);
            if (decoded is null || decoded.PositionsGltf.Length == 0)
                continue;
            int tris = 0;
            foreach (var sec in decoded.Sections)
                tris += sec.Indices.Length / 3;
            if (tris > bestTriCount)
            {
                bestTriCount = tris;
                best = decoded;
            }
        }
        return best;
    }

    public static string ResolveSectionMaterialName(
        string rawSlotName,
        int sectionIndex,
        IReadOnlyList<StaticMaterialSlot> authoredSlots,
        IReadOnlyDictionary<string, string> slotToMaterial,
        IReadOnlyList<string> importedMaterials,
        Func<string, bool> isEmitted)
    {
        // 1. Authoritative StaticMaterials slot -> MaterialInterface lookup
        if (!string.IsNullOrWhiteSpace(rawSlotName))
        {
            if (slotToMaterial.TryGetValue(rawSlotName, out string? mapped) && isEmitted(mapped))
                return mapped;

            string stripped = StripTrailingNumericSuffix(rawSlotName);
            if (!string.Equals(stripped, rawSlotName, StringComparison.Ordinal) &&
                slotToMaterial.TryGetValue(stripped, out string? mappedStripped) &&
                isEmitted(mappedStripped))
            {
                return mappedStripped;
            }

            // 2. Direct emitted material match (exact or MI_/numeric-suffix stem)
            if (isEmitted(rawSlotName))
                return rawSlotName;
        }

        // Build deduplicated pool of emitted candidate materials
        var candidates = new List<string>();
        foreach (var sl in authoredSlots)
        {
            if (!string.IsNullOrWhiteSpace(sl.MaterialInterfaceName) &&
                isEmitted(sl.MaterialInterfaceName) &&
                !candidates.Contains(sl.MaterialInterfaceName, StringComparer.OrdinalIgnoreCase))
            {
                candidates.Add(sl.MaterialInterfaceName);
            }
        }
        foreach (string imp in importedMaterials)
        {
            if (!string.IsNullOrWhiteSpace(imp) &&
                isEmitted(imp) &&
                !candidates.Contains(imp, StringComparer.OrdinalIgnoreCase))
            {
                candidates.Add(imp);
            }
        }

        if (candidates.Count == 1)
            return candidates[0];

        // 3. Semantic token & role matching (prevents alphabetical import swaps such as bark <-> leaves)
        if (candidates.Count > 1 && !string.IsNullOrWhiteSpace(rawSlotName))
        {
            string? bestCand = null;
            int bestScore = int.MinValue;
            foreach (string cand in candidates)
            {
                int score = ScoreMaterialMatch(rawSlotName, cand);
                if (score > bestScore)
                {
                    bestScore = score;
                    bestCand = cand;
                }
            }
            if (bestCand is not null && bestScore > 0)
                return bestCand;
        }

        // 4. Authored StaticMaterials positional fallback ONLY (never alphabetical asset.Imports)
        if (sectionIndex >= 0 && sectionIndex < authoredSlots.Count)
        {
            string? authoredMat = authoredSlots[sectionIndex].MaterialInterfaceName
                               ?? authoredSlots[sectionIndex].MaterialSlotName;
            if (!string.IsNullOrWhiteSpace(authoredMat) &&
                isEmitted(authoredMat) &&
                !HasConflictingMaterialRole(rawSlotName, authoredMat))
            {
                return authoredMat;
            }
        }

        if (!string.IsNullOrWhiteSpace(rawSlotName) && slotToMaterial.TryGetValue(rawSlotName, out string? unemittedMapped))
            return unemittedMapped;

        return rawSlotName;
    }

    private enum MaterialSemanticRole { None, BarkWood, FoliageLeaf, Cap }

    private static readonly HashSet<string> GenericMaterialTokens = new(StringComparer.OrdinalIgnoreCase)
    {
        "mi", "m", "t", "sm", "mat", "material", "inst", "instance",
        "branch", "branches", "lod", "lod0", "lod1", "lod2", "lod3",
        "mesh", "default", "master", "gf", "ue", "tex", "texture"
    };

    private static readonly HashSet<string> BarkWoodKeywords = new(StringComparer.OrdinalIgnoreCase)
    {
        "bark", "trunk", "wood", "log", "stump", "stem", "twig", "twigs", "limb"
    };

    private static readonly HashSet<string> FoliageLeafKeywords = new(StringComparer.OrdinalIgnoreCase)
    {
        "atlas", "leaf", "leaves", "needle", "needles", "foliage", "card", "cards", "crown", "canopy", "billboard"
    };

    private static readonly HashSet<string> CapKeywords = new(StringComparer.OrdinalIgnoreCase)
    {
        "cap", "caps"
    };

    private static int ScoreMaterialMatch(string slotName, string candidateName)
    {
        var slotTokens = TokenizeMaterialName(slotName);
        var candTokens = TokenizeMaterialName(candidateName);

        var slotRole = ClassifyMaterialRole(slotTokens);
        var candRole = ClassifyMaterialRole(candTokens);

        int score = 0;
        if (slotRole != MaterialSemanticRole.None && candRole != MaterialSemanticRole.None)
        {
            if (slotRole == candRole)
                score += 25;
            else
                score -= 100; // Hard guard: never map bark <-> leaves/atlas or caps
        }

        foreach (string st in slotTokens)
        {
            if (GenericMaterialTokens.Contains(st)) continue;
            if (candTokens.Contains(st))
            {
                bool isNumericCode = st.All(char.IsDigit) && st.Length <= 3;
                score += isNumericCode ? 16 : 10;
            }
            else if (st.Length >= 4)
            {
                foreach (string ct in candTokens)
                {
                    if (GenericMaterialTokens.Contains(ct) || ct.Length < 4) continue;
                    if (ct.Contains(st, StringComparison.OrdinalIgnoreCase) || st.Contains(ct, StringComparison.OrdinalIgnoreCase))
                    {
                        score += 4;
                        break;
                    }
                }
            }
        }

        return score;
    }

    private static bool HasConflictingMaterialRole(string slotName, string candidateName)
    {
        if (string.IsNullOrWhiteSpace(slotName) || string.IsNullOrWhiteSpace(candidateName))
            return false;
        var r1 = ClassifyMaterialRole(TokenizeMaterialName(slotName));
        var r2 = ClassifyMaterialRole(TokenizeMaterialName(candidateName));
        return r1 != MaterialSemanticRole.None && r2 != MaterialSemanticRole.None && r1 != r2;
    }

    private static MaterialSemanticRole ClassifyMaterialRole(HashSet<string> tokens)
    {
        bool isBark = tokens.Any(BarkWoodKeywords.Contains);
        bool isCap = tokens.Any(CapKeywords.Contains);
        bool isFoliage = tokens.Any(FoliageLeafKeywords.Contains)
                      || (!isBark && (tokens.Contains("frond") || tokens.Contains("fronds")));

        if (isBark && !isFoliage && !isCap) return MaterialSemanticRole.BarkWood;
        if (isFoliage && !isBark && !isCap) return MaterialSemanticRole.FoliageLeaf;
        if (isCap && !isBark && !isFoliage) return MaterialSemanticRole.Cap;
        return MaterialSemanticRole.None;
    }

    private static HashSet<string> TokenizeMaterialName(string name)
    {
        var tokens = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        if (string.IsNullOrWhiteSpace(name)) return tokens;

        int start = 0;
        for (int i = 0; i <= name.Length; i++)
        {
            bool boundary = i == name.Length
                         || !char.IsLetterOrDigit(name[i])
                         || (i > start && char.IsUpper(name[i]) && char.IsLower(name[i - 1]));
            if (boundary)
            {
                if (i > start)
                {
                    string tok = name[start..i].ToLowerInvariant();
                    if (tok.Length > 0)
                        tokens.Add(tok);
                }
                start = (i < name.Length && !char.IsLetterOrDigit(name[i])) ? i + 1 : i;
            }
        }
        return tokens;
    }

    private static string StripTrailingNumericSuffix(string name)
    {
        int i = name.Length - 1;
        while (i >= 0 && char.IsDigit(name[i])) i--;
        return (i < name.Length - 1 && i > 0 && (name[i] == '_' || name[i] == '.'))
            ? name[..i]
            : name;
    }

    private bool CollectLandscapeGrassType(UAsset asset)
    {
        var extracted = ExtractLandscapeGrassVarieties(asset);
        if (extracted.Count == 0)
            return false;
        _landscapeGrassVarieties.AddRange(extracted);
        return true;
    }

    public static List<LandscapeGrassVariety> ExtractLandscapeGrassVarieties(UAsset asset)
    {
        var results = new List<LandscapeGrassVariety>();
        var lgtExp = asset.Exports.FirstOrDefault(e =>
            GetExportClassName(asset, e).Equals("LandscapeGrassType", StringComparison.OrdinalIgnoreCase));
        if (lgtExp is null)
            return results;

        string lgtName = lgtExp.ObjectName?.Value?.Value ?? "LandscapeGrassType";

        if (lgtExp is NormalExport ne)
        {
            var arr = FindProp<ArrayPropertyData>(ne, "GrassVarieties");
            if (arr?.Value is not null)
            {
                foreach (var st in arr.Value.OfType<StructPropertyData>())
                {
                    if (st.Value is null) continue;
                    string? meshName = ReadObjectRefNameFromProps(asset, st.Value, "GrassMesh");
                    if (string.IsNullOrWhiteSpace(meshName)) continue;

                    float density = 20f;
                    var gdProp = st.Value.FirstOrDefault(p => p.Name?.Value?.Value == "GrassDensity");
                    if (gdProp is FloatPropertyData gdFlt) density = gdFlt.Value;
                    else if (gdProp is StructPropertyData gdSt && gdSt.Value is not null)
                        density = ReadFloatFromProps(gdSt.Value, "Default", 20f);

                    float scaleMin = 0.8f, scaleMax = 1.2f;
                    var sxProp = st.Value.OfType<StructPropertyData>().FirstOrDefault(p => p.Name?.Value?.Value == "ScaleX");
                    if (sxProp?.Value is not null)
                    {
                        scaleMin = ReadFloatFromProps(sxProp.Value, "Min", 0.8f);
                        scaleMax = ReadFloatFromProps(sxProp.Value, "Max", 1.2f);
                    }
                    if (scaleMin <= 0.05f) scaleMin = 0.8f;
                    if (scaleMax < scaleMin) scaleMax = scaleMin;

                    float endCullM = 100f;
                    var ecProp = st.Value.FirstOrDefault(p => p.Name?.Value?.Value == "EndCullDistance");
                    if (ecProp is IntPropertyData ecInt && ecInt.Value > 0) endCullM = ecInt.Value * UnrealTransform.CmToMeters;
                    else if (ecProp is StructPropertyData ecSt && ecSt.Value is not null)
                    {
                        int cm = ReadIntFromProps(ecSt.Value, "Default", 10000);
                        if (cm > 0) endCullM = cm * UnrealTransform.CmToMeters;
                    }

                    bool randomRot = st.Value.OfType<BoolPropertyData>()
                        .FirstOrDefault(p => p.Name?.Value?.Value == "RandomRotation")?.Value ?? true;
                    bool alignSurf = st.Value.OfType<BoolPropertyData>()
                        .FirstOrDefault(p => p.Name?.Value?.Value == "AlignToSurface")?.Value ?? true;

                    results.Add(new LandscapeGrassVariety(lgtName, meshName, density, scaleMin, scaleMax, endCullM, randomRot, alignSurf));
                }
            }
            return results;
        }

        if (lgtExp is RawExport re && re.Data is { Length: >= 64 })
        {
            var names = asset.GetNameMapIndexList();
            int FindName(string s)
            {
                for (int k = 0; k < names.Count; k++)
                    if (string.Equals(names[k]?.Value, s, StringComparison.Ordinal)) return k;
                return -1;
            }

            int gmIdx = FindName("GrassMesh");
            int gdIdx = FindName("GrassDensity");
            int ecIdx = FindName("EndCullDistance");
            int sxIdx = FindName("ScaleX");
            int minIdx = FindName("Min");
            int maxIdx = FindName("Max");
            int rrIdx = FindName("RandomRotation");
            int asIdx = FindName("AlignToSurface");
            int objIdx = FindName("ObjectProperty");
            int fltIdx = FindName("FloatProperty");
            int strIdx = FindName("StructProperty");
            int boolIdx = FindName("BoolProperty");
            if (gmIdx < 0 || objIdx < 0)
                return results;

            byte[] d = re.Data;
            var meshOffsets = new List<(int Offset, string MeshName)>();
            for (int i = 0; i <= d.Length - 29; i++)
            {
                if (System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(d.AsSpan(i, 4)) != gmIdx) continue;
                if (System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(d.AsSpan(i + 4, 4)) != 0) continue;
                if (System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(d.AsSpan(i + 8, 4)) != objIdx) continue;
                if (System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(d.AsSpan(i + 12, 4)) != 0) continue;
                byte hasGuid = d[i + 24];
                if (hasGuid is not (0 or 1)) continue;
                int valOff = i + 25 + (hasGuid != 0 ? 16 : 0);
                if (valOff + 4 > d.Length) continue;
                int pkgIdx = System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(d.AsSpan(valOff, 4));
                string? meshName = ResolvePackageIndexName(asset, pkgIdx);
                meshOffsets.Add((i, meshName ?? ""));
            }

            for (int m = 0; m < meshOffsets.Count; m++)
            {
                var (start, meshName) = meshOffsets[m];
                if (string.IsNullOrWhiteSpace(meshName)) continue;
                int end = m + 1 < meshOffsets.Count ? meshOffsets[m + 1].Offset : System.Math.Min(d.Length, start + 2048);

                float density = 20f, scaleMin = 0.8f, scaleMax = 1.2f, endCullM = 100f;
                bool randomRot = true, alignSurf = true;

                for (int j = start + 29; j + 29 <= end; j++)
                {
                    int ni = System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(d.AsSpan(j, 4));
                    if (System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(d.AsSpan(j + 4, 4)) != 0) continue;
                    int ti = System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(d.AsSpan(j + 8, 4));
                    if (System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(d.AsSpan(j + 12, 4)) != 0) continue;

                    if (ni == gdIdx && ti == strIdx && j + 57 <= end)
                    {
                        float f4 = System.Buffers.Binary.BinaryPrimitives.ReadSingleLittleEndian(d.AsSpan(j + 53, 4));
                        float f1 = System.Buffers.Binary.BinaryPrimitives.ReadSingleLittleEndian(d.AsSpan(j + 50, 4));
                        if (float.IsFinite(f4) && f4 > 0.01f && f4 < 100000f) density = f4;
                        else if (float.IsFinite(f1) && f1 > 0.01f && f1 < 100000f) density = f1;
                    }
                    else if (ni == ecIdx && ti == strIdx && j + 57 <= end)
                    {
                        int c4 = System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(d.AsSpan(j + 53, 4));
                        int c1 = System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(d.AsSpan(j + 50, 4));
                        int cm = (c4 > 0 && c4 < 500000) ? c4 : (c1 > 0 && c1 < 500000 ? c1 : 10000);
                        endCullM = cm * UnrealTransform.CmToMeters;
                    }
                    else if (ni == sxIdx && ti == strIdx && fltIdx >= 0)
                    {
                        int lim = System.Math.Min(end, j + 180);
                        for (int k = j + 49; k + 29 <= lim; k++)
                        {
                            int kn = System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(d.AsSpan(k, 4));
                            int kt = System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(d.AsSpan(k + 8, 4));
                            if (kt != fltIdx) continue;
                            byte khg = d[k + 24];
                            int kvo = k + 25 + (khg != 0 ? 16 : 0);
                            if (kvo + 4 > lim) continue;
                            float fv = System.Buffers.Binary.BinaryPrimitives.ReadSingleLittleEndian(d.AsSpan(kvo, 4));
                            if (!float.IsFinite(fv) || fv <= 0.01f || fv > 50f) continue;
                            if (kn == minIdx) scaleMin = fv;
                            else if (kn == maxIdx) scaleMax = fv;
                        }
                    }
                    else if (ni == rrIdx && ti == boolIdx)
                    {
                        randomRot = d[j + 24] != 0;
                    }
                    else if (ni == asIdx && ti == boolIdx)
                    {
                        alignSurf = d[j + 24] != 0;
                    }
                }

                if (scaleMax < scaleMin) scaleMax = scaleMin;
                results.Add(new LandscapeGrassVariety(lgtName, meshName, density, scaleMin, scaleMax, endCullM, randomRot, alignSurf));
            }
        }

        return results;
    }

    private void ScatterLandscapeGrassVarieties(
        LuciaSceneDocument sceneDoc,
        LuciaSceneEntity terrainEntity,
        ushort[] heights,
        int resX,
        int resZ,
        Dictionary<string, string> emittedAssetMap,
        SceneConversionReport report,
        ref int entityCounter,
        string sceneSeedName)
    {
        if (heights.Length < resX * resZ || resX < 2 || resZ < 2)
            return;

        // Deduplicate varieties by MeshName (summing densities across LGT layers) and keep only converted meshes
        var merged = new Dictionary<string, LandscapeGrassVariety>(StringComparer.OrdinalIgnoreCase);
        foreach (var v in _landscapeGrassVarieties)
        {
            if (!emittedAssetMap.ContainsKey(v.MeshName))
                continue;
            if (merged.TryGetValue(v.MeshName, out var existing))
            {
                merged[v.MeshName] = existing with
                {
                    Density = existing.Density + v.Density,
                    ScaleMin = System.Math.Min(existing.ScaleMin, v.ScaleMin),
                    ScaleMax = System.Math.Max(existing.ScaleMax, v.ScaleMax)
                };
            }
            else
            {
                merged[v.MeshName] = v;
            }
        }
        if (merged.Count == 0)
            return;

        static bool IsRockOrDebrisMesh(string meshName) =>
            meshName.Contains("Rock", StringComparison.OrdinalIgnoreCase) ||
            meshName.Contains("Stone", StringComparison.OrdinalIgnoreCase) ||
            meshName.Contains("Pebble", StringComparison.OrdinalIgnoreCase) ||
            meshName.Contains("GroundPiece", StringComparison.OrdinalIgnoreCase) ||
            meshName.Contains("Boulder", StringComparison.OrdinalIgnoreCase);

        var floraVarieties = merged.Values.Where(v => !IsRockOrDebrisMesh(v.MeshName)).OrderBy(v => v.MeshName, StringComparer.OrdinalIgnoreCase).ToList();
        var rockVarieties = merged.Values.Where(v => IsRockOrDebrisMesh(v.MeshName)).OrderBy(v => v.MeshName, StringComparer.OrdinalIgnoreCase).ToList();

        // Activate Lucia's native GPU TerrainGrass whenever LandscapeGrassType contains flora varieties
        if (floraVarieties.Count > 0)
        {
            terrainEntity.HasTerrainGrass = true;
            terrainEntity.TerrainGrassBladesPerSqm = 42.0f;
            terrainEntity.TerrainGrassBladeHeight = 0.24f;
            terrainEntity.TerrainGrassBladeWidth = 0.022f;
            float maxCull = floraVarieties.Max(v => v.EndCullDistanceMeters);
            terrainEntity.TerrainGrassRange = System.Math.Clamp(maxCull > 10f ? maxCull * 0.85f : 85f, 45f, 110f);
        }

        float sizeX = terrainEntity.TerrainSizeX;
        float sizeZ = terrainEntity.TerrainSizeZ;
        float heightScale = terrainEntity.TerrainHeightScale;
        float minX = terrainEntity.Position.X - sizeX * 0.5f;
        float minZ = terrainEntity.Position.Z - sizeZ * 0.5f;
        float minY = terrainEntity.Position.Y;

        float SampleHeight(float wx, float wz)
        {
            float u = System.Math.Clamp((wx - minX) / sizeX, 0f, 1f);
            float v = System.Math.Clamp((wz - minZ) / sizeZ, 0f, 1f);
            float fx = u * (resX - 1);
            float fz = v * (resZ - 1);
            int x0 = System.Math.Clamp((int)fx, 0, resX - 1);
            int z0 = System.Math.Clamp((int)fz, 0, resZ - 1);
            int x1 = System.Math.Min(resX - 1, x0 + 1);
            int z1 = System.Math.Min(resZ - 1, z0 + 1);
            float tx = fx - x0;
            float tz = fz - z0;
            float h00 = heights[z0 * resX + x0];
            float h10 = heights[z0 * resX + x1];
            float h01 = heights[z1 * resX + x0];
            float h11 = heights[z1 * resX + x1];
            float h0 = h00 + (h10 - h00) * tx;
            float h1 = h01 + (h11 - h01) * tx;
            float h = h0 + (h1 - h0) * tz;
            return minY + (h / 65535.0f) * heightScale;
        }

        Vector3 SampleNormal(float wx, float wz)
        {
            const float step = 0.5f;
            float hL = SampleHeight(wx - step, wz);
            float hR = SampleHeight(wx + step, wz);
            float hD = SampleHeight(wx, wz - step);
            float hU = SampleHeight(wx, wz + step);
            float dhdx = (hR - hL) / (2f * step);
            float dhdz = (hU - hD) / (2f * step);
            return Vector3.Normalize(new Vector3(-dhdx, 1.0f, -dhdz));
        }

        // Compute authored focus zone from cameras & placed props inside the terrain (fallback: central 55%)
        float marginX = sizeX * 0.04f;
        float marginZ = sizeZ * 0.04f;
        float fullMinX = minX + marginX, fullMaxX = minX + sizeX - marginX;
        float fullMinZ = minZ + marginZ, fullMaxZ = minZ + sizeZ - marginZ;

        var focusPts = sceneDoc.Entities
            .Where(e => (e.HasCamera || (!string.IsNullOrEmpty(e.MeshAssetPath) && !e.Name.Contains("Hemlock", StringComparison.OrdinalIgnoreCase))) &&
                        e.Position.X >= fullMinX && e.Position.X <= fullMaxX &&
                        e.Position.Z >= fullMinZ && e.Position.Z <= fullMaxZ)
            .Select(e => e.Position)
            .ToList();

        float focusMinX, focusMaxX, focusMinZ, focusMaxZ;
        if (focusPts.Count >= 4)
        {
            var xs = focusPts.Select(p => p.X).OrderBy(x => x).ToList();
            var zs = focusPts.Select(p => p.Z).OrderBy(z => z).ToList();
            focusMinX = System.Math.Max(fullMinX, xs[xs.Count / 10] - 12f);
            focusMaxX = System.Math.Min(fullMaxX, xs[(xs.Count * 9) / 10] + 12f);
            focusMinZ = System.Math.Max(fullMinZ, zs[zs.Count / 10] - 12f);
            focusMaxZ = System.Math.Min(fullMaxZ, zs[(zs.Count * 9) / 10] + 12f);
        }
        else
        {
            focusMinX = minX + sizeX * 0.22f;
            focusMaxX = minX + sizeX * 0.78f;
            focusMinZ = minZ + sizeZ * 0.22f;
            focusMaxZ = minZ + sizeZ * 0.78f;
        }

        // Deterministic PRNG seeded by scene name
        uint rngState = 2166136261u;
        foreach (char ch in sceneSeedName)
        {
            rngState ^= ch;
            rngState *= 16777619u;
        }
        float NextFloat()
        {
            rngState ^= rngState << 13;
            rngState ^= rngState >> 17;
            rngState ^= rngState << 5;
            return (rngState & 0x00FFFFFFu) / 16777216.0f;
        }

        static double[] BuildCumulativeWeights(List<LandscapeGrassVariety> list)
        {
            var cdf = new double[list.Count];
            double total = 0;
            for (int i = 0; i < list.Count; i++)
            {
                // Square-root compression preserves Unreal relative densities while preventing
                // ultra-dense micro-clovers from starving ferns/wildflowers/shrubs under a capped budget.
                total += System.Math.Sqrt(System.Math.Max(1.0, list[i].Density));
                cdf[i] = total;
            }
            for (int i = 0; i < list.Count; i++)
                cdf[i] /= total;
            return cdf;
        }

        static bool ShouldCastGroundCoverShadow(string meshName) =>
            meshName.Contains("Fern", StringComparison.OrdinalIgnoreCase) ||
            meshName.Contains("Elden", StringComparison.OrdinalIgnoreCase) ||
            meshName.Contains("Vibirnum", StringComparison.OrdinalIgnoreCase) ||
            meshName.Contains("Seedling", StringComparison.OrdinalIgnoreCase) ||
            meshName.Contains("TallDryGrass", StringComparison.OrdinalIgnoreCase) ||
            meshName.Contains("Nettle", StringComparison.OrdinalIgnoreCase) ||
            meshName.Contains("Rock", StringComparison.OrdinalIgnoreCase) ||
            meshName.Contains("GroundPiece", StringComparison.OrdinalIgnoreCase);

        int nextEntityId = entityCounter;
        void EmitScatterGroup(
            List<LandscapeGrassVariety> varieties,
            int budget,
            float minNormalY,
            float maxNormalY,
            float zoneMinX, float zoneMaxX,
            float zoneMinZ, float zoneMaxZ,
            string tag)
        {
            if (varieties.Count == 0 || budget <= 0)
                return;
            var cdf = BuildCumulativeWeights(varieties);
            int gridN = System.Math.Max(4, (int)MathF.Ceiling(MathF.Sqrt(budget * 1.35f)));
            float cellW = (zoneMaxX - zoneMinX) / gridN;
            float cellH = (zoneMaxZ - zoneMinZ) / gridN;
            int placed = 0;

            for (int gz = 0; gz < gridN && placed < budget; gz++)
            {
                for (int gx = 0; gx < gridN && placed < budget; gx++)
                {
                    float wx = zoneMinX + (gx + NextFloat()) * cellW;
                    float wz = zoneMinZ + (gz + NextFloat()) * cellH;
                    var normal = SampleNormal(wx, wz);
                    if (normal.Y < minNormalY || normal.Y > maxNormalY)
                        continue;

                    double r = NextFloat();
                    int vIdx = 0;
                    while (vIdx + 1 < varieties.Count && r > cdf[vIdx])
                        vIdx++;
                    var v = varieties[vIdx];

                    float wy = SampleHeight(wx, wz);
                    float scl = System.Math.Clamp(v.ScaleMin + NextFloat() * (v.ScaleMax - v.ScaleMin), 0.35f, 2.5f);
                    wy -= 0.02f * scl;

                    float yaw = v.RandomRotation ? NextFloat() * MathF.PI * 2f : 0f;
                    var rot = Quaternion.CreateFromAxisAngle(Vector3.UnitY, yaw);
                    if (v.AlignToSurface)
                    {
                        var up = Vector3.Normalize(Vector3.Lerp(Vector3.UnitY, normal, 0.72f));
                        var axis = Vector3.Cross(Vector3.UnitY, up);
                        if (axis.LengthSquared() > 1e-6f)
                        {
                            float dot = System.Math.Clamp(Vector3.Dot(Vector3.UnitY, up), -1f, 1f);
                            var tilt = Quaternion.CreateFromAxisAngle(Vector3.Normalize(axis), MathF.Acos(dot));
                            rot = Quaternion.Normalize(tilt * rot);
                        }
                    }

                    string meshRel = ResolveModelPath(v.MeshName, emittedAssetMap);
                    int subCount = _meshSubmeshCount.GetValueOrDefault(v.MeshName, 1);
                    bool castShadow = ShouldCastGroundCoverShadow(v.MeshName);
                    string? matRel0 = ResolveSubmeshMaterialOverride(v.MeshName, 0, null, emittedAssetMap);

                    sceneDoc.Entities.Add(new LuciaSceneEntity
                    {
                        Id = $"ue_{++nextEntityId:D4}",
                        Name = $"{v.MeshName}_{tag}_{placed:D4}",
                        Position = new Vector3(wx, wy, wz),
                        Rotation = rot,
                        Scale = new Vector3(scl, scl, scl),
                        MeshAssetPath = meshRel,
                        MeshId = 0,
                        MaterialAssetPath = matRel0,
                        CastShadows = castShadow
                    });
                    for (int smIdx = 1; smIdx < subCount; smIdx++)
                    {
                        string? subMatRel = ResolveSubmeshMaterialOverride(v.MeshName, smIdx, null, emittedAssetMap);
                        sceneDoc.Entities.Add(new LuciaSceneEntity
                        {
                            Id = $"ue_{++nextEntityId:D4}",
                            Name = $"{v.MeshName}_{tag}_{placed:D4}_sub{smIdx}",
                            Position = new Vector3(wx, wy, wz),
                            Rotation = rot,
                            Scale = new Vector3(scl, scl, scl),
                            MeshAssetPath = meshRel,
                            MeshId = smIdx,
                            MaterialAssetPath = subMatRel,
                            CastShadows = castShadow
                        });
                    }
                    placed++;
                    report.ResolvedMeshes++;
                    report.SeededMeshes++;
                }
            }
        }

        int floraBudget = rockVarieties.Count > 0 ? 1850 : 2400;
        int rockBudget = floraVarieties.Count > 0 ? 550 : 2400;

        // 70% in the authored focus valley/clearing, 30% across the surrounding terrain slopes
        EmitScatterGroup(floraVarieties, (int)(floraBudget * 0.70f), 0.78f, 1.0f, focusMinX, focusMaxX, focusMinZ, focusMaxZ, "lgt");
        EmitScatterGroup(floraVarieties, floraBudget - (int)(floraBudget * 0.70f), 0.78f, 1.0f, fullMinX, fullMaxX, fullMinZ, fullMaxZ, "lgt_outer");
        EmitScatterGroup(rockVarieties, (int)(rockBudget * 0.70f), 0.55f, 1.0f, focusMinX, focusMaxX, focusMinZ, focusMaxZ, "lgt_rock");
        EmitScatterGroup(rockVarieties, rockBudget - (int)(rockBudget * 0.70f), 0.55f, 1.0f, fullMinX, fullMaxX, fullMinZ, fullMaxZ, "lgt_rock_outer");
        entityCounter = nextEntityId;
    }

    private static int FindPngSignature(ReadOnlySpan<byte> data)
    {
        ReadOnlySpan<byte> sig = [0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A];
        return data.IndexOf(sig);
    }

    private static string SanitizeRelativePath(string rel)
    {
        string normalized = rel.Replace('\\', '/').TrimStart('/');
        if (normalized.EndsWith(".uasset", StringComparison.OrdinalIgnoreCase))
            normalized = normalized[..^7];
        else if (normalized.EndsWith(".umap", StringComparison.OrdinalIgnoreCase))
            normalized = normalized[..^5];
        return string.IsNullOrWhiteSpace(normalized) ? "Asset" : normalized;
    }

    private static string SanitizeFileName(string raw)
    {
        var chars = raw.Select(c => char.IsLetterOrDigit(c) || c is '_' or '-' ? c : '_').ToArray();
        return chars.Length > 0 ? new string(chars) : "UnrealAsset";
    }
}
