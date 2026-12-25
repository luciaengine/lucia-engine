#version 450


layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oColor;

layout(set = 0, binding = 0) uniform sampler2D uSceneColor;
layout(set = 0, binding = 1) uniform sampler2D uDepth;
// The view's exposure state (ExposureHistory). The scene is stored at the frame's
// pre-exposure P; cloud scattering is authored in display-referred units (1.0 =
// white at the current view exposure) and converted to scene-linear via
// displayWhite = 1.0 / viewExposure before multiplying by P.
#define GE_EXPOSURE_HISTORY_BINDING 3
#include "Includes/exposure_history.glsl"

layout(set = 0, binding = 2, std140) uniform ViewParamsBlock
{
    // The whole shared ViewParams list: the height fog reads the relative frame past the core prefix.
#define GE_VP_MAT4(name) mat4 name;
#define GE_VP_VEC4(name) vec4 name;
#include "Includes/view_params_fields.glsl"
#undef GE_VP_VEC4
#undef GE_VP_MAT4
} ViewParams;
// Positions in this pass are relative to the view's render origin, the frame of ge_cameraPosRel.
#include "Includes/view_origin.glsl"
#include "Includes/cloud_layer_lattice.glsl"

// The height fog in front of what each pixel shows (height_fog_pixel.glsl). The scene already
// carries it: every surface took it in its own shader and the sky pass drew the sky fill. The layer
// stands in front of what the pixel shows, so it takes the fog in front of that, and the fog's light
// in front of what the layer now hides is taken back by the layer's opacity.
layout(set = 0, binding = 4, std140) uniform HeightFogParamsBlock
{
#include "Includes/height_fog_params_fields.glsl"
} HeightFogParams;
layout(set = 0, binding = 5) uniform sampler2D uSkyBackdrop;
#define GE_HEIGHT_FOG_BACKDROP uSkyBackdrop
#include "Includes/height_fog_pixel.glsl"
#include "Includes/reverse_z.glsl"
#include "Includes/view_origin.glsl"

layout(push_constant) uniform AtmosLayerPC
{
    float atmosSkyFill;
    float atmosVaporMass;
    float atmosCloudColorR;
    float atmosCloudColorG;
    float atmosCloudColorB;
    float atmosOpacity;
    float atmosFloorHeight;
    float atmosLayerDepth;
    float atmosBodyFrequency;
    float atmosEdgeFrequency;
    float atmosEdgeBreakup;
    float atmosDriftAngle;
    float atmosDriftRate;
    float atmosSunFade;
    float atmosSkyBounce;
    float atmosRimBoost;
    float atmosOcclusion;
    float atmosHistoryWeight;
    float atmosPixelScale;
} pc;

float Saturate(float x)
{
    return clamp(x, 0.0, 1.0);
}

vec2 ViewportUvToNdc(vec2 uv)
{
    return vec2(uv.x * 2.0 - 1.0, (1.0 - uv.y) * 2.0 - 1.0);
}

float Hash(vec3 p)
{
    p = fract(p * 0.1031);
    p += dot(p, p.yzx + 33.33);
    return fract((p.x + p.y) * p.z);
}

float ScreenHash(vec2 p)
{
    vec3 q = fract(vec3(p.xyx) * 0.1031);
    q += dot(q, q.yzx + 33.33);
    return fract((q.x + q.y) * q.z);
}

float Noise(vec3 p)
{
    vec3 i = floor(p);
    vec3 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float n000 = Hash(i + vec3(0.0, 0.0, 0.0));
    float n100 = Hash(i + vec3(1.0, 0.0, 0.0));
    float n010 = Hash(i + vec3(0.0, 1.0, 0.0));
    float n110 = Hash(i + vec3(1.0, 1.0, 0.0));
    float n001 = Hash(i + vec3(0.0, 0.0, 1.0));
    float n101 = Hash(i + vec3(1.0, 0.0, 1.0));
    float n011 = Hash(i + vec3(0.0, 1.0, 1.0));
    float n111 = Hash(i + vec3(1.0, 1.0, 1.0));
    float nx00 = mix(n000, n100, f.x);
    float nx10 = mix(n010, n110, f.x);
    float nx01 = mix(n001, n101, f.x);
    float nx11 = mix(n011, n111, f.x);
    float nxy0 = mix(nx00, nx10, f.y);
    float nxy1 = mix(nx01, nx11, f.y);
    return mix(nxy0, nxy1, f.z);
}

