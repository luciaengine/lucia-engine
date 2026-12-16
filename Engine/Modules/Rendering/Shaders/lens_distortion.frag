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
} pc;

// OpenCV Brown-Conrady optical lens distortion post-process pass.
// Evaluates normalized camera-plane coordinates and samples the rectilinear render target.
void main()
{
    if (pc.enabled == 0u)
    {
        oColor = texture(uSceneColor, vUV);
        return;
    }

    vec2 center = vec2(0.5 + pc.principalOffsetX, 0.5 + pc.principalOffsetY);
    float tanFov = max(pc.tanHalfFovY, 1e-4);
    float aspect = max(pc.aspectRatio, 1e-4);
    vec2 norm = vec2(
        (vUV.x - center.x) * 2.0 * tanFov * aspect,
        (vUV.y - center.y) * 2.0 * tanFov
    );

    float r2 = dot(norm, norm);
    float r4 = r2 * r2;
    float r6 = r4 * r2;
    float radial = 1.0 + pc.k1 * r2 + pc.k2 * r4 + pc.k3 * r6;

    vec2 distorted = vec2(
        norm.x * radial + 2.0 * pc.p1 * norm.x * norm.y + pc.p2 * (r2 + 2.0 * norm.x * norm.x),
        norm.y * radial + pc.p1 * (r2 + 2.0 * norm.y * norm.y) + 2.0 * pc.p2 * norm.x * norm.y
    );

    vec2 sampleUv = vec2(
        center.x + distorted.x / (2.0 * tanFov * aspect),
        center.y + distorted.y / (2.0 * tanFov)
    );

    if (sampleUv.x < 0.0 || sampleUv.x > 1.0 || sampleUv.y < 0.0 || sampleUv.y > 1.0)
    {
        oColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    oColor = texture(uSceneColor, sampleUv);
}
