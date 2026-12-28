#version 450

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oColor;

layout(set = 0, binding = 0) uniform sampler2D uSceneColor;

layout(push_constant) uniform LensDistortionPC {
    float k1;
    float k2;
    float k3;
    float p1;
    float p2;
    float principalOffsetX;
    float principalOffsetY;
    float aspectRatio;
    float tanHalfFovY;
    uint  enabled;
    uint  fisheyeEnabled;
    uint  fisheyeModel;
    float fisheyeStrength;
    uint  fisheyeCircular;
    float pad0;
    float pad1;
} pc;

float FisheyeRadiusFromAngle(float theta, uint model)
{
    if (model == 1u)
        return 2.0 * sin(0.5 * theta); // Equisolid
    if (model == 2u)
        return 2.0 * tan(0.5 * theta); // Stereographic
    if (model == 3u)
        return sin(theta);             // Orthographic
    return theta;                      // Equidistant
}

float FisheyeAngleFromRadius(float q, uint model)
{
    if (model == 1u)
        return 2.0 * asin(clamp(0.5 * q, 0.0, 0.9999)); // Equisolid
    if (model == 2u)
        return 2.0 * atan(max(0.5 * q, 0.0));           // Stereographic
    if (model == 3u)
        return asin(clamp(q, 0.0, 0.9999));             // Orthographic
    return clamp(q, 0.0, 1.56);                         // Equidistant
}

// OpenCV Brown-Conrady optical lens distortion and fisheye projection post-process pass.
// Evaluates normalized camera-plane coordinates and samples the rectilinear render target.
void main()
{
    bool hasFisheye = (pc.fisheyeEnabled != 0u) && (pc.fisheyeStrength > 1e-4);
    if (pc.enabled == 0u && !hasFisheye)
    {
        oColor = textureLod(uSceneColor, vUV, 0.0);
        return;
    }

    vec2 center = vec2(0.5 + pc.principalOffsetX, 0.5 + pc.principalOffsetY);
    float tanFov = max(pc.tanHalfFovY, 1e-4);
    float aspect = max(pc.aspectRatio, 1e-4);
    vec2 p = vec2((vUV.x - center.x) * 2.0 * aspect, (vUV.y - center.y) * 2.0);
    vec2 norm = p * tanFov;
    float circleMask = 1.0;

    if (hasFisheye)
    {
        float s = clamp(pc.fisheyeStrength, 0.0, 1.0);
        float r = length(p);
        float rRef = (pc.fisheyeCircular != 0u) ? min(1.0, aspect) : sqrt(aspect * aspect + 1.0);
        float alphaRef = atan(tanFov * rRef);
        float gMax = max(FisheyeRadiusFromAngle(alphaRef, pc.fisheyeModel), 1e-5);
        float clampedR = (pc.fisheyeCircular != 0u) ? min(r, rRef) : r;
        float q = (clampedR / max(rRef, 1e-5)) * gMax;
        float theta = FisheyeAngleFromRadius(q, pc.fisheyeModel);
        float rSrc = tan(min(theta, 1.56));
        vec2 uFish = (r > 1e-6) ? (p * (rSrc / r)) : vec2(0.0);
        norm = mix(norm, uFish, s);

        if (pc.fisheyeCircular != 0u)
        {
            float vpH = max(float(textureSize(uSceneColor, 0).y), 1.0);
            float edgeSoft = 2.0 / vpH;
            float disc = 1.0 - smoothstep(rRef - edgeSoft, rRef + edgeSoft, r);
            circleMask = mix(1.0, disc, smoothstep(0.0, 0.25, s));
            // Subtle natural optical vignette toward the rim of the circular image.
            float rim01 = clamp(r / max(rRef, 1e-5), 0.0, 1.0);
            float cosFalloff = mix(1.0, 1.0 - 0.16 * rim01 * rim01 * rim01, s);
            circleMask *= cosFalloff;
            if (circleMask <= 0.001)
            {
                oColor = vec4(0.0, 0.0, 0.0, 1.0);
                return;
            }
        }
    }

    vec2 distorted = norm;
    if (pc.enabled != 0u)
    {
        float r2 = dot(norm, norm);
        float r4 = r2 * r2;
        float r6 = r4 * r2;
        float radial = 1.0 + pc.k1 * r2 + pc.k2 * r4 + pc.k3 * r6;
        distorted = vec2(
            norm.x * radial + 2.0 * pc.p1 * norm.x * norm.y + pc.p2 * (r2 + 2.0 * norm.x * norm.x),
            norm.y * radial + pc.p1 * (r2 + 2.0 * norm.y * norm.y) + 2.0 * pc.p2 * norm.x * norm.y
        );
    }

    vec2 sampleUv = vec2(
        center.x + distorted.x / (2.0 * tanFov * aspect),
        center.y + distorted.y / (2.0 * tanFov)
    );

    if (sampleUv.x < 0.0 || sampleUv.x > 1.0 || sampleUv.y < 0.0 || sampleUv.y > 1.0)
    {
        oColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    vec3 col = textureLod(uSceneColor, sampleUv, 0.0).rgb * circleMask;
    oColor = vec4(col, 1.0);
}
