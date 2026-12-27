using System;
using System.Numerics;
using System.Runtime.InteropServices;
using GameEngine.Scripting;

namespace Lucia.Intertidal;

public enum IntertidalMode : byte
{
    SceneIntersection = 0,
    BasaltCove = 1,
}

public enum IntertidalSolver : byte
{
    Adaptive = 0,
    Apic = 1,
    Sph = 2,
}

public enum IntertidalQuality : byte
{
    Lite = 0,
    Low = 1,
    Medium = 2,
    High = 3,
    Ultra = 4,
}

public enum IntertidalViewMode : byte
{
    Beauty = 0,
    Clay = 1,
    Particles = 2,
    Wetness = 3,
    Mesh = 4,
}

/// <summary>Native layout mirror of <c>GameEngine::Components::IntertidalWater</c>.</summary>
[StructLayout(LayoutKind.Explicit, Size = 220)]
[BuiltInComponent("IntertidalWater")]
public partial struct IntertidalWater : IComponent
{
    public IntertidalWater()
    {
        Enabled = true;
        RenderInSceneView = true;
        Paused = false;
        DayCycle = false;
        Mode = IntertidalMode.SceneIntersection;
        Solver = IntertidalSolver.Adaptive;
        Quality = IntertidalQuality.Medium;
        ViewMode = IntertidalViewMode.Beauty;
        SplitRatio = 0.36f;
        PlaybackSpeed = 1.0f;
        ResolutionScale = 0.0f;
        BoundaryFeather = 0.18f;
        SeabedDepth = 0.20f;
        ObstaclePadding = 0.0f;
        IncludeFoamOnObstacles = true;
        StepRequestNonce = 0u;
        RestartRequestNonce = 0u;
        WaterColorR = 0x1a / 255.0f;
        WaterColorG = 0x8d / 255.0f;
        WaterColorB = 0x9a / 255.0f;
        WaterClarity = 1.0f;
        WaterRipples = 1.0f;
        WaterReflections = 1.0f;
        UseSceneLighting = true;
        LightDirectionDeg = -25.8f;
        LightHeightDeg = 51.3f;
        LightSun = 1.0f;
        LightSky = 1.0f;
        UseSceneWind = false;
        MotionWaves = 1.0f;
        MotionApic = 1.0f;
        MotionStiffness = 5.0f;
        MotionViscosity = 3.0f;
        EmissionAmount = 1.0f;
        EmissionOpenSea = 1.0f;
        EmissionShear = 1.0f;
        EmissionSpeed = 1.0f;
        FoamColorR = 0xe2 / 255.0f;
        FoamColorG = 0xe9 / 255.0f;
        FoamColorB = 0xee / 255.0f;
        FoamCoverage = 1.0f;
        FoamSize = 1.0f;
        FoamBubbles = 1.0f;
        FoamCohesion = 1.0f;
        FoamLifetime = 1.0f;
        FoamSpread = 1.0f;
        BubblesBrightness = 1.0f;
        BubblesRise = 1.0f;
        BubblesLifetime = 1.0f;
        SprayAmount = 1.0f;
        SpraySize = 1.0f;
        SprayDrag = 1.0f;
        StirPosX = 0.0f;
        StirPosY = 0.0f;
        StirPosZ = 0.0f;
        StirVelX = 0.0f;
        StirVelY = 0.0f;
        StirVelZ = 0.0f;
        StirRadius = 0.07f;
        StirStrength = 0.0f;
        StirNonce = 0u;
    }

    [FieldOffset(0)] public bool Enabled;
    [FieldOffset(1)] public bool RenderInSceneView;
    [FieldOffset(2)] public bool Paused;
    [FieldOffset(3)] public bool DayCycle;

    [FieldOffset(4)] public IntertidalMode Mode;
    [FieldOffset(5)] public IntertidalSolver Solver;
    [FieldOffset(6)] public IntertidalQuality Quality;
    [FieldOffset(7)] public IntertidalViewMode ViewMode;

    [FieldOffset(8)] public float SplitRatio;
    [FieldOffset(12)] public float PlaybackSpeed;
    [FieldOffset(16)] public float ResolutionScale;

    [FieldOffset(20)] public float BoundaryFeather;
    [FieldOffset(24)] public float SeabedDepth;
    [FieldOffset(28)] public float ObstaclePadding;
    [FieldOffset(32)] public bool IncludeFoamOnObstacles;

    [FieldOffset(36)] public uint StepRequestNonce;
    [FieldOffset(40)] public uint RestartRequestNonce;

    [FieldOffset(44)] public float WaterColorR;
    [FieldOffset(48)] public float WaterColorG;
    [FieldOffset(52)] public float WaterColorB;
    [FieldOffset(56)] public float WaterClarity;
    [FieldOffset(60)] public float WaterRipples;
    [FieldOffset(64)] public float WaterReflections;

    [FieldOffset(68)] public bool UseSceneLighting;
    [FieldOffset(72)] public float LightDirectionDeg;
    [FieldOffset(76)] public float LightHeightDeg;
    [FieldOffset(80)] public float LightSun;
    [FieldOffset(84)] public float LightSky;

