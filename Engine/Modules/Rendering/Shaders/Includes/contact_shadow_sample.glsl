// Shared analytical 2D footprint contact-shadow sampling helper.
// contactMap stores R8_UNORM visibility (1.0 = unoccluded, 0.0 = fully darkened).
// boundsXZ = vec4(minX, minZ, 1.0 / (maxX - minX), 1.0 / (maxZ - minZ)).
// receiverParams = vec4(receiverY, heightTolerance, edgeFadeUV, strength).
float GE_SampleContactShadow(sampler2D contactMap, vec3 worldPos, vec4 boundsXZ, vec4 receiverParams)
{
    vec2 uv = (worldPos.xz - boundsXZ.xy) * boundsXZ.zw;
    if (uv.x <= 0.0 || uv.x >= 1.0 || uv.y <= 0.0 || uv.y >= 1.0)
        return 1.0;

    float heightDelta = abs(worldPos.y - receiverParams.x);
    float heightMask = 1.0 - smoothstep(receiverParams.y * 0.5, max(receiverParams.y, 1e-4), heightDelta);
    if (heightMask <= 0.0)
        return 1.0;

    float edgeFade = max(receiverParams.z, 1e-4);
    vec2 edge = smoothstep(vec2(0.0), vec2(edgeFade), uv) * smoothstep(vec2(0.0), vec2(edgeFade), 1.0 - uv);
    float mask = heightMask * edge.x * edge.y * clamp(receiverParams.w, 0.0, 1.0);
    float vis = textureLod(contactMap, uv, 0.0).r;
    return mix(1.0, vis, mask);
}
