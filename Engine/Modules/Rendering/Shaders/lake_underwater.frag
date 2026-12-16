#version 450

#include "Includes/view_params.glsl"
#include "Includes/view_origin.glsl"

#define GE_EXPOSURE_HISTORY_BINDING 9
#define GE_EXPOSURE_HISTORY_NAME ExposureHistory
#include "Includes/exposure_history.glsl"

layout(set = 0, binding = 0) uniform sampler2D uSceneColor;
layout(set = 0, binding = 1) uniform sampler2D uSceneDepth;
layout(set = 0, binding = 2) uniform sampler2D uSurfaceAtlas;

layout(set = 0, binding = 8, std140) uniform LakeUnderwaterParams
{
    mat4 InvViewProj;
    vec4 CameraPos;       // xyz = camera world pos, w = timeSeconds
    vec4 SurfaceMeta;     // x = waterWorldY, y = clarity, z = submergedDepth, w = meniscusWidth
    vec4 AbsorptionRefr;  // rgb = absorption/m, a = refractionStrength
    vec4 DeepTint;        // rgb = deep underwater scatter, w = windSpeed
    vec4 ShallowTint;     // rgb = shallow inscatter, w = causticsStrength
    vec4 SunDir;          // xyz = normalized sun dir, w = windRad
    vec4 SunColor;        // rgb = linear sun irradiance, a = enable
} uUnderwater;

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oColor;

float saturate(float x) { return clamp(x, 0.0, 1.0); }

vec3 ReconstructPosRel(vec2 uv, float rawDepth)
{
    vec2 ndc = vec2(uv.x * 2.0 - 1.0, (1.0 - uv.y) * 2.0 - 1.0);
    vec4 viewP = ge_invProj * vec4(ndc, rawDepth, 1.0);
    viewP.xyz /= max(abs(viewP.w), 1.0e-20);
    return (ge_invViewRel * vec4(viewP.xyz, 1.0)).xyz;
}

void main()
{
    float preExp = max(GE_PreExposure(), 1.0e-6);
    vec2 screenUV = clamp(vUV, vec2(0.0), vec2(1.0));

    float rawDepth = textureLod(uSceneDepth, screenUV, 0.0).r;
    bool hasGeo = rawDepth > 1.0e-6;
    float sampleDepth = hasGeo ? rawDepth : 1.0e-4;

    vec3 camRel = ge_cameraPosRel.xyz;
    vec3 fragRel = ReconstructPosRel(screenUV, sampleDepth);
    vec3 nearRel = ReconstructPosRel(screenUV, 0.999);
    vec3 rayDir = normalize(hasGeo ? (fragRel - camRel) : (nearRel - camRel));
    float geoDist = hasGeo ? length(fragRel - camRel) : 120.0;

    float waterRelY = uUnderwater.SurfaceMeta.x - GE_ViewOrigin().y;
    float dyFromSurface = nearRel.y - waterRelY;
    float meniscusWidth = max(0.008, uUnderwater.SurfaceMeta.w);
    float belowMask = 1.0 - smoothstep(-meniscusWidth, meniscusWidth, dyFromSurface);
    vec3 baseCol = textureLod(uSceneColor, screenUV, 0.0).rgb / preExp;
    if (belowMask <= 0.001)
    {
        oColor = vec4(baseCol * preExp, 1.0);
        return;
    }

    // Subtle animated underwater refractive distortion on scene samples.
    float time = uUnderwater.CameraPos.w;
    vec2 rippleUv = screenUV * 3.0 + vec2(time * 0.04, -time * 0.03);
    vec2 nOffset = (textureLod(uSurfaceAtlas, rippleUv, 0.0).rg - 0.5) * 0.0035 *
                   saturate(uUnderwater.AbsorptionRefr.a) * min(1.0, geoDist * 0.08);
    vec2 refrUV = clamp(screenUV + nOffset * belowMask, vec2(0.002), vec2(0.998));
    vec3 sceneCol = textureLod(uSceneColor, refrUV, 0.0).rgb / preExp;

    float clarity = max(0.1, uUnderwater.SurfaceMeta.y);
    vec3 extinction = max(vec3(0.01), uUnderwater.AbsorptionRefr.rgb) / clarity + vec3(0.035);
    vec3 trans = exp(-extinction * geoDist);

    vec3 sunDir = normalize(uUnderwater.SunDir.xyz);
    float phase = pow(max(0.0, dot(rayDir, sunDir) * 0.5 + 0.5), 4.0);
    float shaftNoise = textureLod(uSurfaceAtlas, vec2(screenUV.x * 2.5 + time * 0.025, 0.35), 1.0).b;
    vec3 sunShafts = uUnderwater.SunColor.rgb * (0.045 * phase * (0.65 + 0.7 * shaftNoise) *
                     exp(-max(0.0, uUnderwater.SurfaceMeta.z) * 0.14) * saturate(uUnderwater.ShallowTint.w));

    vec3 fogBody = mix(uUnderwater.ShallowTint.rgb, uUnderwater.DeepTint.rgb, smoothstep(0.0, 14.0, geoDist));
    vec3 underwaterCol = sceneCol * trans + fogBody * (1.0 - trans) + sunShafts;

    // Bright meniscus seam where the camera near-plane crosses the rippled waterline.
    float meniscus = exp(-pow(dyFromSurface / (meniscusWidth * 0.55), 2.0));
    underwaterCol += (uUnderwater.ShallowTint.rgb * 1.4 + vec3(0.12, 0.18, 0.17)) * meniscus * 0.45;

    vec3 finalCol = mix(baseCol, underwaterCol, belowMask);
    oColor = vec4(finalCol * preExp, 1.0);
}
