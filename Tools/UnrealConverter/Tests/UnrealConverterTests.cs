using System.Numerics;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using GameEngine.UnrealConverter.Math;
using GameEngine.UnrealConverter.Parsers;
using SharpGLTF.Schema2;
using UAssetAPI;
using UAssetAPI.ExportTypes;
using UAssetAPI.PropertyTypes.Objects;
using UAssetAPI.UnrealTypes;
using Xunit;

namespace GameEngine.UnrealConverter.Tests;

public sealed class UnrealConverterTests : IDisposable
{
    private readonly string _tempDir;

    public UnrealConverterTests()
    {
        _tempDir = Path.Combine(Path.GetTempPath(), $"lucia-ue-tests-{Guid.NewGuid():N}");
        Directory.CreateDirectory(_tempDir);
    }

    public void Dispose()
    {
        try { Directory.Delete(_tempDir, recursive: true); } catch { }
    }

    [Fact]
    public void CoordinateConversion_UnrealCmToLuciaMetersAndGltf()
    {
        // Unreal (X_fwd=1000, Y_right=200, Z_up=300) cm -> Lucia (X_right=2, Y_up=3, Z_fwd=10) m
        var luciaPos = UnrealTransform.PositionToLucia(1000f, 200f, 300f);
        Assert.Equal(2f, luciaPos.X, 4);
        Assert.Equal(3f, luciaPos.Y, 4);
        Assert.Equal(10f, luciaPos.Z, 4);

        // Unreal scale (sx_fwd=2, sy_right=3, sz_up=4) -> Lucia (3, 4, 2)
        var luciaScale = UnrealTransform.ScaleToLucia(2f, 3f, 4f);
        Assert.Equal(new Vector3(3f, 4f, 2f), luciaScale);

        // Unreal -> glTF RH meters (-Y_right, +Z_up, +X_fwd) so Lucia's ModelAssetLoadGltf
        // default Mirror-X (-gx, +gy, +gz) lands identically on PositionToLucia(2, 3, 10).
        var gltfPos = UnrealTransform.PositionToGltf(1000f, 200f, 300f);
        Assert.Equal(new Vector3(-2f, 3f, 10f), gltfPos);
        Assert.Equal(luciaPos, new Vector3(-gltfPos.X, gltfPos.Y, gltfPos.Z));

        // QuatToGltf composed with Lucia Mirror-X (+qx, -qy, -qz, qw) equals QuatToLucia.
        var ueQuat = Quaternion.Normalize(new Quaternion(0.1f, -0.2f, 0.3f, 0.9f));
        var gltfQuat = UnrealTransform.QuatToGltf(ueQuat);
        var luciaQuat = UnrealTransform.QuatToLucia(ueQuat);
        var mirroredGltfQuat = new Quaternion(gltfQuat.X, -gltfQuat.Y, -gltfQuat.Z, gltfQuat.W);
        Assert.True(MathF.Abs(Quaternion.Dot(luciaQuat, mirroredGltfQuat)) > 0.99999f);

        // Identity rotator -> identity quaternion
        var qId = UnrealTransform.RotatorToLucia(0f, 0f, 0f);
        Assert.True(MathF.Abs(qId.W) > 0.9999f);
    }

    [Fact]
    public void UncookedFixtures_ConvertToGlbPngShaderGraphProceduralGraphAndScene()
    {
        string ueDir = SyntheticUnrealFixtures.WriteSyntheticUncookedProject(Path.Combine(_tempDir, "UncookedSrc"));
        string outDir = Path.Combine(_tempDir, "OutProject");

        // 1. --list inventory check
        var listLines = new List<string>();
        int listRc = UnrealConversionPipeline.Execute(
            ["--list", ueDir], listLines.Add, _ => { }, () => false);
        Assert.Equal(0, listRc);
        using var invDoc = JsonDocument.Parse(string.Join("\n", listLines));
        Assert.Equal("uncooked", invDoc.RootElement.GetProperty("sourceMode").GetString());
        Assert.Single(invDoc.RootElement.GetProperty("scenes").EnumerateArray());
        Assert.True(invDoc.RootElement.GetProperty("assets").GetArrayLength() >= 6);

        // 2. Full conversion with --json
        var lines = new List<string>();
        var errs = new List<string>();
        int rc = UnrealConversionPipeline.Execute(
            ["--input", ueDir, "--project", outDir, "--json"],
            lines.Add, errs.Add, () => false);
        Assert.Equal(0, rc);
        Assert.Empty(errs);

        string assetsDir = Path.Combine(outDir, "assets");

        // StaticMesh -> valid GLB readable by SharpGLTF
        string glbPath = Path.Combine(assetsDir, "Models_Unreal", "SM_Crate.glb");
        Assert.True(File.Exists(glbPath), "Expected Models_Unreal/SM_Crate.glb");
        var loadedGlb = ModelRoot.Load(glbPath);
        Assert.Single(loadedGlb.LogicalMeshes);
        Assert.Equal(12, loadedGlb.LogicalMeshes[0].Primitives[0].GetIndices().Count);

        // Textures -> valid PNGs (albedo + DX->GL normal)
        string albedoPng = Path.Combine(assetsDir, "Textures_Unreal", "T_Crate_D.png");
        string normalPng = Path.Combine(assetsDir, "Textures_Unreal", "T_Crate_N.png");
        Assert.True(File.Exists(albedoPng));
        Assert.True(File.Exists(normalPng));
        Assert.Equal(0x89, File.ReadAllBytes(albedoPng)[0]);
        Assert.Equal(0x89, File.ReadAllBytes(normalPng)[0]);

        // Material -> LIVE UNBAKED @sg-graph .glsl + .material referencing it!
        string sgGlsl = Path.Combine(assetsDir, "Shaders_Unreal", "M_Crate.glsl");
        string matJson = Path.Combine(assetsDir, "Materials_Unreal", "M_Crate.material");
        Assert.True(File.Exists(sgGlsl), "Expected live unbaked ShaderGraph .glsl");
        Assert.True(File.Exists(matJson), "Expected Lucia .material");
        string sgText = File.ReadAllText(sgGlsl);
        Assert.Contains("@sg-graph", sgText);
        Assert.Contains("type=ColorConstant", sgText);
        Assert.Contains("type=FloatParameter", sgText);
        Assert.Contains("type=Fresnel", sgText);
        Assert.Contains("type=SurfaceOutput", sgText);
        Assert.Contains("Shaders_Unreal/M_Crate.glsl", File.ReadAllText(matJson));

        // PCGGraph -> LIVE UNBAKED procedural_geometry .graph!
        string pcgGraph = Path.Combine(assetsDir, "Procedural_Unreal", "PCG_Forest.graph");
        Assert.True(File.Exists(pcgGraph), "Expected unbaked PCG_Forest.graph");
        string pcgText = File.ReadAllText(pcgGraph);
        Assert.Contains("\"kind\": \"procedural_geometry\"", pcgText);
        Assert.Contains("\"SurfaceSampler\"", pcgText);
        Assert.Contains("\"DensityFilter\"", pcgText);
        Assert.Contains("\"MeshInstanceSpawner\"", pcgText);

        // GeometryScript Blueprint -> LIVE UNBAKED procedural_geometry .graph!
        string gsGraph = Path.Combine(assetsDir, "Procedural_Unreal", "BP_ParametricWall.graph");
        Assert.True(File.Exists(gsGraph), "Expected unbaked BP_ParametricWall.graph");
        string gsText = File.ReadAllText(gsGraph);
        Assert.Contains("\"PrimitiveBox\"", gsText);
        Assert.Contains("\"ExtrudeFaces\"", gsText);

        // Level (.umap) -> Lucia .scene with unbaked Spline, Terrain, ProceduralGraph, MeshRenderer, Light, Camera
        string scenePath = Path.Combine(assetsDir, "DemoLevel_unreal.scene");
        Assert.True(File.Exists(scenePath), "Expected DemoLevel_unreal.scene");
        string sceneText = File.ReadAllText(scenePath);
        Assert.Contains("Transform.position = (2, 3, 10)", sceneText);
        Assert.Contains("MeshRenderer.meshAsset = [path=\"Models_Unreal/SM_Crate.glb\"]", sceneText);
        Assert.Contains("Spline.pointCount = 3", sceneText);
        Assert.Contains("Terrain.baseSource = 1", sceneText);
        Assert.Contains("Terrain_Unreal/MainLandscape_height.png", sceneText);
        Assert.Contains("ProceduralGraph.graph = [path=\"Procedural_Unreal/PCG_Forest.graph\"]", sceneText);
        Assert.Contains("ProceduralGraph.seed = 777", sceneText);
        Assert.Contains("Light.type = 0", sceneText);
        Assert.Contains("Camera.enabled = true", sceneText);
        Assert.True(File.Exists(Path.Combine(assetsDir, "Terrain_Unreal", "MainLandscape_height.png")));
    }

