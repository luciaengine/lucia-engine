#ifndef GE_SSGI_PROBE_COMMON_GLSL
#define GE_SSGI_PROBE_COMMON_GLSL

// Adapted from SamG-Coder/solstice (MIT License, Copyright (c) 2026 SamG-Coder).
// Sparse screen-space probe layout, R2 jitter, hemisphere stratification, L2 SH
// evaluation, and plane/normal surface weights for HZB screen-space Contact GI.

const uint GE_SSGI_PROBE_TILE = 8u;
const uint GE_SSGI_PROBE_RAYS = 4u;
const float GE_SSGI_PI = 3.14159265358979323846;
const float GE_SSGI_TAU = 6.28318530717958647692;
const float GE_SSGI_PLANE_SHARPNESS = 7000.0;
const float GE_SSGI_MATCH_FLOOR = 0.05;

struct GE_SsgiProbe
{
    vec4 position; // xyz = origin-relative position, w = 1.0 if valid else 0.0
    vec4 normal;   // xyz = world-space normal
    vec4 sh[9];    // xyz = L2 spherical harmonic coefficients
};

uvec2 GE_SsgiProbeGridSize(uvec2 res)
{
    return (max(res, uvec2(1u)) + uvec2(GE_SSGI_PROBE_TILE - 1u)) / GE_SSGI_PROBE_TILE;
}

float GE_SsgiHash12(uvec2 p, uint frameIndex)
{
    uvec3 q = uvec3(p, frameIndex) * uvec3(1597334673u, 3812015801u, 2798796415u);
    uint n = (q.x ^ q.y ^ q.z) * 1597334673u;
    n ^= (n >> 15u);
    return float(n & 0x00FFFFFFu) / 16777216.0;
}

vec2 GE_SsgiR2Sequence(uint index)
{
    const float a1 = 0.7548776662466927;
    const float a2 = 0.5698402909980532;
    return fract(vec2(0.5) + float(index + 1u) * vec2(a1, a2));
}

uvec2 GE_SsgiProbePixel(uvec2 tile, uvec2 res, uint frameIndex)
{
    vec2 jitter = fract(GE_SsgiR2Sequence(frameIndex) +
                        vec2(GE_SsgiHash12(tile, 17u), GE_SsgiHash12(tile, 53u)));
    uvec2 offset = clamp(uvec2(floor(jitter * float(GE_SSGI_PROBE_TILE))),
                         uvec2(0u), uvec2(GE_SSGI_PROBE_TILE - 1u));
    return min(tile * GE_SSGI_PROBE_TILE + offset, max(res, uvec2(1u)) - uvec2(1u));
}

vec3 GE_SsgiRayDirection(uvec2 tile, uvec2 rayCoord, vec3 normal, uint frameIndex)
{
    vec2 cellJitter = fract(GE_SsgiR2Sequence(frameIndex * 19u + rayCoord.y * 4u + rayCoord.x) +
                            vec2(GE_SsgiHash12(tile, frameIndex),
                                 GE_SsgiHash12(tile + uvec2(31u, 11u), frameIndex)));
    vec2 u = (vec2(rayCoord) + clamp(cellJitter, vec2(0.01), vec2(0.99))) / float(GE_SSGI_PROBE_RAYS);

    // Uniform upper hemisphere so each ray covers equal 2*PI / 16 solid angle.
    float cosTheta = clamp(u.x, 1.0e-3, 1.0);
    float sinTheta = sqrt(max(1.0 - cosTheta * cosTheta, 0.0));
    float phi = GE_SSGI_TAU * u.y;
    vec3 localDir = vec3(cos(phi) * sinTheta, sin(phi) * sinTheta, cosTheta);

    vec3 n = normalize(normal);
    vec3 up = abs(n.z) < 0.999 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
    vec3 tangent = normalize(cross(up, n));
    vec3 bitangent = cross(n, tangent);
    return normalize(tangent * localDir.x + bitangent * localDir.y + n * localDir.z);
}

vec3 GE_SsgiShIrradiance(GE_SsgiProbe probe, vec3 n)
{
    const float a0 = GE_SSGI_PI;
    const float a1 = GE_SSGI_TAU / 3.0;
    const float a2 = GE_SSGI_PI * 0.25;
    vec3 e = probe.sh[0].xyz * 0.282095 * a0;
    e += (probe.sh[1].xyz * n.y + probe.sh[2].xyz * n.z + probe.sh[3].xyz * n.x) * 0.488603 * a1;
    e += (probe.sh[4].xyz * n.x * n.y * 1.092548
        + probe.sh[5].xyz * n.y * n.z * 1.092548
        + probe.sh[6].xyz * (3.0 * n.z * n.z - 1.0) * 0.315392
        + probe.sh[7].xyz * n.x * n.z * 1.092548
        + probe.sh[8].xyz * (n.x * n.x - n.y * n.y) * 0.546274) * a2;
    return max(e, vec3(0.0));
}

float GE_SsgiSurfaceWeight(GE_SsgiProbe probe, vec3 posRel, vec3 normal, float invDistance)
{
    if (probe.position.w <= 0.5)
        return 0.0;
    vec3 offset = probe.position.xyz - posRel;
    float fromPixel = dot(offset, normal);
    float fromProbe = dot(offset, probe.normal.xyz);
    float offPlane = (fromPixel * fromPixel + fromProbe * fromProbe) * invDistance * invDistance;
    float facing = max(dot(probe.normal.xyz, normal) * 0.5 + 0.5, 0.0);
    return exp(-offPlane * GE_SSGI_PLANE_SHARPNESS) * facing * facing;
}

#endif
