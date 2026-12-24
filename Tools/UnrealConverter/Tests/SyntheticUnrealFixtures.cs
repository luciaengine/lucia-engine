using System.Buffers.Binary;
using System.IO.Compression;
using System.Numerics;
using System.Security.Cryptography;
using System.Text;
using GameEngine.UnrealConverter.Emitters;
using GameEngine.UnrealConverter.Parsers;
using UAssetAPI;
using UAssetAPI.ExportTypes;
using UAssetAPI.PropertyTypes.Objects;
using UAssetAPI.PropertyTypes.Structs;
using UAssetAPI.UnrealTypes;

namespace GameEngine.UnrealConverter.Tests;

/// <summary>
/// Programmatically generates real binary Unreal Engine synthetic test fixtures:
///   - Uncooked UE5.4 .uasset files (StaticMesh w/ FRawMesh, Texture2D BGRA8 & TC_Normalmap,
///     Material w/ expression graph, PCGGraph, GeometryScript Blueprint)
///   - Uncooked UE5.4 .umap level with StaticMeshActor, SplineComponent+SplineMesh,
///     Landscape (16-bit heights), PCGComponent, Lights, Camera, SkyLight
///   - Cooked Unreal Pak v8 archive (.pak) with mount point, SHA-1 index, uncompressed + Zlib entries
/// </summary>
public static class SyntheticUnrealFixtures
{
    public static string WriteSyntheticUncookedProject(string rootDir)
    {
        Directory.CreateDirectory(rootDir);
        WriteUncookedStaticMesh(Path.Combine(rootDir, "SM_Crate.uasset"));
        WriteUncookedTexture(Path.Combine(rootDir, "T_Crate_D.uasset"), isNormal: false);
        WriteUncookedTexture(Path.Combine(rootDir, "T_Crate_N.uasset"), isNormal: true);
        WriteUncookedMaterialGraph(Path.Combine(rootDir, "M_Crate.uasset"));
        WriteUncookedPcgGraph(Path.Combine(rootDir, "PCG_Forest.uasset"));
        WriteUncookedGeometryScriptBlueprint(Path.Combine(rootDir, "BP_ParametricWall.uasset"));
        WriteUncookedLevel(Path.Combine(rootDir, "DemoLevel.umap"));
        return rootDir;
    }

    public static void WriteUncookedStaticMesh(string path)
    {
        var asset = CreateBaseAsset("SM_Crate");
        var clsIdx = AddClassImport(asset, "/Script/Engine", "StaticMesh");

        var exp = MakeExport(asset, "SM_Crate", clsIdx, FPackageIndex.FromRawIndex(0));

        // Add StaticMaterials slot name
        var slotStruct = new StructPropertyData(FName.FromString(asset, "StaticMaterials"), FName.FromString(asset, "StaticMaterial"))
        {
            Value = [new NamePropertyData(FName.FromString(asset, "MaterialSlotName")) { Value = FName.FromString(asset, "M_Crate") }]
        };
        exp.Data.Add(new ArrayPropertyData(FName.FromString(asset, "StaticMaterials"))
        {
            ArrayType = FName.FromString(asset, "StructProperty"),
            DummyStruct = new StructPropertyData(FName.FromString(asset, "StaticMaterials"), FName.FromString(asset, "StaticMaterial")),
            Value = [slotStruct]
        });

        // Attach clean FRawMesh pyramid (4 triangles, in UE cm)
        Vector3[] verts =
        [
            new(0, 0, 0),
            new(100, 0, 0),
            new(100, 100, 0),
            new(0, 100, 0),
            new(50, 50, 120)
        ];
        uint[] wedges = [0, 1, 4, 1, 2, 4, 2, 3, 4, 3, 0, 4];
        int[] faceMats = [0, 0, 0, 0];
        Vector2[] uvs = Enumerable.Range(0, wedges.Length).Select(i => new Vector2(i % 2, (i / 2) % 2)).ToArray();

        exp.Extras = UncookedBulkMeshDecoder.EncodeFRawMesh(verts, wedges, faceMats, null, uvs);
        asset.Exports.Add(exp);
        asset.Write(path);
    }

    public static void WriteUncookedTexture(string path, bool isNormal)
    {
        string name = Path.GetFileNameWithoutExtension(path);
        var asset = CreateBaseAsset(name);
        var clsIdx = AddClassImport(asset, "/Script/Engine", "Texture2D");

        var exp = MakeExport(asset, name, clsIdx, FPackageIndex.FromRawIndex(0));

        var sourceStruct = new StructPropertyData(FName.FromString(asset, "Source"), FName.FromString(asset, "TextureSource"))
        {
            Value =
            [
                new IntPropertyData(FName.FromString(asset, "SizeX")) { Value = 4 },
                new IntPropertyData(FName.FromString(asset, "SizeY")) { Value = 4 },
                new BytePropertyData(FName.FromString(asset, "Format"))
                {
                    ByteType = BytePropertyType.FName,
                    EnumType = FName.FromString(asset, "ETextureSourceFormat"),
                    EnumValue = FName.FromString(asset, "TSF_BGRA8")
                }
            ]
        };
        exp.Data.Add(sourceStruct);

        if (isNormal)
        {
            exp.Data.Add(new BytePropertyData(FName.FromString(asset, "CompressionSettings"))
            {
                ByteType = BytePropertyType.FName,
                EnumType = FName.FromString(asset, "TextureCompressionSettings"),
                EnumValue = FName.FromString(asset, "TC_Normalmap")
            });
        }

        // 4x4 BGRA8 pixels: B=255, G=64 (so DX->GL normal flip becomes 255-64=191), R=128, A=255
        byte[] bgra = new byte[4 * 4 * 4];
        for (int i = 0; i < 16; i++)
        {
            bgra[i * 4 + 0] = 255; // B
            bgra[i * 4 + 1] = 64;  // G
            bgra[i * 4 + 2] = 128; // R
            bgra[i * 4 + 3] = 255; // A
        }
        exp.Extras = bgra;
        asset.Exports.Add(exp);
        asset.Write(path);
    }

    public static void WriteUncookedMaterialGraph(string path)
    {
        var asset = CreateBaseAsset("M_Crate");
        var matCls = AddClassImport(asset, "/Script/Engine", "Material");
        var colCls = AddClassImport(asset, "/Script/Engine", "MaterialExpressionConstant3Vector");
        var scalarCls = AddClassImport(asset, "/Script/Engine", "MaterialExpressionScalarParameter");
        var fresnelCls = AddClassImport(asset, "/Script/Engine", "MaterialExpressionFresnel");

        // Export 1: Material
        var matExp = MakeExport(asset, "M_Crate", matCls, FPackageIndex.FromRawIndex(0));
        matExp.Data.Add(new BoolPropertyData(FName.FromString(asset, "TwoSided")) { Value = true });

        // BaseColor -> Export 2 (ColorConstant), Roughness -> Export 3 (ScalarParameter)
        matExp.Data.Add(new StructPropertyData(FName.FromString(asset, "BaseColor"), FName.FromString(asset, "ColorMaterialInput"))
        {
            Value = [new ObjectPropertyData(FName.FromString(asset, "Expression")) { Value = FPackageIndex.FromExport(1) }]
        });
        matExp.Data.Add(new StructPropertyData(FName.FromString(asset, "Roughness"), FName.FromString(asset, "ScalarMaterialInput"))
        {
            Value = [new ObjectPropertyData(FName.FromString(asset, "Expression")) { Value = FPackageIndex.FromExport(2) }]
        });

        // Export 2: Constant3Vector
        var colExp = MakeExport(asset, "MaterialExpressionConstant3Vector_0", colCls, FPackageIndex.FromExport(0));
        colExp.Data.Add(new StructPropertyData(FName.FromString(asset, "Constant"), FName.FromString(asset, "LinearColor"))
        {
            Value = [new LinearColorPropertyData(FName.FromString(asset, "Constant")) { Value = new FLinearColor(0.2f, 0.5f, 0.8f, 1.0f) }]
        });

        // Export 3: ScalarParameter
        var scalarExp = MakeExport(asset, "MaterialExpressionScalarParameter_0", scalarCls, FPackageIndex.FromExport(0));
        scalarExp.Data.Add(new NamePropertyData(FName.FromString(asset, "ParameterName")) { Value = FName.FromString(asset, "RoughnessAmt") });
        scalarExp.Data.Add(new FloatPropertyData(FName.FromString(asset, "DefaultValue")) { Value = 0.35f });

        // Export 4: Fresnel
        var fresnelExp = MakeExport(asset, "MaterialExpressionFresnel_0", fresnelCls, FPackageIndex.FromExport(0));
        fresnelExp.Data.Add(new FloatPropertyData(FName.FromString(asset, "Exponent")) { Value = 4.0f });

        asset.Exports.Add(matExp);
        asset.Exports.Add(colExp);
        asset.Exports.Add(scalarExp);
        asset.Exports.Add(fresnelExp);
        asset.Write(path);
    }

    public static void WriteUncookedPcgGraph(string path)
    {
        var asset = CreateBaseAsset("PCG_Forest");
        var graphCls = AddClassImport(asset, "/Script/PCG", "PCGGraph");
        var samplerCls = AddClassImport(asset, "/Script/PCG", "PCGSurfaceSamplerSettings");
        var filterCls = AddClassImport(asset, "/Script/PCG", "PCGDensityFilterSettings");
        var xformCls = AddClassImport(asset, "/Script/PCG", "PCGTransformPointsSettings");
        var spawnerCls = AddClassImport(asset, "/Script/PCG", "PCGStaticMeshSpawnerSettings");
        var meshRef = AddAssetImport(asset, "/Game/SM_Crate", "StaticMesh", "SM_Crate");

        asset.Exports.Add(MakeExport(asset, "PCG_Forest", graphCls, FPackageIndex.FromRawIndex(0)));

        var sampler = MakeExport(asset, "SurfaceSampler_0", samplerCls, FPackageIndex.FromExport(0));
        sampler.Data.Add(new FloatPropertyData(FName.FromString(asset, "PointsPerSquaredMeter")) { Value = 0.2f });
        sampler.Data.Add(new FloatPropertyData(FName.FromString(asset, "Looseness")) { Value = 0.85f });
        asset.Exports.Add(sampler);

        var filter = MakeExport(asset, "DensityFilter_0", filterCls, FPackageIndex.FromExport(0));
        filter.Data.Add(new FloatPropertyData(FName.FromString(asset, "LowerBound")) { Value = 0.4f });
        filter.Data.Add(new FloatPropertyData(FName.FromString(asset, "UpperBound")) { Value = 1.0f });
        asset.Exports.Add(filter);

        var xform = MakeExport(asset, "TransformPoints_0", xformCls, FPackageIndex.FromExport(0));
        xform.Data.Add(new BoolPropertyData(FName.FromString(asset, "bUniformScale")) { Value = true });
        asset.Exports.Add(xform);

        var spawner = MakeExport(asset, "StaticMeshSpawner_0", spawnerCls, FPackageIndex.FromExport(0));
        spawner.Data.Add(new ObjectPropertyData(FName.FromString(asset, "StaticMesh")) { Value = meshRef });
        asset.Exports.Add(spawner);

        asset.Write(path);
    }

    public static void WriteUncookedGeometryScriptBlueprint(string path)
    {
        var asset = CreateBaseAsset("BP_ParametricWall");
        var bpCls = AddClassImport(asset, "/Script/Engine", "Blueprint");
        var k2Cls = AddClassImport(asset, "/Script/BlueprintGraph", "K2Node_CallFunction");

        asset.Exports.Add(MakeExport(asset, "BP_ParametricWall", bpCls, FPackageIndex.FromRawIndex(0)));

        var boxCall = MakeExport(asset, "K2Node_CallFunction_Box", k2Cls, FPackageIndex.FromExport(0));
        boxCall.Data.Add(new NamePropertyData(FName.FromString(asset, "FunctionName")) { Value = FName.FromString(asset, "AppendBox") });
        boxCall.Data.Add(new FloatPropertyData(FName.FromString(asset, "DimensionX")) { Value = 400f });
        boxCall.Data.Add(new FloatPropertyData(FName.FromString(asset, "DimensionY")) { Value = 50f });
        boxCall.Data.Add(new FloatPropertyData(FName.FromString(asset, "DimensionZ")) { Value = 300f });
        asset.Exports.Add(boxCall);

        var extrudeCall = MakeExport(asset, "K2Node_CallFunction_Extrude", k2Cls, FPackageIndex.FromExport(0));
        extrudeCall.Data.Add(new NamePropertyData(FName.FromString(asset, "FunctionName")) { Value = FName.FromString(asset, "ApplyMeshPolygroupExtrude") });
        extrudeCall.Data.Add(new FloatPropertyData(FName.FromString(asset, "Distance")) { Value = 40f });
        asset.Exports.Add(extrudeCall);

        asset.Write(path);
    }