    [Fact]
    public void CookedPakFixture_MountsListsAndConvertsThroughCUE4Parse()
    {
        string pakDir = Path.Combine(_tempDir, "CookedPaks");
        string pakPath = Path.Combine(pakDir, "TestGame-Windows_P.pak");

        // Build real synthetic Pak v8 containing uncompressed & Zlib-compressed entries
        var entries = new Dictionary<string, (byte[] Data, bool CompressZlib)>
        {
            ["Maps/CookedDemo.umap"] = (Encoding.UTF8.GetBytes("SYNTHETIC_COOKED_MAP_PLACEHOLDER"), false),
            ["Meshes/SM_Prop.uasset"] = (Encoding.UTF8.GetBytes("SYNTHETIC_COOKED_MESH_DATA_0123456789"), true),
            ["Textures/T_Prop_D.uasset"] = (Encoding.UTF8.GetBytes("SYNTHETIC_COOKED_TEX_DATA_0123456789"), true)
        };
        SyntheticUnrealFixtures.WriteSyntheticCookedPak(pakPath, entries);

        Assert.True(UnrealConversionPipeline.DetectCookedInput(pakPath));

        var listLines = new List<string>();
        var listErrs = new List<string>();
        int listRc = UnrealConversionPipeline.Execute(
            ["--list", pakPath, "--ue-version", "UE4_25"],
            listLines.Add, listErrs.Add, () => false);
        Assert.Equal(0, listRc);
        Assert.Empty(listErrs);

        using var invDoc = JsonDocument.Parse(string.Join("\n", listLines));
        Assert.Equal("cooked", invDoc.RootElement.GetProperty("sourceMode").GetString());
        Assert.Contains(invDoc.RootElement.GetProperty("scenes").EnumerateArray(),
            s => s.GetProperty("name").GetString() == "CookedDemo");
        Assert.Equal(2, invDoc.RootElement.GetProperty("assets").GetArrayLength());
    }

    [Fact]
    public void TextureDecoder_DecodesBc1AndBc5NormalFlip()
    {
        // Valid 4x4 BC1 block (8 bytes): color0=0xF800 (pure red RGB565), color1=0x0000, all indices=0
        byte[] bc1Block = [0x00, 0xF8, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00];
        var decoded = TextureDecoder.DecodePixels("PF_DXT1", 4, 4, bc1Block, isNormalMap: false);
        Assert.NotNull(decoded);
        Assert.NotNull(decoded!.Rgba8);
        Assert.True(decoded.Rgba8![0] > 240); // Red channel high
        Assert.True(decoded.Rgba8[1] < 10);   // Green channel near 0

        // Valid 4x4 BC5 normal block (16 bytes): X=128 (0.0), Y=64 (-0.5 in DX -> +0.5 => ~191 in GL)
        byte[] bc5Block = [128, 128, 0, 0, 0, 0, 0, 0, 64, 64, 0, 0, 0, 0, 0, 0];
        var decodedNrm = TextureDecoder.DecodePixels("PF_BC5", 4, 4, bc5Block, isNormalMap: true);
        Assert.NotNull(decodedNrm);
        Assert.NotNull(decodedNrm!.Rgba8);
        Assert.InRange(decodedNrm.Rgba8![1], 185, 198); // Green flipped from 64 -> ~191
        Assert.True(decodedNrm.Rgba8[2] > 200);         // Reconstructed +Z normal > 0
    }

    private static readonly List<string> CallbackStdout = [];
    private static int CallbackCancelFlag;

    [UnmanagedCallersOnly]
    private static unsafe int TestWriteCallback(IntPtr user, int stream, byte* utf8, int len)
    {
        if (stream == 1 && len > 0)
            CallbackStdout.Add(Encoding.UTF8.GetString(utf8, len));
        return CallbackCancelFlag;
    }

    [Fact]
    public unsafe void EditorHostRun_StreamsJsonAndRespectsCancelAbi()
    {
        string ueDir = SyntheticUnrealFixtures.WriteSyntheticUncookedProject(Path.Combine(_tempDir, "HostSrc"));
        CallbackStdout.Clear();
        CallbackCancelFlag = 0;

        byte[] argv = Encoding.UTF8.GetBytes($"--list\0{ueDir}\0");
        delegate* unmanaged<IntPtr, int, byte*, int, int> cb = &TestWriteCallback;
        delegate* unmanaged<byte*, int, IntPtr, IntPtr, int> runFn = &EditorHost.Run;

        int rc;
        fixed (byte* p = argv)
        {
            rc = runFn(p, argv.Length, (IntPtr)cb, IntPtr.Zero);
        }

        Assert.Equal(0, rc);
        string combined = string.Join("", CallbackStdout);
        Assert.Contains("DemoLevel", combined);
        Assert.Contains("PCG_Forest", combined);
    }

    [Fact]
    public void SkeletalMeshAnimationGroomAndMetaHumanDna_ConvertToNativeLuciaAssets()
    {
        string ueDir = SyntheticUnrealFixtures.WriteSyntheticCharacterProject(Path.Combine(_tempDir, "CharSrc"));
        string outDir = Path.Combine(_tempDir, "CharOut");

        // 1. Inventory detects skeletal_mesh, animation, groom, and humanoid (.dna)
        var listLines = new List<string>();
        int listRc = UnrealConversionPipeline.Execute(["--list", ueDir], listLines.Add, _ => { }, () => false);
        Assert.Equal(0, listRc);
        using var invDoc = JsonDocument.Parse(string.Join("\n", listLines));
        var counts = invDoc.RootElement.GetProperty("assetCounts");
        Assert.True(counts.GetProperty("skeletal_mesh").GetInt32() >= 1);
        Assert.True(counts.GetProperty("animation").GetInt32() >= 1);
        Assert.True(counts.GetProperty("groom").GetInt32() >= 2);
        Assert.True(counts.GetProperty("humanoid").GetInt32() >= 1);

        // 2. Full conversion
        var outLines = new List<string>();
        var errLines = new List<string>();
        int rc = UnrealConversionPipeline.Execute(
            ["--input", ueDir, "--project", outDir, "--json"],
            outLines.Add, errLines.Add, () => false);
        Assert.Equal(0, rc);
        Assert.Empty(errLines);

        string assetsDir = Path.Combine(outDir, "assets");

        // 2a. Skinned skeletal mesh .glb with joints, weights, and named morph targets + .humanoidrig
        string skelGlb = Path.Combine(assetsDir, "Models_Unreal", "SK_Hero.glb");
        Assert.True(File.Exists(skelGlb), "Expected Models_Unreal/SK_Hero.glb");
        var skelModel = ModelRoot.Load(skelGlb);
        Assert.Single(skelModel.LogicalSkins);
        Assert.Equal(8, skelModel.LogicalSkins[0].JointsCount);
        Assert.Equal(2, skelModel.LogicalMeshes[0].Primitives[0].MorphTargetsCount);
        Assert.Contains("jawOpen", skelModel.LogicalMeshes[0].Extras.ToJsonString());
        Assert.Contains("mouthSmileL", skelModel.LogicalMeshes[0].Extras.ToJsonString());

        string skelRig = Path.Combine(assetsDir, "Models_Unreal", "SK_Hero.humanoidrig");
        Assert.True(File.Exists(skelRig), "Expected Models_Unreal/SK_Hero.humanoidrig");
        string rigJson = File.ReadAllText(skelRig);
        Assert.Contains("\"canonical\": \"Hips\"", rigJson);
        Assert.Contains("\"sourceBoneName\": \"pelvis\"", rigJson);
        Assert.Contains("\"canonical\": \"LeftEye\"", rigJson);

        // 2b. Animation clip (.anim) + facial clip library (.faceanim.json)
        string animPath = Path.Combine(assetsDir, "Animations_Unreal", "AS_HeroTalk.anim");
        Assert.True(File.Exists(animPath), "Expected Animations_Unreal/AS_HeroTalk.anim");
        using var animDoc = JsonDocument.Parse(File.ReadAllText(animPath));
        Assert.Equal(1, animDoc.RootElement.GetProperty("version").GetInt32());
        Assert.True(animDoc.RootElement.GetProperty("channels").GetArrayLength() >= 4);
        string animText = File.ReadAllText(animPath);
        Assert.Contains("\"targetName\": \"pelvis\"", animText);
        Assert.Contains("\"path\": \"MorphWeight\"", animText);
        Assert.Contains("CTRL_expressions.eyeBlinkL", animText);

        string faceAnimPath = Path.Combine(assetsDir, "Animations_Unreal", "AS_HeroTalk.faceanim.json");
        Assert.True(File.Exists(faceAnimPath), "Expected Animations_Unreal/AS_HeroTalk.faceanim.json");
        Assert.Contains("CTRL_expressions.mouthCornerPullL", File.ReadAllText(faceAnimPath));

        // 2c. UGroomAsset -> StrandGroom binary (.hair.strands & .brows.strands) + metadata
        string hairStrands = Path.Combine(assetsDir, "Grooms_Unreal", "Groom_HeroHair.hair.strands");
        string browStrands = Path.Combine(assetsDir, "Grooms_Unreal", "Groom_HeroEyebrows.brows.strands");
        Assert.True(File.Exists(hairStrands), "Expected Grooms_Unreal/Groom_HeroHair.hair.strands");
        Assert.True(File.Exists(browStrands), "Expected Grooms_Unreal/Groom_HeroEyebrows.brows.strands");
        byte[] hairBytes = File.ReadAllBytes(hairStrands);
        Assert.Equal(9 * (2 + 4 * 12), hairBytes.Length); // 9 strands * (uint16 + 4 * 3 floats)

        // 2d. MetaHuman DNA -> editable Lucia Humanoid Editor .humanoid + paired sidecars
        string mhHumanoid = Path.Combine(assetsDir, "Humanoids_Unreal", "MH_Ada.humanoid");
        Assert.True(File.Exists(mhHumanoid), "Expected Humanoids_Unreal/MH_Ada.humanoid");
        var mhModel = ModelRoot.Load(mhHumanoid);
        Assert.Equal(4, mhModel.LogicalMeshes.Count); // Face, Teeth, Left eye, Right eye
        Assert.Equal(4, mhModel.LogicalSkins.Count);
        Assert.Equal(8, mhModel.LogicalSkins[0].JointsCount);
        string assetExtras = mhModel.Asset.Extras.ToJsonString();
        Assert.Contains("\"luciaProject\"", assetExtras);
        Assert.Contains("\"faceFeatures\"", assetExtras);
        Assert.Contains("\"luciaFace\"", assetExtras);
        Assert.Contains("\"metaHuman\"", assetExtras);
        Assert.Contains("CTRL_expressions.eyeBlinkL", assetExtras);

        // Paired StrandGroom, FaceAnim, HumanoidRig, and raw DNA sidecars live right beside MH_Ada.humanoid
        Assert.True(File.Exists(Path.Combine(assetsDir, "Humanoids_Unreal", "MH_Ada.hair.strands")));
        Assert.True(File.Exists(Path.Combine(assetsDir, "Humanoids_Unreal", "MH_Ada.brows.strands")));
        Assert.True(File.Exists(Path.Combine(assetsDir, "Humanoids_Unreal", "MH_Ada.faceanim.json")));
        Assert.True(File.Exists(Path.Combine(assetsDir, "Humanoids_Unreal", "MH_Ada.humanoidrig")));
        Assert.True(File.Exists(Path.Combine(assetsDir, "Humanoids_Unreal", "MH_Ada.dna")));
    }

