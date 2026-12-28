#version 450

// Provenance: Adapted from dxu/water-shader-lab (docs/pond.mjs,
// commit bf1067cab3e03102cfd21e085b76300ed6147f71) under the MIT License
// (Copyright (c) 2026 dxu).

#include "Includes/view_params.glsl"
#include "Includes/view_origin.glsl"

layout(set = 0, binding = 0) uniform sampler2D uWaveField;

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

layout(location = 0) out vec2 vUv;
layout(location = 1) out vec3 vPosRel;
layout(location = 2) out vec2 vLocalXZ;
layout(location = 3) out vec3 vWaveData;
layout(location = 4) out float vEntrained;
layout(location = 5) out float vShoreFade;

void main()
{
    uint divs = max(1u, uint(uSW.GridShapeTime.x));
    uint quadIdx = uint(gl_VertexIndex) / 6u;
    uint corner = uint(gl_VertexIndex) % 6u;

    uint qx = quadIdx % divs;
    uint qz = quadIdx / divs;

    uvec2 offset = uvec2(0u);
    if (corner == 1u || corner == 3u)
        offset = uvec2(1u, 0u);
    else if (corner == 2u || corner == 4u)
        offset = uvec2(0u, 1u);
    else if (corner == 5u)
        offset = uvec2(1u, 1u);

    vec2 uv = vec2(float(qx + offset.x), float(qz + offset.y)) / float(divs);
    vec2 centered = uv * 2.0 - 1.0;
    vec2 localXZ = centered * uSW.ExtentsSin.xy;

    float bd = (uSW.GridShapeTime.y > 0.5)
        ? max(abs(centered.x), abs(centered.y))
        : length(centered);
    float feather = max(0.02, uSW.ExtentsSin.w);
    float shoreFade = 1.0 - smoothstep(max(0.0, 1.0 - feather * 2.5), 1.0, bd);

    // uWaveField stores (height, foam, dh/dx, dh/dz) in RGBA16F.
    vec4 field = textureLod(uWaveField, uv, 0.0);
    vec3 wave = vec3(field.r, field.b, field.a);
    float clock = uSW.GridShapeTime.z;
    float swellAmp = uSW.GridShapeTime.w;
    if (swellAmp > 0.0)
    {
        for (int i = 0; i < 3; ++i)
        {
            vec4 a = uSW.Swells[i];
            float phase = dot(localXZ, a.xy) + clock * a.z;
            wave += (a.w * swellAmp) * vec3(sin(phase), a.xy * cos(phase));
        }
    }
    wave *= uSW.Layers1.x * shoreFade;

    float cYaw = uSW.CenterYaw.w;
    float sYaw = uSW.ExtentsSin.z;
    vec2 worldOffsetXZ = vec2(cYaw * localXZ.x - sYaw * localXZ.y,
                              sYaw * localXZ.x + cYaw * localXZ.y);
    vec3 worldPos = vec3(uSW.CenterYaw.x + worldOffsetXZ.x,
                         uSW.CenterYaw.y + wave.x,
                         uSW.CenterYaw.z + worldOffsetXZ.y);
    vec3 posRel = worldPos - GE_ViewOrigin();

    vUv = uv;
    vPosRel = posRel;
    vLocalXZ = localXZ;
    vWaveData = wave;
    vEntrained = field.g;
    vShoreFade = shoreFade;
    gl_Position = ge_proj * ge_viewRel * vec4(posRel, 1.0);
}
