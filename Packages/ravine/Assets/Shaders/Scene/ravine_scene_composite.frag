#version 450

// Composites Ravine's premultiplied linear HDR color and Euclidean ray distance directly into
// Lucia's main forward pass with per-pixel Reverse-Z depth writes and TAA jitter alignment.

layout(std140, set = 0, binding = 0) uniform RavineSceneUBO
{
    mat4 uViewProjRel;
    vec4 uEyeRelScale;    // xyz = camera eye relative to render origin, w = entity uniform scale
    vec4 uCamForwardTanX; // xyz = camera forward (world), w = tan(fovX/2)
    vec4 uCamRightTanY;   // xyz = camera right (world), w = tan(fovY/2)
    vec4 uCamUpExposure;  // xyz = camera up (world), w = linear exposure multiplier
    vec4 uJitterParams;   // xy = UV offset from jittered screen UV to unjittered Ravine UV
} ubo;

layout(set = 0, binding = 1) uniform sampler2D uRavineHdr;
layout(set = 0, binding = 2) uniform sampler2D uRavineDepth;

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

void main()
{
    vec2 sampleUV = clamp(vUV + ubo.uJitterParams.xy, vec2(0.0), vec2(1.0));
    ivec2 texSize = textureSize(uRavineHdr, 0);
    ivec2 maxCoord = max(texSize - ivec2(1), ivec2(0));
    vec2 texCoord = sampleUV * vec2(texSize);
    ivec2 nearest = clamp(ivec2(floor(texCoord)), ivec2(0), maxCoord);

    // Exact Porter-Duff premultiplied 2x2 bilinear upsample for smooth edges at fractional scale.
    vec2 baseCoord = texCoord - vec2(0.5);
    ivec2 p0 = ivec2(floor(baseCoord));
    vec2 frac = clamp(baseCoord - vec2(p0), vec2(0.0), vec2(1.0));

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

    vec4 hdrAlpha = vec4(0.0);
    float fgMinDepth = 1.0e9;
    bool hasFgDepth = false;
    for (int i = 0; i < 4; ++i)
    {
        vec4 tap = texelFetch(uRavineHdr, coords[i], 0);
        float td = texelFetch(uRavineDepth, coords[i], 0).r;
        hdrAlpha += tap * bilinearW[i];
        if (td > 0.0 && td < 100.0 && tap.a > 0.004)
        {
            fgMinDepth = min(fgMinDepth, td);
            hasFgDepth = true;
        }
    }

    float alpha = clamp(hdrAlpha.a, 0.0, 1.0);
    if (alpha <= 0.002)
        discard;

    float tLocal = hasFgDepth ? fgMinDepth : texelFetch(uRavineDepth, nearest, 0).r;
    if (!(tLocal > 0.0))
        discard;

    vec3 rayDirW = normalize(
        ubo.uCamForwardTanX.xyz
        + ubo.uCamRightTanY.xyz * ((sampleUV.x * 2.0 - 1.0) * ubo.uCamForwardTanX.w)
        - ubo.uCamUpExposure.xyz * ((sampleUV.y * 2.0 - 1.0) * ubo.uCamRightTanY.w));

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
