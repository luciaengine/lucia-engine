using System;
using System.Numerics;
using System.Runtime.InteropServices;
using GameEngine.Scripting;

namespace Lucia.Intertidal;

public enum IntertidalMode : byte
{
    SceneIntersection = 0,
    BasaltCove = 1,
    WholeOcean = 2,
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
[StructLayout(LayoutKind.Explicit, Size = 236)]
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
        OceanHorizonMeters = 2500.0f;
        OpenSeaWaveHeight = 1.0f;
        UnderwaterFogDensity = 0.08f;
        FollowCamera = false;
        EnableUnderwater = true;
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

    [FieldOffset(220)] public float OceanHorizonMeters;
    [FieldOffset(224)] public float OpenSeaWaveHeight;
    [FieldOffset(228)] public float UnderwaterFogDensity;
    [FieldOffset(232)] public bool FollowCamera;
    [FieldOffset(233)] public bool EnableUnderwater;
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

    /// <summary>
    /// Evaluates the world-space ocean surface height (Lucia Y-up) matching the Intertidal wave spectrum.
    /// Useful for buoyancy, ship pitching, audio triggers, and splash placement.
    /// </summary>
    public static float SampleOceanWaveHeight(in IntertidalWater water,
                                              Vector3 entityPos,
                                              float entityScale,
                                              float simTime,
                                              float worldX,
                                              float worldZ)
    {
        float scale = Math.Max(0.01f, entityScale);
        float ix = 1.038f + (worldX - entityPos.X) / scale;
        float iy = 0.87f + (worldZ - entityPos.Z) / scale;

        const float twoPi = 6.28318530717958647692f;
        const float dirX = -0.42f;
        const float dirY = 0.907f;
        float waveSpeed = MathF.Sqrt(9.81f * 0.28f);
        float delay = ((ix - 1.5f) * dirX + (iy - 0.15f) * dirY) / waveSpeed;
        float size = Math.Max(0f, water.MotionWaves);

        float phaseA = (simTime * 5.1f + 0.6f) - delay * 5.1f;
        float phaseB = (simTime * 8.3f) - delay * 8.3f;
        float h = (0.016f * MathF.Sin(phaseA) + 0.009f * MathF.Sin(phaseB)) * size;

        ReadOnlySpan<float> surgeArrival = stackalloc float[] { -1.15f, -0.02f, 1.52f, 3.05f, 4.42f, 5.75f, 6.85f };
        ReadOnlySpan<float> surgeHeight  = stackalloc float[] {  0.035f, 0.052f, 0.066f, 0.024f, 0.055f, 0.030f, 0.034f };
        ReadOnlySpan<float> surgeDur     = stackalloc float[] {  0.17f,  0.16f,  0.17f,  0.16f,  0.17f,  0.16f,  0.16f };
        const float period = 9.4f;
        int firstSet = (int)MathF.Floor((simTime - 9.0f) / period);
        int lastSet = (int)MathF.Ceiling((simTime + 3.0f) / period);
        int used = 0;
        for (int set = firstSet; set <= lastSet && used < 8; ++set)
        {
            if (set < 0) continue;
            for (int i = 0; i < surgeArrival.Length && used < 8; ++i)
            {
                float since = simTime - (surgeArrival[i] + set * period);
                if (since < -2.6f || since > 2.6f) continue;
                float variation = set != 0
                    ? (0.88f + 0.24f * MathF.Abs(MathF.Sin(set * 12.9f + i * 4.1f)))
                    : 1.0f;
                float s = since - delay;
                float dur = surgeDur[i];
                float amp = surgeHeight[i] * size * variation;
                float s0 = Math.Clamp(s / dur, -20f, 20f);
                float s1 = Math.Clamp((s + 2.6f * dur) / (1.5f * dur), -20f, 20f);
                float s2 = Math.Clamp((s - 3.0f * dur) / (1.6f * dur), -20f, 20f);
                float c0 = 1f / MathF.Cosh(s0);
                float c1 = 1f / MathF.Cosh(s1);
                float c2 = 1f / MathF.Cosh(s2);
                h += amp * (c0 * c0 - 0.30f * c1 * c1 - 0.15f * c2 * c2);
                ++used;
            }
        }

        uint seed = 77u;
        float NextRand()
        {
            seed = unchecked(seed * 1664525u + 1013904223u);
            return seed / 4294967296.0f;
        }
        for (int i = 0; i < 12; ++i)
        {
            float wl = 0.1f * (1.0f + 4.5f * MathF.Pow(i / 11.0f, 1.5f)) * (0.9f + 0.2f * NextRand());
            float wn = twoPi / wl;
            float ang = 1.15f * (NextRand() * 2.0f - 1.0f);
            float ca = MathF.Cos(ang);
            float sa = MathF.Sin(ang);
            float kx = (dirX * ca - dirY * sa) * wn;
            float ky = (dirX * sa + dirY * ca) * wn;
            float freq = MathF.Sqrt(9.81f * wn * MathF.Tanh(wn * 0.3f));
            float amp = 0.0105f * wl * size;
            float ph0 = NextRand() * 6.283f;
            float phase = (kx * ix + ky * iy) + (ph0 - freq * simTime);
            h += amp * MathF.Cos(phase);
        }

        return entityPos.Y + (0.34f + h - 0.34f) * scale;
    }
}
