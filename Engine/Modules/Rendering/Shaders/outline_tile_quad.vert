#version 450

// Emits an 8x8-pixel tile quad for each active entry in tileList[] produced by
// outline_tile_classify.comp, preserving exact ViewportUV parity with fullscreen_noinput.vert.

layout(location = 0) out vec2 vUV;

layout(set = 0, binding = 1, std430) readonly buffer TileListBlock
{
    uint tileList[];
};

layout(push_constant) uniform Push
{
    vec4  uOutlineColor;
    vec2  uTexelSize;
    float uOutlineRadius;
    float uVisibleStrength;
    float uHiddenStrength;
    float uTargetWidth;
    float uTargetHeight;
    float uPad2;
} pc;

void main()
{
    uint packedTile = tileList[uint(gl_InstanceIndex)];
    uint tx = packedTile & 0xFFFFu;
    uint ty = packedTile >> 16u;

    vec2 targetSize = max(vec2(pc.uTargetWidth, pc.uTargetHeight), vec2(1.0));
    vec2 minPx = vec2(float(tx * 8u), float(ty * 8u));
    vec2 maxPx = min(minPx + vec2(8.0), targetSize);

    // Two CCW triangles: (0,0)-(1,0)-(1,1) and (0,0)-(1,1)-(0,1).
    const vec2 corners[6] = vec2[6](
        vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(1.0, 1.0),
        vec2(0.0, 0.0), vec2(1.0, 1.0), vec2(0.0, 1.0));
    vec2 c = corners[gl_VertexIndex % 6];
    vec2 px = mix(minPx, maxPx, c);
    vUV = px / targetSize;

    // ViewportUV y=0 maps to top of target (clip y=+1 under negative viewport height).
    gl_Position = vec4(vUV.x * 2.0 - 1.0, 1.0 - vUV.y * 2.0, 0.0, 1.0);
}