    [FieldOffset(88)] public bool UseSceneWind;
    [FieldOffset(92)] public float MotionWaves;
    [FieldOffset(96)] public float MotionApic;
    [FieldOffset(100)] public float MotionStiffness;
    [FieldOffset(104)] public float MotionViscosity;

    [FieldOffset(108)] public float EmissionAmount;
    [FieldOffset(112)] public float EmissionOpenSea;
    [FieldOffset(116)] public float EmissionShear;
    [FieldOffset(120)] public float EmissionSpeed;

    [FieldOffset(124)] public float FoamColorR;
    [FieldOffset(128)] public float FoamColorG;
    [FieldOffset(132)] public float FoamColorB;
    [FieldOffset(136)] public float FoamCoverage;
    [FieldOffset(140)] public float FoamSize;
    [FieldOffset(144)] public float FoamBubbles;
    [FieldOffset(148)] public float FoamCohesion;
    [FieldOffset(152)] public float FoamLifetime;
    [FieldOffset(156)] public float FoamSpread;

    [FieldOffset(160)] public float BubblesBrightness;
    [FieldOffset(164)] public float BubblesRise;
    [FieldOffset(168)] public float BubblesLifetime;

    [FieldOffset(172)] public float SprayAmount;
    [FieldOffset(176)] public float SpraySize;
    [FieldOffset(180)] public float SprayDrag;

    [FieldOffset(184)] public float StirPosX;
    [FieldOffset(188)] public float StirPosY;
    [FieldOffset(192)] public float StirPosZ;
    [FieldOffset(196)] public float StirVelX;
    [FieldOffset(200)] public float StirVelY;
    [FieldOffset(204)] public float StirVelZ;
    [FieldOffset(208)] public float StirRadius;
    [FieldOffset(212)] public float StirStrength;
    [FieldOffset(216)] public uint StirNonce;
}

/// <summary>Gameplay controls for <see cref="IntertidalWater"/>.</summary>
public static class IntertidalWaterControls
{
    public static void SetPaused(ref IntertidalWater water, bool paused) => water.Paused = paused;

    public static void StepOnce(ref IntertidalWater water) =>
        water.StepRequestNonce = unchecked(water.StepRequestNonce + 1u);

    public static void Restart(ref IntertidalWater water) =>
        water.RestartRequestNonce = unchecked(water.RestartRequestNonce + 1u);

    public static void SetWaves(ref IntertidalWater water, float waves)
    {
        if (!float.IsFinite(waves))
            throw new ArgumentOutOfRangeException(nameof(waves));
        water.MotionWaves = Math.Clamp(waves, 0f, 2f);
    }

    public static void SetWaterColor(ref IntertidalWater water, float red, float green, float blue)
    {
        if (!float.IsFinite(red) || !float.IsFinite(green) || !float.IsFinite(blue))
            throw new ArgumentException("Color channels must be finite.");
        water.WaterColorR = Math.Clamp(red, 0f, 1f);
        water.WaterColorG = Math.Clamp(green, 0f, 1f);
        water.WaterColorB = Math.Clamp(blue, 0f, 1f);
    }

    /// <summary>
    /// Applies a short wake/splash impulse in the water entity's local Z-up domain space
    /// (x in [0, 2.076], y in [0, 1.74], sea level near z = 0.34).
    /// </summary>
    public static void Stir(ref IntertidalWater water,
                            Vector3 localPositionZUp,
                            Vector3 velocityZUp,
                            float strength = 0.8f,
                            float radius = 0.1f)
    {
        if (!float.IsFinite(localPositionZUp.X) || !float.IsFinite(localPositionZUp.Y) ||
            !float.IsFinite(localPositionZUp.Z) || !float.IsFinite(velocityZUp.X) ||
            !float.IsFinite(velocityZUp.Y) || !float.IsFinite(velocityZUp.Z) ||
            !float.IsFinite(strength) || !float.IsFinite(radius))
        {
            throw new ArgumentException("Stir values must be finite.");
        }
        water.StirPosX = Math.Clamp(localPositionZUp.X, 0f, 2.076f);
        water.StirPosY = Math.Clamp(localPositionZUp.Y, 0f, 1.74f);
        water.StirPosZ = Math.Clamp(localPositionZUp.Z, 0f, 0.96f);
        water.StirVelX = Math.Clamp(velocityZUp.X, -3.5f, 3.5f);
        water.StirVelY = Math.Clamp(velocityZUp.Y, -3.5f, 3.5f);
        water.StirVelZ = Math.Clamp(velocityZUp.Z, -3.5f, 3.5f);
        water.StirRadius = Math.Clamp(radius, 0.03f, 0.45f);
        water.StirStrength = Math.Clamp(strength, 0f, 1f);
        water.StirNonce = unchecked(water.StirNonce + 1u);
    }

    public static void ClearStir(ref IntertidalWater water)
    {
        water.StirStrength = 0f;
        water.StirNonce = unchecked(water.StirNonce + 1u);
    }
}
