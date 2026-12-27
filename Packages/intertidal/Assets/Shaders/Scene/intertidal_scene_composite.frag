#version 450

// Composites Intertidal's ray-marched linear HDR water and rock buffer directly into
// Lucia's main forward pass with per-pixel Reverse-Z depth writes and horizon fade.

layout(std140, set = 0, binding = 0) uniform IntertidalSceneUBO
{
    mat4 uViewProjRel;
    vec4 uEyeRelScale;    // xyz = camera eye relative to render origin, w = entity uniform scale
    vec4 uCamForwardTanX; // xyz = camera forward (world), w = tan(fovX/2)
    vec4 uCamRightTanY;   // xyz = camera right (world), w = tan(fovY/2)
    vec4 uCamUpExposure;  // xyz = camera up (world), w = linear exposure multiplier
} ubo;

layout(set = 0, binding = 1) uniform sampler2D uIntertidalHdr;
layout(set = 0, binding = 2) uniform sampler2D uIntertidalDepth;

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

void main()
{
    float tLocal = texture(uIntertidalDepth, vUV).r;
    if (!(tLocal > 0.0 && tLocal < 900.0))
        discard;

    vec3 rayDirW = normalize(
        ubo.uCamForwardTanX.xyz
        + ubo.uCamRightTanY.xyz * ((vUV.x * 2.0 - 1.0) * ubo.uCamForwardTanX.w)
        - ubo.uCamUpExposure.xyz * ((vUV.y * 2.0 - 1.0) * ubo.uCamRightTanY.w));

    vec3 hitRel = ubo.uEyeRelScale.xyz + rayDirW * (tLocal * ubo.uEyeRelScale.w);
    vec4 clip = ubo.uViewProjRel * vec4(hitRel, 1.0);
    if (clip.w <= 1.0e-5)
        discard;

    float revZ = clip.z / clip.w;
    if (!(revZ > 0.0 && revZ <= 1.0))
        discard;

    float alpha = 1.0 - smoothstep(18.0, 38.0, tLocal);
    if (alpha <= 0.002)
        discard;

    gl_FragDepth = revZ;
    vec3 hdr = max(texture(uIntertidalHdr, vUV).rgb, vec3(0.0));
    outColor = vec4(hdr * ubo.uCamUpExposure.w, alpha);
}
