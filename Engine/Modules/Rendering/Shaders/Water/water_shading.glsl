// The water shading of the sea and of every water mesh. A source fills WaterInputs, defines the hooks
// below after it includes this file, and returns WaterShade from its EvaluateSurface.
// Fragment stage only. Requires Includes/surface_io.glsl and Includes/view_params.glsl.

#ifndef GE_WATER_SHADING_GLSL
#define GE_WATER_SHADING_GLSL

#include "Includes/quad_any.glsl"
#include "Includes/winter_ice.glsl"
#include "Includes/screen_space.glsl"
#include "Water/water_intersection_gap.glsl"
#include "Water/water_optics.glsl"

// The look of a body of water. The lanes match the look of OceanWaterMaterial (Ocean/ocean_material_profiles.glsl).
struct WaterLook
{
    vec4 Deep;       // rgb: the deep-water body
    vec4 Diffuse;    // rgb: the diffuse scatter seen from above
    vec4 Grazing;    // rgb: the diffuse scatter seen at a grazing angle
    vec4 Shadow;     // rgb: the diffuse scatter in shadow
    vec4 Shallow;    // rgb: the shallow-water tint
    vec4 Subsurface; // rgb: the subsurface scatter
    vec4 Foam;       // rgb: the foam
    vec4 Fog;        // rgb: the depth-fog extinction per meter; a: the refraction strength
    vec4 Surface;    // x normals strength, y normals scale, z roughness, w specular
    vec4 FoamDetail; // x foam amount, y foam scale (m), z foam feather, w foam relief strength
    vec4 Bubbles;    // x bubble coverage, y bubble parallax, z foam roughness, w Fresnel power
    vec4 Optics;     // x reflection strength, y IOR of air, z IOR of water, w subsurface strength
};

// Everything the shading reads that is not in SurfaceInput. World space, meters and seconds.
struct WaterInputs
{
    WaterLook Look;
    vec2 WorldXZ;            // the rest point (not displaced) of every lookup, in the frame of the surface's textures
    float SurfaceFootprint;  // m of surface one pixel covers (WaterSurfaceFootprint)
    vec3 MacroNormal;        // unit wave normal: foam, depth tint, screen-space lookups, shadow bias
    float WaveHeight;        // m above the still water level
    float WaveFoam;          // 0..1 foam of breaking waves
    float SimShoreFoam;      // 0..1 shore foam from a foam simulation
    float FoamFreshness;     // 0..1, 1 = fresh
    float FoamDeposit;       // 0..1 latest foam deposit, read by the foam debug view only
    float BedDepth;          // m from the still water level down to the bed; 1e6 = deep water
    bool BedDepthAvailable;  // read by the foam debug view only
    vec2 Flow;               // m/s horizontal current
    bool FlowAvailable;      // true: textured foam advects along Flow in two phases
    vec4 Paint;              // rgb paint reflectance, a coverage
    vec3 SunDirection;       // unit, toward the sun
    vec3 SunColor;           // the sun's color times its intensity; the shading reads its hue only
    vec3 SkyBase;            // the procedural sky where the environment is faded out
    vec3 SkyTowardsSun;
    vec3 SkyAwayFromSun;
    float SkyDirectionality;
    vec3 FallbackAmbient;    // the ambient light where the environment is faded out
    bool Underwater;         // the camera is under the surface: back faces shade the underside
    vec3 RipplePhase;        // rad, added last to each analytic ripple's phase; 0 near the origin
    uvec2 PatternFrames;     // the source's ids of the fragment's two pattern frames (waterPatternFrame)
    float PatternShare;      // 0..1 the share of slot 1; 0 with the view's frame in slot 0 = the look's scales only
    vec4 PatternScales;      // xy the normals and foam scales of slot 0, zw of slot 1
    float Time;              // s
    bool DetailedSurface;    // a detail normal texture is assigned (WaterDetailNormalSample reads it)
    bool FoamTextureAssigned;// a foam texture is assigned (WaterFoamPattern reads it)
    bool RefractionAvailable;// a grab of the scene behind the surface exists (WaterSampleRefraction reads it)
    bool AccumulatedShadowAvailable; // WaterAccumulatedShadow reads a water shadow of its own
    vec4 DepthFogFalloff;    // x start (m), y end (m, 0 = auto), z power, w mode (0 exp, 1 linear, 2 smooth)
    vec2 ShallowClarity;     // x path length of the window (m), y fog scale at the surface
    vec2 ShorelineFoam;      // x bed depth where shore foam starts (m), y strength
    vec2 SubsurfaceDepth;    // x bed depth of full deep scatter (m), y shaping power
    vec3 SubsurfaceLobe;     // x base, y toward the sun, z the sun lobe's falloff power
    vec2 IntersectionFoam;   // x foam depth (m), y strength (0 = no intersection foam)
    float FlowDetailScale;   // the share of Flow that scrolls the analytic detail ripples
    float ShallowReflectionSuppression; // 0..1 how much clear shallow water lowers the reflection
    uint FoamDebugMode;      // 0 = shade; 1..8 = a foam or bed debug view
};

// The foam reads of WaterShade, for WaterFoamPatternOffset. A textured read takes the cells of the
// untextured read of the same layer.
const uint kWaterFoamContactClumps = 0u;
const uint kWaterFoamContactBubbles = 1u;
const uint kWaterFoamCoverage = 2u;
const uint kWaterFoamBubbles = 3u;
const uint kWaterFoamCoverageTextured = 4u;
const uint kWaterFoamBubblesTextured = 5u;

// The pattern frame whose offsets and phases the hooks return: kWaterViewPatternFrame for the view's own, else the
// source's id of a frame with normals and foam scales of its own. Only WaterReadPatterns sets it.
const uint kWaterViewPatternFrame = 0xffffffffu;
uint waterPatternFrame = kWaterViewPatternFrame;
// Gates read by WaterReadPatterns inside WaterShade so unused foam/contact Worley loops are skipped.
bool waterReadContactFoam = true;
bool waterReadFoam = true;

// What one foam read adds to its pre-scaled point to read the pattern of the world point: Texture in UV,
// modulo 1; Macro and Micro for the two cell layers of WaterProceduralFoam, xy whole cells, zw the fraction.
struct WaterFoamOffset
{
    vec2 Texture;
    vec4 Macro;
    vec4 Micro;
};

// Hooks: the source defines each one after it includes this file. Defaults without the feature: refraction
// vec3(0) with RefractionAvailable false; foam WaterProceduralFoam; foam and detail normal offsets 0; detail
// normal vec2(0.5); planar weight 0 and vec3(0); caustics vec3(1); accumulated shadow the engine shadow.

// The grab of the scene behind the surface at `screenUV`, at the pre-exposure; `referenceDepth` is the raw
// scene depth at `screenUV`.
vec3 WaterSampleRefraction(vec2 screenUV, float referenceDepth);
// The foam bubble pattern, 0..1, at the pre-scaled point `p` with the offsets of its read.
float WaterFoamPattern(vec2 p, WaterFoamOffset offset, float time);
// The offsets of the foam read `read` (kWaterFoam*) in the frame waterPatternFrame.
WaterFoamOffset WaterFoamPatternOffset(uint read);
// The UV offset, modulo 1, of the detail normal tile of 8 * 2^level (WaterLayeredNormals) in the frame
// waterPatternFrame.
vec2 WaterDetailNormalOffset(int level);
// The analytic ripple phases of the frame waterPatternFrame; `viewPhase` is the view's (WaterInputs.RipplePhase).
vec3 WaterRipplePatternPhase(vec3 viewPhase);
// The encoded slopes (rg, 0..1) of the detail normal texture at `uv` with its gradients.
vec2 WaterDetailNormalSample(vec2 uv, vec2 dx, vec2 dy);
// The planar mirror's radiance per unit of reflection weight, and in `weight` the share of the reflected
// environment it hides. `waterHeightOverEye` is the surface's height over the camera (m).
vec3 WaterPlanarReflection(vec2 screenUV, vec3 macroNormal, float waterHeightOverEye, out float weight);
// The caustics factor on the refracted scene, centered on 1, for `pathLength` m of view ray through the water.
vec3 WaterCaustics(vec2 worldXZ, float pathLength, vec3 sunDirection);
// The lit share 0..1 of the water at `worldXZ`; `engineShadow` where the source has no shadow of its own.
float WaterAccumulatedShadow(vec2 worldXZ, float engineShadow);

// The m of surface one pixel covers at this fragment, from its distance and the grazing angle.
float WaterSurfaceFootprint(SurfaceInput sIn)
{
    vec3 V = normalize(sIn.viewDirWS);
    float viewDist = max(length(sIn.viewVectorWS), 1.0);
    float pixelAngle = 2.0 / max(ge_screenSize.y, 1.0);
    float grazing = 1.0 / max(abs(V.y), 0.08);
    return viewDist * pixelAngle * grazing;
}