    [Fact]
    public void CookedPakWithMetaHumanDna_ExtractsEditableHumanoidDocument()
    {
        string pakDir = Path.Combine(_tempDir, "CookedMhPaks");
        string pakPath = Path.Combine(pakDir, "MetaHumanBundle_P.pak");
        string outDir = Path.Combine(_tempDir, "CookedMhOut");

        byte[] dnaBytes = MetaHumanDnaReader.WriteBinary(SyntheticUnrealFixtures.BuildSyntheticMetaHumanDnaData("MH_CookedAda"));
        var entries = new Dictionary<string, (byte[] Data, bool CompressZlib)>
        {
            ["MetaHumans/Ada/MH_CookedAda.dna"] = (dnaBytes, true)
        };
        SyntheticUnrealFixtures.WriteSyntheticCookedPak(pakPath, entries);

        var outLines = new List<string>();
        var errLines = new List<string>();
        int rc = UnrealConversionPipeline.Execute(
            ["--input", pakPath, "--project", outDir, "--ue-version", "UE5_4", "--json"],
            outLines.Add, errLines.Add, () => false);
        Assert.Equal(0, rc);
        Assert.Empty(errLines);

        string mhPath = Path.Combine(outDir, "assets", "Humanoids_Unreal", "Game", "Content", "MetaHumans", "Ada", "MH_CookedAda.humanoid");
        Assert.True(File.Exists(mhPath), $"Expected {mhPath}");
        var model = ModelRoot.Load(mhPath);
        Assert.Equal(4, model.LogicalMeshes.Count);
        Assert.Contains("\"luciaProject\"", model.Asset.Extras.ToJsonString());
    }

    [Fact]
    public void NiagaraSequencerAndAudio_ConvertToParticleStackTimelineWavAndMetaSound()
    {
        string ueDir = SyntheticUnrealFixtures.WriteSyntheticMediaProject(Path.Combine(_tempDir, "MediaSrc"));
        string outDir = Path.Combine(_tempDir, "MediaOut");

        var outLines = new List<string>();
        var errLines = new List<string>();
        int rc = UnrealConversionPipeline.Execute(
            ["--input", ueDir, "--project", outDir, "--json"],
            outLines.Add, errLines.Add, () => false);
        Assert.Equal(0, rc);
        Assert.Empty(errLines);

        string assetsDir = Path.Combine(outDir, "assets");

        // 1. Niagara -> Lucia native .particlestack covering all 14 built-in processors + exotic diagnostics
        string pstackPath = Path.Combine(assetsDir, "Particles_Unreal", "NS_FireSparks.particlestack");
        string pmetaPath = Path.Combine(assetsDir, "Particles_Unreal", "NS_FireSparks.particlestack.meta.json");
        Assert.True(File.Exists(pstackPath), "Expected Particles_Unreal/NS_FireSparks.particlestack");
        Assert.True(File.Exists(pmetaPath), "Expected Particles_Unreal/NS_FireSparks.particlestack.meta.json");
        string pstackText = File.ReadAllText(pstackPath);
        foreach (string procType in new[]
        {
            "emitRate", "emitBurst", "shape", "velocityCone", "acceleration", "drag",
            "limitSpeed", "noise", "orbit", "collision", "property", "event", "light", "trail"
        })
        {
            Assert.Contains($"\"type\": \"{procType}\"", pstackText);
        }
        string pmetaText = File.ReadAllText(pmetaPath);
        Assert.Contains("\"flipbookColumns\": 4", pmetaText);
        Assert.Contains("\"emitParticipatingMedia\": true", pmetaText);
        Assert.Contains("SimulationStage", pmetaText);

        // 2. Sequencer LevelSequence -> Lucia native .timeline
        string timelinePath = Path.Combine(assetsDir, "Timelines_Unreal", "LS_IntroCutscene.timeline");
        Assert.True(File.Exists(timelinePath), "Expected Timelines_Unreal/LS_IntroCutscene.timeline");
        string tlText = File.ReadAllText(timelinePath);
        Assert.Contains("\"schemaVersion\": 1", tlText);
        Assert.Contains("\"assetType\": \"Timeline\"", tlText);
        Assert.Contains("\"type\": \"position3d\"", tlText);
        Assert.Contains("\"type\": \"rotation3d\"", tlText);
        Assert.Contains("\"type\": \"scale3d\"", tlText);
        Assert.Contains("\"type\": \"blendShape\"", tlText);
        Assert.Contains("\"type\": \"animation\"", tlText);
        Assert.Contains("\"type\": \"audio\"", tlText);
        Assert.Contains("\"type\": \"event\"", tlText);
        Assert.Contains("OnExplosionTrigger", tlText);

        // 3. USoundWave -> valid RIFF/WAVE .wav
        string wavPath = Path.Combine(assetsDir, "Audio_Unreal", "SW_Explosion.wav");
        Assert.True(File.Exists(wavPath), "Expected Audio_Unreal/SW_Explosion.wav");
        byte[] wavBytes = File.ReadAllBytes(wavPath);
        Assert.True(Emitters.LuciaAudioEmitter.IsWavBytes(wavBytes));
        Assert.Equal(44 + 4800 * 2, wavBytes.Length);

        // 4. MetaSoundSource -> playable synthesized .wav + unbaked .metasound.json + diagnostic
        string msWavPath = Path.Combine(assetsDir, "Audio_Unreal", "MS_LaserSynth.wav");
        string msGraphPath = Path.Combine(assetsDir, "Audio_Unreal", "MS_LaserSynth.metasound.json");
        Assert.True(File.Exists(msWavPath), "Expected Audio_Unreal/MS_LaserSynth.wav");
        Assert.True(File.Exists(msGraphPath), "Expected Audio_Unreal/MS_LaserSynth.metasound.json");
        byte[] msWav = File.ReadAllBytes(msWavPath);
        Assert.True(Emitters.LuciaAudioEmitter.IsWavBytes(msWav));
        Assert.True(msWav.Length > 44 + 1000);
        string msGraphText = File.ReadAllText(msGraphPath);
        Assert.Contains("ConvolutionReverbDSP", msGraphText);
        Assert.Contains("outside basic synth subset", msGraphText);

        // 5. Scene references ParticleEmitter3D, Animator (Timeline), and AudioEmitter
        string scenePath = Path.Combine(assetsDir, "MediaLevel_unreal.scene");
        Assert.True(File.Exists(scenePath), "Expected MediaLevel_unreal.scene");
        string sceneText = File.ReadAllText(scenePath);
        Assert.Contains("ParticleEmitter3D.Stack = [path=\"Particles_Unreal/NS_FireSparks.particlestack\"]", sceneText);
        Assert.Contains("Animator.source = Timeline", sceneText);
        Assert.Contains("Animator.timelineGuid = [path=\"Timelines_Unreal/LS_IntroCutscene.timeline\"]", sceneText);
        Assert.Contains("AudioEmitter.clipGuid = [path=\"Audio_Unreal/SW_Explosion.wav\"]", sceneText);
    }