float Fbm(vec3 p)
{
    float total = 0.0;
    float amp = 0.5;
    for (int i = 0; i < 4; ++i)
    {
        total += Noise(p) * amp;
        p = p * 2.03 + vec3(17.0, 31.0, 47.0);
        amp *= 0.5;
    }
    return total;
}

bool IntersectHeightSlab(vec3 origin, vec3 dir, float bottom, float top, float limit, out float startT, out float endT)
{
    if (abs(dir.y) < 1e-5)
    {
        if (origin.y < bottom || origin.y > top)
            return false;
        startT = 0.0;
        endT = limit;
        return endT > startT;
    }

    float t0 = (bottom - origin.y) / dir.y;
    float t1 = (top - origin.y) / dir.y;
    startT = max(min(t0, t1), 0.0);
    endT = min(max(t0, t1), limit);
    return endT > startT;
}

// relPos is relative to the render origin; the noise lattice is fixed to the world (GE_CloudLayerLattice).
float CloudDensity(vec3 relPos, float bottom, vec3 drift)
{
    float depth = max(pc.atmosLayerDepth, 1.0);
    float h = Saturate((relPos.y - bottom) / depth);
    float lower = smoothstep(0.0, 0.16, h);
    float upper = 1.0 - smoothstep(0.56, 1.0, h);
    float verticalShape = lower * upper;

    vec3 origin = GE_ViewOriginOf(ViewParams.ge_renderOrigin);
    float bodyScale = max(1800.0 / max(pc.atmosBodyFrequency, 0.01), 40.0);
    float edgeScale = max(520.0 / max(pc.atmosEdgeFrequency, 0.01), 18.0);
    vec2 bodyLattice = GE_CloudLayerLattice(relPos, origin, bodyScale);
    vec2 edgeLattice = GE_CloudLayerLattice(relPos, origin, edgeScale);
    vec3 bodyP = vec3(bodyLattice.x, h * 1.45, bodyLattice.y) + drift;
    vec3 edgeP = vec3(edgeLattice.x, h * 4.2, edgeLattice.y) + drift * 1.73 + vec3(13.1, 19.7, 5.3);

    float body = Fbm(bodyP);
    float edge = Fbm(edgeP);
    float shaped = body + (edge - 0.5) * clamp(pc.atmosEdgeBreakup, 0.0, 1.0) * 0.62 + verticalShape * 0.22;
    float fill = Saturate(pc.atmosSkyFill);
    float mass = Saturate(pc.atmosVaporMass);
    float threshold = mix(0.74, 0.36, fill);
    float softness = mix(0.055, 0.20, mass);
    float coverage = smoothstep(threshold - softness, threshold + softness, shaped);
    return coverage * verticalShape * mass;
}