float WaterDepthFogAutoRange(vec3 density)
{
    float maxDensity = max(max(density.r, density.g), max(density.b, 1.0e-3));
    return 8.0 / maxDensity;
}

float WaterDepthFogShapedDistance(float waterDist, vec3 density, vec4 falloff)
{
    float startDist = max(falloff.x, 0.0);
    float clearDist = max(waterDist - startDist, 0.0);
    float power = max(falloff.z, 0.01);
    float mode = falloff.w;

    if (mode < 0.5)
        return pow(clearDist, power);

    float endDist = falloff.y > startDist ? falloff.y : startDist + WaterDepthFogAutoRange(density);
    float range = max(endDist - startDist, 1.0e-3);
    float t = clamp(clearDist / range, 0.0, 1.0);
    if (mode > 1.5)
        t = t * t * (3.0 - 2.0 * t);
    t = pow(t, power);
    return t * range;
}

vec3 WaterDepthFogAlpha(vec3 density, float waterDist, vec4 falloff)
{
    float shapedDist = WaterDepthFogShapedDistance(waterDist, density, falloff);
    return vec3(1.0) - exp(-density * shapedDist);
}

// The share 0..1 of the reflected sky that the environment term supplies; the procedural sky
// supplies the rest. The engine sets Env.iblIntensity to 0 where no environment source has content.
float WaterEnvironmentReflectionShare()
{
#ifdef GE_IBL_ENABLED
    return clamp(Env.iblIntensity, 0.0, 1.0);
#else
    return 0.0;
#endif
}

// The ambient of the water at `positionWS` facing `normalDir`: the environment's irradiance with the
// point's own sky light, blended over `fallbackAmbient`.
vec3 WaterApplyIblAmbient(vec3 fallbackAmbient, vec3 positionWS, vec3 normalDir)
{
#ifdef GE_IBL_ENABLED
    // The radiometric water body opts out of the standard ambient term; foam and paint use the
    // SurfaceOutput participation flag that WaterShade sets.
    return WaterBlendIblAmbient(fallbackAmbient, GE_SkyLightIrradiance(GE_SkyLightAt(positionWS), normalDir, 0.0),
                                Env.iblIntensity);
#else
    return fallbackAmbient;
#endif
}

vec2 WaterHash2(vec2 p)
{
    p = vec2(dot(p, vec2(127.1, 311.7)), dot(p, vec2(269.5, 183.3)));
    return fract(sin(p) * 43758.5453);
}

// Cellular (Worley) noise: the distance to the nearest feature point. Foam is bubbly and
// cellular, so this is the texture-free foam pattern. About 0 at bubble centers, rising toward
// cell edges; callers invert it for rounded bubbles. `cells` is a whole number of cells added to the
// cell of p; a cell index is exact below 2^24.
float WaterWorley(vec2 p, vec2 cells)
{
    vec2 ip = floor(p) + cells;
    vec2 fp = fract(p);
    float d = 1.0;
    for (int y = -1; y <= 1; ++y)
    {
        for (int x = -1; x <= 1; ++x)
        {
            vec2 g = vec2(float(x), float(y));
            vec2 o = WaterHash2(ip + g);
            vec2 r = g + o - fp;
            d = min(d, dot(r, r));
        }
    }
    return sqrt(d);
}

// Two-scale bubbly foam drifting with time: large foam clumps modulated by fine bubbles. The
// default of the WaterFoamPattern hook.
float WaterProceduralFoam(vec2 p, WaterFoamOffset offset, float time)
{
    float macro = 1.0 - WaterWorley(p * 0.6 + vec2(time * 0.03, time * 0.02) + offset.Macro.zw, offset.Macro.xy);
    float micro = 1.0 - WaterWorley(p * 2.3 - vec2(time * 0.05, time * 0.04) + offset.Micro.zw, offset.Micro.xy);
    return clamp(macro * 0.65 + micro * 0.5, 0.0, 1.0);
}

// Adapted from Crest OceanFoam.hlsl / OceanNormalMapping.hlsl (MIT; see
// Engine/Modules/Ocean/NOTICE). Two overlapping phases keep the flow distortion
// bounded. A phase wraps only while its contribution is zero.
vec3 WaterFlowPhases(float time)
{
    float phase = mod(time, 2.0);
    return vec3(phase, mod(time + 1.0, 2.0), 1.0 - abs(phase - 1.0));
}

// The foam pattern at `worldXZ` advected along `flow` in two phases; without a flow, the pattern in place.
float WaterFlowFoam(vec2 worldXZ, vec2 flow, bool flowAvailable, float scale, vec2 offset, WaterFoamOffset pattern,
                    float time)
{
    vec3 phase = WaterFlowPhases(time);
    vec2 base = worldXZ / max(scale, 0.01) + offset;
    if (!flowAvailable)
        return WaterFoamPattern(base, pattern, time);
    vec2 velocity = flow / max(scale, 0.01);
    float a = WaterFoamPattern(base - velocity * phase.x, pattern, time);
    float b = WaterFoamPattern(base - velocity * phase.y, pattern, time);
    return mix(b, a, phase.z);
}

vec2 WaterNormalLayer(vec2 worldXZ, float tileSize, int level, float time)
{
    vec2 uv = worldXZ / tileSize;
    // The tile's offset is added last, after the drift. At offset 0 each sample point then keeps the
    // operations of the read without an offset, so the drift product cannot fuse in another way.
    vec2 offset = WaterDetailNormalOffset(level);
    // Different pixels can choose adjacent scale bands. Differentiate the world
    // coordinate before dividing by the local tile size, so a band boundary does
    // not create a spurious mip spike from the discontinuous scale selection.
    vec2 dx = dFdx(worldXZ) / tileSize, dy = dFdy(worldXZ) / tileSize;
    vec2 a = WaterDetailNormalSample((uv + time * vec2(0.025, 0.018)) + offset, dx, dy) * 2.0 - 1.0;
    // Rotate the coordinates, offset, gradients and decoded slopes of the second sample.
    vec2 b = WaterDetailNormalSample((vec2(-uv.y, uv.x) + time * vec2(-0.017, 0.023)) + vec2(-offset.y, offset.x),
                                     vec2(-dx.y, dx.x), vec2(-dy.y, dy.x)) *
                 2.0 -
             1.0;
    return 0.5 * (a + vec2(b.y, -b.x));
}

vec2 WaterLayeredNormals(vec2 worldXZ, float footprint, float time)
{
    // Fade between adjacent powers-of-two scales, keeping distant detail
    // resolvable without a visible ring at a cascade boundary.
    float level = max(log2(max(footprint * 32.0, 1.0)), 0.0);
    float tile = 8.0 * exp2(floor(level));
    int tileLevel = int(floor(level));
    return mix(WaterNormalLayer(worldXZ, tile, tileLevel, time),
               WaterNormalLayer(worldXZ, tile * 2.0, tileLevel + 1, time), fract(level));
}

vec3 WaterFlowNormal(vec2 worldXZ, vec2 flow, float footprint, float time)
{
    vec3 phase = WaterFlowPhases(time);
    vec2 a = worldXZ - flow * phase.x;
    vec2 b = worldXZ - flow * phase.y;
    vec2 slope = mix(WaterLayeredNormals(b, footprint, time),
                     WaterLayeredNormals(a, footprint, time), phase.z);
    return normalize(vec3(slope.x, 1.0, slope.y));
}

// Cheap per-pixel high-frequency normal detail (analytic micro-ripples): the fine surface
// sparkle without a texture. `phase` is added last to each ripple. Returns a perturbation normal, Y up.
vec3 WaterDetailNormal(vec2 pointXZ, vec3 phase, float time)
{
    const vec2 kRippleDirection1 = vec2(0.80, 0.60);
    const vec2 kRippleDirection2 = vec2(-0.50, 0.86);
    const vec2 kRippleDirection3 = vec2(0.20, -0.98);
    const float kRippleWavenumber1 = 1.30, kRippleWavenumber2 = 2.10, kRippleWavenumber3 = 3.70; // rad/m
    const float kRippleAmplitude1 = 0.060, kRippleAmplitude2 = 0.040, kRippleAmplitude3 = 0.022;   // m

    float p1 = (dot(kRippleDirection1, pointXZ) * kRippleWavenumber1 + time * 1.7) + phase.x;
    float p2 = (dot(kRippleDirection2, pointXZ) * kRippleWavenumber2 + time * 2.3) + phase.y;
    float p3 = (dot(kRippleDirection3, pointXZ) * kRippleWavenumber3 + time * 3.1) + phase.z;

    // slope = d/dXZ of sum(a*sin(phase)) = sum(a*k*cos(phase)*dir)
    vec2 slope = kRippleAmplitude1 * kRippleWavenumber1 * cos(p1) * kRippleDirection1
               + kRippleAmplitude2 * kRippleWavenumber2 * cos(p2) * kRippleDirection2
               + kRippleAmplitude3 * kRippleWavenumber3 * cos(p3) * kRippleDirection3;
    return normalize(vec3(-slope.x, 1.0, -slope.y));
}

