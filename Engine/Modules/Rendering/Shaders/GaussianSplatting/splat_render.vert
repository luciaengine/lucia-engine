#version 450

// Instanced 3D Gaussian Splat billboard vertex shader (4 vertices per splat instance).

struct ProjectedSplatGPU
{
    vec2 centerPx;
    vec2 conicAB;
    vec4 colorOpacity;
    float conicC;
    float radiusPx;
    float reverseZDepth;
    float pad;
};

layout(std430, set = 0, binding = 0) readonly buffer ProjectedSplats { ProjectedSplatGPU projected[]; };
layout(std430, set = 0, binding = 1) readonly buffer SortedIndices { uint sortedIds[]; };

layout(push_constant) uniform SplatRenderPC {
    vec2 viewportSize;
} pc;

layout(location = 0) out vec2 vDeltaPx;
layout(location = 1) flat out vec3 vConic;
layout(location = 2) flat out vec4 vColorOpacity;
layout(location = 3) flat out float vReverseZDepth;

const vec2 kQuadCorners[4] = vec2[](
    vec2(-1.0, -1.0),
    vec2( 1.0, -1.0),
    vec2(-1.0,  1.0),
    vec2( 1.0,  1.0)
);

void main()
{
    uint splatId = sortedIds[gl_InstanceIndex];
    ProjectedSplatGPU s = projected[splatId];
    vec2 corner = kQuadCorners[gl_VertexIndex & 3];
    vec2 offsetPx = corner * s.radiusPx;
    vec2 posPx = s.centerPx + offsetPx;

    vec2 ndc = vec2(
        (posPx.x / pc.viewportSize.x) * 2.0 - 1.0,
        1.0 - (posPx.y / pc.viewportSize.y) * 2.0
    );

    gl_Position = vec4(ndc, s.reverseZDepth, 1.0);
    vDeltaPx = offsetPx;
    vConic = vec3(s.conicAB, s.conicC);
    vColorOpacity = s.colorOpacity;
    vReverseZDepth = s.reverseZDepth;
}