void main()
{
    vec4 scene = texture(uSceneColor, vUV);
    float preExposure = GE_PreExposure();
    float viewExposure = max(GE_ResolveExposureScale(ViewParams.ge_exposureParams.x,
                                                       int(ViewParams.ge_exposureParams.y),
                                                       uExposure.exposureScale),
                             1.0e-6);
    float displayWhite = 1.0 / viewExposure;
    float rawDepth = texture(uDepth, vUV).r;
    float fill = Saturate(pc.atmosSkyFill);
    float mass = Saturate(pc.atmosVaporMass);
    if (fill <= 1e-5 || mass <= 1e-5)
    {
        oColor = scene;
        return;
    }

    float angle = radians(pc.atmosDriftAngle);
    vec2 driftDir = vec2(cos(angle), sin(angle));
    vec3 drift = vec3(driftDir.x, 0.0, driftDir.y) * pc.atmosDriftRate;

    bool sky = IsBackgroundDepth(rawDepth);
    float depthForRay = sky ? 0.0 : rawDepth;
    vec2 ndc = ViewportUvToNdc(vUV);
    vec4 pV = ViewParams.ge_invProj * vec4(ndc, depthForRay, 1.0);
    pV.xyz /= max(pV.w, 1e-6);

    float worldLimit = sky
        ? max(max(ViewParams.ge_viewRanges.y, pc.atmosFloorHeight + pc.atmosLayerDepth) * 12.0, 1000.0)
        : length(pV.xyz);
    vec3 viewDirV = normalize(pV.xyz);
    vec3 viewDirWS = normalize(transpose(mat3(ViewParams.ge_viewRel)) * viewDirV);
    vec3 eyeRel = ViewParams.ge_cameraPosRel.xyz;

    float bottom = pc.atmosFloorHeight - GE_ViewOriginOf(ViewParams.ge_renderOrigin).y;
    float top = bottom + max(pc.atmosLayerDepth, 1.0);
    float startT;
    float endT;
    if (!IntersectHeightSlab(eyeRel, viewDirWS, bottom, top, worldLimit, startT, endT))
    {
        oColor = scene;
        return;
    }

    float marchLength = endT - startT;
    if (marchLength <= 1.0)
    {
        oColor = scene;
        return;
    }

    float horizonFade = (sky && eyeRel.y < bottom)
        ? smoothstep(0.0, 0.065, max(viewDirWS.y, 0.0))
        : 1.0;
    if (horizonFade <= 1e-4)
    {
        oColor = scene;
        return;
    }

    const int kMaxSteps = 20;
    int stepCount = int(clamp(floor(mix(8.0, 18.0, Saturate(pc.atmosPixelScale)) + 0.5), 6.0, float(kMaxSteps)));
    float stepLength = marchLength / float(stepCount);
    float jitter = ScreenHash(gl_FragCoord.xy + vec2(pc.atmosDriftRate * 31.0, pc.atmosDriftAngle));

    vec3 cloudColor = max(vec3(pc.atmosCloudColorR, pc.atmosCloudColorG, pc.atmosCloudColorB), vec3(0.0));
    vec3 fogSunDir = vec3(HeightFogParams.sunDirX, HeightFogParams.sunDirY, HeightFogParams.sunDirZ);
    vec3 lightDir = (dot(fogSunDir, fogSunDir) > 1.0e-5)
        ? normalize(fogSunDir)
        : normalize(vec3(0.35, 0.62, 0.71));
    float sunElev = smoothstep(-0.08, 0.16, lightDir.y);

    // Dual-lobe Henyey-Greenstein phase for natural silver linings near the sun.
    float cosTheta = dot(viewDirWS, lightDir);
    float gF = 0.62;
    float gB = -0.22;
    float hgFwd = (1.0 - gF * gF) /
                  (4.0 * 3.14159265 * pow(max(1.0 + gF * gF - 2.0 * gF * cosTheta, 0.05), 1.5));
    float hgBack = (1.0 - gB * gB) /
                   (4.0 * 3.14159265 * pow(max(1.0 + gB * gB - 2.0 * gB * cosTheta, 0.05), 1.5));
    float sunFocus = clamp(mix(hgBack, hgFwd, 0.68) * 2.1, 0.0, 2.0);

    // Ambient sky fill in display-referred units so shadowed cloud bases stay clean blue-white instead of dark grey.
    vec3 rawSkyMean = vec3(HeightFogParams.skyHorizonMeanR,
                           HeightFogParams.skyHorizonMeanG,
                           HeightFogParams.skyHorizonMeanB) * max(HeightFogParams.skyHorizonScale, 0.0);
    vec3 skyBounceTint = vec3(0.68, 0.76, 0.88) * mix(0.18, 1.0, sunElev);
    if (dot(rawSkyMean, vec3(1.0)) > 1.0e-5)
    {
        vec3 dispSky = clamp(rawSkyMean * viewExposure, vec3(0.12), vec3(1.15));
        float skyLuma = dot(dispSky, vec3(0.2126, 0.7152, 0.0722));
        skyBounceTint = mix(vec3(skyLuma), dispSky, 0.45);
    }
    vec3 sunTint = mix(vec3(1.0, 0.78, 0.62), vec3(1.0, 0.99, 0.96), smoothstep(0.05, 0.35, lightDir.y));

    // Opacity scales optical depth without changing procedural coverage.
    float opacityScale = clamp(pc.atmosOpacity, 0.0, 8.0);
    float extinctionScale = mix(0.00052, 0.00165, mass) * opacityScale;
    float shadowStep = max(pc.atmosLayerDepth * 0.14, 18.0);
    float occlusionAmt = Saturate(pc.atmosOcclusion);
    float skyBounceAmt = Saturate(pc.atmosSkyBounce);
    float rimAmt = clamp(pc.atmosRimBoost, 0.0, 2.0);
    float sunFadeAmt = Saturate(pc.atmosSunFade);
    float transmittance = 1.0;
    vec3 scattering = vec3(0.0);

    for (int i = 0; i < kMaxSteps; ++i)
    {
        if (i >= stepCount)
            break;

        float t = startT + (float(i) + jitter) * stepLength;
        vec3 samplePos = eyeRel + viewDirWS * t;
        float density = CloudDensity(samplePos, bottom, drift) * horizonFade;
        if (density <= 1e-4)
            continue;

        float h = Saturate((samplePos.y - bottom) / max(pc.atmosLayerDepth, 1.0));
        // Two short directional taps give sunlit tops bright white peaks and sculpted shaded undersides.
        float dSun0 = CloudDensity(samplePos + lightDir * shadowStep, bottom, drift);
        float dSun1 = CloudDensity(samplePos + lightDir * (shadowStep * 2.5), bottom, drift);
        float sunTau = (dSun0 * 0.65 + dSun1 * 1.15) * mix(1.0, 4.0, mass) * clamp(opacityScale, 0.25, 4.0) * occlusionAmt;
        float beer = exp(-sunTau);
        float multiScatter = 0.45 * exp(-sunTau * 0.25);
        float powder = mix(1.0, 1.0 - 0.32 * exp(-density * 3.2), Saturate(rimAmt * 0.5));
        float sunTrans = clamp(max(beer, multiScatter) * powder, 0.0, 1.25);

        float topFill = smoothstep(0.04, 0.88, h);
        float directLit = mix(0.76, 1.24, topFill) * mix(0.58, 1.0, sunTrans) * mix(0.18, 1.0, sunElev);
        float silverLining = (sunFocus * 0.32 + pow(1.0 - Saturate(density), 2.0) * 0.22) *
                             rimAmt * mix(0.22, 1.0, sunElev) * mix(0.35, 1.0, sunFadeAmt);
        vec3 ambient = mix(vec3(0.58, 0.66, 0.78), skyBounceTint, skyBounceAmt * 0.75) *
                       mix(0.34, 0.64, topFill) * mix(0.22, 1.0, sunElev);
        vec3 cloudLight = cloudColor * (sunTint * (directLit + silverLining) + ambient);

        float opticalDepth = density * stepLength * extinctionScale;
        float stepTransmittance = exp(-opticalDepth);
        float stepAlpha = 1.0 - stepTransmittance;
        scattering += transmittance * stepAlpha * cloudLight;
        transmittance *= stepTransmittance;

        if (transmittance <= 0.025)
            break;
    }

    // Beer-Lambert integration already carries transmittance. Scale display-referred
    // cloud scattering by displayWhite (1 / viewExposure) so CloudColor = (1, 1, 1)
    // renders sunlit white under physical daylight, manual EV, and HDR alike.
    ivec2 depthSize = textureSize(uDepth, 0);
    ivec2 pixel = ivec2(clamp(vUV * vec2(depthSize), vec2(0.0), vec2(depthSize) - vec2(1.0)));
    vec3 fogScattering;
    float fogTransmittance;
    GE_HeightFogAtPixel(vUV, texelFetch(uDepth, pixel, 0).r, fogScattering, fogTransmittance);
    vec3 rgb = scene.rgb * transmittance +
               (scattering * displayWhite * fogTransmittance + fogScattering * (1.0 - transmittance)) * preExposure;
    oColor = vec4(max(rgb, vec3(0.0)), scene.a);
}