const vec2 kFoamWindDirection = vec2(0.866, 0.5);

// The patterns that the normals and foam scales set, read in one pattern frame. WaterShade reads them in each
// pattern frame of the fragment and blends the results, so each pattern reads its own world point in every frame.
struct WaterPatternReads
{
    vec3 Detail;          // the detail perturbation normal, Y up
    float ContactClumps;  // the two intersection foam reads; 0 without intersection foam
    float ContactBubbles;
    float Coverage;       // the foam pattern that the coverage dissolves
    float Bubbles;        // the bubble underlayer pattern
    float Lace;           // Storm Passage-inspired rotated foam lace layer
    float FineFoam;       // Storm Passage-inspired fine cellular foam layer
};

// The reads in the frame `frame` at `normalsScale` and `foamScale`; Nmacro is the side's wave normal.
WaterPatternReads WaterReadPatterns(WaterInputs inputs, uint frame, float normalsScale, float foamScale, vec3 Nmacro,
                                    vec3 V, bool texturedFoam)
{
    waterPatternFrame = frame;
    inputs.RipplePhase = WaterRipplePatternPhase(inputs.RipplePhase);
    WaterPatternReads reads;
    vec2 foamSampleXZ = inputs.WorldXZ;
    vec2 flowVel = inputs.Flow;
    float detailFootprint = inputs.SurfaceFootprint * normalsScale;
    vec3 detail;
    if (inputs.DetailedSurface)
    {
        detail = WaterFlowNormal(inputs.WorldXZ * normalsScale, flowVel * normalsScale * inputs.FlowDetailScale,
                                 detailFootprint, inputs.Time);
    }
    else
    {
        vec2 detailUV = inputs.WorldXZ - flowVel * inputs.Time * inputs.FlowDetailScale;
        detail = WaterDetailNormal(detailUV * normalsScale, inputs.RipplePhase, inputs.Time);
    }
    reads.Detail = detail;

    reads.ContactClumps = 0.0;
    reads.ContactBubbles = 0.0;
    if (waterReadContactFoam && inputs.IntersectionFoam.y > 0.0)
    {
        vec2 contactUV = foamSampleXZ / max(foamScale, 0.01);
        reads.ContactClumps =
            WaterFoamPattern(contactUV * 0.85 + vec2(inputs.Time * 0.07, -inputs.Time * 0.035),
                             WaterFoamPatternOffset(kWaterFoamContactClumps), inputs.Time);
        reads.ContactBubbles =
            WaterFoamPattern(contactUV * 2.6 - vec2(inputs.Time * 0.04, inputs.Time * 0.055),
                             WaterFoamPatternOffset(kWaterFoamContactBubbles), inputs.Time);
    }

    reads.Coverage = 0.0;
    reads.Bubbles = 0.0;
    reads.Lace = 0.0;
    reads.FineFoam = 0.0;
    if (waterReadFoam)
    {
        if (texturedFoam)
        {
            float foamTile = max(foamScale, 0.01) / 1.25;
            vec2 foamDrift = vec2(inputs.Time * 0.1);
            reads.Coverage = WaterFlowFoam(foamSampleXZ, flowVel, inputs.FlowAvailable, foamTile, foamDrift,
                                           WaterFoamPatternOffset(kWaterFoamCoverageTextured), inputs.Time);
            float bubbleTile = max(foamScale, 0.01) / 0.74;
            // Bounded parallax suggests bubbles below the surface without a grazing-angle
            // singularity. Use the geometric normal to avoid sparkle in this broad layer.
            vec2 parallax = -inputs.Look.Bubbles.y * V.xz / max(abs(dot(Nmacro, V)), 0.25);
            vec2 bubbleOffset = 0.5 * inputs.Time * kFoamWindDirection / bubbleTile +
                                0.125 * Nmacro.xz + parallax;
            reads.Bubbles = WaterFlowFoam(foamSampleXZ, flowVel, inputs.FlowAvailable, bubbleTile, bubbleOffset,
                                          WaterFoamPatternOffset(kWaterFoamBubblesTextured), inputs.Time);
            // Multi-layer foam lace + fine cellular breakup adapted from heldeneye/storm-passage
            // (MIT; see Engine/Modules/Ocean/NOTICE).
            WaterFoamOffset covOff = WaterFoamPatternOffset(kWaterFoamCoverageTextured);
            WaterFoamOffset laceOff = WaterFoamOffset(vec2(-covOff.Texture.y, covOff.Texture.x),
                                                      covOff.Macro, covOff.Micro);
            WaterFoamOffset fineOff = WaterFoamOffset(fract(covOff.Texture * 2.0), covOff.Macro, covOff.Micro);
            vec2 baseFoamUV = foamSampleXZ / foamTile;
            reads.Lace = WaterFoamPattern(vec2(-baseFoamUV.y, baseFoamUV.x) + vec2(0.37, 0.61) +
                                          vec2(inputs.Time * 0.04, -inputs.Time * 0.07) + Nmacro.xz * 0.14,
                                          laceOff, inputs.Time);
            reads.FineFoam = WaterFoamPattern(baseFoamUV * 2.0 + vec2(-inputs.Time * 0.06, inputs.Time * 0.04) +
                                              Nmacro.xz * 0.08,
                                              fineOff, inputs.Time);
        }
        else
        {
            vec2 foamUV = 1.25 * foamSampleXZ / max(foamScale, 0.01) + vec2(inputs.Time * 0.1);
            reads.Coverage = WaterFoamPattern(foamUV, WaterFoamPatternOffset(kWaterFoamCoverage), inputs.Time);
            vec2 bubbleUV = (foamSampleXZ + 0.5 * inputs.Time * kFoamWindDirection) * (0.74 / max(foamScale, 0.01)) +
                            0.125 * Nmacro.xz;
            reads.Bubbles = WaterFoamPattern(bubbleUV, WaterFoamPatternOffset(kWaterFoamBubbles), inputs.Time);
        }
    }
    return reads;
}

// The fragment's reads. With share 0 and the view's frame in slot 0: the view's frame at the look's scales
// `normalsScale` and `foamScale`. Else each slot's frame at its own scales, blended by the share of slot 1. A slot
// reads where a fragment of its quad needs it, so the implicit derivatives of its reads come from four fragments that
// all read; a fragment that does not need the slot does not use the result.
WaterPatternReads WaterReadFragmentPatterns(WaterInputs inputs, float normalsScale, float foamScale, vec3 Nmacro,
                                            vec3 V, bool texturedFoam)
{
    float share = inputs.PatternShare;
    bvec2 quadReads = bvec2(GE_QuadAny(share < 1.0), GE_QuadAny(share > 0.0));
    WaterPatternReads first;
    WaterPatternReads second;
    if (quadReads.x)
    {
        bool viewOnly = share <= 0.0 && inputs.PatternFrames.x == kWaterViewPatternFrame;
        vec2 firstScales = viewOnly ? vec2(normalsScale, foamScale) : inputs.PatternScales.xy;
        first = WaterReadPatterns(inputs, inputs.PatternFrames.x, firstScales.x, firstScales.y, Nmacro, V,
                                  texturedFoam);
    }
    if (quadReads.y)
        second = WaterReadPatterns(inputs, inputs.PatternFrames.y, inputs.PatternScales.z, inputs.PatternScales.w,
                                   Nmacro, V, texturedFoam);
    if (share <= 0.0)
        return first;
    if (share >= 1.0)
        return second;
    first.Detail = normalize(mix(first.Detail, second.Detail, share));
    first.ContactClumps = mix(first.ContactClumps, second.ContactClumps, share);
    first.ContactBubbles = mix(first.ContactBubbles, second.ContactBubbles, share);
    first.Coverage = mix(first.Coverage, second.Coverage, share);
    first.Bubbles = mix(first.Bubbles, second.Bubbles, share);
    first.Lace = mix(first.Lace, second.Lace, share);
    first.FineFoam = mix(first.FineFoam, second.FineFoam, share);
    return first;
}

vec3 WaterTintPositiveHighlights(vec3 factor, vec3 tint)
{
    vec3 darkening = min(factor, vec3(1.0));
    vec3 highlight = max(factor - vec3(1.0), vec3(0.0));
    float highlightPeak = max(max(highlight.r, highlight.g), highlight.b);
    if (highlightPeak <= 1.0e-5)
        return factor;

    vec3 highlightTint = max(tint, vec3(0.0));
    float tintPeak = max(max(highlightTint.r, highlightTint.g), max(highlightTint.b, 1.0e-3));
    highlightTint /= tintPeak;
    return darkening + highlight * highlightTint;
}