    public static void WriteUncookedLevel(string path)
    {
        var asset = CreateBaseAsset("DemoLevel");
        var worldCls = AddClassImport(asset, "/Script/Engine", "World");
        var smCompCls = AddClassImport(asset, "/Script/Engine", "StaticMeshComponent");
        var splineCls = AddClassImport(asset, "/Script/Engine", "SplineComponent");
        var landscapeCls = AddClassImport(asset, "/Script/Landscape", "Landscape");
        var pcgCompCls = AddClassImport(asset, "/Script/PCG", "PCGComponent");
        var sunCls = AddClassImport(asset, "/Script/Engine", "DirectionalLightComponent");
        var camCls = AddClassImport(asset, "/Script/Engine", "CameraComponent");
        var meshRef = AddAssetImport(asset, "/Game/SM_Crate", "StaticMesh", "SM_Crate");
        var matRef = AddAssetImport(asset, "/Game/M_Crate", "Material", "M_Crate");
        var pcgRef = AddAssetImport(asset, "/Game/PCG_Forest", "PCGGraph", "PCG_Forest");

        asset.Exports.Add(MakeExport(asset, "DemoLevel", worldCls, FPackageIndex.FromRawIndex(0)));

        // 1. StaticMeshComponent at UE (1000, 200, 300) cm -> Lucia (2, 3, 10) m
        var smComp = MakeExport(asset, "CrateActor_Mesh", smCompCls, FPackageIndex.FromExport(0));
        smComp.Data.Add(MakeVectorStruct(asset, "RelativeLocation", 1000, 200, 300));
        smComp.Data.Add(MakeVectorStruct(asset, "RelativeScale3D", 2, 3, 4));
        smComp.Data.Add(new ObjectPropertyData(FName.FromString(asset, "StaticMesh")) { Value = meshRef });
        smComp.Data.Add(new ArrayPropertyData(FName.FromString(asset, "OverrideMaterials"))
        {
            ArrayType = FName.FromString(asset, "ObjectProperty"),
            Value = [new ObjectPropertyData(FName.FromString(asset, "OverrideMaterials")) { Value = matRef }]
        });
        asset.Exports.Add(smComp);

        // 2. SplineComponent (unbaked!)
        var splineComp = MakeExport(asset, "RoadSpline", splineCls, FPackageIndex.FromExport(0));
        splineComp.Data.Add(new BoolPropertyData(FName.FromString(asset, "bClosedLoop")) { Value = false });
        splineComp.Data.Add(new ArrayPropertyData(FName.FromString(asset, "SplinePoints"))
        {
            ArrayType = FName.FromString(asset, "StructProperty"),
            DummyStruct = new StructPropertyData(FName.FromString(asset, "SplinePoints"), FName.FromString(asset, "Vector")),
            Value =
            [
                MakeVectorStruct(asset, "Point0", 0, 0, 0),
                MakeVectorStruct(asset, "Point1", 500, 100, 0),
                MakeVectorStruct(asset, "Point2", 1200, -200, 50)
            ]
        });
        asset.Exports.Add(splineComp);

        // 3. Landscape (unbaked 16x16 16-bit heightfield!)
        var landscape = MakeExport(asset, "MainLandscape", landscapeCls, FPackageIndex.FromExport(0));
        landscape.Data.Add(new IntPropertyData(FName.FromString(asset, "ComponentSizeQuads")) { Value = 15 });
        byte[] hmBytes = new byte[16 * 16 * 2];
        for (int i = 0; i < 256; i++)
            BinaryPrimitives.WriteUInt16LittleEndian(hmBytes.AsSpan(i * 2, 2), (ushort)(32768 + i * 32));
        landscape.Extras = hmBytes;
        asset.Exports.Add(landscape);

        // 4. PCGComponent referencing PCG_Forest (unbaked!)
        var pcgComp = MakeExport(asset, "ForestScatter", pcgCompCls, FPackageIndex.FromExport(0));
        pcgComp.Data.Add(new ObjectPropertyData(FName.FromString(asset, "Graph")) { Value = pcgRef });
        pcgComp.Data.Add(new IntPropertyData(FName.FromString(asset, "Seed")) { Value = 777 });
        asset.Exports.Add(pcgComp);

        // 5. DirectionalLight
        var sun = MakeExport(asset, "SunLight", sunCls, FPackageIndex.FromExport(0));
        sun.Data.Add(new FloatPropertyData(FName.FromString(asset, "Intensity")) { Value = 8.0f });
        asset.Exports.Add(sun);

        // 6. Camera
        var cam = MakeExport(asset, "MainCamera", camCls, FPackageIndex.FromExport(0));
        cam.Data.Add(new FloatPropertyData(FName.FromString(asset, "FieldOfView")) { Value = 90.0f });
        asset.Exports.Add(cam);

        asset.Write(path);
    }