    [Fact]
    public void Ue5PackageTrailer_FMeshDescription_FoliageMatrix_And_PngBgraSwap_RoundTrip()
    {
        // 1. Synthetic UE 5.3 FMeshDescription binary payload (with 4-byte bool default & FName TArray without elemBytes)
        using var mdStream = new MemoryStream();
        using (var bw = new BinaryWriter(mdStream, System.Text.Encoding.UTF8, leaveOpen: true))
        {
            void WriteFStr(string s)
            {
                byte[] bytes = System.Text.Encoding.UTF8.GetBytes(s);
                bw.Write(bytes.Length + 1);
                bw.Write(bytes);
                bw.Write((byte)0);
            }

            bw.Write(5); // numContainers: Vertices, VertexInstances, Edges, Triangles, PolygonGroups

            // Container 0: Vertices (3 positions in UE cm)
            WriteFStr("Vertices");
            bw.Write(1); // numSubSets
            bw.Write(3); bw.Write(0x00000007u); // TBitArray (3 bits)
            bw.Write(0); bw.Write(3); bw.Write(1); // firstFree, numElements, numAttrs
            WriteFStr("Position ");
            bw.Write(1); bw.Write(1); bw.Write(3); bw.Write(1); // Vec3f, 1ch, 3el, 1rep
            bw.Write(1); bw.Write(12); bw.Write(3); // strideMul, elemBytes, arrayLen
            bw.Write(0f); bw.Write(0f); bw.Write(0f);
            bw.Write(100f); bw.Write(0f); bw.Write(0f);
            bw.Write(0f); bw.Write(100f); bw.Write(200f);
            bw.Write(0f); bw.Write(0f); bw.Write(0f); // default Vec3f
            bw.Write(0x21); // flags

            // Container 1: VertexInstances
            WriteFStr("VertexInstances");
            bw.Write(1);
            bw.Write(3); bw.Write(0x00000007u);
            bw.Write(0); bw.Write(3); bw.Write(1);
            WriteFStr("VertexIndex");
            bw.Write(4); bw.Write(1); bw.Write(3); bw.Write(1);
            bw.Write(1); bw.Write(4); bw.Write(3);
            bw.Write(0); bw.Write(1); bw.Write(2);
            bw.Write(-1); bw.Write(0x30);

            // Container 2: Edges (exercises 4-byte bool default on IsHard!)
            WriteFStr("Edges");
            bw.Write(1);
            bw.Write(3); bw.Write(0x00000007u);
            bw.Write(0); bw.Write(3); bw.Write(1);
            WriteFStr("IsHard");
            bw.Write(5); bw.Write(1); bw.Write(3); bw.Write(1);
            bw.Write(1); bw.Write(1); bw.Write(3);
            bw.Write((byte)0); bw.Write((byte)1); bw.Write((byte)0);
            bw.Write(0); // 4-byte UE bool default!
            bw.Write(0x20);

            // Container 3: Triangles
            WriteFStr("Triangles");
            bw.Write(1);
            bw.Write(1); bw.Write(0x00000001u);
            bw.Write(0); bw.Write(1); bw.Write(2);
            WriteFStr("VertexInstanceIndex");
            bw.Write(4); bw.Write(3); bw.Write(1); bw.Write(1);
            bw.Write(3); bw.Write(4); bw.Write(3);
            bw.Write(0); bw.Write(1); bw.Write(2);
            bw.Write(-1); bw.Write(0x30);
            WriteFStr("PolygonGroupIndex");
            bw.Write(4); bw.Write(1); bw.Write(1); bw.Write(1);
            bw.Write(1); bw.Write(4); bw.Write(1);
            bw.Write(0);
            bw.Write(-1); bw.Write(0x30);

            // Container 4: PolygonGroups (exercises FName TArray without BulkSerialize elemBytes!)
            WriteFStr("PolygonGroups");
            bw.Write(1);
            bw.Write(1); bw.Write(0x00000001u);
            bw.Write(0); bw.Write(1); bw.Write(1);
            WriteFStr("ImportedMaterialSlotName");
            bw.Write(6); bw.Write(1); bw.Write(1); bw.Write(1);
            bw.Write(1); bw.Write(1); // strideMul=1, count=1
            WriteFStr("MI_Hemlock_Atlas");
            WriteFStr("None"); // default FName
            bw.Write(0x21);
        }
        byte[] mdRaw = mdStream.ToArray();

        // Wrap in a synthetic UE 5.3 FPackageTrailer + Zlib FCompressedBuffer and read back
        string tmpDir = Path.Combine(Path.GetTempPath(), "lucia_ue5_trailer_test_" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(tmpDir);
        try
        {
            string pkgPath = Path.Combine(tmpDir, "SM_Test.uasset");
            byte[] hash20 = Enumerable.Range(1, 20).Select(i => (byte)i).ToArray();
            using var zms = new MemoryStream();
            using (var zs = new System.IO.Compression.ZLibStream(zms, System.IO.Compression.CompressionLevel.Fastest, leaveOpen: true))
                zs.Write(mdRaw);
            byte[] zBytes = zms.ToArray();

            using (var fs = File.Create(pkgPath))
            using (var bw = new BinaryWriter(fs))
            {
                bw.Write(new byte[32]); // dummy export bytes
                // TrailerTag: 0x9E2A83C1 + 0xD1C43B2E80A5F697
                bw.Write(new byte[] { 0xC1, 0x83, 0x2A, 0x9E, 0x97, 0xF6, 0xA5, 0x80, 0x2E, 0x3B, 0xC4, 0xD1 });
                uint headerLen = 8 + 4 + 4 + 8 + 4 + 49; // 77
                bw.Write(2u); // version 2
                bw.Write(headerLen);
                bw.Write((ulong)(64 + 4 + zBytes.Length)); // payloadsLen
                bw.Write(1u); // numPayloads
                // Entry (49B)
                bw.Write(hash20);
                bw.Write(0L); // relOffset
                bw.Write((long)(64 + 4 + zBytes.Length));
                bw.Write((long)mdRaw.Length);
                bw.Write(0u); // flags
                bw.Write((byte)0); // accessMode

                // FCompressedBuffer (64B big-endian header + 1 block size + zlib block)
                byte[] cbHdr = new byte[64];
                System.Buffers.Binary.BinaryPrimitives.WriteUInt32BigEndian(cbHdr.AsSpan(0, 4), 0xB7756362u);
                cbHdr[8] = 1; // Zlib
                cbHdr[11] = 18; // 256 KB block size
                System.Buffers.Binary.BinaryPrimitives.WriteUInt32BigEndian(cbHdr.AsSpan(12, 4), 1u);
                System.Buffers.Binary.BinaryPrimitives.WriteUInt64BigEndian(cbHdr.AsSpan(16, 8), (ulong)mdRaw.Length);
                bw.Write(cbHdr);
                byte[] blkSz = new byte[4];
                System.Buffers.Binary.BinaryPrimitives.WriteUInt32BigEndian(blkSz, (uint)zBytes.Length);
                bw.Write(blkSz);
                bw.Write(zBytes);
            }

            var trailer = Parsers.Ue5PackageTrailer.TryOpen(pkgPath, 32);
            Assert.NotNull(trailer);
            byte[]? roundTripped = trailer!.ReadPayloadByHash(hash20);
            Assert.NotNull(roundTripped);
            Assert.Equal(mdRaw, roundTripped);

            var geo = Parsers.MeshDescriptionDecoder.TryDecode(roundTripped!, "SM_Test");
            Assert.NotNull(geo);
            Assert.Equal(3, geo!.PositionsGltf.Length);
            Assert.Single(geo.Sections);
            Assert.Equal("MI_Hemlock_Atlas", geo.Sections[0].MaterialName);
            // Vertex 2 (0, 100cm, 200cm) -> glTF RH Mirror-X meters (-1.0, 2.0, 0.0)
            // After Lucia ModelAssetLoadGltf Mirror-X (-gx, gy, gz) -> (+1.0, 2.0, 0.0) = PositionToLucia(0, 100, 200)
            Assert.Equal(-1.0f, geo.PositionsGltf[2].X, 3);
            Assert.Equal(2.0f, geo.PositionsGltf[2].Y, 3);

            // 2. Foliage FMatrix44d (128B) decoding + TranslatedInstanceSpaceOrigin
            byte[] foliageExtras = new byte[20 + 128];
            System.Buffers.Binary.BinaryPrimitives.WriteInt32LittleEndian(foliageExtras.AsSpan(12, 4), 128);
            System.Buffers.Binary.BinaryPrimitives.WriteInt32LittleEndian(foliageExtras.AsSpan(16, 4), 1);
            // Identity rotation, scale (2, 3, 4) in UE, translation (500, 600, 700) cm
            double[] m16 = [2, 0, 0, 0,  0, 3, 0, 0,  0, 0, 4, 0,  500, 600, 700, 1];
            for (int k = 0; k < 16; k++)
                System.Buffers.Binary.BinaryPrimitives.WriteDoubleLittleEndian(foliageExtras.AsSpan(20 + k * 8, 8), m16[k]);

            var insts = Parsers.UncookedUAssetReader.ExtractInstancedMeshTransforms(foliageExtras, new Vector3(100f, 0f, 0f));
            Assert.Single(insts);
            // UE (600, 600, 700) cm -> Lucia (6.0, 7.0, 6.0) m; UE scale (2, 3, 4) -> Lucia (3, 4, 2)
            Assert.Equal(6.0f, insts[0].Position.X, 3);
            Assert.Equal(7.0f, insts[0].Position.Y, 3);
            Assert.Equal(6.0f, insts[0].Position.Z, 3);
            Assert.Equal(3.0f, insts[0].Scale.X, 3);
            Assert.Equal(4.0f, insts[0].Scale.Y, 3);
            Assert.Equal(2.0f, insts[0].Scale.Z, 3);

            // 3. PNG decode round-trip + BGRA swap + alpha-preserving downsample
            byte[] srcRgba = new byte[4 * 4 * 4];
            for (int i = 0; i < 16; i++)
            {
                // Write BGRA (B=10, G=120, R=200, A=255) for top-left pixel, transparent black elsewhere
                if (i == 0) { srcRgba[0] = 10; srcRgba[1] = 120; srcRgba[2] = 200; srcRgba[3] = 255; }
            }
            using var pngMs = new MemoryStream();
            Emitters.PngWriter.WriteRgba8(pngMs, 4, 4, srcRgba);
            Assert.True(Emitters.PngWriter.TryDecodePngToRgba8(pngMs.ToArray(), out int dw, out int dh, out byte[] decoded));
            Assert.Equal(4, dw);
            Assert.Equal(4, dh);
            Parsers.TextureDecoder.SwapRedBlueInPlace(decoded);
            Assert.Equal(200, decoded[0]); // R restored
            Assert.Equal(120, decoded[1]); // G
            Assert.Equal(10, decoded[2]);  // B restored
            var down = Parsers.TextureDecoder.DownsampleRgba8IfNeeded(dw, dh, decoded, false, 2);
            Assert.Equal(2, down.Width);
            Assert.Equal(200, down.Rgba8![0]); // Alpha-weighted RGB preserves bright color without black halo
            Assert.True(down.Rgba8[3] >= 180); // Coverage-preserving alpha keeps thin foliage visible

            // 4. High-poly Nanite mesh vertex-cluster simplification preserves material sections
            var hiPos = new Vector3[6];
            var hiNrm = Enumerable.Repeat(Vector3.UnitY, 6).ToArray();
            var hiUv = new Vector2[6];
            hiPos[0] = new(0, 0, 0); hiPos[1] = new(10, 0, 0); hiPos[2] = new(0, 0, 10);
            hiPos[3] = new(10, 0, 0.001f); hiPos[4] = new(10, 0, 10); hiPos[5] = new(0, 0, 10.001f);
            var hiMesh = new Emitters.StaticMeshGeometry("SM_Hi", hiPos, hiNrm, hiUv,
                [new Emitters.MeshSectionData("MI_Mountain", [0, 1, 2, 3, 4, 5])]);
            var simp = Parsers.MeshDescriptionDecoder.SimplifyHighPolyMesh(hiMesh, targetGridDim: 8);
            Assert.True(simp.PositionsGltf.Length < hiPos.Length);
            Assert.Single(simp.Sections);
            Assert.Equal("MI_Mountain", simp.Sections[0].MaterialName);
            Assert.True(simp.Sections[0].Indices.Length >= 3);

            // 5. Triangle winding regression: in UE LH (+X fwd, +Y right, +Z up),
            // a +Z_ue top face has LH CW winding v0=(0,0,0), v1=(0,100,0), v2=(100,0,0)
            // (since e1 x_LH e2 = -(e1 x_RH e2) = +Z_ue). After PositionToGltf (det = -1):
            // p0=(0,0,0), p1=(1,0,0), p2=(0,0,-1) -> (p1-p0) x_RH (p2-p0) = (0,+1,0) = +Y_gltf (CCW)!
            var p0 = Math.UnrealTransform.PositionToGltf(0, 0, 0);
            var p1 = Math.UnrealTransform.PositionToGltf(0, 100, 0);
            var p2 = Math.UnrealTransform.PositionToGltf(100, 0, 0);
            var faceN = Vector3.Cross(p1 - p0, p2 - p0);
            var expectedN = Math.UnrealTransform.NormalToGltf(0, 0, 1);
            Assert.True(Vector3.Dot(faceN, expectedN) > 0.99f,
                $"Expected outward CCW normal (+Y), got {faceN} vs {expectedN}");
            // And decoded MeshDescription preserves (0, 1, 2) order
            Assert.Equal([0, 1, 2], geo.Sections[0].Indices);
        }
        finally
        {
            if (Directory.Exists(tmpDir))
                Directory.Delete(tmpDir, true);
        }
    }

    [Fact]
    public void AutomaticSkyAtmosphereVolumetricCloudsAndHeightFogConversion()
    {
        string tmpDir = Path.Combine(Path.GetTempPath(), "lucia_ue_sky_test_" + Guid.NewGuid().ToString("N"));
        string ueDir = Path.Combine(tmpDir, "UE");
        string outDir = Path.Combine(tmpDir, "Out");
        Directory.CreateDirectory(ueDir);
        Directory.CreateDirectory(outDir);

        try
        {
            SyntheticUnrealFixtures.WriteUncookedSkyLevel(Path.Combine(ueDir, "SkyLevel.umap"));

            var outLines = new List<string>();
            var errLines = new List<string>();
            int rc = UnrealConversionPipeline.Execute(
                ["--input", ueDir, "--project", outDir, "--ue-version", "UE5_3", "--json"],
                outLines.Add, errLines.Add, () => false);
            Assert.Equal(0, rc);
            Assert.Empty(errLines);

            string sceneText = File.ReadAllText(Path.Combine(outDir, "assets", "SkyLevel_unreal.scene"));
            Assert.Contains("Light.type = 0", sceneText);
            Assert.Contains("Light.cascadeCount = 4", sceneText);
            Assert.Contains("Light.shadowAngularDiameter = 1.8", sceneText);
            Assert.Contains("SkyEnvironment.Enabled = true", sceneText);
            Assert.Contains("SkyEnvironment.Mode = 0", sceneText);
            Assert.Contains("SkyEnvironment.SunLight = \"ue_0001\"", sceneText);
            Assert.Contains("SkyEnvironment.SunDirOverride =", sceneText);
            Assert.Contains("SkyEnvironment.IblIntensity = 0.85", sceneText);
            Assert.Contains("PostProcessVolume.isGlobal = true", sceneText);
            Assert.Contains("VolumetricClouds.enabled = true", sceneText);
            Assert.Contains("VolumetricClouds.altitude = 1100", sceneText);
            Assert.Contains("VolumetricClouds.thickness = 1200", sceneText);
            Assert.Contains("HeightFogEffect.enabled = true", sceneText);
            Assert.Contains("HeightFogEffect.phase = 0.6", sceneText);
            Assert.Contains("VolumetricFogEffect.enabled = true", sceneText);
            Assert.Contains("VolumetricFogEffect.anisotropy = 0.6", sceneText);
            Assert.Contains("VolumetricFogEffect.fogGlowEnabled = true", sceneText);
        }
        finally
        {
            if (Directory.Exists(tmpDir))
                Directory.Delete(tmpDir, true);
        }
    }

    [Fact]
    public void VegetationWindMultiLayerTerrainAndCustomMaterialSlots_ConvertAutomatically()
    {
        string tmpDir = Path.Combine(Path.GetTempPath(), "lucia_ue_wind_terrain_" + Guid.NewGuid().ToString("N"));
        string ueDir = Path.Combine(tmpDir, "UE");
        string outDir = Path.Combine(tmpDir, "Out");
        Directory.CreateDirectory(ueDir);
        Directory.CreateDirectory(outDir);

        try
        {
            SyntheticUnrealFixtures.WriteUncookedWindTerrainAndCustomMaterialsProject(ueDir);

            var outLines = new List<string>();
            var errLines = new List<string>();
            int rc = UnrealConversionPipeline.Execute(
                ["--input", ueDir, "--project", outDir, "--ue-version", "UE5_3", "--unbaked", "--json"],
                outLines.Add, errLines.Add, () => false);
            Assert.Equal(0, rc);
            Assert.Empty(errLines);

            string assetsDir = Path.Combine(outDir, "assets");

            // 1. Custom UE parameter names ("ZL - BC", "ZL - N", "ZL - ORM") bind cleanly as canonical { "path": ... } objects
            using (var roadDoc = JsonDocument.Parse(File.ReadAllText(Path.Combine(assetsDir, "Materials_Unreal", "MI_Road.material"))))
            {
                var tex = roadDoc.RootElement.GetProperty("textures");
                Assert.Contains("T_Road_BC.png", tex.GetProperty("albedoMap").GetProperty("path").GetString());
                Assert.Contains("T_Road_N.png", tex.GetProperty("normalMap").GetProperty("path").GetString());
                Assert.Contains("T_Road_ORM.png", tex.GetProperty("metallicRoughnessMap").GetProperty("path").GetString());
                Assert.False(roadDoc.RootElement.TryGetProperty("vertexModifier", out _), "Rigid road material must not get foliage wind");
            }

            // 2. Vegetation material attaches Lucia VertexModifiers/foliage_wind.glsl + Mask + alphaCutoff
            using (var pineDoc = JsonDocument.Parse(File.ReadAllText(Path.Combine(assetsDir, "Materials_Unreal", "MI_Pine_Atlas.material"))))
            {
                Assert.Equal("VertexModifiers/foliage_wind.glsl", pineDoc.RootElement.GetProperty("vertexModifier").GetString());
                Assert.Equal("Mask", pineDoc.RootElement.GetProperty("alphaMode").GetString());
                Assert.True(pineDoc.RootElement.GetProperty("doubleSided").GetBoolean());
                var props = pineDoc.RootElement.GetProperty("properties");
                Assert.True(props.TryGetProperty("foliageWindHeight", out _));
                Assert.True(props.TryGetProperty("foliageWindMotion", out _));
                Assert.InRange(props.GetProperty("alphaCutoff").GetSingle(), 0.15f, 0.35f);
            }

            // 3. Multi-layer TerrainMaterialLibrary (.terrainmatlib) emits 4 role-mapped layers with Albedo/Normal/ORM + tiling ratio
            string matLibPath = Path.Combine(assetsDir, "Terrain_Unreal", "Landscape.terrainmatlib");
            Assert.True(File.Exists(matLibPath), "Expected Terrain_Unreal/Landscape.terrainmatlib");
            using (var libDoc = JsonDocument.Parse(File.ReadAllText(matLibPath)))
            {
                Assert.Equal("TerrainMaterialLibrary", libDoc.RootElement.GetProperty("assetType").GetString());
                var mats = libDoc.RootElement.GetProperty("materials");
                Assert.Equal(4, mats.GetArrayLength());
                // Slot 0 = Ground, Slot 1 = Rock (tiling 0.5 relative to ground 1.0), Slot 2 = Var1, Slot 3 = Pebbles
                Assert.Contains("T_MainGround_BC.png", mats[0].GetProperty("albedoTexture").GetString());
                Assert.Contains("T_MainGround_N.png", mats[0].GetProperty("normalTexture").GetString());
                Assert.Contains("T_MainGround_ORD.png", mats[0].GetProperty("ormTexture").GetString());
                Assert.Contains("T_Rock_BC.png", mats[1].GetProperty("albedoTexture").GetString());
                Assert.Contains("T_Rock_Normal.png", mats[1].GetProperty("normalTexture").GetString());
                Assert.Equal(0.5f, mats[1].GetProperty("tiling").GetSingle(), 2);
                Assert.True(mats[0].GetProperty("hexTiling").GetBoolean());
            }

            // 4. Scene emits Terrain.materialLibrary, Terrain.materialTiling, 4 layer albedos, .material binding on foliage, and GlobalWindVolume
            string sceneText = File.ReadAllText(Path.Combine(assetsDir, "ForestLevel_unreal.scene"));
            Assert.Contains("Terrain.materialLibrary = [path=\"Terrain_Unreal/Landscape.terrainmatlib\"]", sceneText);
            Assert.Contains("Terrain.materialTiling = 4", sceneText);
            Assert.Contains("Terrain.layerAlbedo0 = [path=", sceneText);
            Assert.Contains("Terrain.layerAlbedo1 = [path=", sceneText);
            Assert.Contains("Terrain.layerHex0 = true", sceneText);
            Assert.Contains("MeshRenderer.material = [path=\"Materials_Unreal/MI_Pine_Atlas.material\"]", sceneText);
            Assert.Contains("WindVolume.isGlobal = true", sceneText);
            Assert.Contains("WindVolume.speed =", sceneText);
            Assert.Contains("SurfaceBlendEffect.Enabled = true", sceneText);
            Assert.Contains("SurfaceBlendEffect.LargeRadiusMeters = 0.95", sceneText);
            Assert.Contains("SurfaceBlendEffect.DitheredBlend = false", sceneText);

            // 5. Higher-res texture cap preserves 2048x2048 textures without clamping to 1024
            byte[] rgba2k = new byte[2048 * 2048 * 4];
            var kept2k = Parsers.TextureDecoder.DownsampleRgba8IfNeeded(2048, 2048, rgba2k, false);
            Assert.Equal(2048, kept2k.Width);
            Assert.Equal(2048, kept2k.Height);
        }
        finally
        {
            if (Directory.Exists(tmpDir))
                Directory.Delete(tmpDir, true);
        }
    }

    [Fact]
    public void MultiBlockUdimTexture_CompositesAllTilesAndEmitsMaterialUvTiling()
    {
        string tmpDir = Path.Combine(Path.GetTempPath(), "lucia_ue_udim_" + Guid.NewGuid().ToString("N"));
        string ueDir = Path.Combine(tmpDir, "UE");
        string outDir = Path.Combine(tmpDir, "Out");
        Directory.CreateDirectory(ueDir);
        Directory.CreateDirectory(outDir);

        try
        {
            SyntheticUnrealFixtures.WriteUncookedUdimTextureAndMaterial(ueDir);

            var outLines = new List<string>();
            var errLines = new List<string>();
            int rc = UnrealConversionPipeline.Execute(
                ["--input", ueDir, "--project", outDir, "--ue-version", "UE5_3", "--json"],
                outLines.Add, errLines.Add, () => false);
            Assert.Equal(0, rc);
            Assert.Empty(errLines);

            string pngPath = Path.Combine(outDir, "assets", "Textures_Unreal", "T_UdimRock_BC.png");
            Assert.True(File.Exists(pngPath), "Expected stitched UDIM PNG");
            byte[] pngBytes = File.ReadAllBytes(pngPath);
            Assert.True(Emitters.PngWriter.TryDecodePngToRgba8(pngBytes, out int w, out int h, out byte[] rgba));
            Assert.Equal(8, w); // 2x1 UDIM of 4x4 tiles -> 8x4 stitched atlas
            Assert.Equal(4, h);
            // Left tile (1001, BGRA=(20,40,220,255) -> RGBA=(220,40,20,255))
            Assert.Equal(220, rgba[0]);
            Assert.Equal(20, rgba[2]);
            // Right tile (1002, BGRA=(230,50,15,255) -> RGBA=(15,50,230,255)) at x=4, y=0
            int rightIdx = 4 * 4;
            Assert.Equal(15, rgba[rightIdx]);
            Assert.Equal(230, rgba[rightIdx + 2]);

            // Material referencing T_UdimRock_BC must emit tiling: [0.5, 1] so U in [0..2] maps across the 2x1 atlas
            string matPath = Path.Combine(outDir, "assets", "Materials_Unreal", "MI_UdimRock.material");
            using var matDoc = JsonDocument.Parse(File.ReadAllText(matPath));
            var albedoSlot = matDoc.RootElement.GetProperty("textures").GetProperty("albedoMap");
            Assert.Contains("T_UdimRock_BC.png", albedoSlot.GetProperty("path").GetString());
            var tiling = albedoSlot.GetProperty("tiling");
            Assert.Equal(0.5f, tiling[0].GetSingle(), 3);
            Assert.Equal(1.0f, tiling[1].GetSingle(), 3);
        }
        finally
        {
            if (Directory.Exists(tmpDir))
                Directory.Delete(tmpDir, true);
        }
    }

    [Fact]
    public void StaticMesh_OutOfOrderLodPayloads_And_DccSectionNames_BindBarkAndLeavesCorrectly()
    {
        // Regression test for SM_Hemlock_Field_2a ("bark textures on leaves"):
        // 1. FPackageTrailer payloads where index 0 is low-poly LOD2 (2 tris) and index 1 is high-poly LOD0 (6 tris):
        //    SelectHighestDetailMeshDescription must select LOD0 instead of stopping at payload 0.
        static byte[] BuildSyntheticMeshDescription(int triCount, string[] groupNames)
        {
            using var ms = new MemoryStream();
            using var bw = new BinaryWriter(ms, System.Text.Encoding.UTF8, leaveOpen: true);
            void WriteFStr(string s)
            {
                byte[] b = System.Text.Encoding.UTF8.GetBytes(s);
                bw.Write(b.Length + 1);
                bw.Write(b);
                bw.Write((byte)0);
            }

            int vertCount = triCount * 3;
            int wordCount = (vertCount + 31) / 32;
            uint[] AllBits(int n)
            {
                int wc = (n + 31) / 32;
                var w = new uint[wc];
                for (int i = 0; i < n; i++) w[i / 32] |= 1u << (i % 32);
                return w;
            }

            bw.Write(4); // Vertices, VertexInstances, Triangles, PolygonGroups

            // Vertices
            WriteFStr("Vertices");
            bw.Write(1);
            bw.Write(vertCount);
            foreach (uint w in AllBits(vertCount)) bw.Write(w);
            bw.Write(0); bw.Write(vertCount); bw.Write(1);
            WriteFStr("Position ");
            bw.Write(1); bw.Write(1); bw.Write(vertCount); bw.Write(1);
            bw.Write(1); bw.Write(12); bw.Write(vertCount);
            for (int v = 0; v < vertCount; v++)
            {
                bw.Write((float)(v % 3) * 100f);
                bw.Write((float)(v / 3) * 50f);
                bw.Write((float)((v + 1) % 2) * 100f);
            }
            bw.Write(0f); bw.Write(0f); bw.Write(0f);
            bw.Write(0x21);

            // VertexInstances
            WriteFStr("VertexInstances");
            bw.Write(1);
            bw.Write(vertCount);
            foreach (uint w in AllBits(vertCount)) bw.Write(w);
            bw.Write(0); bw.Write(vertCount); bw.Write(1);
            WriteFStr("VertexIndex");
            bw.Write(4); bw.Write(1); bw.Write(vertCount); bw.Write(1);
            bw.Write(1); bw.Write(4); bw.Write(vertCount);
            for (int v = 0; v < vertCount; v++) bw.Write(v);
            bw.Write(-1); bw.Write(0x30);

            // Triangles
            WriteFStr("Triangles");
            bw.Write(1);
            bw.Write(triCount);
            foreach (uint w in AllBits(triCount)) bw.Write(w);
            bw.Write(0); bw.Write(triCount); bw.Write(2);
            WriteFStr("VertexInstanceIndex");
            bw.Write(4); bw.Write(3); bw.Write(triCount); bw.Write(1);
            bw.Write(3); bw.Write(4); bw.Write(vertCount);
            for (int v = 0; v < vertCount; v++) bw.Write(v);
            bw.Write(-1); bw.Write(0x30);
            WriteFStr("PolygonGroupIndex");
            bw.Write(4); bw.Write(1); bw.Write(triCount); bw.Write(1);
            bw.Write(1); bw.Write(4); bw.Write(triCount);
            for (int t = 0; t < triCount; t++) bw.Write(t % groupNames.Length);
            bw.Write(-1); bw.Write(0x30);

            // PolygonGroups
            WriteFStr("PolygonGroups");
            bw.Write(1);
            bw.Write(groupNames.Length);
            foreach (uint w in AllBits(groupNames.Length)) bw.Write(w);
            bw.Write(0); bw.Write(groupNames.Length); bw.Write(1);
            WriteFStr("ImportedMaterialSlotName");
            bw.Write(6); bw.Write(1); bw.Write(groupNames.Length); bw.Write(1);
            bw.Write(1); bw.Write(groupNames.Length);
            foreach (string g in groupNames) WriteFStr(g);
            WriteFStr("None");
            bw.Write(0x21);

            return ms.ToArray();
        }

        byte[] lod2LowPoly = BuildSyntheticMeshDescription(2, ["T_Hemlock_Bark_Branch_Mat", "T_Hemlock_Atlas_Branch_Mat"]);
        byte[] lod3Billboard = BuildSyntheticMeshDescription(1, ["SM_Hemlock_Field_2a_Billboard_Mat"]);
        byte[] lod0HighPoly = BuildSyntheticMeshDescription(6, ["MI_Hemlock_Bark_002", "MI_Hemlock_Caps_002", "MI_Hemlock_Atlas_002"]);

        var selected = Parsers.UncookedUAssetReader.SelectHighestDetailMeshDescription(
            [lod2LowPoly, lod3Billboard, lod0HighPoly],
            "SM_Hemlock_Field_2a");
        Assert.NotNull(selected);
        Assert.Equal(6, selected!.Sections.Sum(s => s.Indices.Length / 3));
        Assert.Equal("MI_Hemlock_Bark_002", selected.Sections[0].MaterialName);
        Assert.Equal("MI_Hemlock_Caps_002", selected.Sections[1].MaterialName);
        Assert.Equal("MI_Hemlock_Atlas_002", selected.Sections[2].MaterialName);

        // 2. Even when StaticMaterials is absent and package imports are in ALPHABETICAL order
        //    [MI_Hemlock_Atlas, MI_Hemlock_Bark, MI_Hemlock_Caps], DCC section names must NEVER
        //    swap bark onto leaves or leaves onto bark via positional indexing!
        var emitted = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
        {
            "MI_Hemlock_Atlas", "MI_Hemlock_Bark", "MI_Hemlock_Caps"
        };
        string[] alphabeticalImports = ["MI_Hemlock_Atlas", "MI_Hemlock_Bark", "MI_Hemlock_Caps"];
        var emptySlots = Array.Empty<Parsers.UncookedUAssetReader.StaticMaterialSlot>();
        var emptyMap = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);

        Assert.Equal("MI_Hemlock_Bark",
            Parsers.UncookedUAssetReader.ResolveSectionMaterialName(
                "T_Hemlock_Bark_Branch_Mat", 0, emptySlots, emptyMap, alphabeticalImports, emitted.Contains));
        Assert.Equal("MI_Hemlock_Atlas",
            Parsers.UncookedUAssetReader.ResolveSectionMaterialName(
                "T_Hemlock_Atlas_Branch_Mat", 1, emptySlots, emptyMap, alphabeticalImports, emitted.Contains));
        Assert.Equal("MI_Hemlock_Atlas",
            Parsers.UncookedUAssetReader.ResolveSectionMaterialName(
                "T_Hemlock_Atlas_Leaf_Mat", 2, emptySlots, emptyMap, alphabeticalImports, emitted.Contains));
        Assert.Equal("MI_Hemlock_Caps",
            Parsers.UncookedUAssetReader.ResolveSectionMaterialName(
                "T_Caps_Branch_Mat", 1, emptySlots, emptyMap, alphabeticalImports, emitted.Contains));

        // 3. Authoritative StaticMaterials mapping resolves suffixed slot names to exact MaterialInterface
        var authoredSlots = new Parsers.UncookedUAssetReader.StaticMaterialSlot[]
        {
            new("MI_Hemlock_Bark_002", "MI_Hemlock_Bark_002", "MI_Hemlock_Bark"),
            new("MI_Hemlock_Caps_002", "MI_Hemlock_Caps_002", "MI_Hemlock_Caps"),
            new("MI_Hemlock_Atlas_002", "MI_Hemlock_Atlas_002", "MI_Hemlock_Atlas")
        };
        var slotMap = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
        {
            ["MI_Hemlock_Bark_002"] = "MI_Hemlock_Bark",
            ["MI_Hemlock_Caps_002"] = "MI_Hemlock_Caps",
            ["MI_Hemlock_Atlas_002"] = "MI_Hemlock_Atlas"
        };
        Assert.Equal("MI_Hemlock_Bark",
            Parsers.UncookedUAssetReader.ResolveSectionMaterialName(
                "MI_Hemlock_Bark_002", 0, authoredSlots, slotMap, alphabeticalImports, emitted.Contains));
        Assert.Equal("MI_Hemlock_Atlas",
            Parsers.UncookedUAssetReader.ResolveSectionMaterialName(
                "MI_Hemlock_Atlas_002", 2, authoredSlots, slotMap, alphabeticalImports, emitted.Contains));
    }