#ifdef HAS_SHADOWS
// WaterShade samples the sun's cascade shadow once, for the scatter tint. The direct sun light reads the
// same value through GE_SurfaceSunShadow (shadow_sampling.glsl), so the fragment samples the cascade once.
#define GE_SURFACE_SUN_SHADOW
float g_WaterSunShadow = 1.0;
vec3 g_WaterSunShadowTint = vec3(1.0);
float GE_SurfaceSunShadow(vec3 posRel, vec3 normalWS, float linearDepth, vec3 lightDirWS, vec2 screenPos)
{
    ge_lastShadowTint = g_WaterSunShadowTint;
    return g_WaterSunShadow;
}
#endif

#if !defined(GE_COMPAT_PROFILE)
// Short screen-space depth trace from the underside water surface along a reflected
// or refracted ray (adapted from Ravine nearBank in compose.wgsl:643-679, MIT).
vec3 WaterUndersideNearTrace(vec3 originRel, vec3 rayDir, vec3 fallbackColor,
                             bool applyWaterFog, vec3 fogSigma, vec3 waterTint)
{
    float prevT = 0.0;
    float travel = 0.05;
    for (int i = 0; i < 8; ++i)
    {
        vec3 hitRel = originRel + rayDir * travel;
        vec4 clip = ge_proj * (ge_viewRel * vec4(hitRel, 1.0));
        if (clip.w < 0.04)
            break;
        vec2 uv = vec2(clip.x / clip.w * 0.5 + 0.5, 0.5 - clip.y / clip.w * 0.5);
        vec2 edge = min(uv, 1.0 - uv);
        if (min(edge.x, edge.y) < 0.002)
            break;
        float sceneRaw = texelFetch(ge_sceneDepth, GE_ScreenTexel(uv), 0).r;
        float rayDepth = clip.z / clip.w;
        if (sceneRaw > 0.0 && sceneRaw > rayDepth)
        {
            float lo = prevT;
            float hi = travel;
            for (int k = 0; k < 3; ++k)
            {
                float mid = 0.5 * (lo + hi);
                vec4 tmp = ge_proj * (ge_viewRel * vec4(originRel + rayDir * mid, 1.0));
                if (tmp.w > 0.04)
                {
                    vec2 mUV = vec2(tmp.x / tmp.w * 0.5 + 0.5, 0.5 - tmp.y / tmp.w * 0.5);
                    float mRaw = texelFetch(ge_sceneDepth, GE_ScreenTexel(mUV), 0).r;
                    if (mRaw > 0.0 && mRaw > tmp.z / tmp.w)
                        hi = mid;
                    else
                        lo = mid;
                }
            }
            vec3 ptRel = originRel + rayDir * hi;
            vec4 ptClip = ge_proj * (ge_viewRel * vec4(ptRel, 1.0));
            if (ptClip.w <= 0.04)
                break;
            vec2 hitUV = vec2(ptClip.x / ptClip.w * 0.5 + 0.5, 0.5 - ptClip.y / ptClip.w * 0.5);
            vec2 hitEdge = min(hitUV, 1.0 - hitUV);
            float hitRaw = texelFetch(ge_sceneDepth, GE_ScreenTexel(hitUV), 0).r;
            if (hitRaw <= 0.0)
                break;
            float err = distance(ptRel, GE_RelativePositionFromRaw(hitRaw, hitUV));
            float valid = smoothstep(0.14 + 0.12 * hi, 0.02, err)
                        * smoothstep(3.2, 1.4, hi)
                        * smoothstep(0.0, 0.02, min(hitEdge.x, hitEdge.y));
            vec3 hitCol = WaterSampleRefraction(hitUV, hitRaw) / GE_PreExposure();
            if (applyWaterFog)
            {
                vec3 tr = exp(-fogSigma * hi);
                hitCol = hitCol * tr + waterTint * (vec3(1.0) - tr);
            }
            return mix(fallbackColor, hitCol, valid);
        }
        prevT = travel;
        travel *= 1.65;
    }
    return fallbackColor;
}
#endif

