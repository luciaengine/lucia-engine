using System.Globalization;
using System.Numerics;
using System.Text;

namespace GameEngine.UnrealConverter.Emitters;

public sealed class LuciaSceneEntity
{
    public string Id { get; set; } = "";
    public string Name { get; set; } = "";
    public string? ParentId { get; set; }
    public Vector3 Position { get; set; } = Vector3.Zero;
    public Quaternion Rotation { get; set; } = Quaternion.Identity;
    public Vector3 Scale { get; set; } = Vector3.One;

    // Optional MeshRenderer
    public string? MeshAssetPath { get; set; }
    public int? MeshId { get; set; }
    public string? MeshPrimitive { get; set; }
    public string? MaterialAssetPath { get; set; }
    public bool CastShadows { get; set; } = true;

    // Optional Light (0=Directional, 1=Point, 2=Spot)
    public int? LightType { get; set; }
    public Vector3 LightColor { get; set; } = Vector3.One;
    public float LightIntensity { get; set; } = 1.0f;
    public float LightRange { get; set; } = 10.0f;
    public float LightOuterConeDeg { get; set; } = 44.0f;
    public int LightCascadeCount { get; set; } = 4;
    public float LightShadowAngularDiameter { get; set; } = 1.2f;

    // Optional Camera
    public bool HasCamera { get; set; }
    public float CameraFovY { get; set; } = 60.0f;
    public float CameraNearZ { get; set; } = 0.05f;
    public float CameraFarZ { get; set; } = 1000.0f;

    // Optional SkyEnvironment (Mode 0 = Physical Atmosphere, Mode 1 = Gradient)
    public bool HasSkyEnvironment { get; set; }
    public int SkyMode { get; set; } = 0;
    public float SkyIblIntensity { get; set; } = 1.0f;
    public float SkyGroundHazeStrength { get; set; } = 0.35f;
    public float SkySunSize { get; set; } = 1.5f;
    public Vector3 SkySunTint { get; set; } = Vector3.One;
    public Vector3? SkySunDirOverride { get; set; }
    public string? SkySunLightEntityId { get; set; }

    // Optional VolumetricClouds (converted from UE VolumetricCloudComponent; requires PostProcessVolume)
    public bool HasVolumetricClouds { get; set; }
    public float CloudAltitude { get; set; } = 950.0f;
    public float CloudThickness { get; set; } = 1300.0f;
    public float CloudDensityMultiplier { get; set; } = 1.0f;
    public float CloudDensityOffset { get; set; } = -5.0f;

    // Optional HeightFogEffect (converted from UE ExponentialHeightFogComponent; requires PostProcessVolume)
    public bool HasHeightFog { get; set; }
    public float FogDensity { get; set; } = 0.005f;
    public float FogMaxOpacity { get; set; } = 0.45f;
    public float FogBaseHeight { get; set; } = 0.0f;
    public float FogTransitionLength { get; set; } = 80.0f;
    public float FogMinDistance { get; set; } = 25.0f;
    public float FogPhase { get; set; } = 0.55f;
    public Vector3 FogLowColor { get; set; } = new(0.55f, 0.66f, 0.78f);
    public Vector3 FogHighColor { get; set; } = new(0.70f, 0.80f, 0.90f);

    // Optional VolumetricFogEffect (froxel volumetric fog from UE bEnableVolumetricFog + light shafts)
    public bool HasVolumetricFog { get; set; }
    public float VolFogDensity { get; set; } = 0.018f;
    public float VolFogMaxDistance { get; set; } = 280.0f;
    public float VolFogBaseHeight { get; set; } = 0.0f;
    public float VolFogHeightFalloff { get; set; } = 32.0f;
    public float VolFogSkyFade { get; set; } = 0.6f;
    public float VolFogAnisotropy { get; set; } = 0.62f;
    public float VolFogSunIntensityScale { get; set; } = 1.2f;
    public Vector3 VolFogAlbedo { get; set; } = new(0.76f, 0.82f, 0.88f);
    public Vector3 VolFogSunScatteringTint { get; set; } = new(1.0f, 0.86f, 0.68f);
    public Vector3 VolFogAmbientScatteringTint { get; set; } = new(0.36f, 0.46f, 0.58f);
    public bool VolFogGlowEnabled { get; set; }
    public float VolFogGlowIntensity { get; set; } = 0.35f;

    // Optional directional light volumetric hints (linked to VolumetricFogEffect in scene post-pass)
    public float LightVolumetricScattering { get; set; } = 1.0f;
    public bool LightShaftBloom { get; set; }

