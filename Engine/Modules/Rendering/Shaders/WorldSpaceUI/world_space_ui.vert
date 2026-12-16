#version 450

// Diegetic world-space UI quad vertex shader (4 vertices per quad instance via TriangleStrip).

layout(std140, set = 0, binding = 0) uniform WorldSpaceUIParams
{
    mat4 viewProjRel;
    vec4 centerRelWidth;   // xyz = panel center relative to render origin, w = width (meters)
    vec4 rightHeight;      // xyz = world right unit axis, w = height (meters)
    vec4 upLit;            // xyz = world up unit axis, w = lit flag (unused in unlit pass)
    vec4 tintOpacity;      // rgb = tint, a = opacity
    vec4 viewportSizePad;  // xy = render target pixel size
} ubo;

layout(location = 0) out vec2 vUv;
layout(location = 1) flat out float vReverseZDepth;

const vec2 kQuadCorners[4] = vec2[](
    vec2(-0.5,  0.5),
    vec2( 0.5,  0.5),
    vec2(-0.5, -0.5),
    vec2( 0.5, -0.5)
);

void main()
{
    vec2 corner = kQuadCorners[gl_VertexIndex & 3];
    vec3 worldRel = ubo.centerRelWidth.xyz
                  + ubo.rightHeight.xyz * (corner.x * ubo.centerRelWidth.w)
                  + ubo.upLit.xyz * (corner.y * ubo.rightHeight.w);

    vec4 clipPos = ubo.viewProjRel * vec4(worldRel, 1.0);
    gl_Position = clipPos;
    vReverseZDepth = clipPos.z / max(abs(clipPos.w), 1.0e-6);
    vUv = vec2(corner.x + 0.5, 0.5 - corner.y);
}