    [Fact]
    public void PomHeightMapExtraction_And_LandscapeGrassTypeScatter_EndToEnd()
    {
        string tmpDir = Path.Combine(Path.GetTempPath(), "lucia_ue_pom_lgt_" + Guid.NewGuid().ToString("N"));
        string ueDir = Path.Combine(tmpDir, "UE");
        string outDir = Path.Combine(tmpDir, "Out");
        Directory.CreateDirectory(ueDir);
        Directory.CreateDirectory(outDir);

        try
        {
            SyntheticUnrealFixtures.WriteUncookedPomAndLandscapeGrassProject(ueDir);

            var outLines = new List<string>();
            var errLines = new List<string>();
            int rc = UnrealConversionPipeline.Execute(
                ["--input", ueDir, "--project", outDir, "--ue-version", "UE5_3", "--json"],
                outLines.Add, errLines.Add, () => false);
            Assert.Equal(0, rc);
            Assert.Empty(errLines);

            string assetsDir = Path.Combine(outDir, "assets");

            // 1. Packed ORD texture with Blue-channel ramp generated a grayscale _Height.png; flat-B ORM did not
            string barkHeightPng = Path.Combine(assetsDir, "Textures_Unreal", "T_Bark_ORD_Height.png");
            Assert.True(File.Exists(barkHeightPng), "Expected extracted Blue-channel grayscale height PNG for T_Bark_ORD");
            Assert.False(File.Exists(Path.Combine(assetsDir, "Textures_Unreal", "T_Road_ORM_Height.png")));

            // 2. Rigid MI_Ground_Stone wires heightMap + reliefDepth (0.032); curved wind-swayed MI_Hemlock_Bark, flat-B MI_Road, and masked MI_Fern_Atlas do not
            using (var groundMat = JsonDocument.Parse(File.ReadAllText(Path.Combine(assetsDir, "Materials_Unreal", "MI_Ground_Stone.material"))))
            {
                var tex = groundMat.RootElement.GetProperty("textures");
                Assert.True(tex.TryGetProperty("heightMap", out var hmSlot), "MI_Ground_Stone must bind heightMap");
                Assert.Contains("T_Bark_ORD_Height.png", hmSlot.GetProperty("path").GetString());
                Assert.Equal(0.032f, groundMat.RootElement.GetProperty("properties").GetProperty("reliefDepth").GetSingle(), 3);
            }
            using (var barkMat = JsonDocument.Parse(File.ReadAllText(Path.Combine(assetsDir, "Materials_Unreal", "MI_Hemlock_Bark.material"))))
            {
                Assert.False(barkMat.RootElement.GetProperty("textures").TryGetProperty("heightMap", out _));
            }
            using (var twigMat = JsonDocument.Parse(File.ReadAllText(Path.Combine(assetsDir, "Materials_Unreal", "MI_Twig_01.material"))))
            {
                Assert.Equal("Opaque", twigMat.RootElement.GetProperty("alphaMode").GetString());
                Assert.False(twigMat.RootElement.GetProperty("textures").TryGetProperty("albedoMap", out _));
                Assert.False(twigMat.RootElement.GetProperty("textures").TryGetProperty("normalMap", out _));
                Assert.Equal("VertexModifiers/foliage_wind.glsl", twigMat.RootElement.GetProperty("vertexModifier").GetString());
            }
            using (var roadMat = JsonDocument.Parse(File.ReadAllText(Path.Combine(assetsDir, "Materials_Unreal", "MI_Road.material"))))
            {
                Assert.False(roadMat.RootElement.GetProperty("textures").TryGetProperty("heightMap", out _));
            }
            using (var fernMat = JsonDocument.Parse(File.ReadAllText(Path.Combine(assetsDir, "Materials_Unreal", "MI_Fern_Atlas.material"))))
            {
                Assert.False(fernMat.RootElement.GetProperty("textures").TryGetProperty("heightMap", out _));
            }

            // 3. LandscapeGrassType activated native TerrainGrass (with synchronized windDirection) AND scattered 3D SM_Fern + SM_Pebble_Rock
            string sceneText = File.ReadAllText(Path.Combine(assetsDir, "MeadowLevel_unreal.scene"));
            Assert.Contains("TerrainGrass.enabled = true", sceneText);
            Assert.Contains("TerrainGrass.bladesPerSquareMeter =", sceneText);
            Assert.Contains("TerrainGrass.windDirection =", sceneText);
            Assert.Contains("SM_Fern_lgt_", sceneText);
            Assert.Contains("SM_Pebble_Rock_lgt_rock_", sceneText);
        }
        finally
        {
            if (Directory.Exists(tmpDir))
                Directory.Delete(tmpDir, true);
        }
    }

