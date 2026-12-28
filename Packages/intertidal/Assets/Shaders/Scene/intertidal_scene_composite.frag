#version 450

// Composites Intertidal's packed linear HDR water/foam/spray and ray-distance buffer
// directly into Lucia's forward pass (with per-pixel Reverse-Z depth writes) or post-Ocean
// LateTransparent pass (depth-tested in-shader against pre-ocean opaque ge_sceneDepthTex).
// Alpha is computed per mode by Intertidal's scenePack pass (quintic rounded feather in
// WholeOcean / Lucia-Ocean overlay mode, rectangular box feather in SceneIntersection,
// distant horizon fade in BasaltCove).

layout(std140, set = 0, binding = 0) uniform IntertidalSceneUBO
{
    mat4 uViewProjRel;
    vec4 uEyeRelScale;    // xyz = camera eye relative to render origin, w = entity uniform scale
    vec4 uCamForwardTanX; // xyz = camera forward (world), w = tan(fovX/2)
    vec4 uCamRightTanY;   // xyz = camera right (world), w = tan(fovY/2)
    vec4 uCamUpExposure;  // xyz = camera up (world), w = linear exposure multiplier
    vec4 uPostOceanParams;// x = usePreOceanDepthTest (0 or 1), y = vpW, z = vpH, w = 0
} ubo;

layout(set = 0, binding = 1) uniform sampler2D uIntertidalHdr;
layout(set = 0, binding = 2) uniform sampler2D uIntertidalDepth;
layout(set = 0, binding = 3) uniform sampler2D ge_sceneDepthTex;

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

void main()
{
    float tLocal = texture(uIntertidalDepth, vUV).r;
    if (!(tLocal > 0.0 && tLocal < 900.0))
        discard;

    vec4 hdrAlpha = texture(uIntertidalHdr, vUV);
    float alpha = clamp(hdrAlpha.a, 0.0, 1.0);
    if (alpha <= 0.002)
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

    if (ubo.uPostOceanParams.x > 0.5)
    {
        ivec2 depthSize = textureSize(ge_sceneDepthTex, 0);
        vec2 screenUV = (depthSize.x > 1 && depthSize.y > 1)
            ? (gl_FragCoord.xy / vec2(depthSize))
            : (gl_FragCoord.xy / max(ubo.uPostOceanParams.yz, vec2(1.0)));
        float opaqueRevZ = texture(ge_sceneDepthTex, screenUV).r;
        if (opaqueRevZ > 0.00001 && revZ < opaqueRevZ)
            discard;
    }

    gl_FragDepth = revZ;
    outColor = vec4(max(hdrAlpha.rgb, vec3(0.0)) * ubo.uCamUpExposure.w, alpha);
}
