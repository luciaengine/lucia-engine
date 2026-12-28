#version 450

// Provenance: Adapted from dxu/water-shader-lab (docs/spray.mjs,
// commit bf1067cab3e03102cfd21e085b76300ed6147f71) under the MIT License
// (Copyright (c) 2026 dxu).

#include "Includes/view_params.glsl"
#include "Includes/view_origin.glsl"

struct DropletData
{
    vec4 PosLocalRadius; // xyz = local pos, w = radius
    vec4 VelStretch;     // xyz = velocity, w = stretch
    vec4 LustrePad;      // x = lustre
};

layout(std430, set = 0, binding = 2) readonly buffer Droplets
{
    DropletData droplets[];
};

layout(set = 0, binding = 8, std140) uniform ShallowWaterParams
{
    mat4 MirrorViewProjRel;
    vec4 CenterYaw;
    vec4 ExtentsSin;
    vec4 GridShapeTime;
    vec4 Layers0;
    vec4 Layers1;
    vec4 Layers2;
    vec4 AbsorptionPad;
    vec4 HazeDarkPad;
    vec4 HazeLightPad;
    vec4 OpeningBluePad;
    vec4 BodyPosRadius;
    vec4 SunDir;
    vec4 SunColor;
    vec4 SkyHorizon;
    vec4 SkyZenith;
    vec4 Swells[3];
    vec4 Winter;
    vec4 WaveLightParams;
    vec4 PlanarParams;
} uSW;

layout(location = 0) out vec3 vPosRel;
layout(location = 1) out vec3 vNormal;
layout(location = 2) out float vLustre;

vec3 SpherePoint(uint seg, uint ring)
{
    const float kTau = 6.28318530718;
    const float kPi = 3.14159265359;
    float phi = kTau * float(seg) / 6.0;
    float theta = kPi * float(ring) / 4.0;
    float y = cos(theta);
    float s = sin(theta);
    float taper = 1.0 + 0.15 * y - 0.08 * y * y;
    return vec3(taper * s * cos(phi), y, taper * s * sin(phi));
}

void main()
{
    const uint kSegs = 6u;
    uint quadIdx = uint(gl_VertexIndex) / 6u;
    uint corner = uint(gl_VertexIndex) % 6u;
    uint seg = quadIdx % kSegs;
    uint ring = quadIdx / kSegs;

    uint sOff = (corner == 1u || corner == 4u || corner == 5u) ? 1u : 0u;
    uint rOff = (corner == 2u || corner == 3u || corner == 5u) ? 1u : 0u;
    vec3 localPt = SpherePoint(seg + sOff, ring + rOff);
    vec3 localN = normalize(localPt);

    DropletData d = droplets[gl_InstanceIndex];
    float radius = max(d.PosLocalRadius.w, 0.0005);
    float stretch = max(d.VelStretch.w, 0.25);
    float width = radius / sqrt(stretch);
    float height = radius * stretch;

    vec3 dir = d.VelStretch.xyz;
    float speed = length(dir);
    vec3 up = (speed > 1.0e-5) ? (dir / speed) : vec3(0.0, 1.0, 0.0);
    vec3 refAxis = (abs(up.y) < 0.99) ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    vec3 right = normalize(cross(refAxis, up));
    vec3 forward = cross(up, right);

    vec3 scaled = localPt * vec3(width, height, width);
    vec3 localOffset = right * scaled.x + up * scaled.y + forward * scaled.z;
    vec3 nLocalScaled = localN / vec3(width, height, width);
    vec3 nLocal = normalize(right * nLocalScaled.x + up * nLocalScaled.y + forward * nLocalScaled.z);

    float cYaw = uSW.CenterYaw.w;
    float sYaw = uSW.ExtentsSin.z;
    vec3 lp = d.PosLocalRadius.xyz + localOffset;
    vec3 worldPos = vec3(
        uSW.CenterYaw.x + cYaw * lp.x - sYaw * lp.z,
        uSW.CenterYaw.y + lp.y,
        uSW.CenterYaw.z + sYaw * lp.x + cYaw * lp.z);
    vec3 worldN = normalize(vec3(
        cYaw * nLocal.x - sYaw * nLocal.z,
        nLocal.y,
        sYaw * nLocal.x + cYaw * nLocal.z));

    vec3 posRel = worldPos - GE_ViewOrigin();
    vPosRel = posRel;
    vNormal = worldN;
    vLustre = d.LustrePad.x;
    gl_Position = ge_proj * ge_viewRel * vec4(posRel, 1.0);
}
