#version 450
#include "Includes/view_origin.glsl"
#include "Includes/allweather_rain_skin.glsl"

layout(location = 0) noperspective in vec2 vLocal;
layout(location = 1) flat in vec4 vMeta; // x = effectiveRadiusPx, y = streakPx, z = opacity, w = viewDist
layout(location = 2) flat in vec3 vPositionRel;
layout(location = 3) flat in vec4 vStyle; // x = elongation, y = progress01, z = blurPx, w = state
layout(location = 0) out vec4 oColor;

layout(set = 0, binding = 0) uniform sampler2D uSceneColor;
layout(set = 0, binding = 1) uniform sampler2D uDepth;
layout(set = 0, binding = 2, std140) uniform ViewParamsBlock
{
#define GE_VP_MAT4(name) mat4 name;
#define GE_VP_VEC4(name) vec4 name;
#include "Includes/view_params_fields.glsl"
#undef GE_VP_VEC4
#undef GE_VP_MAT4
} ViewParams;

layout(set = 0, binding = 3, std140) uniform RainLightsBlock
{
    mat4 lightVP;
    vec4 direction;
    vec4 color;
    vec4 ambient;
    vec4 time;
    vec4 secondaryCount;
    vec4 secondaryDirs[3];
    vec4 secondaryColors[3];
#include "Includes/weather_wind_fields.glsl"
} RainLights;

layout(set = 0, binding = 5) uniform samplerCube ge_irradianceCube;
#define GE_ENV_DATA_BINDING 6
#include "Includes/env_data_ubo.glsl"
#include "Includes/sky_light.glsl"
#define GE_EXPOSURE_HISTORY_BINDING 7
#include "Includes/exposure_history.glsl"

void main()
{
    float radius = max(vMeta.x, 0.85);
    float streak = vMeta.y;
    float elongation = max(vStyle.x, 1.0);
    float blurPx = vStyle.z;
    float along = vLocal.y - clamp(vLocal.y, 0.0, streak);

    // Taper the upper neck of a pendant drop into a teardrop silhouette while forming.
    float taper = 1.0;
    if (vStyle.w < 0.5 && along > 0.0)
        taper = mix(1.0, 0.58, clamp(along / (radius * elongation), 0.0, 1.0) * vStyle.y);

    vec2 q = vec2(vLocal.x / (radius * taper), along / (radius * elongation));
    float d = length(q);
    if (d >= 1.15)
        discard;

    // Soften silhouette as the droplet moves out of focus (DoF circle of confusion).
    float edgeInner = mix(0.75, 0.12, smoothstep(0.5, 6.0, blurPx));
    float edgeOuter = mix(1.08, 1.14, smoothstep(0.5, 6.0, blurPx));
    float alpha = (1.0 - smoothstep(edgeInner, edgeOuter, d)) * vMeta.z;
    if (alpha <= 0.002)
        discard;

    vec2 screen = max(vec2(textureSize(uSceneColor, 0)), vec2(1.0));
    vec2 uv = gl_FragCoord.xy / screen;
    vec2 depthUv = uv + ViewParams.ge_taaJitter.xy * vec2(0.5, -0.5);
    float depth = texture(uDepth, depthUv).r;
    if (depth > 0.000001)
    {
        vec2 ndc = vec2(depthUv.x * 2.0 - 1.0, 1.0 - depthUv.y * 2.0);
        vec4 sceneView = ViewParams.ge_invProj * vec4(ndc, depth, 1.0);
        float sceneDistance = abs(sceneView.z / max(abs(sceneView.w), 1e-7));
        alpha *= smoothstep(0.0, 0.08, sceneDistance - vMeta.w);
    }
    if (alpha <= 0.002)
        discard;

    vec3 toEye = normalize(ViewParams.ge_cameraPosRel.xyz - vPositionRel);
    float rClamped = min(d, 0.99);
    float nz = sqrt(max(1.0 - rClamped * rClamped, 0.08));

    vec3 camRight = normalize(vec3(ViewParams.ge_viewRel[0][0], ViewParams.ge_viewRel[1][0], ViewParams.ge_viewRel[2][0]));
    vec3 camUp = normalize(vec3(ViewParams.ge_viewRel[0][1], ViewParams.ge_viewRel[1][1], ViewParams.ge_viewRel[2][1]));
    vec3 beadN = normalize(toEye * nz + camRight * q.x * 0.85 + camUp * q.y * 0.85);

    // Exact 2-interface spherical Snell refraction projected into camera XY for the live scene backdrop.
    vec3 through = awSphereRefract(toEye, beadN);
    vec2 refrOffset = vec2(dot(through, camRight), -dot(through, camUp));
    vec2 refrUv = clamp(uv + refrOffset * (radius * 0.65) / screen, vec2(0.0), vec2(1.0));
    vec3 bg = textureLod(uSceneColor, uv, 0.0).rgb;
    vec3 refracted = textureLod(uSceneColor, refrUv, 0.0).rgb;

    vec3 positionWS = vPositionRel + GE_ViewOriginOf(ViewParams.ge_renderOrigin);
    vec3 skyIrr = max(GE_SkyLightIrradiance(GE_SkyLightAt(positionWS), vec3(0.0, 1.0, 0.0), 0.0), vec3(0.0));
    vec3 skyRad = max(RainLights.ambient.rgb * RainLights.ambient.w, vec3(0.0)) * 0.22 + skyIrr * 0.82;
    vec3 sunDir = dot(RainLights.direction.xyz, RainLights.direction.xyz) > 0.0
                      ? normalize(-RainLights.direction.xyz)
                      : vec3(0.0, 1.0, 0.0);
    vec3 sunRad = max(RainLights.color.rgb, vec3(0.0)) * RainLights.direction.w * 0.35;

    // Shared AllWeatherJS 2-interface spherical Snell bead lighting (freeShare = 1.0 in air).
    float preExp = max(GE_PreExposure(), 1e-6);
    vec3 beadRadiance = awShadeRefractiveBead(max(refracted / preExp, vec3(0.0)), beadN, toEye,
                                              vec3(0.0, 1.0, 0.0), sunDir, sunRad, skyRad, 1.0, 0.75) * preExp;
    vec3 radiance = max(refracted - bg, vec3(0.0)) * 0.7 + beadRadiance * 0.55;
    oColor = vec4(max(radiance, vec3(0.0)) * alpha, 0.0);
}