SurfaceOutput WaterShade(SurfaceInput sIn, WaterInputs inputs)
{
    // The detailed surface (filtered normal-map ripples, foam relief, submerged
    // bubbles, filtered glint) shades only where a detail normal texture is
    // assigned. Without one, every term below is the analytic surface's.
    bool detailedSurface = inputs.DetailedSurface;
    SurfaceOutput o = DefaultSurfaceOutput();
    o.iblGroundDarkening = 0.0;
    vec3 V = normalize(sIn.viewDirWS);
    float surfaceFootprint = inputs.SurfaceFootprint;
    float normalsStrength = inputs.Look.Surface.x;
    float normalsScale = inputs.Look.Surface.y;
    float foamScale = inputs.Look.FoamDetail.y;
    float foamFeather = inputs.Look.FoamDetail.z;
    float reflectionStrength = inputs.Look.Optics.x;
    float iorAir = inputs.Look.Optics.y;
    float iorWater = inputs.Look.Optics.z;
    float subsurfaceStrength = inputs.Look.Optics.w;

    // The wave normal drives foam, the depth tint, the screen-space lookups and the shadow bias.
    // The detail ripples change only the shading normal.
    vec3 macroN = inputs.MacroNormal;
    vec2 foamSampleXZ = inputs.WorldXZ;

    // Under water the surface draws two-sided and a back face is the underside. The adapter flips
    // o.normalWS for back faces; these local normals flip here for the underside terms only.
    float underBelow = (inputs.Underwater && !gl_FrontFacing) ? 1.0 : 0.0;
    vec3 NmacroTop = normalize(macroN);
    vec3 Nmacro = mix(NmacroTop, -NmacroTop, underBelow);
    bool texturedFoam = detailedSurface && inputs.FoamTextureAssigned;

    // Evaluate foam coverage bounds before pattern reads so open-water quads without breaking,
    // shoreline, intersection or steep-crest foam skip all 4 Worley/texture foam pattern fetches.
    float waveHeight = inputs.WaveHeight;
    float breaking = inputs.WaveFoam;
    float shoreFoam = inputs.SimShoreFoam;
    float foamFresh = inputs.FoamFreshness;
    float foamDepositDebug = inputs.FoamDeposit;
    float crest = clamp(1.0 - macroN.y, 0.0, 1.0);
    float seabedDepth = inputs.BedDepth;
    if (seabedDepth > 50000.0 && inputs.RefractionAvailable)
    {
        ivec2 extTexel = GE_ScreenTexel(gl_FragCoord.xy * ge_screenSize.zw);
        float extSceneRaw = texelFetch(ge_sceneDepth, extTexel, 0).r;
        if (extSceneRaw > 0.0)
        {
            float extWaterDist = max(GE_EyeDepthFromRaw(extSceneRaw, sIn.screenUV) -
                                     GE_EyeDepthFromRaw(gl_FragCoord.z, sIn.screenUV), 0.0);
            seabedDepth = extWaterDist * max(abs(V.y), 0.25);
        }
    }
    float shoreline = max(shoreFoam, smoothstep(inputs.ShorelineFoam.x, 0.0, seabedDepth) * inputs.ShorelineFoam.y);
    float intersectionLine = 0.0;
    float intersectionWash = 0.0;
    bool needContactFoam = false;
    if (inputs.IntersectionFoam.y > 0.0)
    {
        float ifFragEye  = GE_EyeDepthFromRaw(gl_FragCoord.z, sIn.screenUV);
        ivec2 ifTexel = GE_ScreenTexel(gl_FragCoord.xy * ge_screenSize.zw);
        float ifSceneEye = GE_EyeDepthFromRaw(texelFetch(ge_sceneDepth, ifTexel, 0).r, sIn.screenUV);
        float ifGap = ifSceneEye - ifFragEye;
        vec2 ifGapDerivatives = WaterIntersectionGapDerivatives(ifGap, ifFragEye, ifTexel, sIn.screenUV);
        vec2 ifProfile = WaterIntersectionFoamProfile(ifGap, ifGapDerivatives, inputs.IntersectionFoam.x);
        intersectionLine = ifProfile.x;
        intersectionWash = ifProfile.y;
        needContactFoam = GE_QuadAny(intersectionWash > 0.0);
    }
    float steepCrest = smoothstep(0.32, 0.72, crest) * smoothstep(0.45, 1.5, waveHeight) * 0.42;
    float maxIntersection = inputs.IntersectionFoam.y > 0.0
        ? clamp((intersectionLine + intersectionWash * 0.75) * inputs.IntersectionFoam.y, 0.0, 1.0)
        : 0.0;
    float maxCoverage = max(max(max(breaking, shoreline), maxIntersection), steepCrest) * inputs.Look.FoamDetail.x;
    bool needFoam = GE_QuadAny(maxCoverage > 0.0);
    waterReadContactFoam = needContactFoam;
    waterReadFoam = needFoam;

    // The current scrolls the detail ripples downstream; zero flow leaves them in place. The detail
    // texture advects in two overlapping phases, so it never stretches; the analytic detail scrolls.
    WaterPatternReads patterns = WaterReadFragmentPatterns(inputs, normalsScale, foamScale, Nmacro, V, texturedFoam);

    // The detail fades at grazing angles and with the footprint, so it does not shimmer.
    float detailFade = smoothstep(0.06, 0.35, abs(dot(macroN, V)));
    float detailFootprint = surfaceFootprint * normalsScale;
    detailFade *= 1.0 - smoothstep(0.16, 0.95, detailFootprint);
    vec3 detail = patterns.Detail;
    // Keep geometric normals for contact and shadow bias; the filtered shading
    // normal adds ripple detail to reflections and surface lighting.
    vec3 Ntop = normalize(NmacroTop + vec3(detail.x, 0.0, detail.z) * detailFade * 0.72 * normalsStrength);
    if (detailedSurface)
    {
        // Orthogonal grazing wave-face ripples and horizon-normal stabilization adapted
        // from heldeneye/storm-passage (MIT; see Engine/Modules/Ocean/NOTICE).
        float distToEye = length(sIn.viewVectorWS);
        float faceDistFade = 1.0 - smoothstep(26.0, 72.0, distToEye);
        float grazingFace = (1.0 - smoothstep(0.05, 0.34, abs(dot(NmacroTop, V)))) * faceDistFade;
        if (grazingFace > 0.001)
        {
            vec2 faceGrad = vec2(max(surfaceFootprint * 0.22 * normalsScale, 0.04));
            vec2 windShift = vec2(0.08, -0.05) * inputs.Time;
            vec2 frontUV = vec2(inputs.WorldXZ.x, inputs.WaveHeight) * 0.55 * normalsScale + windShift;
            vec2 sideUV  = vec2(inputs.WorldXZ.y, inputs.WaveHeight) * 0.58 * normalsScale - windShift;
            vec2 frontSlope = WaterDetailNormalSample(frontUV, faceGrad, faceGrad) * 2.0 - 1.0;
            vec2 sideSlope  = WaterDetailNormalSample(sideUV, faceGrad, faceGrad).yx * 2.0 - 1.0;
            vec2 faceSlope = mix(sideSlope, frontSlope, smoothstep(0.23, 0.83, abs(V.z)));
            Ntop = normalize(Ntop + vec3(faceSlope.x, 0.0, faceSlope.y) * grazingFace * 0.22 * normalsStrength);
            Ntop = normalize(Ntop + V * (0.20 * grazingFace * max(0.0, 0.16 - dot(Ntop, V))));
        }
    }
    vec3 N = mix(Ntop, -Ntop, underBelow);

    vec3 sunDir = normalize(inputs.SunDirection); // toward the sun
    vec3 sunCol = inputs.SunColor;

    // The detailed surface reflects and weights Fresnel with its filtered
    // shading normal; the analytic surface keeps the wave normal so unfiltered
    // ripples cannot alias the reflection.
    vec3 Nreflect = detailedSurface ? N : Nmacro;
    float ndv = max(dot(Nreflect, V), 0.0);
    vec3 R = reflect(-V, Nreflect);

    float waveTop = smoothstep(-1.4, 1.8, waveHeight);
    float crestMask = clamp(0.28 + max(waveHeight, 0.0) * 1.15 +
                            smoothstep(0.08, 0.42, crest) * (0.45 + 0.55 * waveTop),
                            0.0, 1.65);

    // Diffuse scatter: the grazing tint to the up-look tint by |view.y|, the shadow tint in shadow,
    // and the shallow tint as the bed comes near.
    // At the underside it is the reflected ray that travels into the water column.
    float viewUp = underBelow > 0.0 ? clamp(-R.y, 0.0, 1.0) : abs(V.y);
    vec3 scatter = mix(inputs.Look.Grazing.rgb, inputs.Look.Diffuse.rgb, viewUp);
    // The engine's sun shadow darkens the scatter. The bias takes the wave normal, so the ripples
    // cannot make the shadow jitter. The receiver is relative to the render origin, the frame of the cascades.
    float shadow = 1.0;
#ifdef HAS_SHADOWS
    shadow = GE_SampleShadow(sIn.positionRelWS, Nmacro, sIn.linearDepth, sunDir, gl_FragCoord.xy);
    g_WaterSunShadow = shadow;
    g_WaterSunShadowTint = ge_lastShadowTint;
#endif
    // Accumulated water shadows darken the shallow tint too; the engine shadow
    // alone darkens the deep scatter before the shallow mix.
    bool accumulatedShadows = inputs.AccumulatedShadowAvailable;
    if (!accumulatedShadows)
        scatter = mix(inputs.Look.Shadow.rgb, scatter, shadow);
    shadow = WaterAccumulatedShadow(inputs.WorldXZ, shadow);
    // Without a bed depth (1e6) the shallow factor is 0 and the scatter stays deep.
    float shallow = pow(1.0 - clamp(seabedDepth / max(inputs.SubsurfaceDepth.x, 1e-3), 0.0, 1.0),
                        inputs.SubsurfaceDepth.y);
    scatter = mix(scatter, inputs.Look.Shallow.rgb, shallow);
    if (accumulatedShadows)
        scatter = mix(inputs.Look.Shadow.rgb, scatter, shadow);

    // Wave trough self-shadowing (Storm Passage): back-facing troughs receive less scattered sky light.
    float troughShadow = clamp(0.42 + 0.58 * waveTop + dot(NmacroTop.xz, sunDir.xz) * 0.38, 0.18, 1.12);
    scatter *= mix(1.0, troughShadow, 0.72);

    // Subsurface scatter through raised crests: a base term and a lobe toward the sun, gated by
    // 1 - |view.y|^2. The weights use the crest height and the view only, so the ripples cannot alias it.
    float v = viewUp;
    // V points from the surface to the camera and sunlight travels along -sunDir: the lobe peaks
    // when the view looks into the incoming light (tilted slightly downward for wave transmission).
    vec3 sssLightDir = normalize(sunDir + vec3(0.0, -0.18, 0.0));
    float sunLobe = pow(max(dot(-sssLightDir, V), 0.0), inputs.SubsurfaceLobe.z);
    float fold = crestMask;
    // Use the sun's HUE, not its raw intensity, so a bright light doesn't wash out.
    vec3 sunTint = sunCol / max(max(sunCol.r, sunCol.g), max(sunCol.b, 1e-3));
    vec3 sss = (inputs.SubsurfaceLobe.x + inputs.SubsurfaceLobe.y * sunLobe)
             * inputs.Look.Subsurface.rgb * mix(vec3(1.0), sunTint, 0.5)
             * subsurfaceStrength * (1.0 - v * v) * fold * mix(0.35, 1.0, shadow);

    // --- Reflected environment: the environment, the procedural sky dome where it is faded out ---
    // Reflected sky steered relative to the sun: blend SkyBase toward AwayFromSun
    // by the away-from-sun weight, then toward TowardsSun by towards^Directionality.
    float sunUp = max(dot(R, sunDir), 0.0);
    float away = clamp(1.0 - sunUp, 0.0, 1.0);
    float towards = pow(sunUp, max(inputs.SkyDirectionality, 1e-3));
    vec3 proceduralSky = mix(mix(inputs.SkyBase, inputs.SkyAwayFromSun, away), inputs.SkyTowardsSun, towards);
    float environmentShare = WaterEnvironmentReflectionShare();

    // Planar reflection: the capture's radiance per unit of reflection weight and its coverage over the
    // reflected environment. Weight 0 (no capture): the reflection is the environment term and the sky.
    float planarWeight = 0.0;
    vec3 planarRadiance =
        WaterPlanarReflection(sIn.screenUV, underBelow > 0.0 ? Nreflect * 1.85 : Nmacro,
                              sIn.positionRelWS.y - ge_cameraPosRel.y, planarWeight);
    // The body is radiance and leaves through o.emissive. Only reflectances go into o.baseColor.
    vec3 skyAmbient = WaterApplyIblAmbient(inputs.FallbackAmbient, sIn.positionWS, NmacroTop);
    vec3 waterBody = (inputs.Look.Deep.rgb + scatter) * skyAmbient + sss;

    // A ray reflected back into the water sees the water column wherever the planar
    // capture is empty. The environment's lower hemisphere is on the air side of the interface.
    float environmentReflection = 0.0;
    vec4 reflectionEmission;
    if (underBelow > 0.0)
    {
        // Grazing rays stay near the illuminated surface; wave slopes modulate the non-planar
        // TIR ceiling so it reads as undulating liquid mercury instead of a flat slab.
        float slopeRelief = clamp(length(Nreflect.xz) * 2.2, 0.0, 1.0);
        float crestFacing = clamp(dot(Ntop, sunDir), 0.0, 1.0);
        waterBody += inputs.Look.Shallow.rgb * skyAmbient
                   * ((0.42 + 0.45 * crestFacing * mix(0.35, 1.0, shadow)) * subsurfaceStrength * (1.0 - viewUp * 0.65)
                      + 0.28 * slopeRelief * mix(0.4, 1.0, shadow));
        // The planar sample already carries the mirror's strength in color and coverage.
        float reflectedShare = clamp(reflectionStrength, 0.0, 1.0);
        planarRadiance *= reflectedShare;
        planarWeight *= reflectedShare;
        float approxReflDist = clamp((abs(sIn.positionRelWS.y - ge_cameraPosRel.y) + 2.5) / max(viewUp, 0.18), 1.2, 26.0);
        vec3 reflTrans = exp(-inputs.Look.Fog.rgb * approxReflDist * 0.65);
        planarRadiance = planarRadiance * reflTrans + waterBody * (vec3(1.0) - reflTrans);
        reflectionEmission = WaterEmittedReflection(planarRadiance, planarWeight, waterBody, 0.0, environmentReflection);
#if !defined(GE_COMPAT_PROFILE)
        if (inputs.RefractionAvailable)
        {
            reflectionEmission.rgb = WaterUndersideNearTrace(
                sIn.positionRelWS, R, reflectionEmission.rgb, true, inputs.Look.Fog.rgb, waterBody);
        }
#endif
    }
    else
    {
        reflectionEmission =
            WaterEmittedReflection(planarRadiance, planarWeight, proceduralSky, environmentShare, environmentReflection);
#ifdef GE_WATER_CLOUD_REFLECTION
        // Keep opaque mirror coverage in front of the clouds and sky.
        bool capturedClouds;
        vec4 clouds = GE_WATER_CLOUD_REFLECTION(R, capturedClouds);
        if (capturedClouds || clouds.a < 0.999 || any(greaterThan(clouds.rgb, vec3(0.0))))
        {
            WaterCompositeClouds(clouds, capturedClouds, proceduralSky, planarWeight, environmentShare,
                                 reflectionEmission, environmentReflection);
        }
#endif
    }
    vec3 emittedSky = reflectionEmission.rgb;
    float emittedSkyWeight = reflectionEmission.a;

    // IOR-driven Schlick Fresnel: base reflectance from the air/water boundary.
    float iorRatio = (iorAir - iorWater) / (iorAir + iorWater);
    float R0 = iorRatio * iorRatio;
    float fresnel = R0 + (1.0 - R0) * pow(1.0 - ndv, inputs.Look.Bubbles.w);
    // Outside Snell's window no air-side radiance crosses the surface, even without a mirror capture.
    // From below, use Ravine's exact unpolarized dielectric reflectance (river.wgsl) so Snell's
    // window transitions accurately from clear sky transmission to total internal reflection.
    float ndvWidth = fwidth(ndv);
    float tirMask = 0.0;
    if (underBelow > 0.0 && iorWater > iorAir)
    {
        float nRel = iorWater / max(iorAir, 1e-3);
        float k = 1.0 - nRel * nRel * (1.0 - ndv * ndv);
        if (k > 0.0)
        {
            float cosT = sqrt(k);
            float rs = (nRel * ndv - cosT) / max(1.0e-5, nRel * ndv + cosT);
            float rp = (ndv - nRel * cosT) / max(1.0e-5, ndv + nRel * cosT);
            fresnel = 0.5 * (rs * rs + rp * rp);
        }
        else
        {
            fresnel = 1.0;
        }
        float cosCrit = sqrt(max(1.0 - 1.0 / (nRel * nRel), 0.0));
        float tirBand = max(0.015, ndvWidth * 1.5);
        tirMask = 1.0 - smoothstep(max(cosCrit - tirBand, 0.0), cosCrit + tirBand, ndv);
    }

    // Paint is a reflectance and leaves through o.baseColor; here its coverage only hides the body.
    vec4 albedoPaint = inputs.Paint;
    waterBody *= (1.0 - albedoPaint.a);

    // Refraction: the grab behind the surface, bent by the wave normal, fades to the body by the
    // per-channel depth fog over the view ray's path through the water. Without a grab, the body only.
    vec3 body = waterBody;
    float refractionClarity = 0.0;
    if (inputs.RefractionAvailable)
    {
        vec2 screenUV = sIn.screenUV;
        vec3 airRay = underBelow > 0.0
            ? refract(-V, Nreflect, iorWater / max(iorAir, 1e-3))
            : vec3(0.0, 1.0, 0.0);
        // Distort the grab UV by the surface normal's horizontal component.
        vec2 refractNormalXZ = underBelow > 0.0 ? Nreflect.xz : Nmacro.xz;
        float refractScale = underBelow > 0.0 ? 0.095 : 0.05;
        vec2 grabUV = clamp(screenUV + refractNormalXZ * inputs.Look.Fog.a * refractScale,
                            vec2(0.0), vec2(1.0));

        // The path length through the water (reverse-Z). A grab texel in front of the surface is a
        // foreground object: the undistorted UV is used there, so the object does not bleed across the edge.
        float sceneRaw = texelFetch(ge_sceneDepth, GE_ScreenTexel(grabUV), 0).r;
        float fragEye  = GE_EyeDepthFromRaw(gl_FragCoord.z, screenUV);
        float sceneEye = GE_EyeDepthFromRaw(sceneRaw, grabUV);
        if (sceneEye < fragEye)
        {
            sceneRaw = texelFetch(ge_sceneDepth, GE_ScreenTexel(screenUV), 0).r;
            sceneEye = GE_EyeDepthFromRaw(sceneRaw, screenUV);
            grabUV = screenUV;
        }
        float waterDist = max(sceneEye - fragEye, 0.0);

        // From below the grab is in air. The underwater pass handles the water between
        // the eye and the surface. Only transmission through the interface remains here.
        vec3 fogAlpha = WaterDepthFogAlpha(inputs.Look.Fog.rgb, waterDist, inputs.DepthFogFalloff);
        fogAlpha *= WaterShallowFogScale(waterDist, underBelow, inputs.ShallowClarity.x, inputs.ShallowClarity.y);
        vec3 clampedFogAlpha = underBelow > 0.0 ? vec3(0.0) : clamp(fogAlpha, 0.0, 1.0);
        // When every channel has extinguished the refracted scene, mix(sceneColour, waterBody, 1.0)
        // equals waterBody and causticVisibility is 0. Gate on the 2x2 quad because WaterCaustics
        // reads its distortion normal with implicit screen derivatives.
        bool refractionVisible = tirMask < 1.0 && any(lessThan(clampedFogAlpha, vec3(0.999)));
        if (GE_QuadAny(refractionVisible))
        {
            // The grab is scene colour, stored at the pre-exposure P; the water shades in absolute
            // units and the adapter stores its output at P.
            vec3 sceneColour = WaterSampleRefraction(grabUV, sceneRaw) / GE_PreExposure();
#ifdef GE_FORWARD_FOG
            // The grab holds the bed fogged at its own distance; that fog comes off here, and the adapter
            // fogs the water colour once at the surface's distance. The sky (raw depth 0) reads as deep water.
            if (underBelow == 0.0 && sceneRaw > 0.0)
                sceneColour = GE_RemoveForwardFog(sceneColour, GE_RelativePositionFromRaw(sceneRaw, grabUV),
                                                  grabUV);
#endif
            // Underwater caustics: refracted-sunlight focusing modulates whatever the
            // water refracts, before the depth fog blends it toward the water body.
            // Driven by the path length to the bed (waterDist) for the focal blur.
            if (GE_QuadAny(underBelow == 0.0))
            {
                vec3 throughCaustics = WaterCaustics(inputs.WorldXZ, waterDist, sunDir);
                throughCaustics = WaterTintPositiveHighlights(
                    throughCaustics, mix(sunTint, inputs.Look.Shallow.rgb, 0.45));
                if (underBelow == 0.0)
                    sceneColour *= throughCaustics;
            }
            if (underBelow > 0.0)
            {
                vec3 airDir = dot(airRay, airRay) > 0.001 ? normalize(airRay) : vec3(0.0, 1.0, 0.0);
                float airSunUp = max(dot(airDir, sunDir), 0.0);
                vec3 refractedSky = mix(mix(inputs.SkyBase, inputs.SkyAwayFromSun, clamp(1.0 - airSunUp, 0.0, 1.0)),
                                        inputs.SkyTowardsSun, pow(airSunUp, max(inputs.SkyDirectionality, 1e-3)));
#ifdef GE_IBL_ENABLED
                if (environmentShare > 0.0)
                {
                    vec3 envSky = max(GE_SkyLightPrefilter(GE_SkyLightAt(sIn.positionWS), airDir, 0.0, 0.0), vec3(0.0));
                    refractedSky = mix(refractedSky, envSky, environmentShare);
                }
#endif
                vec3 transmitted = sceneRaw > 0.0 ? sceneColour : refractedSky;
#if !defined(GE_COMPAT_PROFILE)
                transmitted = WaterUndersideNearTrace(sIn.positionRelWS, airDir, transmitted, false, vec3(0.0), waterBody);
#endif
                sceneColour = mix(waterBody, transmitted, smoothstep(-0.073, 0.051, airDir.y));
            }
            body = mix(sceneColour, waterBody, clampedFogAlpha);
            float causticVisibility = (1.0 - max(max(clampedFogAlpha.r, clampedFogAlpha.g), clampedFogAlpha.b))
                                    * (1.0 - underBelow);
            refractionClarity = causticVisibility;
            // Leave caustics single-pass: re-multiplying after fog turns bright shallow
            // highlights on pale beds into flat gray-white plates.
        }
    }

    // Seen from below, the surface is a mirror at grazing angles and clear at near-normal angles.
    float reflectionWeight = clamp(fresnel * inputs.Look.Surface.w * reflectionStrength, 0.0, 1.0);
    reflectionWeight = mix(reflectionWeight, 1.0, tirMask);
    float shallowReflectionTarget =
        mix(1.0, 0.28, clamp(inputs.ShallowReflectionSuppression, 0.0, 1.0));
    reflectionWeight *= mix(1.0, shallowReflectionTarget, clamp(refractionClarity, 0.0, 1.0));

    // The body takes the reflection this surface emits; the environment's share goes out below for
    // the adapter's environment term.
    body = body * (1.0 - reflectionWeight) + emittedSky * reflectionWeight;

    // Foam coverage: finalize intersection foam from the earlier depth-gap profile, then gate
    // dissolve/bubble shading on the quad-wide coverage flag.
    float waveFoam = breaking;
    float intersection = 0.0;
    if (inputs.IntersectionFoam.y > 0.0)
    {
        float breakup = needContactFoam
            ? smoothstep(0.18, 0.82, patterns.ContactClumps * 0.65 + patterns.ContactBubbles * 0.45)
            : 0.0;
        intersection = clamp((intersectionLine + intersectionWash * breakup * 0.75) * inputs.IntersectionFoam.y, 0.0, 1.0);
    }
    float coverage = max(max(max(breaking, shoreline), intersection), steepCrest) * inputs.Look.FoamDetail.x;
    if (inputs.FoamDebugMode != 0u)
    {
        float dbg = 0.0;
        vec3 dbgColor = vec3(0.0);
        if (inputs.FoamDebugMode == 1u)
            dbg = clamp(max(waveFoam, shoreFoam), 0.0, 1.0);
        else if (inputs.FoamDebugMode == 2u)
            dbg = waveFoam;
        else if (inputs.FoamDebugMode == 3u)
            dbg = clamp(max(shoreline, intersection), 0.0, 1.0);
        else if (inputs.FoamDebugMode == 4u)
            dbg = foamFresh;
        else if (inputs.FoamDebugMode == 6u)
            dbgColor = vec3(clamp(seabedDepth / 50.0, 0.0, 1.0));
        else if (inputs.FoamDebugMode == 7u)
            dbgColor = mix(vec3(0.02, 0.08, 0.22), vec3(0.2, 0.95, 0.75), shallow);
        else if (inputs.FoamDebugMode == 8u)
        {
            bool invalid = !inputs.BedDepthAvailable || (inputs.BedDepth > 59000.0);
            dbgColor = invalid ? vec3(1.0, 0.08, 0.0) : vec3(0.05, 0.85, 0.22);
        }
        else
            dbg = foamDepositDebug;
        if (inputs.FoamDebugMode < 6u || inputs.FoamDebugMode > 8u)
            dbgColor = vec3(dbg);

        o.baseColor = dbgColor;
        o.normalWS = NmacroTop;
        o.metallic = 0.0;
        o.roughness = 0.6;
        o.opacity = 1.0;
        o.ao = 1.0;
        o.emissive = dbgColor;
        return o;
    }
    // The pattern is read at the rest XZ where the foam was deposited, so whitecaps stay on the wave.
    // foam = smoothstep(1 - coverage, 1 - coverage + feather, pattern): the edges dissolve into bubbles.
    float blackPoint = clamp(1.0 - coverage, 0.0, 1.0);
    float foamTex;
    float foam = 0.0;
    vec3 foamCol = vec3(0.0);
    vec3 foamNormal = NmacroTop;
    if (needFoam)
    {
        foamTex = patterns.Coverage;
        if (texturedFoam)
        {
            float foamTile = max(foamScale, 0.01) / 1.25;
            float feather = mix(max(foamFeather, 0.001) * 1.35,
                                max(foamFeather, 0.001) * 0.65, foamFresh);
            // Multi-layer dark-gapped foam lace adapted from heldeneye/storm-passage
            // (MIT; see Engine/Modules/Ocean/NOTICE).
            float laceMask = clamp(foamTex * 0.78 + patterns.Lace * 0.26 + patterns.FineFoam * 0.22, 0.0, 1.0);
            float crispWeb = pow(laceMask, 1.35);
            float farFoamSmooth = smoothstep(2.5, 14.0, surfaceFootprint);
            crispWeb = mix(crispWeb, laceMask * 0.55, farFoamSmooth);
            feather = max(feather, fwidth(laceMask));
            float remnant = clamp(max(breaking, steepCrest) * inputs.Look.FoamDetail.x, 0.0, 1.0);
            float cap = smoothstep(0.58, 0.94, breaking) * foamFresh * clamp(inputs.Look.FoamDetail.x, 0.0, 1.0);
            float crestFroth = smoothstep(0.24, 0.58, crest) * smoothstep(0.35, 1.35, waveHeight) *
                               smoothstep(0.10, 0.68, foamTex + 0.25 * patterns.FineFoam) *
                               (0.35 + 0.65 * fresnel) * clamp(inputs.Look.FoamDetail.x, 0.0, 1.0);
            float waveLace = clamp(max(remnant + cap * 0.40 - 0.06, 0.0) * (0.02 + 1.45 * crispWeb) +
                                   cap * (0.34 + 0.42 * patterns.FineFoam + 0.28 * patterns.Lace) +
                                   crestFroth * 0.55,
                                   0.0, 1.0);
            float contactCov = clamp(max(shoreline, intersection) * inputs.Look.FoamDetail.x, 0.0, 1.0);
            float contactBlack = clamp(1.0 - contactCov, 0.0, 1.0);
            float contactFoam = smoothstep(contactBlack, contactBlack + feather, laceMask) *
                                clamp(contactCov * 6.0, 0.0, 1.0);
            foam = clamp(max(waveLace, contactFoam), 0.0, 1.0);
            float aeration = 0.58 + 0.42 * patterns.FineFoam + 0.26 * foamTex + 0.14 * cap;
            foamCol = inputs.Look.Foam.rgb * mix(0.76, 1.04, foamFresh) * clamp(aeration, 0.55, 1.15) *
                      mix(0.42, 1.0, shadow);

            // The pattern's world gradient from its screen derivatives, with no extra sample. An edge-on
            // projection (determinant near 0) gets no relief.
            vec2 px = dFdx(foamSampleXZ), py = dFdy(foamSampleXZ);
            vec2 df = vec2(dFdx(foamTex), dFdy(foamTex));
            float determinant = px.x * py.y - px.y * py.x;
            if (abs(determinant) > 1.0e-10)
            {
                vec2 slope = vec2(df.x * py.y - df.y * px.y,
                                  df.y * px.x - df.x * py.x) / determinant;
                slope = clamp(slope * foamTile * 0.05, vec2(-1.0), vec2(1.0));
                // Relief fades with distance and with thin coverage: sparse foam is a
                // film of bubbles, not a crumpled sheet.
                float reliefFade = (1.0 - smoothstep(0.02, 0.15, surfaceFootprint / foamTile)) *
                                   smoothstep(0.0, 0.6, coverage);
                foamNormal = normalize(NmacroTop - vec3(slope.x, 0.0, slope.y) *
                                       inputs.Look.FoamDetail.w * reliefFade);
            }
        }
        else
        {
            float feather = mix(max(foamFeather, 0.001) * 1.35,
                                max(foamFeather, 0.001) * 0.65,
                                foamFresh);
            foam = smoothstep(blackPoint, blackPoint + feather, foamTex);
            foamCol = inputs.Look.Foam.rgb * (0.70 + 0.35 * foamTex);
            foamCol *= mix(0.82, 1.12, foamFresh);
        }
        if (underBelow > 0.0)
            foamCol *= vec3(0.42, 0.68, 0.76);
    }
    // baseColor is reflectance only: foam and paint. The water's own upwelling is in the body.
    vec3 paintAlbedo = albedoPaint.rgb * albedoPaint.a;
    vec3 baseColor = mix(paintAlbedo, foamCol, foam);

    // The bubble underlayer (after Crest's BubbleFoamTexture): a faint tint below the whitecaps that
    // scrolls with the wind and bends with the world-locked normal, so it does not slide with the camera.
    float albedoCoverage = clamp(albedoPaint.a, 0.0, 1.0);
    if (needFoam)
    {
        if (texturedFoam)
        {
            float bubbleLayer = clamp(patterns.Bubbles * clamp(coverage, 0.0, 1.0) * (1.0 - foam) *
                                      inputs.Look.Bubbles.x, 0.0, 0.65);
            // Submerged bubbles receive water's ambient illumination and absorption tint;
            // they do not acquire the dry foam's direct surface specular lobe.
            vec3 bubbleTint = mix(inputs.Look.Foam.rgb,
                                  mix(inputs.Look.Shallow.rgb, inputs.Look.Subsurface.rgb, 0.45), 0.45);
            body = mix(body, bubbleTint * WaterApplyIblAmbient(vec3(0.12), sIn.positionWS, NmacroTop), bubbleLayer);
            albedoCoverage = clamp(max(foam, albedoPaint.a), 0.0, 1.0);
        }
        else
        {
            float bubbleLayer = patterns.Bubbles * clamp(coverage, 0.0, 1.0) * (1.0 - foam);
            baseColor = mix(baseColor, inputs.Look.Foam.rgb * 0.55, bubbleLayer * 0.35);
            // How much reflectance now covers this fragment: the radiometric body is
            // occluded underneath it.
            albedoCoverage = clamp(max(foam, max(albedoPaint.a, bubbleLayer * 0.35)), 0.0, 1.0);
        }
    }
    o.baseColor = baseColor;
    // The topside normal: the adapter flips it for back faces. With a detail normal it carries the
    // ripples, bent by the foam relief where a foam texture drives it.
    o.normalWS  = detailedSurface ? normalize(mix(Ntop, foamNormal, foam)) : NmacroTop;
    o.metallic  = 0.0;
    // Filtered sub-pixel wavelets widen the specular lobe with footprint so
    // distant sun reflections read as silky shimmer instead of 1-pixel sparkle.
    float distRoughness = 0.28 * smoothstep(0.10, 4.5, surfaceFootprint);
    float openRoughness = sqrt(clamp(inputs.Look.Surface.z * inputs.Look.Surface.z +
                                     distRoughness * distRoughness, 0.0, 0.85));
    o.roughness = clamp(mix(openRoughness, texturedFoam ? inputs.Look.Bubbles.z : 0.5, foam), 0.0, 1.0);
    o.opacity   = 1.0;
    o.ao        = 1.0;
#ifdef GE_SCENE_WEATHER
    // Frozen patches occlude the liquid body and its reflections through the same coverage as foam.
    if (GE_FORWARD_WEATHER_SNOW && !inputs.Underwater)
        albedoCoverage = mix(albedoCoverage, 1.0, Light.uSnowCover.w);
#endif
    // The standard environment lobe covers foam, paint and ice. The open water publishes its own
    // reflection weight and emitted reflection, so the environment term and SSR replace all of it.
    o.environmentSpecularCoverage = albedoCoverage;
    float openWater = 1.0 - albedoCoverage;
    o.environmentReflectionWeight = vec3(reflectionWeight * environmentReflection * openWater);
    o.emittedReflection = vec4(emittedSky, emittedSkyWeight) * (reflectionWeight * openWater);
    // The lights reflect through the adapter's standard lobe at the air/water F0 (0.02 at the defaults).
    // A boundary reflects the same from either side, so the ratio is the larger index over the smaller.
    o.specularIor = max(iorWater, iorAir) / max(min(iorWater, iorAir), 1.0);

    // The complete radiometric water body (ambient-lit scatter + subsurface +
    // refraction + Fresnel sky/planar reflection), occluded where foam/paint
    // reflectance covers the surface. The sun is not in it: the standard lobe reflects it.
    o.emissive = body * (1.0 - albedoCoverage);

    // Seen from below, the underside glows with the shallow tint, brightest toward the refracted sun.
    // It takes the sun's hue only: its intensity would turn the underside white.
    if (underBelow > 0.0)
    {
        // Adapted from Ravine compose.wgsl (under / visibleSun, MIT; Engine/Modules/Ocean/NOTICE):
        // refracted sun disk & aureole through Snell's window, aqua-silver critical-angle rim,
        // and liquid-mercury TIR wave-slope shimmer scaled to scene radiance (skyAmbient).
        float nRel = iorWater / max(iorAir, 1e-3);
        vec3 refractedAirRay = refract(-V, Nreflect, nRel);
        float refractedValid = step(0.001, dot(refractedAirRay, refractedAirRay));
        vec3 airDir = refractedValid > 0.5 ? normalize(refractedAirRay) : vec3(0.0, 1.0, 0.0);
        float sunCos = clamp(dot(airDir, sunDir), 0.0, 1.0) * refractedValid;
        float sunDisk = pow(sunCos, 640.0);
        float sunGlow = pow(sunCos, 64.0);
        float sunCorona = pow(sunCos, 10.0);
        float windowOpen = (1.0 - fresnel) * (1.0 - tirMask) * smoothstep(-0.073, 0.051, airDir.y);

        vec3 sunWindow = sunTint * skyAmbient * vec3(1.0, 0.94, 0.84)
                       * (0.25 * sunCorona + 1.8 * sunGlow + 8.5 * sunDisk)
                       * windowOpen * mix(0.25, 1.0, shadow);

        float cosCritU = sqrt(max(1.0 - 1.0 / (nRel * nRel), 0.0));
        float critDist = (ndv - cosCritU) / 0.095;
        float snellRim = exp(-critDist * critDist) * (0.45 + 0.55 * clamp(dot(Ntop, sunDir), 0.0, 1.0));
        float crestLit = pow(max(dot(Ntop, sunDir), 0.0), 2.5);
        float slopeRelief = pow(clamp(length(Nreflect.xz) * 2.5, 0.0, 1.0), 1.35);
        vec3 tirReflAim = normalize(vec3(sunDir.x, -0.45, sunDir.z));
        float rippleSheen = pow(max(dot(normalize(R + vec3(0.0, -0.35, 0.0)), tirReflAim), 0.0), 6.0);
        float tirWaveGloss = tirMask * (0.28 * slopeRelief + 0.55 * rippleSheen * (0.35 + 0.65 * slopeRelief));

        vec3 envScale = skyAmbient;
        vec3 aquaTint = mix(inputs.Look.Shallow.rgb, vec3(0.32, 0.78, 0.84), 0.55);
        vec3 silverTint = mix(aquaTint, vec3(0.76, 0.92, 0.96), 0.55);

        vec3 underSurfaceLight =
            sunWindow
            + aquaTint * envScale * (0.38 * crestLit * (0.4 + 0.6 * (1.0 - tirMask)) + 0.42 * tirWaveGloss)
              * subsurfaceStrength * mix(0.35, 1.0, shadow)
            + silverTint * envScale * (0.52 * snellRim + 0.26 * tirMask * pow(clamp(1.0 - viewUp, 0.0, 1.0), 2.0) * slopeRelief)
              * mix(0.4, 1.0, shadow);

        o.emissive += underSurfaceLight * (1.0 - albedoCoverage);
    }
    o.subsurfaceColor = inputs.Look.Shallow.rgb;
    o.thickness = clamp(0.3 + waveHeight * 0.5, 0.0, 1.0);
#ifdef GE_SCENE_WEATHER
    if (GE_FORWARD_WEATHER_SNOW && Light.uSnowCover.w > 0.0 && !inputs.Underwater)
    {
        float frozen = Light.uSnowCover.w;
        float powder;
        vec3 ice = GE_IceColor(sIn.positionWS.xz, Light.uSnowCover.x * Light.uSnowOptics.w * frozen, powder);
        o.baseColor = mix(o.baseColor, ice, frozen);
        o.normalWS = normalize(mix(o.normalWS, vec3(0,1,0), frozen));
        o.roughness = mix(o.roughness, mix(0.23,0.78,powder), frozen);
    }
#endif

    return o;
}

#endif // GE_WATER_SHADING_GLSL
