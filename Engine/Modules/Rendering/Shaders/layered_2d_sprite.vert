#version 450

struct Layered2DSpriteGPU
{
    vec4 posSize;       // xy center, zw world size
    vec4 rotDepthPivot; // x=cos, y=sin, z=zDepth, w=unused
    vec4 uvRect;        // u0, v0, u1, v1
    vec4 tintColor;     // linear RGBA
};

layout(set = 0, binding = 0, std140) uniform Layered2DViewBlock
{
    mat4 viewProj;
} uView;

layout(std430, set = 0, binding = 1) readonly buffer SpritesBlock
{
    Layered2DSpriteGPU sprites[];
} uSprites;

layout(location = 0) out vec2 vUv;
layout(location = 1) out vec4 vTint;

void main()
{
    const vec2 corners[6] = vec2[6](
        vec2(-0.5, -0.5),
        vec2( 0.5, -0.5),
        vec2( 0.5,  0.5),
        vec2(-0.5, -0.5),
        vec2( 0.5,  0.5),
        vec2(-0.5,  0.5)
    );
    const vec2 cornerUvs[6] = vec2[6](
        vec2(0.0, 1.0),
        vec2(1.0, 1.0),
        vec2(1.0, 0.0),
        vec2(0.0, 1.0),
        vec2(1.0, 0.0),
        vec2(0.0, 0.0)
    );

    const Layered2DSpriteGPU s = uSprites.sprites[gl_InstanceIndex];
    const vec2 local = corners[gl_VertexIndex] * s.posSize.zw;
    const float c = s.rotDepthPivot.x;
    const float sn = s.rotDepthPivot.y;
    const vec2 rotated = vec2(local.x * c - local.y * sn, local.x * sn + local.y * c);
    const vec2 worldXy = s.posSize.xy + rotated;

    const vec2 uvT = cornerUvs[gl_VertexIndex];
    vUv = mix(s.uvRect.xy, s.uvRect.zw, uvT);
    vTint = s.tintColor;
    gl_Position = uView.viewProj * vec4(worldXy, s.rotDepthPivot.z, 1.0);
}
