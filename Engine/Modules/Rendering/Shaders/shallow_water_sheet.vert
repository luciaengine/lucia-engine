#version 450

// Provenance: Adapted from dxu/water-shader-lab (docs/sheets.mjs,
// commit bf1067cab3e03102cfd21e085b76300ed6147f71) under the MIT License
// (Copyright (c) 2026 dxu).

#include "Includes/view_params.glsl"
#include "Includes/view_origin.glsl"

struct SheetVertex
{
    vec4 PosLocalEdge; // xyz = local pos, w = edge margin
    vec4 NormalU;      // xyz = local normal, w = row u
    vec4 StretchPad;   // x = stretch
};

layout(std430, set = 0, binding = 2) readonly buffer SheetVertices
{
    SheetVertex vertices[];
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
layout(location = 2) out vec3 vFilm;

void main()
{
    const uint kAround = 96u;
    const uint kRows = 17u;
    const uint kPoints = kAround * kRows;
    const uint kQuadsPerSheet = kAround * (kRows - 1u);

    uint globalQuad = uint(gl_VertexIndex) / 6u;
    uint corner = uint(gl_VertexIndex) % 6u;
    uint sheetIdx = globalQuad / kQuadsPerSheet;
    uint localQuad = globalQuad % kQuadsPerSheet;
    uint row = localQuad / kAround;
    uint col = localQuad % kAround;
    uint nextCol = (col + 1u) % kAround;

    uint a = sheetIdx * kPoints + row * kAround + col;
    uint b = sheetIdx * kPoints + row * kAround + nextCol;
    uint c = a + kAround;
    uint d = b + kAround;

    uint idx = a;
    if (corner == 1u || corner == 4u)
        idx = b;
    else if (corner == 2u || corner == 3u)
        idx = c;
    else if (corner == 5u)
        idx = d;

    SheetVertex sv = vertices[idx];
    float cYaw = uSW.CenterYaw.w;
    float sYaw = uSW.ExtentsSin.z;
    vec3 lp = sv.PosLocalEdge.xyz;
    vec3 ln = sv.NormalU.xyz;

    vec3 worldPos = vec3(
        uSW.CenterYaw.x + cYaw * lp.x - sYaw * lp.z,
        uSW.CenterYaw.y + lp.y,
        uSW.CenterYaw.z + sYaw * lp.x + cYaw * lp.z);
    vec3 worldNormal = vec3(
        cYaw * ln.x - sYaw * ln.z,
        ln.y,
        sYaw * ln.x + cYaw * ln.z);

    vec3 posRel = worldPos - GE_ViewOrigin();
    vPosRel = posRel;
    vNormal = worldNormal;
    vFilm = vec3(sv.PosLocalEdge.w, sv.NormalU.w, sv.StretchPad.x);
    gl_Position = ge_proj * ge_viewRel * vec4(posRel, 1.0);
}