    // Optional SurfaceBlendEffect (smooth rock/cliff/prop-to-terrain seam blending; requires PostProcessVolume)
    public bool HasSurfaceBlend { get; set; }
    public float SurfaceBlendStrength { get; set; } = 1.0f;
    public float SurfaceBlendMediumRadius { get; set; } = 0.60f;
    public float SurfaceBlendMediumSoftness { get; set; } = 0.85f;
    public float SurfaceBlendLargeRadius { get; set; } = 0.95f;
    public float SurfaceBlendLargeSoftness { get; set; } = 0.90f;
    public float SurfaceBlendNoiseAmplitude { get; set; } = 0.42f;
    public float SurfaceBlendNoiseScale { get; set; } = 2.6f;
    public int SurfaceBlendQuality { get; set; } = 2;

    // Optional WindVolume (drives VertexModifiers/foliage_wind.glsl for imported vegetation)
    public bool HasWindVolume { get; set; }
    public bool WindIsGlobal { get; set; } = true;
    public Vector3 WindDirection { get; set; } = new(0.7071f, 0.0f, 0.7071f);
    public float WindSpeed { get; set; } = 2.2f;
    public float WindTurbulence { get; set; } = 0.35f;
    public float WindGustFrequency { get; set; } = 0.45f;
    public float WindGustScale { get; set; } = 55.0f;
    public float WindRainAmount { get; set; } = 0.0f;

    // Optional unbaked Spline + SplinePlacement / SplineExtrude
    public List<Vector3>? SplinePoints { get; set; }
    public bool SplineClosed { get; set; }
    public List<string>? SplinePlacementMeshes { get; set; }
    public float SplinePlacementSpacing { get; set; } = 2.0f;
    public bool HasSplineExtrude { get; set; }
    public float SplineExtrudeWidth { get; set; } = 2.0f;

    // Optional unbaked Terrain (HeightmapAsset + optional TerrainMaterialLibrary + 4-layer albedos/tiling)
    public string? TerrainHeightmapPath { get; set; }
    public string? TerrainMaterialLibraryPath { get; set; }
    public float TerrainMaterialTiling { get; set; } = 4.0f;
    public string? TerrainLayerAlbedo0 { get; set; }
    public float TerrainLayerTiling0 { get; set; } = 1.0f;
    public string?[] TerrainLayerAlbedos { get; } = new string?[4];
    public float[] TerrainLayerTilings { get; } = [1.0f, 1.0f, 1.0f, 1.0f];
    public bool[] TerrainLayerHex { get; } = [true, true, true, true];
    public float TerrainSizeX { get; set; } = 256.0f;
    public float TerrainSizeZ { get; set; } = 256.0f;
    public float TerrainHeightScale { get; set; } = 64.0f;
    public float TerrainSamplesPerMeter { get; set; } = 1.0f;

    // Optional native GPU TerrainGrass (derived from Unreal ULandscapeGrassType assets)
    public bool HasTerrainGrass { get; set; }
    public float TerrainGrassBladesPerSqm { get; set; } = 42.0f;
    public float TerrainGrassBladeHeight { get; set; } = 0.24f;
    public float TerrainGrassBladeWidth { get; set; } = 0.022f;
    public float TerrainGrassRange { get; set; } = 85.0f;
    public float TerrainGrassWindDirectionRad { get; set; } = 0.785398f;
    public float TerrainGrassWindStrength { get; set; } = 1.2f;
    public float TerrainGrassWindGustSpeed { get; set; } = 0.45f;
    public float TerrainGrassWindGustScale { get; set; } = 55.0f;

    // Optional unbaked ProceduralGraphRef (PCG / Geometry Script / Construction Script)
    public string? ProceduralGraphPath { get; set; }
    public uint ProceduralSeed { get; set; } = 1337u;
    public Vector3 ProceduralBoundsExtent { get; set; } = new(10f, 10f, 10f);

    // Optional native ParticleEmitter3D + ParticleRenderer (converted from Niagara VFX)
    public string? ParticleStackPath { get; set; }
    public ParticleRendererHints? ParticleHints { get; set; }

    // Optional native Animator referencing a Lucia Timeline (converted from LevelSequence)
    public string? TimelineAssetPath { get; set; }