    [Fact]
    public void GeometryCacheAndVatVertexAnimations_ConvertToMorphTargetsAndAnimCurves()
    {
        string ueDir = SyntheticUnrealFixtures.WriteSyntheticVertexAnimProject(Path.Combine(_tempDir, "VatSrc"));
        string outDir = Path.Combine(_tempDir, "VatOut");

        // 1. Inventory classifies geometry_cache assets cleanly
        var listLines = new List<string>();
        int listRc = UnrealConversionPipeline.Execute(["--list", ueDir], listLines.Add, _ => { }, () => false);
        Assert.Equal(0, listRc);
        using (var invDoc = JsonDocument.Parse(string.Join("\n", listLines)))
        {
            var counts = invDoc.RootElement.GetProperty("assetCounts");
            Assert.True(counts.GetProperty("geometry_cache").GetInt32() >= 2);
        }

        // 2. Full conversion succeeds without crashing on compressed codecs or missing VAT bounds
        var outLines = new List<string>();
        var errLines = new List<string>();
        int rc = UnrealConversionPipeline.Execute(
            ["--input", ueDir, "--project", outDir, "--json"],
            outLines.Add, errLines.Add, () => false);
        Assert.Equal(0, rc);
        Assert.Empty(errLines);

        string assetsDir = Path.Combine(outDir, "assets");
        using var summaryDoc = JsonDocument.Parse(outLines.Last());
        var diagnostics = summaryDoc.RootElement.GetProperty("diagnostics").EnumerateArray()
            .Select(d => (Kind: d.GetProperty("kind").GetString() ?? "", Detail: d.GetProperty("detail").GetString() ?? ""))
            .ToList();

        // 2a. Raw UGeometryCache -> unskinned .glb with 3 morph targets (Frame_001..Frame_003) + linear crossfade .anim
        string gcGlb = Path.Combine(assetsDir, "Models_Unreal", "GC_ClothWave.glb");
        string gcAnim = Path.Combine(assetsDir, "Animations_Unreal", "GC_ClothWave.anim");
        Assert.True(File.Exists(gcGlb), "Expected Models_Unreal/GC_ClothWave.glb");
        Assert.True(File.Exists(gcAnim), "Expected Animations_Unreal/GC_ClothWave.anim");

        var gcModel = ModelRoot.Load(gcGlb);
        var gcPrim = gcModel.LogicalMeshes[0].Primitives[0];
        Assert.Equal(3, gcPrim.MorphTargetsCount);
        string gcExtras = gcModel.LogicalMeshes[0].Extras.ToJsonString();
        Assert.Contains("Frame_001", gcExtras);
        Assert.Contains("Frame_002", gcExtras);
        Assert.Contains("Frame_003", gcExtras);

        // Verify Frame_002 delta at vertex (100,100,0) -> (100,100,50) UE cm => (0, +0.5, 0) m glTF
        var frame2Deltas = gcPrim.GetMorphTargetAccessors(1)["POSITION"].AsVector3Array();
        Assert.Contains(frame2Deltas, d => MathF.Abs(d.Y - 0.5f) < 1e-4f);

        using (var animDoc = JsonDocument.Parse(File.ReadAllText(gcAnim)))
        {
            var channels = animDoc.RootElement.GetProperty("channels");
            Assert.Equal(3, channels.GetArrayLength());
            Assert.Equal("MorphWeight", channels[0].GetProperty("path").GetString());
            Assert.Equal("Frame_001", channels[0].GetProperty("targetName").GetString());
            var keys = channels[0].GetProperty("keys");
            Assert.Equal(4, keys.GetArrayLength());
            Assert.Equal(0.0f, keys[0].GetProperty("translation")[0].GetSingle(), 4);
            Assert.Equal(1.0f, keys[1].GetProperty("translation")[0].GetSingle(), 4);
            Assert.Equal(0.0f, keys[2].GetProperty("translation")[0].GetSingle(), 4);
        }

        // 2b. Compressed GeometryCacheCodecV1 emits diagnostic and does not block sibling assets
        Assert.Contains(diagnostics, d =>
            d.Kind == "unsupported_vertex_anim_codec" && d.Detail.Contains("GeometryCacheCodecV1"));
        Assert.True(File.Exists(Path.Combine(assetsDir, "Models_Unreal", "SM_Crate.glb")));

        // 2c. 8-bit PNG VAT material + StaticMesh -> morph targets + _VAT.anim
        string vatGlb = Path.Combine(assetsDir, "Models_Unreal", "SM_VatFlag.glb");
        string vatAnim = Path.Combine(assetsDir, "Animations_Unreal", "SM_VatFlag_VAT.anim");
        Assert.True(File.Exists(vatGlb), "Expected Models_Unreal/SM_VatFlag.glb");
        Assert.True(File.Exists(vatAnim), "Expected Animations_Unreal/SM_VatFlag_VAT.anim");
        var vatModel = ModelRoot.Load(vatGlb);
        Assert.Equal(3, vatModel.LogicalMeshes[0].Primitives[0].MorphTargetsCount);
        var vatFrame2 = vatModel.LogicalMeshes[0].Primitives[0].GetMorphTargetAccessors(1)["POSITION"].AsVector3Array();
        Assert.Contains(vatFrame2, d => MathF.Abs(d.Y - 0.5f) < 0.01f); // 8-bit quantized +50 cm -> +0.5 m
        Assert.Contains("\"path\": \"MorphWeight\"", File.ReadAllText(vatAnim));

        // 2d. Signed Float32 VAT preserves exact negative deltas without BoundsMin/BoundsMax
        string floatGlb = Path.Combine(assetsDir, "Models_Unreal", "SM_VatFloat.glb");
        Assert.True(File.Exists(floatGlb), "Expected Models_Unreal/SM_VatFloat.glb");
        var floatModel = ModelRoot.Load(floatGlb);
        Assert.Equal(3, floatModel.LogicalMeshes[0].Primitives[0].MorphTargetsCount);
        var floatFrame2 = floatModel.LogicalMeshes[0].Primitives[0].GetMorphTargetAccessors(1)["POSITION"].AsVector3Array();
        // UE delta (0, -25, 40) cm -> glTF delta (+0.25, +0.40, 0) m; frame 3 has UE dz=-12 cm -> glTF -0.12 m
        Assert.Contains(floatFrame2, d => MathF.Abs(d.X - 0.25f) < 1e-4f && MathF.Abs(d.Y - 0.40f) < 1e-4f);
        var floatFrame3 = floatModel.LogicalMeshes[0].Primitives[0].GetMorphTargetAccessors(2)["POSITION"].AsVector3Array();
        Assert.Contains(floatFrame3, d => MathF.Abs(d.Y - (-0.12f)) < 1e-4f);

        // 2e. 8-bit PNG VAT without BoundsMin/BoundsMax emits vat_bounds_missing diagnostic cleanly
        Assert.Contains(diagnostics, d => d.Kind == "vat_bounds_missing");
        Assert.True(File.Exists(Path.Combine(assetsDir, "Models_Unreal", "SM_VatNoBounds.glb")));
    }

