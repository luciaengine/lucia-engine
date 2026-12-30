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
    ivec2 texSize = textureSize(uRavineHdr, 0);
    ivec2 maxCoord = max(texSize - ivec2(1), ivec2(0));
    vec2 texCoord = vUV * vec2(texSize);
    ivec2 nearest = clamp(ivec2(floor(texCoord)), ivec2(0), maxCoord);

    float tLocal = texelFetch(uRavineDepth, nearest, 0).r;
    if (!(tLocal > 0.0))
        discard;

    // Depth-aware 2x2 bilateral upsample so sky texels never bleed into foreground silhouettes.
    vec2 baseCoord = texCoord - vec2(0.5);
    ivec2 p0 = ivec2(floor(baseCoord));
    vec2 frac = clamp(baseCoord - vec2(p0), vec2(0.0), vec2(1.0));
    bool isSky = tLocal >= 100.0;
    float depthScale = max(0.25, tLocal * 0.15);

    ivec2 coords[4] = ivec2[4](
        clamp(p0, ivec2(0), maxCoord),
        clamp(p0 + ivec2(1, 0), ivec2(0), maxCoord),
        clamp(p0 + ivec2(0, 1), ivec2(0), maxCoord),
        clamp(p0 + ivec2(1, 1), ivec2(0), maxCoord));
    float bilinearW[4] = float[4](
        (1.0 - frac.x) * (1.0 - frac.y),
        frac.x * (1.0 - frac.y),
        (1.0 - frac.x) * frac.y,
        frac.x * frac.y);

    vec4 hdrSum = vec4(0.0);
    float wSum = 0.0;
    for (int i = 0; i < 4; ++i)
    {
        float td = texelFetch(uRavineDepth, coords[i], 0).r;
        if (!(td > 0.0) || ((td >= 100.0) != isSky))
            continue;
        float w = bilinearW[i];
        if (!isSky)
            w *= exp(-abs(td - tLocal) / depthScale);
        if (w <= 0.0)
            continue;
        hdrSum += texelFetch(uRavineHdr, coords[i], 0) * w;
        wSum += w;
    }

    vec4 hdrAlpha = (wSum > 1.0e-5) ? (hdrSum / wSum) : texelFetch(uRavineHdr, nearest, 0);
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
