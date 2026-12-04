#version 450

layout(set = 0, binding = 1) uniform sampler2D uAtlas;
// The sprite's tangent-space normal atlas, laid out like uAtlas. Bound to the
// atlas itself for sprites without one; only read when vSurface.z says so.
layout(set = 0, binding = 2) uniform sampler2D uNormal;

// Mirrors SpriteLight in SpriteRenderFeature.h (std430, 48 bytes).
struct SpriteLight
{
    vec4 PositionType;     // xyz = point position relative to this view's render origin, w = Components::LightType
    vec4 ColorRange;       // rgb = colour times intensity, w = range (point)
    vec4 DirectionFalloff; // xyz = direction the light shines (directional), w = Components::LightFalloff
};

layout(std430, set = 0, binding = 3) readonly buffer Lights
{
    SpriteLight uLights[];
};

layout(location = 0) in vec2 vUV;
layout(location = 1) in vec4 vTint;
layout(location = 2) in vec3 vPosition;
layout(location = 3) in vec3 vTangent;
layout(location = 4) in vec3 vBitangent;
layout(location = 5) in vec3 vNormal;
// x = lit, y = normal strength, z = has a normal map, w = light count.
layout(location = 6) flat in vec4 vSurface;
layout(location = 7) flat in vec4 vFrameBounds;

layout(location = 0) out vec4 outColor;

// Components::LightType and Components::LightFalloff values the lights carry.
const int kLightPoint = 1;
const int kLightAmbient = 3;
const int kFalloffPhysicalInverseSquare = 0;
const int kFalloffLinear = 1;
const float PI = 3.14159265359;

// Sample within base-level texel centers. Mipmapped atlases need padded frames.
vec4 SampleFrame(sampler2D source)
{
    const vec2 halfTexel = 0.5 / vec2(textureSize(source, 0));
    const vec2 inset = min(halfTexel, (vFrameBounds.zw - vFrameBounds.xy) * 0.5);
    const vec2 uv = clamp(vUV, vFrameBounds.xy + inset, vFrameBounds.zw - inset);
    return textureGrad(source, uv, dFdx(vUV), dFdy(vUV));
}

vec3 SurfaceNormal()
{
    vec2 tilt = vec2(0.0);
    if (vSurface.z > 0.5 && vSurface.y > 0.0)
        tilt = (SampleFrame(uNormal).xy * 2.0 - 1.0) * vSurface.y;
    const vec3 n = vec3(tilt, sqrt(max(0.0001, 1.0 - dot(tilt, tilt))));
    return normalize(normalize(vTangent) * n.x + normalize(vBitangent) * n.y + normalize(vNormal) * n.z);
}

// Irradiance the frame's lights deliver to a surface facing N at vPosition.
vec3 Irradiance(vec3 N)
{
    vec3 irradiance = vec3(0.0);
    const int count = int(vSurface.w);
    for (int i = 0; i < count; ++i)
    {
        const SpriteLight light = uLights[i];
        const int type = int(light.PositionType.w);
        if (type == kLightAmbient)
        {
            irradiance += light.ColorRange.rgb;
            continue;
        }
        vec3 L;
        float attenuation = 1.0;
        if (type == kLightPoint)
        {
            const vec3 delta = light.PositionType.xyz - vPosition;
            const float distanceSquared = dot(delta, delta);
            const float range = light.ColorRange.w;
            if (distanceSquared >= range * range)
                continue;
            const float distanceToLight = sqrt(distanceSquared);
            L = delta / max(distanceToLight, 0.0001);
            const float rangeFade = max(0.0, 1.0 - distanceToLight / range);
            const int falloff = int(light.DirectionFalloff.w);
            if (falloff == kFalloffLinear)
                attenuation = rangeFade;
            else if (falloff == kFalloffPhysicalInverseSquare)
                attenuation = rangeFade * rangeFade / max(distanceSquared, 0.01);
            else
                attenuation = rangeFade * rangeFade;
        }
        else
            L = -normalize(light.DirectionFalloff.xyz);

        irradiance += light.ColorRange.rgb * max(dot(N, L), 0.0) * attenuation;
    }
    return irradiance;
}

void main()
{
    // No discard: the pass attaches no depth and writes none, so a transparent
    // texel already contributes nothing under SrcAlpha blending.
    outColor = SampleFrame(uAtlas) * vTint;
    if (vSurface.x > 0.5)
        outColor.rgb *= Irradiance(SurfaceNormal()) / PI;
}
