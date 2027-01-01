#version 450
layout(location = 0) in vec2 uv;
#ifndef ISLAND_DEPTH
layout(location = 0) out vec4 color;
#endif
#ifdef ISLAND_NORMALS
#include "Includes/octahedral_normal.glsl"
layout(location = 1) out vec4 normalRoughness;
layout(location = 2) out vec4 specularWeight;
layout(location = 3) out vec4 specularRadiance;
layout(set = 0, binding = 4) uniform sampler2D islandInfo;
#endif
#ifdef ISLAND_AO
layout(set = 0, binding = 5) uniform sampler2D ge_gtaoTex;
#endif
#ifdef ISLAND_BLEND
#ifdef ISLAND_NORMALS
layout(location = 4) out uint surfaceBlendId;
#else
layout(location = 1) out uint surfaceBlendId;
#endif
#endif
layout(set = 0, binding = 0, std140) uniform IslandParams
{
    vec4 projection;
    vec4 display;
    vec4 eyeRel;
    vec4 right;
    vec4 up;
    vec4 forward;
    vec4 localRight;
    vec4 localUp;
    vec4 localForward;
};
layout(set = 0, binding = 1) uniform sampler2D islandColor;
layout(set = 0, binding = 2) uniform sampler2D islandDepth;
layout(set = 0, binding = 3, std140) uniform IslandFogBlock
{
#include "Includes/height_fog_params_fields.glsl"
} HeightFogParams;
// Shadeland's painted horizon is constant. The shared fog code also accepts a sky LUT.
#define GE_HEIGHT_FOG_BACKDROP islandColor
#include "Includes/height_fog_term.glsl"
// The island shader has already painted the display colors. Undo the
// default Neutral curve before compositing in scene space so its toe does
// not darken them twice. Cap the highlight inverse near white, where it
// would otherwise turn paper and foam into unbounded bloom sources.
vec3 neutralInput(vec3 painted)
{
    float high = max(painted.r, max(painted.g, painted.b));
    if (high > .76)
    {
        float peak = .52 + .0576 / max(1. - high, .06);
        painted = max(vec3(0.), painted + (painted - high) * (.15 * (peak - high))) * (peak / high);
    }
    float low = max(0., min(painted.r, min(painted.g, painted.b)));
    return painted + (low < .04 ? .4 * sqrt(low) - low : .04);
}

void main()
{
    float z = texture(islandDepth, uv).r;
    if (display.y == 0.0 && z >= 1.0) discard;
    // The island stores conventional depth. Reproject axial distance into the active reverse-Z camera.
    float inverseDistance = mix(projection.x, projection.y, z);
    gl_FragDepth = z >= 1.0 ? 0.0 : clamp(projection.z + projection.w * inverseDistance, 0.0, 1.0);
#ifdef ISLAND_DEPTH
    if (z >= 1.0) discard;
#else
    vec4 paint = texture(islandColor, uv);
    vec3 surface = eyeRel.w > 0. ? neutralInput(paint.rgb) : paint.rgb;
#ifdef ISLAND_BLEND
    // Procedural paint does not belong to an authored surface blend group.
    surfaceBlendId = 0u;
#endif
#ifdef ISLAND_AO
    if (z < 1.0)
        surface *= mix(1.0, clamp(texture(ge_gtaoTex, uv).a, 0.0, 1.0), 0.6);
#endif
#ifdef ISLAND_NORMALS
    vec4 info = texture(islandInfo, uv);
    vec3 n = GE_OctDecode(info.xy).xzy;
    vec3 normalVS = normalize(vec3(dot(localRight.xyz, n), dot(localUp.xyz, n), dot(localForward.xyz, n)));
    vec3 eyeRay = normalize(vec3((uv * 2.0 - 1.0) * vec2(length(right.xyz), length(up.xyz)), 1.0));
    vec2 reflected = GE_OctEncode(reflect(eyeRay, normalVS));
    bool sea = info.a < 0.5 && z < 1.0;
    normalRoughness = vec4(GE_OctEncode(normalVS), sea ? 0.24 : 0.86, 0.0);
    // The sea already carries painted reflections. Supply the existing incident
    // radiance so a screen-space hit replaces its share of the painted lobe.
    specularWeight = vec4(vec3(sea ? mix(0.02, 0.5, info.b) : 0.0), reflected.x);
    specularRadiance = vec4(surface * display.x, reflected.y);
#endif
    if (display.z > 0.0 && paint.a > 0.0)
    {
        vec2 ndc = uv * 2.0 - 1.0;
        vec3 ray = forward.xyz + right.xyz * ndc.x + up.xyz * ndc.y;
        float distanceWS = length(ray) * display.w / inverseDistance;
        vec3 scattering;
        float transmission;
        if (z >= 1.0)
            GE_HeightFogSky(eyeRel.xyz, normalize(ray), distanceWS, uv, scattering, transmission);
        else
            GE_HeightFogSurface(eyeRel.xyz, normalize(ray), distanceWS, uv, scattering, transmission);
        // Underwater scattering replaces atmospheric fog for submerged views.
        surface = mix(surface, surface * transmission + scattering, paint.a);
    }
    color = vec4(surface * display.x, 1.0);
#endif
}
