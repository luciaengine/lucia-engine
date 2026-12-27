#version 450

// Composites Ravine's rendered linear HDR color and Euclidean ray distance directly into
// Lucia's main forward pass with per-pixel Reverse-Z depth writes.

layout(std140, set = 0, binding = 0) uniform RavineSceneUBO
{
    mat4 uViewProjRel;
    vec4 uEyeRelScale;    // xyz = camera eye relative to render origin, w = entity uniform scale
    vec4 uCamForwardTanX; // xyz = camera forward (world), w = tan(fovX/2)
    vec4 uCamRightTanY;   // xyz = camera right (world), w = tan(fovY/2)
    vec4 uCamUpExposure;  // xyz = camera up (world), w = linear exposure multiplier
} ubo;

layout(set = 0, binding = 1) uniform sampler2D uRavineHdr;
layout(set = 0, binding = 2) uniform sampler2D uRavineDepth;

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

void main()
{
    float tLocal = texture(uRavineDepth, vUV).r;
    if (!(tLocal > 0.0))
        discard;

    vec4 hdrAlpha = texture(uRavineHdr, vUV);
    float alpha = clamp(hdrAlpha.a, 0.0, 1.0);
    if (alpha <= 0.002)
        discard;

    vec3 rayDirW = normalize(
        ubo.uCamForwardTanX.xyz
        + ubo.uCamRightTanY.xyz * ((vUV.x * 2.0 - 1.0) * ubo.uCamForwardTanX.w)
        - ubo.uCamUpExposure.xyz * ((vUV.y * 2.0 - 1.0) * ubo.uCamRightTanY.w));

    float revZ = 1.0e-6;
    if (tLocal < 100.0)
    {
        vec3 hitRel = ubo.uEyeRelScale.xyz + rayDirW * (tLocal * ubo.uEyeRelScale.w);
        vec4 clip = ubo.uViewProjRel * vec4(hitRel, 1.0);
        if (clip.w <= 1.0e-5)
            discard;
        revZ = clip.z / clip.w;
        if (!(revZ > 0.0 && revZ <= 1.0))
            discard;
    }

    gl_FragDepth = revZ;
    outColor = vec4(max(hdrAlpha.rgb, vec3(0.0)) * ubo.uCamUpExposure.w, alpha);
}