    /// <summary>
    /// Writes a valid Unreal Engine Pak v3 binary archive (.pak) containing real entries
    /// (both uncompressed and Zlib-compressed) that CUE4Parse mounts and inventories directly.
    /// </summary>
    public static string WriteSyntheticCookedPak(string pakPath, IReadOnlyDictionary<string, (byte[] Data, bool CompressZlib)> entries)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(pakPath) ?? ".");
        using var fs = File.Create(pakPath);
        using var bw = new BinaryWriter(fs, Encoding.UTF8, leaveOpen: true);

        const uint pakMagic = 0x5A6F12E1u;
        const int pakVersion = 3; // Clean v3: 44-byte footer, standard Zlib/None compression

        var records = new List<(string RelPath, long Offset, long CompSize, long UncompSize, uint CompMethod, byte[] Sha1, List<(long Start, long End)>? Blocks)>();

        foreach (var (relPath, (rawData, compressZlib)) in entries)
        {
            long entryOffset = fs.Position;
            byte[] sha1 = SHA1.HashData(rawData);

            byte[] payload;
            uint compMethod = 0; // COMPRESS_None
            List<(long Start, long End)>? blocks = null;

            if (compressZlib)
            {
                using var zms = new MemoryStream();
                using (var zs = new ZLibStream(zms, CompressionLevel.Optimal, leaveOpen: true))
                    zs.Write(rawData);
                payload = zms.ToArray();
                compMethod = 1; // COMPRESS_ZLIB
            }
            else
            {
                payload = rawData;
            }

            // FPakEntry v3 inline header:
            //   int64 Pos (0 in inline header)
            //   int64 Size (compressed)
            //   int64 UncompressedSize
            //   uint32 CompressionMethod
            //   byte[20] Hash
            //   if compressed: int32 BlockCount + (int64 Start, int64 End) * BlockCount (v3 uses absolute file offsets!)
            //   byte IsEncrypted (0)
            //   uint32 CompressionBlockSize
            bw.Write(0L);
            bw.Write((long)payload.Length);
            bw.Write((long)rawData.Length);
            bw.Write(compMethod);
            bw.Write(sha1);

            if (compMethod != 0)
            {
                long payloadStart = entryOffset + 8 + 8 + 8 + 4 + 20 + 4 + 16 + 1 + 4;
                long payloadEnd = payloadStart + payload.Length;
                blocks = [(payloadStart, payloadEnd)];
                bw.Write(1);
                bw.Write(payloadStart);
                bw.Write(payloadEnd);
            }

            bw.Write((byte)0); // IsEncrypted = false
            bw.Write(compMethod != 0 ? (uint)System.Math.Max(65536, rawData.Length) : 0u);
            bw.Write(payload);

            records.Add((relPath, entryOffset, payload.Length, rawData.Length, compMethod, sha1, blocks));
        }

        // Write Pak Index
        long indexOffset = fs.Position;
        using var indexMs = new MemoryStream();
        using (var ibw = new BinaryWriter(indexMs, Encoding.UTF8, leaveOpen: true))
        {
            WriteFString(ibw, "../../../Game/Content/");
            ibw.Write(records.Count);

            foreach (var r in records)
            {
                WriteFString(ibw, r.RelPath);
                ibw.Write(r.Offset);
                ibw.Write(r.CompSize);
                ibw.Write(r.UncompSize);
                ibw.Write(r.CompMethod);
                ibw.Write(r.Sha1);
                if (r.CompMethod != 0 && r.Blocks is not null)
                {
                    ibw.Write(r.Blocks.Count);
                    foreach (var (s, e) in r.Blocks)
                    {
                        ibw.Write(s);
                        ibw.Write(e);
                    }
                }
                ibw.Write((byte)0);
                ibw.Write(r.CompMethod != 0 ? (uint)System.Math.Max(65536, r.UncompSize) : 0u);
            }
        }

        byte[] indexBytes = indexMs.ToArray();
        bw.Write(indexBytes);
        byte[] indexHash = SHA1.HashData(indexBytes);

        // Write Pak v3 Footer (44 bytes): Magic(4) + Version(4) + IndexOffset(8) + IndexSize(8) + IndexHash(20)
        bw.Write(pakMagic);
        bw.Write(pakVersion);
        bw.Write(indexOffset);
        bw.Write((long)indexBytes.Length);
        bw.Write(indexHash);

        return pakPath;
    }

    private static NormalExport MakeExport(UAsset asset, string name, FPackageIndex clsIdx, FPackageIndex outerIdx) =>
        new(asset, Array.Empty<byte>())
        {
            ObjectName = FName.FromString(asset, name),
            ClassIndex = clsIdx,
            SuperIndex = FPackageIndex.FromRawIndex(0),
            TemplateIndex = FPackageIndex.FromRawIndex(0),
            OuterIndex = outerIdx,
            Data = [],
            Extras = Array.Empty<byte>(),
            SerializationBeforeSerializationDependencies = [],
            CreateBeforeSerializationDependencies = [],
            SerializationBeforeCreateDependencies = [],
            CreateBeforeCreateDependencies = []
        };

    private static UAsset CreateBaseAsset(string assetName)
    {
        var asset = new UAsset(EngineVersion.VER_UE5_3);
        asset.ClearNameIndexList();
        asset.Imports = [];
        asset.Exports = [];
        asset.CustomVersionContainer = [];
        asset.Generations = [new FGenerationInfo(0, 0)];
        asset.DependsMap = [];
        asset.SoftPackageReferenceList = [];
        asset.SoftObjectPathList = [];
        asset.GatherableTextData = [];
        asset.DataResources = [];
        asset.AssetRegistryRecords = [];
        asset.ImportBits = new System.Collections.BitArray(0);
        asset.SoftPackageBits = new System.Collections.BitArray(0);
        asset.ExtraPackageDependencies = [];
        asset.ChunkIDs = [];
        asset.BulkData = [];
        asset.AdditionalFiles = [];
        asset.Trailer = [];
        asset.LocalizationId = FString.FromString("");
        asset.PackageGuid = Guid.NewGuid();
        asset.PersistentGuid = Guid.NewGuid();
        asset.RecordedEngineVersion = new FEngineVersion(5, 3, 0, 0, FString.FromString("++UE5+Release-5.3"));
        asset.RecordedCompatibleWithEngineVersion = asset.RecordedEngineVersion;
        asset.LegacyFileVersion = -8;
        asset.UsesEventDrivenLoader = false;
        asset.UseSeparateBulkDataFiles = false;
        asset.FolderName = FString.FromString($"/Game/{assetName}");
        asset.PackageFlags = EPackageFlags.PKG_None;
        // Initialize UAssetAPI internal header lists for from-scratch synthetic .uasset emission
        const System.Reflection.BindingFlags kNonPub =
            System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance;
        typeof(UAsset).GetField("SavedHash", kNonPub)?.SetValue(asset, new byte[20]);
        typeof(UAsset).GetField("AdditionalPackagesToCook", kNonPub)?.SetValue(asset, new List<FString>());
        typeof(UAsset).GetField("doWeHaveWorldTileInfo", kNonPub)?.SetValue(asset, false);
        typeof(UAsset).GetField("doWeHaveAssetRegistryData", kNonPub)?.SetValue(asset, false);
        foreach (string builtinName in new[]
        {
            "None", "ArrayProperty", "StructProperty", "NameProperty", "ObjectProperty",
            "IntProperty", "FloatProperty", "DoubleProperty", "BoolProperty", "ByteProperty",
            "StrProperty", "Vector", "LinearColor", "Rotator"
        })
        {
            asset.AddNameReference(FString.FromString(builtinName));
        }
        return asset;
    }

    private static FPackageIndex AddClassImport(UAsset asset, string packagePath, string className)
    {
        var pkgImport = new Import(
            FName.FromString(asset, "/Script/CoreUObject"),
            FName.FromString(asset, "Package"),
            FPackageIndex.FromRawIndex(0),
            FName.FromString(asset, packagePath),
            false)
        {
            PackageName = FName.FromString(asset, "None")
        };
        asset.Imports.Add(pkgImport);
        var pkgIdx = FPackageIndex.FromImport(asset.Imports.Count - 1);

        var clsImport = new Import(
            FName.FromString(asset, "/Script/CoreUObject"),
            FName.FromString(asset, "Class"),
            pkgIdx,
            FName.FromString(asset, className),
            false)
        {
            PackageName = FName.FromString(asset, "None")
        };
        asset.Imports.Add(clsImport);
        return FPackageIndex.FromImport(asset.Imports.Count - 1);
    }

    private static FPackageIndex AddAssetImport(UAsset asset, string pkgPath, string clsName, string objName)
    {
        var pkgImport = new Import(
            FName.FromString(asset, "/Script/CoreUObject"),
            FName.FromString(asset, "Package"),
            FPackageIndex.FromRawIndex(0),
            FName.FromString(asset, pkgPath),
            false)
        {
            PackageName = FName.FromString(asset, "None")
        };
        asset.Imports.Add(pkgImport);
        var pkgIdx = FPackageIndex.FromImport(asset.Imports.Count - 1);

        var objImport = new Import(
            FName.FromString(asset, "/Script/Engine"),
            FName.FromString(asset, clsName),
            pkgIdx,
            FName.FromString(asset, objName),
            false)
        {
            PackageName = FName.FromString(asset, "None")
        };
        asset.Imports.Add(objImport);
        return FPackageIndex.FromImport(asset.Imports.Count - 1);
    }

    private static StructPropertyData MakeVectorStruct(UAsset asset, string propName, double x, double y, double z)
    {
        return new StructPropertyData(FName.FromString(asset, propName), FName.FromString(asset, "Vector"))
        {
            Value = [new VectorPropertyData(FName.FromString(asset, propName)) { Value = new FVector(x, y, z) }]
        };
    }

    private static void WriteFString(BinaryWriter bw, string text)
    {
        byte[] bytes = Encoding.UTF8.GetBytes(text);
        bw.Write(bytes.Length + 1);
        bw.Write(bytes);
        bw.Write((byte)0);
    }

    // =========================================================================
    // Skeletal Mesh, Animation, Morph Target, Groom, and MetaHuman DNA Fixtures
    // =========================================================================

    public static string WriteSyntheticCharacterProject(string rootDir)
    {
        Directory.CreateDirectory(rootDir);
        WriteUncookedSkeletalMesh(Path.Combine(rootDir, "SK_Hero.uasset"));
        WriteUncookedAnimSequence(Path.Combine(rootDir, "AS_HeroTalk.uasset"));
        WriteUncookedGroomAsset(Path.Combine(rootDir, "Groom_HeroHair.uasset"), "Groom_HeroHair", isBrows: false);
        WriteUncookedGroomAsset(Path.Combine(rootDir, "Groom_HeroEyebrows.uasset"), "Groom_HeroEyebrows", isBrows: true);
        WriteSyntheticMetaHumanDna(Path.Combine(rootDir, "MH_Ada.dna"), "MH_Ada");
        return rootDir;
    }

    public static void WriteUncookedSkeletalMesh(string path)
    {
        string name = Path.GetFileNameWithoutExtension(path);
        var asset = CreateBaseAsset(name);
        var clsIdx = AddClassImport(asset, "/Script/Engine", "SkeletalMesh");
        var exp = MakeExport(asset, name, clsIdx, FPackageIndex.FromRawIndex(0));

        // UE LH cm humanoid skeleton (root -> pelvis -> spine_01 -> neck_01 -> head -> eyes & jaw)
        (string Name, int Parent, Vector3 PosUeCm, Quaternion RotUe, Vector3 ScaleUe)[] bones =
        [
            ("root", -1, Vector3.Zero, Quaternion.Identity, Vector3.One),
            ("pelvis", 0, new Vector3(0, 0, 95), Quaternion.Identity, Vector3.One),
            ("spine_01", 1, new Vector3(0, 0, 20), Quaternion.Identity, Vector3.One),
            ("neck_01", 2, new Vector3(0, 0, 40), Quaternion.Identity, Vector3.One),
            ("head", 3, new Vector3(0, 0, 10), Quaternion.Identity, Vector3.One),
            ("FACIAL_L_Eye", 4, new Vector3(8, -3.2f, 4), Quaternion.Identity, Vector3.One),
            ("FACIAL_R_Eye", 4, new Vector3(8, 3.2f, 4), Quaternion.Identity, Vector3.One),
            ("FACIAL_C_Jaw", 4, new Vector3(6, 0, -5), Quaternion.Identity, Vector3.One),
        ];

        Vector3[] verts =
        [
            new(0, -10, 155),
            new(0, 10, 155),
            new(0, 10, 178),
            new(0, -10, 178),
            new(12, 0, 166)
        ];
        Vector3[] normals =
        [
            new(1, 0, 0), new(1, 0, 0), new(1, 0, 0), new(1, 0, 0), new(1, 0, 0)
        ];
        Vector2[] uvs = [new(0, 0), new(1, 0), new(1, 1), new(0, 1), new(0.5f, 0.5f)];
        SkinWeight4[] weights =
        [
            new(4, 3, 0, 0, 0.75f, 0.25f, 0f, 0f),
            new(4, 3, 0, 0, 0.75f, 0.25f, 0f, 0f),
            SkinWeight4.Rigid(4),
            SkinWeight4.Rigid(4),
            new(4, 7, 0, 0, 0.6f, 0.4f, 0f, 0f)
        ];
        int[] indices = [0, 1, 4, 1, 2, 4, 2, 3, 4, 3, 0, 4];

        (string Name, (int VertIdx, Vector3 PosDeltaUeCm, Vector3 NormalDeltaUe)[] Deltas)[] morphs =
        [
            ("jawOpen", [(0, new Vector3(0, 0, -2.5f), Vector3.Zero), (1, new Vector3(0, 0, -2.5f), Vector3.Zero)]),
            ("mouthSmileL", [(4, new Vector3(0.5f, -1.2f, 0.8f), Vector3.Zero)])
        ];

        exp.Extras = SkeletalAnimParser.EncodeUncookedSkeletalBulk(
            new SkeletalAnimParser.UncookedSkeletalInput(
                name, bones, verts, normals, uvs, weights,
                [("Skin", indices)], morphs));

        asset.Exports.Add(exp);
        asset.Write(path);
    }

    public static void WriteUncookedAnimSequence(string path)
    {
        string name = Path.GetFileNameWithoutExtension(path);
        var asset = CreateBaseAsset(name);
        var clsIdx = AddClassImport(asset, "/Script/Engine", "AnimSequence");
        var exp = MakeExport(asset, name, clsIdx, FPackageIndex.FromRawIndex(0));
        exp.Data.Add(new FloatPropertyData(FName.FromString(asset, "SequenceLength")) { Value = 1.0f });

        var qStart = Quaternion.Identity;
        var qMid = Quaternion.CreateFromAxisAngle(Vector3.UnitZ, 0.35f);
        var qEnd = Quaternion.Identity;

        var input = new SkeletalAnimParser.UncookedAnimInput(
            name,
            Duration: 1.0f,
            Fps: 30.0f,
            BoneTracks:
            [
                new SkeletalAnimParser.UncookedAnimTrackInput(
                    "pelvis", 1,
                    Positions: [(0f, new Vector3(0, 0, 95)), (0.5f, new Vector3(10, 0, 98)), (1f, new Vector3(0, 0, 95))],
                    Rotations: [(0f, qStart), (0.5f, qMid), (1f, qEnd)],
                    Scales: null),
                new SkeletalAnimParser.UncookedAnimTrackInput(
                    "head", 4,
                    Positions: null,
                    Rotations: [(0f, qStart), (0.5f, Quaternion.CreateFromAxisAngle(Vector3.UnitY, 0.25f)), (1f, qEnd)],
                    Scales: null)
            ],
            Curves:
            [
                ("CTRL_expressions.eyeBlinkL", [(0f, 0f), (0.5f, 1f), (1f, 0f)]),
                ("CTRL_expressions.mouthCornerPullL", [(0f, 0f), (0.5f, 0.7f), (1f, 0f)])
            ]);

        exp.Extras = SkeletalAnimParser.EncodeUncookedAnimBulk(input);
        asset.Exports.Add(exp);
        asset.Write(path);
    }

    public static void WriteUncookedGroomAsset(string path, string name, bool isBrows)
    {
        var asset = CreateBaseAsset(name);
        var clsIdx = AddClassImport(asset, "/Script/HairStrandsCore", "GroomAsset");
        var exp = MakeExport(asset, name, clsIdx, FPackageIndex.FromRawIndex(0));
        exp.Data.Add(new FloatPropertyData(FName.FromString(asset, "HairWidth")) { Value = isBrows ? 0.008f : 0.012f });
        exp.Data.Add(new NamePropertyData(FName.FromString(asset, "GroupName")) { Value = FName.FromString(asset, name) });

        // Build strands in Unreal LH cm (X_fwd, Y_right, Z_up) around a head centered at (0, 0, 168)
        var strands = new List<Vector3[]>();
        if (isBrows)
        {
            for (int i = -3; i <= 3; i++)
            {
                if (i == 0) continue;
                float y = i * 1.1f;
                strands.Add([
                    new Vector3(9.5f, y, 171.2f),
                    new Vector3(9.6f, y + (i > 0 ? 0.3f : -0.3f), 171.5f),
                    new Vector3(9.5f, y + (i > 0 ? 0.6f : -0.6f), 171.3f)
                ]);
            }
        }
        else
        {
            for (int i = -4; i <= 4; i++)
            {
                float y = i * 1.8f;
                strands.Add([
                    new Vector3(0.0f, y, 179.0f),
                    new Vector3(-2.0f, y * 1.05f, 176.5f),
                    new Vector3(-4.0f, y * 1.10f, 171.0f),
                    new Vector3(-5.0f, y * 1.12f, 164.0f)
                ]);
            }
        }

        exp.Extras = GroomParser.EncodeUncookedBulk(strands);
        asset.Exports.Add(exp);
        asset.Write(path);
    }

    public static MetaHumanDnaData BuildSyntheticMetaHumanDnaData(string name = "MH_Ada")
    {
        // Y-up centimeters, face centered around eye midpoint (0, 168, 8) -> interocular = 6.4 cm
        string[] jointNames = ["root", "pelvis", "spine_01", "neck_01", "head", "FACIAL_L_Eye", "FACIAL_R_Eye", "FACIAL_C_Jaw"];
        int[] jointParents = [-1, 0, 1, 2, 3, 4, 4, 4];
        Vector3[] neutralT =
        [
            new(0, 0, 0),
            new(0, 95, 0),
            new(0, 20, 0),
            new(0, 40, 0),
            new(0, 10, 0),
            new(-3.2f, 3.0f, 8.0f),
            new(3.2f, 3.0f, 8.0f),
            new(0.0f, -5.0f, 6.0f)
        ];
        Vector3[] neutralR = Enumerable.Repeat(Vector3.Zero, jointNames.Length).ToArray();

        // Head dome mesh in Y-up cm (surrounds scalp + brow + face region)
        Vector3[] headPos =
        [
            new(-7.5f, 160f, 8f), new(7.5f, 160f, 8f), new(7.5f, 179f, 4f), new(-7.5f, 179f, 4f),
            new(0f, 168f, 10.5f), new(0f, 179.5f, -2f), new(-7.5f, 168f, -6f), new(7.5f, 168f, -6f)
        ];
        Vector3[] headNrm = headPos.Select(p => Vector3.Normalize(p - new Vector3(0, 168f, 0f))).ToArray();
        Vector2[] headUv = headPos.Select((_, i) => new Vector2((i % 4) / 3f, (i / 4) / 2f)).ToArray();
        int[] headTris = [0, 1, 4, 1, 2, 4, 2, 3, 4, 3, 0, 4, 3, 2, 5, 2, 7, 5, 7, 6, 5, 6, 3, 5];
        var headSkin = Enumerable.Repeat((new[] { 4 }, new[] { 1.0f }), headPos.Length).ToArray();

        var headMesh = new DnaMeshData(
            "head_lod0_mesh",
            headPos, headNrm, headUv, headTris, headSkin,
            [
                ("eyeBlinkL", [(3, new Vector3(0f, -0.4f, 0f))]),
                ("mouthSmileL", [(0, new Vector3(-0.6f, 0.5f, 0.3f))])
            ]);

        // Left & right eye quads
        DnaMeshData MakeEye(string mName, float cx, int jointIdx)
        {
            Vector3[] p = [new(cx - 1f, 167f, 8f), new(cx + 1f, 167f, 8f), new(cx + 1f, 169f, 8f), new(cx - 1f, 169f, 8f)];
            Vector3[] n = Enumerable.Repeat(Vector3.UnitZ, 4).ToArray();
            Vector2[] uv = [new(0, 0), new(1, 0), new(1, 1), new(0, 1)];
            int[] tris = [0, 1, 2, 0, 2, 3];
            var skin = Enumerable.Repeat((new[] { jointIdx }, new[] { 1.0f }), 4).ToArray();
            return new DnaMeshData(mName, p, n, uv, tris, skin, []);
        }

        // Teeth quad
        var teethMesh = new DnaMeshData(
            "teeth_lod0_mesh",
            [new(-2.5f, 162f, 8.5f), new(2.5f, 162f, 8.5f), new(2.5f, 163.5f, 8.5f), new(-2.5f, 163.5f, 8.5f)],
            Enumerable.Repeat(Vector3.UnitZ, 4).ToArray(),
            [new(0, 0), new(1, 0), new(1, 1), new(0, 1)],
            [0, 1, 2, 0, 2, 3],
            Enumerable.Repeat((new[] { 7 }, new[] { 1.0f }), 4).ToArray(),
            []);

        return new MetaHumanDnaData(
            name, 2, 1, "Caucasian", "Female", 28, ZUp: false, Meters: false,
            jointNames, jointParents, neutralT, neutralR,
            GuiControlNames: ["CTRL_L_eye_blink", "CTRL_L_mouth_cornerPull"],
            RawControlNames: ["CTRL_expressions.eyeBlinkL", "CTRL_expressions.mouthCornerPullL"],
            BlendShapeChannelNames: ["eyeBlinkL", "mouthSmileL"],
            Meshes: [headMesh, teethMesh, MakeEye("eyeLeft_lod0_mesh", -3.2f, 5), MakeEye("eyeRight_lod0_mesh", 3.2f, 6)]);
    }

    public static void WriteSyntheticMetaHumanDna(string path, string name = "MH_Ada")
    {
        var data = BuildSyntheticMetaHumanDnaData(name);
        byte[] binary = MetaHumanDnaReader.WriteBinary(data);
        File.WriteAllBytes(path, binary);
    }

    // =========================================================================
    // Niagara VFX, Sequencer LevelSequence, SoundWave, and MetaSounds Fixtures
    // =========================================================================

    public static string WriteSyntheticMediaProject(string rootDir)
    {
        Directory.CreateDirectory(rootDir);
        WriteUncookedNiagaraSystem(Path.Combine(rootDir, "NS_FireSparks.uasset"));
        WriteUncookedSoundWave(Path.Combine(rootDir, "SW_Explosion.uasset"));
        WriteUncookedMetaSound(Path.Combine(rootDir, "MS_LaserSynth.uasset"));
        WriteUncookedLevelSequence(Path.Combine(rootDir, "LS_IntroCutscene.uasset"));
        WriteUncookedMediaLevel(Path.Combine(rootDir, "MediaLevel.umap"));
        return rootDir;
    }

    public static void WriteUncookedNiagaraSystem(string path)
    {
        string name = Path.GetFileNameWithoutExtension(path);
        var asset = CreateBaseAsset(name);
        var sysCls = AddClassImport(asset, "/Script/Niagara", "NiagaraSystem");
        var emitCls = AddClassImport(asset, "/Script/Niagara", "NiagaraEmitter");
        var modCls = AddClassImport(asset, "/Script/Niagara", "NiagaraNodeFunctionCall");
        var spriteCls = AddClassImport(asset, "/Script/Niagara", "NiagaraSpriteRendererProperties");
        var ribbonCls = AddClassImport(asset, "/Script/Niagara", "NiagaraRibbonRendererProperties");
        var lightCls = AddClassImport(asset, "/Script/Niagara", "NiagaraLightRendererProperties");
        var simStageCls = AddClassImport(asset, "/Script/Niagara", "NiagaraSimulationStageGeneric");

        var sysExp = MakeExport(asset, name, sysCls, FPackageIndex.FromRawIndex(0));
        sysExp.Data.Add(new BoolPropertyData(FName.FromString(asset, "bLocalSpace")) { Value = true });
        asset.Exports.Add(sysExp);

        var emExp = MakeExport(asset, "SparksEmitter", emitCls, FPackageIndex.FromExport(0));
        emExp.Data.Add(new IntPropertyData(FName.FromString(asset, "MaxParticles")) { Value = 512 });
        emExp.Data.Add(new FloatPropertyData(FName.FromString(asset, "Lifetime")) { Value = 2.0f });
        asset.Exports.Add(emExp);

        void AddMod(string objName, string fnName, params PropertyData[] props)
        {
            var e = MakeExport(asset, objName, modCls, FPackageIndex.FromExport(1));
            e.Data.Add(new NamePropertyData(FName.FromString(asset, "FunctionName")) { Value = FName.FromString(asset, fnName) });
            foreach (var p in props) e.Data.Add(p);
            asset.Exports.Add(e);
        }

        AddMod("Mod_SpawnRate", "SpawnRate", new FloatPropertyData(FName.FromString(asset, "SpawnRate")) { Value = 40f });
        AddMod("Mod_SpawnBurst", "SpawnBurstInstantaneous", new IntPropertyData(FName.FromString(asset, "SpawnCount")) { Value = 24 });
        AddMod("Mod_Shape", "SphereLocation", new FloatPropertyData(FName.FromString(asset, "SphereRadius")) { Value = 35f });
        AddMod("Mod_VelCone", "AddVelocityInCone",
            new FloatPropertyData(FName.FromString(asset, "VelocitySpeedMin")) { Value = 200f },
            new FloatPropertyData(FName.FromString(asset, "VelocitySpeedMax")) { Value = 450f },
            new FloatPropertyData(FName.FromString(asset, "ConeAngle")) { Value = 35f });
        AddMod("Mod_Init", "InitializeParticle",
            new FloatPropertyData(FName.FromString(asset, "LifetimeMin")) { Value = 1.0f },
            new FloatPropertyData(FName.FromString(asset, "LifetimeMax")) { Value = 2.0f },
            new FloatPropertyData(FName.FromString(asset, "SpriteSize")) { Value = 15f });
        AddMod("Mod_Gravity", "GravityForce", new FloatPropertyData(FName.FromString(asset, "GravityZ")) { Value = -980f });
        AddMod("Mod_Drag", "Drag", new FloatPropertyData(FName.FromString(asset, "Drag")) { Value = 0.8f });
        AddMod("Mod_LimitSpeed", "LimitSpeed", new FloatPropertyData(FName.FromString(asset, "MaxSpeed")) { Value = 600f });
        AddMod("Mod_CurlNoise", "CurlNoiseForce", new FloatPropertyData(FName.FromString(asset, "NoiseStrength")) { Value = 120f });
        AddMod("Mod_Vortex", "VortexForce", new FloatPropertyData(FName.FromString(asset, "VortexForceAmount")) { Value = 150f });
        AddMod("Mod_Collision", "Collision", new FloatPropertyData(FName.FromString(asset, "Restitution")) { Value = 0.6f });
        AddMod("Mod_Color", "ScaleColor", new FloatPropertyData(FName.FromString(asset, "EndAlpha")) { Value = 0f });
        AddMod("Mod_Size", "ScaleSpriteSize", new FloatPropertyData(FName.FromString(asset, "EndScale")) { Value = 0.2f });
        AddMod("Mod_Event", "GenerateDeathEvent", new IntPropertyData(FName.FromString(asset, "SpawnCount")) { Value = 4 });

        var spriteExp = MakeExport(asset, "FireSpriteRenderer", spriteCls, FPackageIndex.FromExport(1));
        spriteExp.Data.Add(new IntPropertyData(FName.FromString(asset, "SubImageSizeX")) { Value = 4 });
        spriteExp.Data.Add(new IntPropertyData(FName.FromString(asset, "SubImageSizeY")) { Value = 4 });
        spriteExp.Data.Add(new FloatPropertyData(FName.FromString(asset, "FrameRate")) { Value = 24f });
        spriteExp.Data.Add(new BoolPropertyData(FName.FromString(asset, "bEmitParticipatingMedia")) { Value = true });
        spriteExp.Data.Add(new FloatPropertyData(FName.FromString(asset, "TemperatureKelvin")) { Value = 2600f });
        asset.Exports.Add(spriteExp);

        var ribbonExp = MakeExport(asset, "SparkRibbonRenderer", ribbonCls, FPackageIndex.FromExport(1));
        ribbonExp.Data.Add(new FloatPropertyData(FName.FromString(asset, "TrailLifetime")) { Value = 0.4f });
        asset.Exports.Add(ribbonExp);

        var lightExp = MakeExport(asset, "SparkLightRenderer", lightCls, FPackageIndex.FromExport(1));
        lightExp.Data.Add(new FloatPropertyData(FName.FromString(asset, "LightIntensity")) { Value = 3.5f });
        asset.Exports.Add(lightExp);

        // Exotic unsupported stage to verify diagnostic reporting without failing conversion
        var exoticExp = MakeExport(asset, "Grid3DFluidSimulationStage", simStageCls, FPackageIndex.FromExport(1));
        exoticExp.Data.Add(new StrPropertyData(FName.FromString(asset, "CustomHlsl")) { Value = FString.FromString("return float3(0,0,0);") });
        asset.Exports.Add(exoticExp);

        asset.Write(path);
    }

    public static void WriteUncookedSoundWave(string path)
    {
        string name = Path.GetFileNameWithoutExtension(path);
        var asset = CreateBaseAsset(name);
        var clsIdx = AddClassImport(asset, "/Script/Engine", "SoundWave");
        var exp = MakeExport(asset, name, clsIdx, FPackageIndex.FromRawIndex(0));
        exp.Data.Add(new IntPropertyData(FName.FromString(asset, "SampleRate")) { Value = 48000 });
        exp.Data.Add(new IntPropertyData(FName.FromString(asset, "NumChannels")) { Value = 1 });

        // 0.1s 440Hz sine wave PCM16
        int samples = 4800;
        byte[] pcm = new byte[samples * 2];
        for (int i = 0; i < samples; i++)
        {
            short v = (short)(MathF.Sin(2f * MathF.PI * 440f * i / 48000f) * 20000f);
            BinaryPrimitives.WriteInt16LittleEndian(pcm.AsSpan(i * 2, 2), v);
        }
        exp.Extras = AudioParser.EncodeUncookedPcm16Bulk(48000, 1, pcm);
        asset.Exports.Add(exp);
        asset.Write(path);
    }

    public static void WriteUncookedMetaSound(string path)
    {
        string name = Path.GetFileNameWithoutExtension(path);
        var asset = CreateBaseAsset(name);
        var msCls = AddClassImport(asset, "/Script/MetasoundEngine", "MetaSoundSource");
        var nodeCls = AddClassImport(asset, "/Script/MetasoundFrontend", "MetaSoundNode");

        var rootExp = MakeExport(asset, name, msCls, FPackageIndex.FromRawIndex(0));
        rootExp.Data.Add(new FloatPropertyData(FName.FromString(asset, "Duration")) { Value = 0.25f });
        asset.Exports.Add(rootExp);

        var oscExp = MakeExport(asset, "Node_Osc", nodeCls, FPackageIndex.FromExport(0));
        oscExp.Data.Add(new NamePropertyData(FName.FromString(asset, "NodeClass")) { Value = FName.FromString(asset, "Saw") });
        oscExp.Data.Add(new FloatPropertyData(FName.FromString(asset, "Frequency")) { Value = 330f });
        oscExp.Data.Add(new FloatPropertyData(FName.FromString(asset, "Gain")) { Value = 0.6f });
        asset.Exports.Add(oscExp);

        var envExp = MakeExport(asset, "Node_Env", nodeCls, FPackageIndex.FromExport(0));
        envExp.Data.Add(new NamePropertyData(FName.FromString(asset, "NodeClass")) { Value = FName.FromString(asset, "AD Envelope") });
        envExp.Data.Add(new FloatPropertyData(FName.FromString(asset, "AttackTime")) { Value = 0.01f });
        envExp.Data.Add(new FloatPropertyData(FName.FromString(asset, "DecayTime")) { Value = 0.2f });
        asset.Exports.Add(envExp);

        var lpfExp = MakeExport(asset, "Node_LPF", nodeCls, FPackageIndex.FromExport(0));
        lpfExp.Data.Add(new NamePropertyData(FName.FromString(asset, "NodeClass")) { Value = FName.FromString(asset, "LowPassFilter") });
        lpfExp.Data.Add(new FloatPropertyData(FName.FromString(asset, "CutoffFrequency")) { Value = 1400f });
        asset.Exports.Add(lpfExp);

        var exoticExp = MakeExport(asset, "Node_Exotic", nodeCls, FPackageIndex.FromExport(0));
        exoticExp.Data.Add(new NamePropertyData(FName.FromString(asset, "NodeClass")) { Value = FName.FromString(asset, "ConvolutionReverbDSP") });
        asset.Exports.Add(exoticExp);

        asset.Write(path);
    }

    public static void WriteUncookedLevelSequence(string path)
    {
        string name = Path.GetFileNameWithoutExtension(path);
        var asset = CreateBaseAsset(name);
        var seqCls = AddClassImport(asset, "/Script/LevelSequence", "LevelSequence");
        var exp = MakeExport(asset, name, seqCls, FPackageIndex.FromRawIndex(0));

        var input = new SequencerParser.UncookedSeqInput(
            name,
            TransformTracks:
            [
                ("HeroActor", [
                    new SequencerParser.UncookedSeqTransformKey(0f, new Vector3(0, 0, 0), Vector3.Zero, Vector3.One),
                    new SequencerParser.UncookedSeqTransformKey(2f, new Vector3(500, 100, 0), new Vector3(0, 90, 0), Vector3.One)
                ])
            ],
            FloatTracks:
            [
                ("CameraActor", "Camera.fovY", false, [new(0f, 60f), new(2f, 45f)]),
                ("HeroActor", "jawOpen", true, [new(0f, 0f), new(1f, 0.8f)])
            ],
            AnimClips: [("HeroActor", "AS_HeroTalk", "Animations_Unreal/AS_HeroTalk.anim", 0f, 2f)],
            AudioClips: [("SW_Explosion", "Audio_Unreal/SW_Explosion.wav", 0.5f, 1.5f, -3f)],
            Events: [(1.0f, "OnExplosionTrigger", "intensity=1")]);

        exp.Extras = SequencerParser.EncodeUncookedSequenceBulk(input);
        asset.Exports.Add(exp);
        asset.Write(path);
    }

    public static void WriteUncookedMediaLevel(string path)
    {
        var asset = CreateBaseAsset("MediaLevel");
        var worldCls = AddClassImport(asset, "/Script/Engine", "World");
        var niagCls = AddClassImport(asset, "/Script/Niagara", "NiagaraComponent");
        var seqActorCls = AddClassImport(asset, "/Script/LevelSequence", "LevelSequenceActor");
        var audioCls = AddClassImport(asset, "/Script/Engine", "AudioComponent");

        var nsRef = AddAssetImport(asset, "/Game/NS_FireSparks", "NiagaraSystem", "NS_FireSparks");
        var seqRef = AddAssetImport(asset, "/Game/LS_IntroCutscene", "LevelSequence", "LS_IntroCutscene");
        var swRef = AddAssetImport(asset, "/Game/SW_Explosion", "SoundWave", "SW_Explosion");

        asset.Exports.Add(MakeExport(asset, "MediaLevel", worldCls, FPackageIndex.FromRawIndex(0)));

        var nc = MakeExport(asset, "FireVfx", niagCls, FPackageIndex.FromExport(0));
        nc.Data.Add(MakeVectorStruct(asset, "RelativeLocation", 200, 0, 100));
        nc.Data.Add(new ObjectPropertyData(FName.FromString(asset, "Asset")) { Value = nsRef });
        asset.Exports.Add(nc);

        var sa = MakeExport(asset, "CutsceneDirector", seqActorCls, FPackageIndex.FromExport(0));
        sa.Data.Add(new ObjectPropertyData(FName.FromString(asset, "LevelSequence")) { Value = seqRef });
        asset.Exports.Add(sa);

        var ac = MakeExport(asset, "ExplosionAudio", audioCls, FPackageIndex.FromExport(0));
        ac.Data.Add(MakeVectorStruct(asset, "RelativeLocation", 0, 300, 50));
        ac.Data.Add(new ObjectPropertyData(FName.FromString(asset, "Sound")) { Value = swRef });
        ac.Data.Add(new FloatPropertyData(FName.FromString(asset, "VolumeMultiplier")) { Value = 0.85f });
        asset.Exports.Add(ac);

        asset.Write(path);
    }

    public static void WriteUncookedSkyLevel(string path)
    {
        var asset = CreateBaseAsset("SkyLevel");
        var worldCls = AddClassImport(asset, "/Script/Engine", "World");
        var dirLightCls = AddClassImport(asset, "/Script/Engine", "DirectionalLightComponent");
        var skyAtmoCls = AddClassImport(asset, "/Script/Engine", "SkyAtmosphereComponent");
        var skyLightCls = AddClassImport(asset, "/Script/Engine", "SkyLightComponent");
        var volCloudCls = AddClassImport(asset, "/Script/Engine", "VolumetricCloudComponent");
        var fogCls = AddClassImport(asset, "/Script/Engine", "ExponentialHeightFogComponent");

        asset.Exports.Add(MakeExport(asset, "SkyLevel", worldCls, FPackageIndex.FromRawIndex(0)));

        var sun = MakeExport(asset, "SunLightComp", dirLightCls, FPackageIndex.FromExport(0));
        sun.Data.Add(new FloatPropertyData(FName.FromString(asset, "Intensity")) { Value = 8.5f });
        sun.Data.Add(new FloatPropertyData(FName.FromString(asset, "LightSourceAngle")) { Value = 1.8f });
        sun.Data.Add(new IntPropertyData(FName.FromString(asset, "DynamicShadowCascades")) { Value = 4 });
        sun.Data.Add(new BoolPropertyData(FName.FromString(asset, "bUseTemperature")) { Value = true });
        sun.Data.Add(new FloatPropertyData(FName.FromString(asset, "Temperature")) { Value = 5800f });
        sun.Data.Add(new FloatPropertyData(FName.FromString(asset, "VolumetricScatteringIntensity")) { Value = 1.4f });
        sun.Data.Add(new BoolPropertyData(FName.FromString(asset, "bEnableLightShaftBloom")) { Value = true });
        asset.Exports.Add(sun);

        var skyAtmo = MakeExport(asset, "SkyAtmoComp", skyAtmoCls, FPackageIndex.FromExport(0));
        skyAtmo.Data.Add(new FloatPropertyData(FName.FromString(asset, "RayleighScatteringScale")) { Value = 0.0331f });
        skyAtmo.Data.Add(new FloatPropertyData(FName.FromString(asset, "MieScatteringScale")) { Value = 0.006f });
        asset.Exports.Add(skyAtmo);

        var skyLight = MakeExport(asset, "SkyLightComp", skyLightCls, FPackageIndex.FromExport(0));
        skyLight.Data.Add(new FloatPropertyData(FName.FromString(asset, "Intensity")) { Value = 0.85f });
        asset.Exports.Add(skyLight);

        var clouds = MakeExport(asset, "VolCloudComp", volCloudCls, FPackageIndex.FromExport(0));
        clouds.Data.Add(new FloatPropertyData(FName.FromString(asset, "LayerBottomAltitude")) { Value = 5.0f });
        clouds.Data.Add(new FloatPropertyData(FName.FromString(asset, "LayerHeight")) { Value = 8.0f });
        asset.Exports.Add(clouds);

        var fog = MakeExport(asset, "HeightFogComp", fogCls, FPackageIndex.FromExport(0));
        fog.Data.Add(new FloatPropertyData(FName.FromString(asset, "FogDensity")) { Value = 0.03f });
        fog.Data.Add(new FloatPropertyData(FName.FromString(asset, "FogHeightFalloff")) { Value = 0.25f });
        fog.Data.Add(new BoolPropertyData(FName.FromString(asset, "bEnableVolumetricFog")) { Value = true });
        fog.Data.Add(new FloatPropertyData(FName.FromString(asset, "VolumetricFogScatteringDistribution")) { Value = 0.6f });
        asset.Exports.Add(fog);

        asset.Write(path);
    }

    public static string WriteUncookedWindTerrainAndCustomMaterialsProject(string rootDir)
    {
        Directory.CreateDirectory(rootDir);

        // 1. Custom-named road/rock MaterialInstance ("ZL - BC", "ZL - N", "ZL - ORM") -> must NOT produce untextured white
        WriteCustomParamMaterialInstance(
            Path.Combine(rootDir, "MI_Road.uasset"),
            "MI_Road",
            texParams: [("ZL - BC", "T_Road_BC"), ("ZL - N", "T_Road_N"), ("ZL - ORM", "T_Road_ORM")],
            scalarParams: [("ZL - Tille", 1.0f)],
            isMasked: false,
            hasWind: false);

        // 2. Foliage MaterialInstance with EnableWPOWind -> must attach VertexModifiers/foliage_wind.glsl + Mask + alphaCutoff
        WriteCustomParamMaterialInstance(
            Path.Combine(rootDir, "MI_Pine_Atlas.uasset"),
            "MI_Pine_Atlas",
            texParams: [("00_BaseColor", "T_Pine_Atlas_BC"), ("00_Normal", "T_Pine_Atlas_N"), ("00_ORH", "T_Pine_Atlas_ORH")],
            scalarParams: [("WindSwayControls", 1.0f)],
            isMasked: true,
            hasWind: true);

        // 3. Multi-layer Landscape MaterialInstance (Base Color_A..E, Normal_A..E, ORM_A..E, Tiling_A..E)
        WriteCustomParamMaterialInstance(
            Path.Combine(rootDir, "MI_Landscape.uasset"),
            "MI_Landscape",
            texParams:
            [
                ("Base Color_A", "T_MainGround_BC"), ("Normal_A", "T_MainGround_N"), ("ORM_A", "T_MainGround_ORD"),
                ("Base Color_B", "T_MainGround_Var1_BC"), ("Normal_B", "T_MainGround_Var1_N"), ("ORM_B", "T_MainGround_Var1_ORD"),
                ("Base Color_D", "T_Pebbles_BC"), ("Normal_D", "T_Pebbles_N"), ("ORM_D", "T_Pebbles_ORD"),
                ("Base Color_E", "T_Rock_BC"), ("Normal_E", "T_Rock_Normal"), ("ORM_E", "T_Rock_ORDp")
            ],
            scalarParams: [("Tiling_A", 0.1f), ("Tiling_B", 0.1f), ("Tiling_D", 0.1f), ("Tiling_E", 0.05f)],
            isMasked: false,
            hasWind: false);

        // 4. StaticMesh referencing MI_Pine_Atlas + Level with Landscape + StaticMeshActor
        WriteUncookedStaticMeshWithMaterial(Path.Combine(rootDir, "SM_Pine.uasset"), "SM_Pine", "MI_Pine_Atlas");
        WriteUncookedWindAndTerrainLevel(Path.Combine(rootDir, "ForestLevel.umap"), "MI_Landscape", "SM_Pine");
        return rootDir;
    }

    private static void WriteUncookedStaticMeshWithMaterial(string path, string meshName, string materialSlotName)
    {
        var asset = CreateBaseAsset(meshName);
        var clsIdx = AddClassImport(asset, "/Script/Engine", "StaticMesh");
        var exp = MakeExport(asset, meshName, clsIdx, FPackageIndex.FromRawIndex(0));

        var slotStruct = new StructPropertyData(FName.FromString(asset, "StaticMaterials"), FName.FromString(asset, "StaticMaterial"))
        {
            Value = [new NamePropertyData(FName.FromString(asset, "MaterialSlotName")) { Value = FName.FromString(asset, materialSlotName) }]
        };
        exp.Data.Add(new ArrayPropertyData(FName.FromString(asset, "StaticMaterials"))
        {
            ArrayType = FName.FromString(asset, "StructProperty"),
            DummyStruct = new StructPropertyData(FName.FromString(asset, "StaticMaterials"), FName.FromString(asset, "StaticMaterial")),
            Value = [slotStruct]
        });

        Vector3[] verts = [new(0, 0, 0), new(0, 100, 0), new(100, 0, 0)];
        uint[] wedges = [0, 1, 2];
        int[] faceMats = [0];
        Vector2[] uvs = [new(0, 0), new(1, 0), new(0, 1)];
        exp.Extras = UncookedBulkMeshDecoder.EncodeFRawMesh(verts, wedges, faceMats, null, uvs);
        asset.Exports.Add(exp);
        asset.Write(path);
    }

    private static void WriteCustomParamMaterialInstance(
        string path,
        string matName,
        (string Param, string TexName)[] texParams,
        (string Param, float Val)[] scalarParams,
        bool isMasked,
        bool hasWind)
    {
        var asset = CreateBaseAsset(matName);
        if (hasWind)
            asset.AddNameReference(new FString("EnableWPOWind?"));
        var miCls = AddClassImport(asset, "/Script/Engine", "MaterialInstanceConstant");
        var exp = MakeExport(asset, matName, miCls, FPackageIndex.FromRawIndex(0));

        if (isMasked)
        {
            var ov = new StructPropertyData(FName.FromString(asset, "BasePropertyOverrides"), FName.FromString(asset, "MaterialInstanceBasePropertyOverrides"));
            ov.Value.Add(new BoolPropertyData(FName.FromString(asset, "TwoSided")) { Value = true });
            ov.Value.Add(new FloatPropertyData(FName.FromString(asset, "OpacityMaskClipValue")) { Value = 0.28f });
            exp.Data.Add(ov);
        }

        if (scalarParams.Length > 0)
        {
            var arr = new List<PropertyData>();
            foreach (var (p, v) in scalarParams)
            {
                var st = new StructPropertyData(FName.FromString(asset, "ScalarParameterValue"), FName.FromString(asset, "ScalarParameterValue"));
                var info = new StructPropertyData(FName.FromString(asset, "ParameterInfo"), FName.FromString(asset, "MaterialParameterInfo"));
                info.Value.Add(new NamePropertyData(FName.FromString(asset, "Name")) { Value = FName.FromString(asset, p) });
                st.Value.Add(info);
                st.Value.Add(new FloatPropertyData(FName.FromString(asset, "ParameterValue")) { Value = v });
                arr.Add(st);
            }
            exp.Data.Add(new ArrayPropertyData(FName.FromString(asset, "ScalarParameterValues")) { ArrayType = FName.FromString(asset, "StructProperty"), Value = arr.ToArray() });
        }

        if (texParams.Length > 0)
        {
            var arr = new List<PropertyData>();
            foreach (var (p, tex) in texParams)
            {
                var texRef = AddAssetImport(asset, $"/Game/Textures/{tex}", "Texture2D", tex);
                var st = new StructPropertyData(FName.FromString(asset, "TextureParameterValue"), FName.FromString(asset, "TextureParameterValue"));
                var info = new StructPropertyData(FName.FromString(asset, "ParameterInfo"), FName.FromString(asset, "MaterialParameterInfo"));
                info.Value.Add(new NamePropertyData(FName.FromString(asset, "Name")) { Value = FName.FromString(asset, p) });
                st.Value.Add(info);
                st.Value.Add(new ObjectPropertyData(FName.FromString(asset, "ParameterValue")) { Value = texRef });
                arr.Add(st);
            }
            exp.Data.Add(new ArrayPropertyData(FName.FromString(asset, "TextureParameterValues")) { ArrayType = FName.FromString(asset, "StructProperty"), Value = arr.ToArray() });
        }

        asset.Exports.Add(exp);
        asset.Write(path);
    }

    private static void WriteUncookedWindAndTerrainLevel(string path, string landscapeMatName, string meshName)
    {
        var asset = CreateBaseAsset("ForestLevel");
        var worldCls = AddClassImport(asset, "/Script/Engine", "World");
        var lsCls = AddClassImport(asset, "/Script/Engine", "Landscape");
        var smCompCls = AddClassImport(asset, "/Script/Engine", "StaticMeshComponent");

        var lsMatRef = AddAssetImport(asset, $"/Game/Materials/{landscapeMatName}", "MaterialInstanceConstant", landscapeMatName);
        var meshRef = AddAssetImport(asset, $"/Game/Meshes/{meshName}", "StaticMesh", meshName);

        asset.Exports.Add(MakeExport(asset, "ForestLevel", worldCls, FPackageIndex.FromRawIndex(0)));

        var ls = MakeExport(asset, "Landscape", lsCls, FPackageIndex.FromExport(0));
        ls.Data.Add(new IntPropertyData(FName.FromString(asset, "ComponentSizeQuads")) { Value = 63 });
        ls.Data.Add(new ObjectPropertyData(FName.FromString(asset, "LandscapeMaterial")) { Value = lsMatRef });
        ls.Data.Add(MakeVectorStruct(asset, "RelativeScale3D", 100, 100, 100));
        asset.Exports.Add(ls);

        var tree = MakeExport(asset, "PineTree_01", smCompCls, FPackageIndex.FromExport(0));
        tree.Data.Add(new ObjectPropertyData(FName.FromString(asset, "StaticMesh")) { Value = meshRef });
        tree.Data.Add(MakeVectorStruct(asset, "RelativeLocation", 0, 0, 0));
        asset.Exports.Add(tree);

        asset.Write(path);
    }

    public static void WriteUncookedUdimTextureAndMaterial(string rootDir)
    {
        Directory.CreateDirectory(rootDir);

        // 1. 2x1 UDIM Texture2D (4x4 per tile, TSF_BGRA8): Block 0 (red-ish RGBA=(220,40,20)), Block 1 (blue-ish RGBA=(15,50,230))
        var texAsset = CreateBaseAsset("T_UdimRock_BC");
        var texCls = AddClassImport(texAsset, "/Script/Engine", "Texture2D");
        var texExp = MakeExport(texAsset, "T_UdimRock_BC", texCls, FPackageIndex.FromRawIndex(0));

        var blk1 = new StructPropertyData(FName.FromString(texAsset, "Blocks"), FName.FromString(texAsset, "TextureSourceBlock"))
        {
            Value =
            [
                new IntPropertyData(FName.FromString(texAsset, "BlockX")) { Value = 1 },
                new IntPropertyData(FName.FromString(texAsset, "BlockY")) { Value = 0 },
                new IntPropertyData(FName.FromString(texAsset, "SizeX")) { Value = 4 },
                new IntPropertyData(FName.FromString(texAsset, "SizeY")) { Value = 4 },
                new IntPropertyData(FName.FromString(texAsset, "NumSlices")) { Value = 1 },
                new IntPropertyData(FName.FromString(texAsset, "NumMips")) { Value = 1 }
            ]
        };
        // Test non-monotonic UE5 BlockDataOffsets ([64, 0]: Tile 1001 stored at offset 64, Tile 1002 at offset 0)
        // matching real-world assets such as T_Log_Mossy_8K_BC ([536870912, 268435456, 0, 805306368]).
        var srcStruct = new StructPropertyData(FName.FromString(texAsset, "Source"), FName.FromString(texAsset, "TextureSource"))
        {
            Value =
            [
                new IntPropertyData(FName.FromString(texAsset, "SizeX")) { Value = 4 },
                new IntPropertyData(FName.FromString(texAsset, "SizeY")) { Value = 4 },
                new BytePropertyData(FName.FromString(texAsset, "Format"))
                {
                    ByteType = BytePropertyType.FName,
                    EnumType = FName.FromString(texAsset, "ETextureSourceFormat"),
                    EnumValue = FName.FromString(texAsset, "TSF_BGRA8")
                },
                new ArrayPropertyData(FName.FromString(texAsset, "Blocks"))
                {
                    ArrayType = FName.FromString(texAsset, "StructProperty"),
                    DummyStruct = new StructPropertyData(FName.FromString(texAsset, "Blocks"), FName.FromString(texAsset, "TextureSourceBlock")),
                    Value = [blk1]
                },
                new ArrayPropertyData(FName.FromString(texAsset, "BlockDataOffsets"))
                {
                    ArrayType = FName.FromString(texAsset, "Int64Property"),
                    Value =
                    [
                        new Int64PropertyData(FName.FromString(texAsset, "BlockDataOffsets")) { Value = 64 },
                        new Int64PropertyData(FName.FromString(texAsset, "BlockDataOffsets")) { Value = 0 }
                    ]
                }
            ]
        };
        texExp.Data.Add(srcStruct);

        byte[] payload = new byte[128];
        for (int p = 0; p < 16; p++)
        {
            // Offset 0 = Tile 1002: BGRA = (230, 50, 15, 255) -> RGBA = (15, 50, 230, 255)
            payload[p * 4 + 0] = 230;
            payload[p * 4 + 1] = 50;
            payload[p * 4 + 2] = 15;
            payload[p * 4 + 3] = 255;
            // Offset 64 = Tile 1001: BGRA = (20, 40, 220, 255) -> RGBA = (220, 40, 20, 255)
            payload[64 + p * 4 + 0] = 20;
            payload[64 + p * 4 + 1] = 40;
            payload[64 + p * 4 + 2] = 220;
            payload[64 + p * 4 + 3] = 255;
        }
        texExp.Extras = payload;
        texAsset.Exports.Add(texExp);
        texAsset.Write(Path.Combine(rootDir, "T_UdimRock_BC.uasset"));

        // 2. MaterialInstance referencing T_UdimRock_BC
        WriteCustomParamMaterialInstance(
            Path.Combine(rootDir, "MI_UdimRock.uasset"),
            "MI_UdimRock",
            texParams: [("00_BaseColor", "T_UdimRock_BC")],
            scalarParams: [],
            isMasked: false,
            hasWind: false);
    }

    public static void WriteUncookedPomAndLandscapeGrassProject(string rootDir)
    {
        Directory.CreateDirectory(rootDir);

        // 1. Packed ORD texture (T_Bark_ORD) whose Blue channel encodes a ramp 20..220 (real height!)
        var ordAsset = CreateBaseAsset("T_Bark_ORD");
        var texCls = AddClassImport(ordAsset, "/Script/Engine", "Texture2D");
        var ordExp = MakeExport(ordAsset, "T_Bark_ORD", texCls, FPackageIndex.FromRawIndex(0));
        ordExp.Data.Add(new StructPropertyData(FName.FromString(ordAsset, "Source"), FName.FromString(ordAsset, "TextureSource"))
        {
            Value =
            [
                new IntPropertyData(FName.FromString(ordAsset, "SizeX")) { Value = 8 },
                new IntPropertyData(FName.FromString(ordAsset, "SizeY")) { Value = 8 },
                new BytePropertyData(FName.FromString(ordAsset, "Format"))
                {
                    ByteType = BytePropertyType.FName,
                    EnumType = FName.FromString(ordAsset, "ETextureSourceFormat"),
                    EnumValue = FName.FromString(ordAsset, "TSF_BGRA8")
                }
            ]
        });
        byte[] ordBgra = new byte[8 * 8 * 4];
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++)
            {
                int o = (y * 8 + x) * 4;
                byte height = (byte)(20 + x * 28);
                ordBgra[o + 0] = height; // B in BGRA -> B in RGBA = Height!
                ordBgra[o + 1] = 200;    // G = Roughness
                ordBgra[o + 2] = 240;    // R = AO
                ordBgra[o + 3] = 255;
            }
        ordExp.Extras = ordBgra;
        ordAsset.Exports.Add(ordExp);
        ordAsset.Write(Path.Combine(rootDir, "T_Bark_ORD.uasset"));

        // 2. Flat ORM texture (T_Road_ORM) whose Blue channel is constant 0 (metallic=0, NOT height!)
        var ormAsset = CreateBaseAsset("T_Road_ORM");
        var texCls2 = AddClassImport(ormAsset, "/Script/Engine", "Texture2D");
        var ormExp = MakeExport(ormAsset, "T_Road_ORM", texCls2, FPackageIndex.FromRawIndex(0));
        ormExp.Data.Add(new StructPropertyData(FName.FromString(ormAsset, "Source"), FName.FromString(ormAsset, "TextureSource"))
        {
            Value =
            [
                new IntPropertyData(FName.FromString(ormAsset, "SizeX")) { Value = 4 },
                new IntPropertyData(FName.FromString(ormAsset, "SizeY")) { Value = 4 },
                new BytePropertyData(FName.FromString(ormAsset, "Format"))
                {
                    ByteType = BytePropertyType.FName,
                    EnumType = FName.FromString(ormAsset, "ETextureSourceFormat"),
                    EnumValue = FName.FromString(ormAsset, "TSF_BGRA8")
                }
            ]
        });
        byte[] ormBgra = new byte[4 * 4 * 4];
        for (int i = 0; i < 16; i++)
        {
            ormBgra[i * 4 + 0] = 0;   // constant 0 B channel
            ormBgra[i * 4 + 1] = 190;
            ormBgra[i * 4 + 2] = 255;
            ormBgra[i * 4 + 3] = 255;
        }
        ormExp.Extras = ormBgra;
        ormAsset.Exports.Add(ormExp);
        ormAsset.Write(Path.Combine(rootDir, "T_Road_ORM.uasset"));

        // 3. Opaque rigid ground material using T_Bark_ORD -> MUST wire heightMap + reliefDepth (0.032)
        WriteCustomParamMaterialInstance(
            Path.Combine(rootDir, "MI_Ground_Stone.uasset"),
            "MI_Ground_Stone",
            texParams: [("ORD", "T_Bark_ORD")],
            scalarParams: [("ParallaxHeight", 0.032f)],
            isMasked: false,
            hasWind: false);

        // 3b. Curved wind-swayed bark material -> must NOT wire heightMap (prevents grazing silhouette holes)
        WriteCustomParamMaterialInstance(
            Path.Combine(rootDir, "MI_Hemlock_Bark.uasset"),
            "MI_Hemlock_Bark",
            texParams: [("ORD", "T_Bark_ORD")],
            scalarParams: [("ParallaxHeight", 0.032f)],
            isMasked: false,
            hasWind: true);

        // 3c. Twig/stem material whose only texture parameter is a *_Mask -> must reject mask and stay Opaque woodland stem
        WriteCustomParamMaterialInstance(
            Path.Combine(rootDir, "MI_Twig_01.uasset"),
            "MI_Twig_01",
            texParams: [("00_BaseColor", "T_Gradient_Twig_Mask"), ("00_Normal", "T_Gradient_Twig_Mask")],
            scalarParams: [],
            isMasked: true,
            hasWind: true);

        // 4. Opaque road material using flat-B T_Road_ORM -> must NOT wire heightMap
        WriteCustomParamMaterialInstance(
            Path.Combine(rootDir, "MI_Road.uasset"),
            "MI_Road",
            texParams: [("ORM", "T_Road_ORM")],
            scalarParams: [],
            isMasked: false,
            hasWind: false);

        // 5. Masked foliage material using T_Bark_ORD -> must NOT wire heightMap on thin alpha-cutout leaves
        WriteCustomParamMaterialInstance(
            Path.Combine(rootDir, "MI_Fern_Atlas.uasset"),
            "MI_Fern_Atlas",
            texParams: [("ORH", "T_Bark_ORD")],
            scalarParams: [],
            isMasked: true,
            hasWind: true);

        // 6. Ground-cover StaticMeshes: SM_Fern and SM_Pebble_Rock
        WriteUncookedStaticMeshWithMaterial(Path.Combine(rootDir, "SM_Fern.uasset"), "SM_Fern", "MI_Fern_Atlas");
        WriteUncookedStaticMeshWithMaterial(Path.Combine(rootDir, "SM_Pebble_Rock.uasset"), "SM_Pebble_Rock", "MI_Road");

        // 7. LandscapeGrassType asset referencing SM_Fern + SM_Pebble_Rock
        var lgtAsset = CreateBaseAsset("LGT_ForestFloor");
        var lgtCls = AddClassImport(lgtAsset, "/Script/Landscape", "LandscapeGrassType");
        var fernRef = AddAssetImport(lgtAsset, "/Game/SM_Fern", "StaticMesh", "SM_Fern");
        var rockRef = AddAssetImport(lgtAsset, "/Game/SM_Pebble_Rock", "StaticMesh", "SM_Pebble_Rock");
        var lgtExp = MakeExport(lgtAsset, "LGT_ForestFloor", lgtCls, FPackageIndex.FromRawIndex(0));
        StructPropertyData MakeVariety(string name, FPackageIndex meshRef, float density, float sMin, float sMax) =>
            new(FName.FromString(lgtAsset, name), FName.FromString(lgtAsset, "GrassVariety"))
            {
                Value =
                [
                    new ObjectPropertyData(FName.FromString(lgtAsset, "GrassMesh")) { Value = meshRef },
                    new FloatPropertyData(FName.FromString(lgtAsset, "GrassDensity")) { Value = density },
                    new IntPropertyData(FName.FromString(lgtAsset, "EndCullDistance")) { Value = 9000 },
                    new StructPropertyData(FName.FromString(lgtAsset, "ScaleX"), FName.FromString(lgtAsset, "FloatInterval"))
                    {
                        Value =
                        [
                            new FloatPropertyData(FName.FromString(lgtAsset, "Min")) { Value = sMin },
                            new FloatPropertyData(FName.FromString(lgtAsset, "Max")) { Value = sMax }
                        ]
                    },
                    new BoolPropertyData(FName.FromString(lgtAsset, "RandomRotation")) { Value = true },
                    new BoolPropertyData(FName.FromString(lgtAsset, "AlignToSurface")) { Value = true }
                ]
            };
        lgtExp.Data.Add(new ArrayPropertyData(FName.FromString(lgtAsset, "GrassVarieties"))
        {
            ArrayType = FName.FromString(lgtAsset, "StructProperty"),
            DummyStruct = new StructPropertyData(FName.FromString(lgtAsset, "GrassVarieties"), FName.FromString(lgtAsset, "GrassVariety")),
            Value =
            [
                MakeVariety("Var0", fernRef, 40f, 0.7f, 1.2f),
                MakeVariety("Var1", rockRef, 20f, 0.5f, 0.9f)
            ]
        });
        lgtAsset.Exports.Add(lgtExp);
        lgtAsset.Write(Path.Combine(rootDir, "LGT_ForestFloor.uasset"));

        // 8. Minimal World with Landscape
        var map = CreateBaseAsset("MeadowLevel");
        var worldCls = AddClassImport(map, "/Script/Engine", "World");
        var lsCls = AddClassImport(map, "/Script/Landscape", "Landscape");
        map.Exports.Add(MakeExport(map, "MeadowLevel", worldCls, FPackageIndex.FromRawIndex(0)));
        var ls = MakeExport(map, "Landscape", lsCls, FPackageIndex.FromExport(0));
        ls.Data.Add(new IntPropertyData(FName.FromString(map, "ComponentSizeQuads")) { Value = 15 });
        byte[] hm = new byte[16 * 16 * 2];
        for (int i = 0; i < 256; i++)
            BinaryPrimitives.WriteUInt16LittleEndian(hm.AsSpan(i * 2, 2), 32768);
        ls.Extras = hm;
        map.Exports.Add(ls);
        map.Write(Path.Combine(rootDir, "MeadowLevel.umap"));
    }

    // =========================================================================
    // Vertex Animation (UGeometryCache + VAT Texture/Material) Fixtures
    // =========================================================================

    public static string WriteSyntheticVertexAnimProject(string rootDir)
    {
        Directory.CreateDirectory(rootDir);
        WriteUncookedGeometryCacheRaw(Path.Combine(rootDir, "GC_ClothWave.uasset"));
        WriteUncookedGeometryCacheCompressed(Path.Combine(rootDir, "GC_CompressedDemo.uasset"));
        WriteUncookedStaticMesh(Path.Combine(rootDir, "SM_Crate.uasset")); // sibling valid asset

        // 8-bit PNG VAT project: SM_VatFlag using MI_VatFlag referencing T_VatFlag_Pos (4x4 BGRA8, 4 frames of 4 verts)
        WriteUncookedVatTexture(Path.Combine(rootDir, "T_VatFlag_Pos.uasset"), isFloat32: false);
        WriteUncookedVatMaterialInstance(Path.Combine(rootDir, "MI_VatFlag.uasset"), "T_VatFlag_Pos", includeBounds: true);
        WriteUncookedVatStaticMesh(Path.Combine(rootDir, "SM_VatFlag.uasset"), "MI_VatFlag");

        // Signed Float32 VAT project: negative & positive deltas without needing BoundsMin/BoundsMax
        WriteUncookedVatTexture(Path.Combine(rootDir, "T_VatFloat_Pos.uasset"), isFloat32: true);
        WriteUncookedVatMaterialInstance(Path.Combine(rootDir, "MI_VatFloat.uasset"), "T_VatFloat_Pos", includeBounds: false);
        WriteUncookedVatStaticMesh(Path.Combine(rootDir, "SM_VatFloat.uasset"), "MI_VatFloat");

        // 8-bit PNG VAT missing BoundsMin/BoundsMax -> must emit vat_bounds_missing diagnostic cleanly
        WriteUncookedVatMaterialInstance(Path.Combine(rootDir, "MI_VatNoBounds.uasset"), "T_VatFlag_Pos", includeBounds: false);
        WriteUncookedVatStaticMesh(Path.Combine(rootDir, "SM_VatNoBounds.uasset"), "MI_VatNoBounds");
        return rootDir;
    }

    public static void WriteUncookedGeometryCacheRaw(string path)
    {
        string name = Path.GetFileNameWithoutExtension(path);
        var asset = CreateBaseAsset(name);
        var gcCls = AddClassImport(asset, "/Script/GeometryCache", "GeometryCache");
        var trackCls = AddClassImport(asset, "/Script/GeometryCache", "GeometryCacheTrack_FlipbookAnimation");
        var rawCodecCls = AddClassImport(asset, "/Script/GeometryCache", "GeometryCacheCodecRaw");

        var rootExp = MakeExport(asset, name, gcCls, FPackageIndex.FromRawIndex(0));
        var trackExp = MakeExport(asset, $"{name}_Track0", trackCls, FPackageIndex.FromExport(0));
        var codecExp = MakeExport(asset, "GeometryCacheCodecRaw_0", rawCodecCls, FPackageIndex.FromExport(1));
        trackExp.Data.Add(new ObjectPropertyData(FName.FromString(asset, "Codec")) { Value = FPackageIndex.FromExport(2) });

        Vector3[] baseVerts =
        [
            new(0, 0, 0),
            new(100, 0, 0),
            new(100, 100, 0),
            new(0, 100, 0)
        ];
        Vector3[] n0 = [Vector3.UnitZ, Vector3.UnitZ, Vector3.UnitZ, Vector3.UnitZ];
        Vector3[] n1 = [Vector3.UnitZ, Vector3.UnitZ, Vector3.Normalize(new Vector3(0.2f, 0f, 1f)), Vector3.UnitZ];
        Vector2[] uvs = [new(0, 0), new(1, 0), new(1, 1), new(0, 1)];
        int[] indices = [0, 1, 2, 0, 2, 3];

        // 4 frames (frame 0 = base rest pose, frames 1..3 displace vertices in UE cm Z / Y)
        var frames = new VertexAnimParser.UncookedVertexAnimFrameInput[]
        {
            new(0.00f, baseVerts, n0),
            new(0.10f, [new(0, 0, 0), new(100, 0, 0), new(100, 100, 20), new(0, 100, 10)], n1),
            new(0.20f, [new(0, 0, 0), new(100, 0, 0), new(100, 100, 50), new(0, 100, 25)], n1),
            new(0.30f, [new(0, 0, 0), new(100, 0, 0), new(100, 100, -15), new(0, 100, 5)], n0),
        };

        trackExp.Extras = VertexAnimParser.EncodeUncookedVertexAnimBulk(
            new VertexAnimParser.UncookedVertexAnimInput(
                name, 10f, true, uvs, [("M_Cloth", indices)], frames));

        asset.Exports.Add(rootExp);
        asset.Exports.Add(trackExp);
        asset.Exports.Add(codecExp);
        asset.Write(path);
    }

    public static void WriteUncookedGeometryCacheCompressed(string path)
    {
        string name = Path.GetFileNameWithoutExtension(path);
        var asset = CreateBaseAsset(name);
        var gcCls = AddClassImport(asset, "/Script/GeometryCache", "GeometryCache");
        var trackCls = AddClassImport(asset, "/Script/GeometryCache", "GeometryCacheTrack_FlipbookAnimation");
        var codecV1Cls = AddClassImport(asset, "/Script/GeometryCache", "GeometryCacheCodecV1");

        var rootExp = MakeExport(asset, name, gcCls, FPackageIndex.FromRawIndex(0));
        var trackExp = MakeExport(asset, $"{name}_Track0", trackCls, FPackageIndex.FromExport(0));
        var codecExp = MakeExport(asset, "GeometryCacheCodecV1_0", codecV1Cls, FPackageIndex.FromExport(1));
        trackExp.Data.Add(new ObjectPropertyData(FName.FromString(asset, "Codec")) { Value = FPackageIndex.FromExport(2) });

        asset.Exports.Add(rootExp);
        asset.Exports.Add(trackExp);
        asset.Exports.Add(codecExp);
        asset.Write(path);
    }

    private static void WriteUncookedVatStaticMesh(string path, string matSlotName)
    {
        string name = Path.GetFileNameWithoutExtension(path);
        var asset = CreateBaseAsset(name);
        var clsIdx = AddClassImport(asset, "/Script/Engine", "StaticMesh");
        var exp = MakeExport(asset, name, clsIdx, FPackageIndex.FromRawIndex(0));

        var slotStruct = new StructPropertyData(FName.FromString(asset, "StaticMaterials"), FName.FromString(asset, "StaticMaterial"))
        {
            Value = [new NamePropertyData(FName.FromString(asset, "MaterialSlotName")) { Value = FName.FromString(asset, matSlotName) }]
        };
        exp.Data.Add(new ArrayPropertyData(FName.FromString(asset, "StaticMaterials"))
        {
            ArrayType = FName.FromString(asset, "StructProperty"),
            DummyStruct = new StructPropertyData(FName.FromString(asset, "StaticMaterials"), FName.FromString(asset, "StaticMaterial")),
            Value = [slotStruct]
        });

        Vector3[] verts =
        [
            new(0, 0, 0),
            new(100, 0, 0),
            new(100, 100, 0),
            new(0, 100, 0)
        ];
        uint[] wedges = [0, 1, 2, 0, 2, 3];
        int[] faceMats = [0, 0];
        Vector2[] uvs = [new(0, 0), new(1, 0), new(1, 1), new(0, 1), new(0, 0), new(0, 1)];
        // Author UV1 matching Unreal soft-body VAT layout: (sourceVertexIndex + 0.5) / texWidth
        Vector2[] uvs1 = wedges.Select(wi => new Vector2((wi + 0.5f) / 4f, 0.5f)).ToArray();
        exp.Extras = UncookedBulkMeshDecoder.EncodeFRawMesh(verts, wedges, faceMats, null, uvs, uvs1);
        asset.Exports.Add(exp);
        asset.Write(path);
    }

    private static void WriteUncookedVatTexture(string path, bool isFloat32)
    {
        string name = Path.GetFileNameWithoutExtension(path);
        var asset = CreateBaseAsset(name);
        var clsIdx = AddClassImport(asset, "/Script/Engine", "Texture2D");
        var exp = MakeExport(asset, name, clsIdx, FPackageIndex.FromRawIndex(0));

        const int w = 4, h = 4; // 4 vertices wide x 4 frames tall
        string fmt = isFloat32 ? "TSF_RGBA32F" : "TSF_BGRA8";
        var sourceStruct = new StructPropertyData(FName.FromString(asset, "Source"), FName.FromString(asset, "TextureSource"))
        {
            Value =
            [
                new IntPropertyData(FName.FromString(asset, "SizeX")) { Value = w },
                new IntPropertyData(FName.FromString(asset, "SizeY")) { Value = h },
                new BytePropertyData(FName.FromString(asset, "Format"))
                {
                    ByteType = BytePropertyType.FName,
                    EnumType = FName.FromString(asset, "ETextureSourceFormat"),
                    EnumValue = FName.FromString(asset, fmt)
                }
            ]
        };
        exp.Data.Add(sourceStruct);

        if (isFloat32)
        {
            // Store signed UE cm deltas directly (including negative values!).
            byte[] buf = new byte[w * h * 16];
            for (int f = 0; f < h; f++)
            {
                for (int v = 0; v < w; v++)
                {
                    float dx = 0f;
                    float dy = (f == 2 && v == 2) ? -25f : 0f;
                    float dz = f switch { 0 => 0f, 1 => (v >= 2 ? 15f : 0f), 2 => (v >= 2 ? 40f : 0f), _ => (v == 3 ? -12f : 0f) };
                    int o = (f * w + v) * 16;
                    BitConverter.TryWriteBytes(buf.AsSpan(o, 4), dx);
                    BitConverter.TryWriteBytes(buf.AsSpan(o + 4, 4), dy);
                    BitConverter.TryWriteBytes(buf.AsSpan(o + 8, 4), dz);
                    BitConverter.TryWriteBytes(buf.AsSpan(o + 12, 4), 1f);
                }
            }
            exp.Extras = buf;
        }
        else
        {
            // BoundsMin=(-50,-50,-50), BoundsMax=(50,50,50) -> encode 0 -> 128, +50 -> 255, -50 -> 0 (BGRA8 order)
            byte Enc(float cm) => (byte)System.Math.Clamp((int)MathF.Round((cm + 50f) / 100f * 255f), 0, 255);
            byte[] bgra = new byte[w * h * 4];
            for (int f = 0; f < h; f++)
            {
                for (int v = 0; v < w; v++)
                {
                    float dx = 0f, dy = 0f;
                    float dz = f switch { 0 => 0f, 1 => (v == 2 ? 25f : 0f), 2 => (v == 2 ? 50f : 0f), _ => (v == 2 ? -25f : 0f) };
                    int o = (f * w + v) * 4;
                    bgra[o + 0] = Enc(dz); // B
                    bgra[o + 1] = Enc(dy); // G
                    bgra[o + 2] = Enc(dx); // R
                    bgra[o + 3] = 255;     // A
                }
            }
            exp.Extras = bgra;
        }

        asset.Exports.Add(exp);
        asset.Write(path);
    }

    private static void WriteUncookedVatMaterialInstance(string path, string posTexName, bool includeBounds)
    {
        string name = Path.GetFileNameWithoutExtension(path);
        var asset = CreateBaseAsset(name);
        var miCls = AddClassImport(asset, "/Script/Engine", "MaterialInstanceConstant");
        var texRef = AddAssetImport(asset, $"/Game/{posTexName}", "Texture2D", posTexName);
        var exp = MakeExport(asset, name, miCls, FPackageIndex.FromRawIndex(0));

        StructPropertyData MakeParamInfo(string pName) => new(FName.FromString(asset, "ParameterInfo"), FName.FromString(asset, "MaterialParameterInfo"))
        {
            Value = [new NamePropertyData(FName.FromString(asset, "Name")) { Value = FName.FromString(asset, pName) }]
        };

        var texEntry = new StructPropertyData(FName.FromString(asset, "TextureParameterValues"), FName.FromString(asset, "TextureParameterValue"))
        {
            Value =
            [
                MakeParamInfo("VAT_Position"),
                new ObjectPropertyData(FName.FromString(asset, "ParameterValue")) { Value = texRef }
            ]
        };
        exp.Data.Add(new ArrayPropertyData(FName.FromString(asset, "TextureParameterValues"))
        {
            ArrayType = FName.FromString(asset, "StructProperty"),
            DummyStruct = new StructPropertyData(FName.FromString(asset, "TextureParameterValues"), FName.FromString(asset, "TextureParameterValue")),
            Value = [texEntry]
        });

        var scalarEntries = new PropertyData[]
        {
            new StructPropertyData(FName.FromString(asset, "ScalarParameterValues"), FName.FromString(asset, "ScalarParameterValue"))
            {
                Value = [MakeParamInfo("NumFrames"), new FloatPropertyData(FName.FromString(asset, "ParameterValue")) { Value = 4f }]
            },
            new StructPropertyData(FName.FromString(asset, "ScalarParameterValues"), FName.FromString(asset, "ScalarParameterValue"))
            {
                Value = [MakeParamInfo("VAT_Fps"), new FloatPropertyData(FName.FromString(asset, "ParameterValue")) { Value = 24f }]
            }
        };
        exp.Data.Add(new ArrayPropertyData(FName.FromString(asset, "ScalarParameterValues"))
        {
            ArrayType = FName.FromString(asset, "StructProperty"),
            DummyStruct = new StructPropertyData(FName.FromString(asset, "ScalarParameterValues"), FName.FromString(asset, "ScalarParameterValue")),
            Value = scalarEntries
        });

        if (includeBounds)
        {
            var vecEntries = new PropertyData[]
            {
                new StructPropertyData(FName.FromString(asset, "VectorParameterValues"), FName.FromString(asset, "VectorParameterValue"))
                {
                    Value =
                    [
                        MakeParamInfo("BoundsMin"),
                        new LinearColorPropertyData(FName.FromString(asset, "ParameterValue")) { Value = new FLinearColor(-50f, -50f, -50f, 1f) }
                    ]
                },
                new StructPropertyData(FName.FromString(asset, "VectorParameterValues"), FName.FromString(asset, "VectorParameterValue"))
                {
                    Value =
                    [
                        MakeParamInfo("BoundsMax"),
                        new LinearColorPropertyData(FName.FromString(asset, "ParameterValue")) { Value = new FLinearColor(50f, 50f, 50f, 1f) }
                    ]
                }
            };
            exp.Data.Add(new ArrayPropertyData(FName.FromString(asset, "VectorParameterValues"))
            {
                ArrayType = FName.FromString(asset, "StructProperty"),
                DummyStruct = new StructPropertyData(FName.FromString(asset, "VectorParameterValues"), FName.FromString(asset, "VectorParameterValue")),
                Value = vecEntries
            });
        }

        asset.Exports.Add(exp);
        asset.Write(path);
    }
}