    [Fact]
    public void VertexAnimOver64Frames_SubsamplesToMaxMorphTargetsWithDiagnostic()
    {
        var basePos = new[] { Vector3.Zero, Vector3.UnitX, Vector3.UnitZ };
        var baseNrm = new[] { Vector3.UnitY, Vector3.UnitY, Vector3.UnitY };
        var uvs = new[] { Vector2.Zero, Vector2.UnitX, Vector2.UnitY };
        var sections = new[] { new Emitters.MeshSectionData("Mat", [0, 1, 2]) };

        var frames = new VertexAnimFrameData[80];
        for (int f = 0; f < frames.Length; f++)
        {
            float dy = f * 0.01f;
            frames[f] = new VertexAnimFrameData(
                f / 30f,
                [new Vector3(0, dy, 0), new Vector3(1, dy, 0), new Vector3(0, dy, 1)],
                baseNrm);
        }

        var data = new VertexAnimGeometryData("LongWave", basePos, baseNrm, uvs, sections, 30f, frames, Looping: false);
        var diags = new List<(string Asset, string Kind, string Detail)>();
        var res = VertexAnimParser.BuildMorphTargetsAndAnimClip(data, "Models_Unreal/LongWave.glb", diags);

        Assert.NotNull(res);
        Assert.True(res!.MorphTargets.Length <= VertexAnimParser.MaxMorphTargets);
        Assert.Equal(63, res.MorphTargets.Length); // Frame 0 equals base rest pose; 63 displaced frames retained
        Assert.Equal(res.MorphTargets.Length, res.AnimClip.Channels.Length);
        Assert.Contains(diags, d => d.Kind == "vertex_anim_frames_subsampled");
        Assert.Equal(79f / 30f, res.AnimClip.Duration, 3);
    }
}
