#version 450
// Near-lens 3D faceted ice crystal grains (stars, broken arms, rimmed plates, and prism needles).
// Adapted from dxu/wobble-fx (snow/docs/snow/stars.mjs, MIT License, Copyright (c) 2026 dxu).
// See THIRD_PARTY_NOTICES.md.
#include "Includes/rain_streak_params.glsl"
#define GE_WEATHER_LIGHT RainLights
#define GE_WATER_WEATHER_VERTEX
#include "Includes/water_weather.glsl"
#include "Includes/snow_noise.glsl"
#include "Includes/view_origin.glsl"

layout(location = 0) out vec3 vPosRel;
layout(location = 1) flat out float vLuck;
layout(location = 2) flat out float vBright;
layout(location = 3) flat out float vFade;

const float kTwoPi = 6.2831853;
const float kPiOver3 = 1.04719755;

vec3 BladeVert(vec2 p0, vec2 p1, float halfW, float ridgeY, int vIdx)
{
    vec2 d = p1 - p0;
    float len = max(length(d), 1e-5);
    vec2 n = vec2(-d.y, d.x) * (halfW / len);
    // 2 triangles forming a ridged symmetric crystal blade.
    if (vIdx == 0) return vec3(p0.x, ridgeY, p0.y);
    if (vIdx == 1) return vec3(p0.x + n.x, 0.0, p0.y + n.y);
    if (vIdx == 2) return vec3(p1.x, ridgeY * 0.35, p1.y);
    if (vIdx == 3) return vec3(p0.x, ridgeY, p0.y);
    if (vIdx == 4) return vec3(p1.x, ridgeY * 0.35, p1.y);
    return vec3(p0.x - n.x, 0.0, p0.y - n.y);
}

bool StarVertex(int arms, int tri, int corner, out vec3 outPos)
{
    outPos = vec3(0.0);
    int arm = tri / 4;
    if (arm >= arms)
        return false;
    int sub = tri % 4;
    float a = float(arm) * kPiOver3;
    vec2 dir = vec2(cos(a), sin(a));
    if (sub < 2)
    {
        outPos = BladeVert(vec2(0.0), dir, 0.075, 0.045, sub * 3 + corner);
        return true;
    }
    int side = (sub == 2) ? 1 : -1;
    float b = a + float(side) * kPiOver3;
    vec2 base = dir * 0.48;
    vec2 tip = base + vec2(cos(b), sin(b)) * 0.38;
    vec2 perp = vec2(-sin(b), cos(b)) * 0.055;
    if (corner == 0) outPos = vec3(base.x, 0.032, base.y);
    else if (corner == 1) outPos = vec3(base.x + perp.x, 0.0, base.y + perp.y);
    else outPos = vec3(tip.x, 0.012, tip.y);
    return true;
}

bool PlateVertex(int tri, int corner, out vec3 outPos)
{
    outPos = vec3(0.0);
    int sector = tri / 3;
    if (sector >= 6)
        return false;
    int ring = tri % 3;
    float a = float(sector) * kPiOver3;
    float b = a + kPiOver3;
    vec2 ca = vec2(cos(a), sin(a));
    vec2 cb = vec2(cos(b), sin(b));
    if (ring == 0)
    {
        if (corner == 0) outPos = vec3(0.0, 0.035, 0.0);
        else if (corner == 1) outPos = vec3(ca.x * 0.60, 0.0, ca.y * 0.60);
        else outPos = vec3(cb.x * 0.60, 0.0, cb.y * 0.60);
        return true;
    }
    if (ring == 1)
    {
        if (corner == 0) outPos = vec3(ca.x * 0.60, 0.0, ca.y * 0.60);
        else if (corner == 1) outPos = vec3(ca.x * 0.85, 0.14, ca.y * 0.85);
        else outPos = vec3(cb.x * 0.85, 0.14, cb.y * 0.85);
        return true;
    }
    if (corner == 0) outPos = vec3(ca.x * 0.85, 0.14, ca.y * 0.85);
    else if (corner == 1) outPos = vec3(ca.x * 1.0, 0.0, ca.y * 1.0);
    else outPos = vec3(cb.x * 1.0, 0.0, cb.y * 1.0);
    return true;
}

bool NeedleVertex(int tri, int corner, out vec3 outPos)
{
    outPos = vec3(0.0);
    if (tri >= 12)
        return false;
    int face = tri / 2;
    int halfTri = tri % 2;
    float a = float(face) * kPiOver3;
    float b = a + kPiOver3;
    vec2 ra = vec2(cos(a), sin(a)) * 0.095;
    vec2 rb = vec2(cos(b), sin(b)) * 0.095;
    if (halfTri == 0)
    {
        if (corner == 0) outPos = vec3(-0.95, ra.x, ra.y);
        else if (corner == 1) outPos = vec3(0.95, ra.x * 0.85, ra.y * 0.85);
        else outPos = vec3(0.95, rb.x * 0.85, rb.y * 0.85);
        return true;
    }
    if (corner == 0) outPos = vec3(-0.95, ra.x, ra.y);
    else if (corner == 1) outPos = vec3(0.95, rb.x * 0.85, rb.y * 0.85);
    else outPos = vec3(-0.95, rb.x, rb.y);
    return true;
}

