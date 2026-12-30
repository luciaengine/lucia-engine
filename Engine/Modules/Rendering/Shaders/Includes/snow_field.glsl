#ifndef GE_SNOW_FIELD_GLSL
#define GE_SNOW_FIELD_GLSL
// Live GPU snow track field, trunk-hollow wind moats, and powder state.
// Trunk hollow shaping adapted from dxu/wobble-fx (snow/docs/snow/drifts.mjs,
// MIT License, Copyright (c) 2026 dxu). See THIRD_PARTY_NOTICES.md.

layout(std140, set = 0, binding = 86) uniform SnowFieldUBO
{
    vec4 uTrackDomain; // x = centerX, y = centerZ, z = worldSizeMeters (0 if unbound), w = resolution
    vec4 uMeta;        // x = bindlessIndex + 1 (0 if unbound), y = trunk count, z = powder active, w = reserved
    vec4 uTrunks[16];  // x = worldX, y = worldZ, z = radiusMeters, w = weight
} SnowField;

// Wind-carved moat hollow around tree trunks with upwind lip and downwind lee tail.
float GE_SnowTrunkHollow(vec2 xz, vec2 windDir)
{
    int count = int(SnowField.uMeta.y);
    if (count <= 0)
        return 0.0;
    vec2 w = dot(windDir, windDir) > 1e-6 ? normalize(windDir) : vec2(0.93, 0.37);
    vec2 perp = vec2(-w.y, w.x);
    float delta = 0.0;
    for (int i = 0; i < 16; ++i)
    {
        if (i >= count)
            break;
        vec4 trunk = SnowField.uTrunks[i];
        if (trunk.w <= 0.0 || trunk.z <= 0.01)
            continue;
        vec2 rel = xz - trunk.xy;
        vec2 away = vec2(dot(rel, w), dot(rel, perp));
        float r = trunk.z;
        float dist = length(away);
        float d = dist / r;
        if (d > 9.0)
            continue;
        float front = smoothstep(0.6, -0.9, away.x / max(dist, 0.01));
        float moat = max(0.0, d - 0.95) / 0.55;
        float lipFront = (d - 2.0) / 0.55;
        float lipBack = (d - 0.85) / 0.38;
        float h = -0.14 * exp(-moat * moat) * (0.15 + 0.95 * front);
        h += 0.084 * exp(-lipFront * lipFront) * front;
        h += 0.077 * exp(-lipBack * lipBack) * (1.0 - front);
        float lee = smoothstep(-0.2, 0.9, d > 1e-4 ? away.x / r : 0.0);
        float along = away.x / r - 0.4;
        float past = 0.5 * (along + sqrt(along * along + 0.3));
        float side = away.y / r / (0.95 + 0.10 * past);
        h += 0.147 * lee * exp(-past * 0.42) * exp(-side * side) * smoothstep(9.0, 4.0, d);
        delta += h * trunk.w;
    }
    return delta;
}

// Samples persistent GPU track field (heightDelta, compaction, looseRim).
// Returns mask [0..1] indicating blend confidence inside the track domain.
float GE_SampleSnowTrackField(vec3 world, out vec3 outTrack)
{
    outTrack = vec3(0.0);
#if !defined(GE_COMPAT_PROFILE) && defined(GE_TEXTURE_ARRAYS_DECLARED)
    float domainSize = SnowField.uTrackDomain.z;
    if (domainSize <= 0.0 || SnowField.uMeta.x < 1.0)
        return 0.0;
    vec2 uv = (world.xz - SnowField.uTrackDomain.xy) / domainSize + 0.5;
    if (any(lessThanEqual(uv, vec2(0.0))) || any(greaterThanEqual(uv, vec2(1.0))))
        return 0.0;
    vec2 edge = min(uv, 1.0 - uv);
    float fade = smoothstep(0.0, 0.06, min(edge.x, edge.y));
    uint texIdx = uint(max(SnowField.uMeta.x - 1.0, 0.0));
    outTrack = textureLod(GE_BTEX_UNIFORM(texIdx, GE_TS_CLAMP), uv, 0.0).rgb;
    return fade;
#else
    return 0.0;
#endif
}

#endif // GE_SNOW_FIELD_GLSL