    // Optional native AudioEmitter (converted from USoundWave / MetaSounds)
    public string? AudioClipPath { get; set; }
    public float AudioVolume { get; set; } = 1.0f;
    public float AudioPitch { get; set; } = 1.0f;
    public bool AudioLoop { get; set; }
    public bool AudioSpatialized { get; set; } = true;
    public float AudioMinDistance { get; set; } = 1.0f;
    public float AudioMaxDistance { get; set; } = 50.0f;
}

public sealed class LuciaSceneDocument
{
    public string SceneName { get; set; } = "UnrealScene";
    public List<LuciaSceneEntity> Entities { get; } = [];
    public List<(string Kind, string Detail)> Dropped { get; } = [];
}

/// <summary>
/// Writes canonical Lucia .scene text files preserving live unbaked Spline, SplinePlacement,
/// Terrain, and ProceduralGraph entities alongside MeshRenderer, Light, Camera, and SkyEnvironment.
/// </summary>
public static class LuciaSceneEmitter
{
    public static string Serialize(LuciaSceneDocument scene)
    {
        var sb = new StringBuilder();
        sb.AppendLine($"[scene name=\"{Escape(scene.SceneName)}\" version=1]");
        sb.AppendLine("; Converted from Unreal Engine by UnrealConverter (unbaked procedural mode).");
        sb.AppendLine();

        int order = 10;
        foreach (var e in scene.Entities)
        {
            sb.AppendLine($"[entity id=\"{Escape(e.Id)}\"]");
            sb.AppendLine($"HierarchyOrder.order = {order}");
            order += 10;
            sb.AppendLine($"Name.value = \"{Escape(e.Name)}\"");
            if (!string.IsNullOrEmpty(e.ParentId))
                sb.AppendLine($"Parent.entity = \"{Escape(e.ParentId)}\"");

            sb.AppendLine($"Transform.position = {FmtVec3(e.Position)}");
            sb.AppendLine($"Transform.rotation = {FmtQuat(e.Rotation)}");
            sb.AppendLine($"Transform.scale = {FmtVec3(e.Scale)}");

            if (!string.IsNullOrEmpty(e.MeshAssetPath) || !string.IsNullOrEmpty(e.MeshPrimitive))
            {
                if (!string.IsNullOrEmpty(e.MeshPrimitive))
                    sb.AppendLine($"MeshRenderer.meshPrimitive = {Escape(e.MeshPrimitive)}");
                else
                {
                    sb.AppendLine($"MeshRenderer.meshAsset = [path=\"{Escape(e.MeshAssetPath!)}\"]");
                    if (e.MeshId.HasValue && e.MeshId.Value > 0)
                        sb.AppendLine($"MeshRenderer.meshId = {e.MeshId.Value}");
                }
                if (!string.IsNullOrEmpty(e.MaterialAssetPath))
                    sb.AppendLine($"MeshRenderer.material = [path=\"{Escape(e.MaterialAssetPath)}\"]");
                sb.AppendLine("MeshRenderer.enabled = true");
                sb.AppendLine("MeshRenderer.renderLayers = [0]");
                sb.AppendLine($"MeshRenderer.shadowCasting = {(e.CastShadows ? "On" : "Off")}");
                sb.AppendLine("MeshRenderer.receiveShadows = true");
            }

            if (e.LightType.HasValue)
            {
                sb.AppendLine("Light.enabled = true");
                sb.AppendLine($"Light.type = {e.LightType.Value}");
                sb.AppendLine($"Light.color = {FmtVec3(e.LightColor)}");
                sb.AppendLine($"Light.intensity = {Fmt(e.LightIntensity)}");
                if (e.LightType.Value == 0)
                {
                    sb.AppendLine("Light.intensityUnit = Lux");
                    sb.AppendLine($"Light.cascadeCount = {System.Math.Clamp(e.LightCascadeCount, 1, 4)}");
                    sb.AppendLine($"Light.shadowAngularDiameter = {Fmt(e.LightShadowAngularDiameter)}");
                }
                else
                    sb.AppendLine($"Light.range = {Fmt(e.LightRange)}");
                if (e.LightType.Value == 2)
                    sb.AppendLine($"Light.outerSpotAngle = {Fmt(e.LightOuterConeDeg)}");
                sb.AppendLine("Light.castsLight = true");
                sb.AppendLine($"Light.castsShadows = {(e.CastShadows ? "true" : "false")}");
            }

            if (e.HasCamera)
            {
                sb.AppendLine("Camera.enabled = true");
                sb.AppendLine("Camera.perspective = true");
                sb.AppendLine($"Camera.fovY = {Fmt(e.CameraFovY)}");
                sb.AppendLine($"Camera.nearZ = {Fmt(e.CameraNearZ)}");
                sb.AppendLine($"Camera.farZ = {Fmt(e.CameraFarZ)}");
            }

            if (e.HasSkyEnvironment)
            {
                sb.AppendLine("SkyEnvironment.Enabled = true");
                sb.AppendLine($"SkyEnvironment.Mode = {e.SkyMode}");
                if (e.SkyMode == 1)
                {
                    sb.AppendLine("SkyEnvironment.GradientSkyTopColor = (0.16, 0.30, 0.52)");
                    sb.AppendLine("SkyEnvironment.GradientSkyHorizonColor = (0.50, 0.62, 0.72)");
                    sb.AppendLine("SkyEnvironment.GradientSkyBottomColor = (0.12, 0.15, 0.14)");
                    sb.AppendLine("SkyEnvironment.GradientSkyIntensity = 32000");
                }
                else
                {
                    sb.AppendLine($"SkyEnvironment.GroundHazeStrength = {Fmt(e.SkyGroundHazeStrength)}");
                    sb.AppendLine($"SkyEnvironment.SunSize = {Fmt(e.SkySunSize)}");
                    sb.AppendLine($"SkyEnvironment.SunTint = {FmtVec3(e.SkySunTint)}");
                    if (e.SkySunDirOverride.HasValue)
                        sb.AppendLine($"SkyEnvironment.SunDirOverride = {FmtVec3(e.SkySunDirOverride.Value)}");
                }
                sb.AppendLine("SkyEnvironment.AnimateTimeOfDay = false");
                sb.AppendLine("SkyEnvironment.AutoSunMoon = false");
                sb.AppendLine("SkyEnvironment.TimeOfDayDrivesSunLight = false");
                if (!string.IsNullOrEmpty(e.SkySunLightEntityId))
                    sb.AppendLine($"SkyEnvironment.SunLight = \"{Escape(e.SkySunLightEntityId)}\"");
                sb.AppendLine($"SkyEnvironment.IblIntensity = {Fmt(e.SkyIblIntensity)}");
                sb.AppendLine("SkyEnvironment.ShowSun = true");
            }

            if (e.HasVolumetricClouds || e.HasHeightFog || e.HasVolumetricFog || e.HasSurfaceBlend)
            {
                // Lucia post-process effects (VolumetricClouds, HeightFogEffect, VolumetricFogEffect,
                // SurfaceBlendEffect) require a PostProcessVolume on the same entity to be resolved.
                sb.AppendLine("PostProcessVolume.isGlobal = true");
                sb.AppendLine("PostProcessVolume.weight = 1");
                sb.AppendLine("PostProcessVolume.priority = 0");
                sb.AppendLine("PostProcessVolume.shape = 0");
                sb.AppendLine("PostProcessVolume.blendDistance = 0");
            }

            if (e.HasVolumetricClouds)
            {
                sb.AppendLine("VolumetricClouds.enabled = true");
                sb.AppendLine("VolumetricClouds.preset = 1");
                sb.AppendLine("VolumetricClouds.radius = 12000");
                sb.AppendLine($"VolumetricClouds.altitude = {Fmt(e.CloudAltitude)}");
                sb.AppendLine($"VolumetricClouds.thickness = {Fmt(e.CloudThickness)}");
                sb.AppendLine($"VolumetricClouds.densityMultiplier = {Fmt(e.CloudDensityMultiplier)}");
                sb.AppendLine($"VolumetricClouds.densityOffset = {Fmt(e.CloudDensityOffset)}");
            }

            if (e.HasHeightFog)
            {
                sb.AppendLine("HeightFogEffect.enabled = true");
                sb.AppendLine("HeightFogEffect.intensity = 1");
                sb.AppendLine($"HeightFogEffect.density = {Fmt(e.FogDensity)}");
                sb.AppendLine($"HeightFogEffect.maxOpacity = {Fmt(e.FogMaxOpacity)}");
                sb.AppendLine("HeightFogEffect.heightFogEnabled = true");
                sb.AppendLine($"HeightFogEffect.baseHeight = {Fmt(e.FogBaseHeight)}");
                sb.AppendLine($"HeightFogEffect.transitionLength = {Fmt(e.FogTransitionLength)}");
                sb.AppendLine("HeightFogEffect.distanceFogEnabled = true");
                sb.AppendLine($"HeightFogEffect.minDistance = {Fmt(e.FogMinDistance)}");
                sb.AppendLine("HeightFogEffect.trackDirectionalLight = true");
                sb.AppendLine($"HeightFogEffect.gradientLowColor = {FmtVec3(e.FogLowColor)}");
                sb.AppendLine($"HeightFogEffect.gradientHighColor = {FmtVec3(e.FogHighColor)}");
                sb.AppendLine($"HeightFogEffect.phase = {Fmt(e.FogPhase)}");
            }

            if (e.HasVolumetricFog)
            {
                sb.AppendLine("VolumetricFogEffect.enabled = true");
                sb.AppendLine("VolumetricFogEffect.intensity = 1");
                sb.AppendLine($"VolumetricFogEffect.maxDistance = {Fmt(e.VolFogMaxDistance)}");
                sb.AppendLine("VolumetricFogEffect.xyCellSizePixels = 8");
                sb.AppendLine("VolumetricFogEffect.zSliceCount = 128");
                sb.AppendLine("VolumetricFogEffect.depthDistribution = 1.6");
                sb.AppendLine($"VolumetricFogEffect.density = {Fmt(e.VolFogDensity)}");
                sb.AppendLine($"VolumetricFogEffect.baseHeight = {Fmt(e.VolFogBaseHeight)}");
                sb.AppendLine($"VolumetricFogEffect.heightFalloff = {Fmt(e.VolFogHeightFalloff)}");
                sb.AppendLine($"VolumetricFogEffect.skyFade = {Fmt(e.VolFogSkyFade)}");
                sb.AppendLine($"VolumetricFogEffect.albedo = {FmtVec3(e.VolFogAlbedo)}");
                sb.AppendLine($"VolumetricFogEffect.anisotropy = {Fmt(e.VolFogAnisotropy)}");
                sb.AppendLine("VolumetricFogEffect.trackDirectionalLight = true");
                sb.AppendLine($"VolumetricFogEffect.sunIntensityScale = {Fmt(e.VolFogSunIntensityScale)}");
                sb.AppendLine($"VolumetricFogEffect.sunScatteringTint = {FmtVec3(e.VolFogSunScatteringTint)}");
                sb.AppendLine($"VolumetricFogEffect.ambientScatteringTint = {FmtVec3(e.VolFogAmbientScatteringTint)}");
                sb.AppendLine("VolumetricFogEffect.noiseEnabled = true");
                sb.AppendLine("VolumetricFogEffect.noiseScale = 65");
                sb.AppendLine("VolumetricFogEffect.noiseStrength = 0.25");
                sb.AppendLine("VolumetricFogEffect.noiseVelocity = (0.35, 0.05, 0.25)");
                sb.AppendLine("VolumetricFogEffect.temporalEnabled = true");
                sb.AppendLine($"VolumetricFogEffect.fogGlowEnabled = {(e.VolFogGlowEnabled ? "true" : "false")}");
                if (e.VolFogGlowEnabled)
                    sb.AppendLine($"VolumetricFogEffect.fogGlowIntensity = {Fmt(e.VolFogGlowIntensity)}");
            }

            if (e.HasSurfaceBlend)
            {
                sb.AppendLine("SurfaceBlendEffect.Enabled = true");
                sb.AppendLine($"SurfaceBlendEffect.BlendStrength = {Fmt(e.SurfaceBlendStrength)}");
                sb.AppendLine("SurfaceBlendEffect.AutoBlendPlacedAssetsOnTerrain = true");
                sb.AppendLine("SurfaceBlendEffect.AutoBlendTerrain = true");
                sb.AppendLine("SurfaceBlendEffect.AutoBlendTreesAndFoliage = true");
                sb.AppendLine("SurfaceBlendEffect.AutoBlendRocksAndStaticProps = true");
                sb.AppendLine("SurfaceBlendEffect.AutoTerrainPreset = 3");
                sb.AppendLine("SurfaceBlendEffect.AutoLargeAssetPreset = 3");
                sb.AppendLine("SurfaceBlendEffect.AutoSmallPropPreset = 2");
                sb.AppendLine("SurfaceBlendEffect.SmallRadiusMeters = 0.25");
                sb.AppendLine($"SurfaceBlendEffect.MediumRadiusMeters = {Fmt(e.SurfaceBlendMediumRadius)}");
                sb.AppendLine($"SurfaceBlendEffect.LargeRadiusMeters = {Fmt(e.SurfaceBlendLargeRadius)}");
                sb.AppendLine("SurfaceBlendEffect.ExtraLargeRadiusMeters = 1.4");
                sb.AppendLine("SurfaceBlendEffect.SmallSoftness = 0.78");
                sb.AppendLine($"SurfaceBlendEffect.MediumSoftness = {Fmt(e.SurfaceBlendMediumSoftness)}");
                sb.AppendLine($"SurfaceBlendEffect.LargeSoftness = {Fmt(e.SurfaceBlendLargeSoftness)}");
                sb.AppendLine("SurfaceBlendEffect.ExtraLargeSoftness = 0.92");
                sb.AppendLine($"SurfaceBlendEffect.NoiseAmplitude = {Fmt(e.SurfaceBlendNoiseAmplitude)}");
                sb.AppendLine($"SurfaceBlendEffect.NoiseScale = {Fmt(e.SurfaceBlendNoiseScale)}");
                sb.AppendLine("SurfaceBlendEffect.UseWorldSpaceNoise = true");
                sb.AppendLine("SurfaceBlendEffect.DitheredBlend = false");
                sb.AppendLine($"SurfaceBlendEffect.Quality = {e.SurfaceBlendQuality}");
            }

            if (e.HasWindVolume)
            {
                sb.AppendLine($"WindVolume.isGlobal = {(e.WindIsGlobal ? "true" : "false")}");
                sb.AppendLine("WindVolume.shape = 0");
                sb.AppendLine("WindVolume.blendMode = 1");
                sb.AppendLine("WindVolume.blendDistance = 2");
                sb.AppendLine("WindVolume.weight = 1");
                sb.AppendLine("WindVolume.priority = 0");
                sb.AppendLine("WindVolume.layerMask = 4294967295");
                sb.AppendLine($"WindVolume.direction = {FmtVec3(e.WindDirection)}");
                sb.AppendLine($"WindVolume.speed = {Fmt(e.WindSpeed)}");
                sb.AppendLine($"WindVolume.rainAmount = {Fmt(e.WindRainAmount)}");
                sb.AppendLine($"WindVolume.turbulence = {Fmt(e.WindTurbulence)}");
                sb.AppendLine($"WindVolume.gustFrequency = {Fmt(e.WindGustFrequency)}");
                sb.AppendLine($"WindVolume.gustScale = {Fmt(e.WindGustScale)}");
            }

            if (e.SplinePoints is { Count: >= 2 })
            {
                sb.AppendLine("Spline.enabled = true");
                sb.AppendLine("Spline.type = 0");
                sb.AppendLine($"Spline.closed = {(e.SplineClosed ? "true" : "false")}");
                sb.AppendLine($"Spline.pointCount = {e.SplinePoints.Count}");
                for (int i = 0; i < e.SplinePoints.Count; i++)
                    sb.AppendLine($"Spline.point{i}.position = {FmtVec3(e.SplinePoints[i])}");

                if (e.SplinePlacementMeshes is { Count: > 0 })
                {
                    int cap = System.Math.Min(6, e.SplinePlacementMeshes.Count);
                    for (int i = 0; i < cap; i++)
                        sb.AppendLine($"SplinePlacement.StraightPool{i} = [path=\"{Escape(e.SplinePlacementMeshes[i])}\"]");
                    sb.AppendLine($"SplinePlacement.Spacing = {Fmt(e.SplinePlacementSpacing)}");
                    sb.AppendLine("SplinePlacement.ConformMode = 0");
                }
                else if (e.HasSplineExtrude)
                {
                    sb.AppendLine($"SplineExtrude.Width = {Fmt(e.SplineExtrudeWidth)}");
                    sb.AppendLine("SplineExtrude.ConformMode = 0");
                }
            }

            if (!string.IsNullOrEmpty(e.TerrainHeightmapPath))
            {
                sb.AppendLine("Terrain.enabled = true");
                sb.AppendLine("Terrain.baseSource = 1");
                sb.AppendLine($"Terrain.terrainAsset = [path=\"{Escape(e.TerrainHeightmapPath)}\"]");
                sb.AppendLine($"Terrain.materialTiling = {Fmt(e.TerrainMaterialTiling > 0.05f ? e.TerrainMaterialTiling : 4.0f)}");
                if (!string.IsNullOrEmpty(e.TerrainMaterialLibraryPath))
                    sb.AppendLine($"Terrain.materialLibrary = [path=\"{Escape(e.TerrainMaterialLibraryPath)}\"]");

                // Emit per-layer albedo, tiling multiplier, and hex tiling for slots 0..3.
                string? slot0 = !string.IsNullOrEmpty(e.TerrainLayerAlbedos[0]) ? e.TerrainLayerAlbedos[0] : e.TerrainLayerAlbedo0;
                float tile0 = !string.IsNullOrEmpty(e.TerrainLayerAlbedos[0]) ? e.TerrainLayerTilings[0] : e.TerrainLayerTiling0;
                if (!string.IsNullOrEmpty(slot0))
                {
                    sb.AppendLine($"Terrain.layerAlbedo0 = [path=\"{Escape(slot0)}\"]");
                    sb.AppendLine($"Terrain.layerTiling0 = {Fmt(tile0 > 0.001f ? tile0 : 1.0f)}");
                    if (e.TerrainLayerHex[0])
                        sb.AppendLine("Terrain.layerHex0 = true");
                }
                for (int li = 1; li < 4; li++)
                {
                    if (!string.IsNullOrEmpty(e.TerrainLayerAlbedos[li]))
                    {
                        sb.AppendLine($"Terrain.layerAlbedo{li} = [path=\"{Escape(e.TerrainLayerAlbedos[li]!)}\"]");
                        sb.AppendLine($"Terrain.layerTiling{li} = {Fmt(e.TerrainLayerTilings[li] > 0.001f ? e.TerrainLayerTilings[li] : 1.0f)}");
                        if (e.TerrainLayerHex[li])
                            sb.AppendLine($"Terrain.layerHex{li} = true");
                    }
                }
                sb.AppendLine($"Terrain.sizeX = {Fmt(e.TerrainSizeX)}");
                sb.AppendLine($"Terrain.sizeZ = {Fmt(e.TerrainSizeZ)}");
                sb.AppendLine($"Terrain.heightScale = {Fmt(e.TerrainHeightScale)}");
                sb.AppendLine($"Terrain.samplesPerMeter = {Fmt(e.TerrainSamplesPerMeter)}");
                sb.AppendLine("Terrain.renderLayers = [0]");
                sb.AppendLine("Terrain.castShadows = true");
                sb.AppendLine("Terrain.receiveShadows = true");

                if (e.HasTerrainGrass)
                {
                    sb.AppendLine("TerrainGrass.enabled = true");
                    sb.AppendLine("TerrainGrass.preset = Custom");
                    sb.AppendLine($"TerrainGrass.bladesPerSquareMeter = {Fmt(e.TerrainGrassBladesPerSqm)}");
                    sb.AppendLine("TerrainGrass.maskThreshold = 0.05");
                    sb.AppendLine($"TerrainGrass.bladeHeight = {Fmt(e.TerrainGrassBladeHeight)}");
                    sb.AppendLine($"TerrainGrass.bladeWidth = {Fmt(e.TerrainGrassBladeWidth)}");
                    sb.AppendLine("TerrainGrass.bladeSegments = 3");
                    sb.AppendLine($"TerrainGrass.range = {Fmt(e.TerrainGrassRange)}");
                    sb.AppendLine("TerrainGrass.densityFalloff = 1.4");
                    sb.AppendLine($"TerrainGrass.windDirection = {Fmt(e.TerrainGrassWindDirectionRad)}");
                    sb.AppendLine($"TerrainGrass.windGustSpeed = {Fmt(e.TerrainGrassWindGustSpeed)}");
                    sb.AppendLine($"TerrainGrass.windGustScale = {Fmt(e.TerrainGrassWindGustScale)}");
                    sb.AppendLine($"TerrainGrass.windStrength = {Fmt(e.TerrainGrassWindStrength)}");
                    sb.AppendLine("TerrainGrass.windFlutterAmount = 0.3");
                    sb.AppendLine("TerrainGrass.useSplatRootColor = true");
                    sb.AppendLine("TerrainGrass.rootColor = 4281223716");
                    sb.AppendLine("TerrainGrass.groundingStrength = 1");
                    sb.AppendLine("TerrainGrass.groundTintHeight = 0.22");
                    sb.AppendLine("TerrainGrass.rootFadeEnd = 0.14");
                    sb.AppendLine("TerrainGrass.canopyShade = 0.58");
                    sb.AppendLine("TerrainGrass.translucency = 0.45");
                    sb.AppendLine("TerrainGrass.brightness = 0.85");
                    sb.AppendLine("TerrainGrass.groundDarkening = 0.06");
                    sb.AppendLine("TerrainGrass.tipColor = 4286418006");
                }
            }

            if (!string.IsNullOrEmpty(e.ProceduralGraphPath))
            {
                sb.AppendLine($"ProceduralGraph.graph = [path=\"{Escape(e.ProceduralGraphPath)}\"]");
                sb.AppendLine($"ProceduralGraph.seed = {e.ProceduralSeed}");
                sb.AppendLine($"ProceduralGraph.boundsExtent = {FmtVec3(e.ProceduralBoundsExtent)}");
                sb.AppendLine("ProceduralGraph.autoRebuild = true");
            }

            if (!string.IsNullOrEmpty(e.ParticleStackPath))
            {
                var hints = e.ParticleHints ?? new ParticleRendererHints();
                sb.AppendLine($"ParticleEmitter3D.Stack = [path=\"{Escape(e.ParticleStackPath)}\"]");
                sb.AppendLine("ParticleEmitter3D.Emitting = true");
                sb.AppendLine($"ParticleEmitter3D.Amount = {hints.MaxParticles}");
                sb.AppendLine($"ParticleEmitter3D.LocalSpace = {(hints.LocalSpace ? "true" : "false")}");

                if (!string.IsNullOrEmpty(hints.MaterialAssetPath))
                    sb.AppendLine($"ParticleRenderer.Material = [path=\"{Escape(hints.MaterialAssetPath)}\"]");
                if (!string.IsNullOrEmpty(hints.TextureAssetPath))
                    sb.AppendLine($"ParticleRenderer.Texture = [path=\"{Escape(hints.TextureAssetPath)}\"]");
                if (hints.FlipbookColumns > 1 || hints.FlipbookRows > 1)
                {
                    sb.AppendLine($"ParticleRenderer.Columns = {hints.FlipbookColumns}");
                    sb.AppendLine($"ParticleRenderer.Rows = {hints.FlipbookRows}");
                    if (hints.FlipbookFrameRate > 0f)
                        sb.AppendLine($"ParticleRenderer.FrameRate = {Fmt(hints.FlipbookFrameRate)}");
                }
                if (!string.IsNullOrEmpty(hints.MeshAssetPath))
                    sb.AppendLine($"ParticleRenderer.Meshes0 = [path=\"{Escape(hints.MeshAssetPath)}\"]");
                if (hints.TrailOnly)
                    sb.AppendLine("ParticleRenderer.TrailOnly = true");
                if (hints.EmitParticipatingMedia)
                {
                    sb.AppendLine("ParticleRenderer.EmitParticipatingMedia = true");
                    sb.AppendLine($"ParticleRenderer.MediaTemperatureKelvin = {Fmt(hints.MediaTemperatureKelvin)}");
                }
            }

            if (!string.IsNullOrEmpty(e.TimelineAssetPath))
            {
                sb.AppendLine("Animator.active = true");
                sb.AppendLine("Animator.autoPlayOnEnterPlayMode = true");
                sb.AppendLine("Animator.source = Timeline");
                sb.AppendLine($"Animator.timelineGuid = [path=\"{Escape(e.TimelineAssetPath)}\"]");
            }

            if (!string.IsNullOrEmpty(e.AudioClipPath))
            {
                sb.AppendLine($"AudioEmitter.clipGuid = [path=\"{Escape(e.AudioClipPath)}\"]");
                sb.AppendLine($"AudioEmitter.spatialized = {(e.AudioSpatialized ? "true" : "false")}");
                sb.AppendLine($"AudioEmitter.loop = {(e.AudioLoop ? "true" : "false")}");
                sb.AppendLine("AudioEmitter.playOnStart = true");
                sb.AppendLine($"AudioEmitter.volume = {Fmt(e.AudioVolume)}");
                sb.AppendLine($"AudioEmitter.pitch = {Fmt(e.AudioPitch)}");
                sb.AppendLine($"AudioEmitter.minDistance = {Fmt(e.AudioMinDistance)}");
                sb.AppendLine($"AudioEmitter.maxDistance = {Fmt(e.AudioMaxDistance)}");
            }

            sb.AppendLine();
        }

        return sb.ToString();
    }

    public static void WriteScene(string outputPath, LuciaSceneDocument scene)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(outputPath) ?? ".");
        File.WriteAllText(outputPath, Serialize(scene));
    }

    private static string Fmt(float v) => v.ToString("0.######", CultureInfo.InvariantCulture);
    private static string FmtVec3(Vector3 v) => $"({Fmt(v.X)}, {Fmt(v.Y)}, {Fmt(v.Z)})";
    private static string FmtQuat(Quaternion q) => $"({Fmt(q.X)}, {Fmt(q.Y)}, {Fmt(q.Z)}, {Fmt(q.W)})";
    private static string Escape(string s) => s.Replace("\\", "\\\\").Replace("\"", "\\\"");
}