void main()
{
    vPosRel = vec3(0.0);
    vLuck = 0.0;
    vBright = 0.0;
    vFade = 0.0;
    gl_Position = vec4(2.0, 2.0, 2.0, 1.0);

    float depth = RainLights.uSnowCover.x * RainLights.uSnowOptics.w;
    float crystalGain = clamp(RainLights.uSnowCover.z * 0.55 + RainLights.uSnowOptics.y * 0.45, 0.0, 1.5);
    if (depth <= 0.01 || crystalGain <= 0.01)
        return;

    // 24 x 24 near-camera crystal lattice focused ahead of the eye.
    const int kAcross = 24;
    const float kCellRoom = 0.14;
    int kind = gl_InstanceIndex % 6;
    ivec2 localCell = ivec2(gl_InstanceIndex % kAcross, gl_InstanceIndex / kAcross) - kAcross / 2;
    vec3 origin = GE_ViewOriginOf(ViewParams.ge_renderOrigin);
    vec3 camWS = ViewParams.ge_cameraPosRel.xyz + origin;
    vec3 camFwd = -normalize(vec3(ViewParams.ge_viewRel[0][2], ViewParams.ge_viewRel[1][2], ViewParams.ge_viewRel[2][2]));
    vec2 focusXZ = camWS.xz + camFwd.xz * 1.1;
    ivec2 cell = localCell + ivec2(floor(focusXZ / kCellRoom));

    uint seed = GE_SnowCellSeed(cell + ivec2(kind * 5167, kind * 173));
    vec2 pXZ = (vec2(cell) + vec2(GE_SnowRand(seed), GE_SnowRand(seed))) * kCellRoom;
    float luck = GE_SnowRand(seed);
    float distEdge = length(pXZ - focusXZ) / (float(kAcross) * kCellRoom * 0.5);
    if (luck < smoothstep(0.45, 1.0, distEdge))
        return;

    float surfaceY;
    if (!GE_RainSurfaceHeight(pXZ, surfaceY))
        return;
    vec3 worldPos = vec3(pXZ.x, surfaceY + depth + 0.004, pXZ.y);
    float eyeDist = length(worldPos - camWS);
    float distFade = 1.0 - smoothstep(1.2, 3.6, eyeDist);
    if (distFade <= 0.01 || GE_RainSheltered(worldPos))
        return;

    int tri = gl_VertexIndex / 3;
    int corner = gl_VertexIndex % 3;
    vec3 local = vec3(0.0);
    bool keep = false;
    if (kind == 0) keep = StarVertex(6, tri, corner, local);
    else if (kind == 1) keep = StarVertex(3, tri, corner, local);
    else if (kind == 2) keep = StarVertex(2, tri, corner, local);
    else if (kind == 3) keep = StarVertex(1, tri, corner, local);
    else if (kind == 4) keep = PlateVertex(tri, corner, local);
    else keep = NeedleVertex(tri, corner, local);
    if (!keep)
        return;

    float size = (0.004 + 0.009 * pow(GE_SnowRand(seed), 2.5)) * mix(0.65, 1.15, clamp(depth / 0.12, 0.0, 1.0));
    if (kind == 4)
        size *= 0.72;
    vec3 upTilt = normalize(vec3(GE_SnowRand(seed) - 0.5, 0.75 + 0.5 * GE_SnowRand(seed), GE_SnowRand(seed) - 0.5));
    vec3 side = normalize(cross(upTilt, vec3(0.0, 0.1, 1.0)));
    vec3 ahead = cross(side, upTilt);
    float turn = GE_SnowRand(seed) * kTwoPi;
    float c = cos(turn);
    float s = sin(turn);
    vec3 q = vec3(local.x * c - local.z * s, local.y, local.x * s + local.z * c) * size;
    worldPos += side * q.x + upTilt * q.y + ahead * q.z;

    vPosRel = worldPos - origin;
    vLuck = luck;
    vBright = GE_SnowRand(seed);
    vFade = distFade * crystalGain * smoothstep(0.01, 0.04, depth) * (1.0 - smoothstep(0.45, 1.0, distEdge));

    vec4 clip = ViewParams.ge_proj * (ViewParams.ge_viewRel * vec4(vPosRel, 1.0));
    clip.xy -= ViewParams.ge_taaJitter.xy * clip.w;
    gl_Position = clip;
}
