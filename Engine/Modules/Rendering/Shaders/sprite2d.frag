#version 450

layout(push_constant) uniform SpritePush
{
    vec4 InvExposure;
    uvec4 Batch; // x = first instance, y = shadow segment count
} uPush;

layout(set = 0, binding = 1) uniform sampler2D uAtlas;
// The sprite's tangent-space normal atlas, laid out like uAtlas. Bound to the
// atlas itself for sprites without one; only read when vSurface.z says so.
layout(set = 0, binding = 2) uniform sampler2D uNormal;

// Mirrors SpriteLight in SpriteRenderFeature.h (std430, 64 bytes).
struct SpriteLight
{
    vec4 PositionType;     // xyz = position relative to view origin, w = Components::LightType
    vec4 ColorRange;       // rgb = color times intensity, w = range (point/spot)
    vec4 DirectionFalloff; // xyz = direction the light shines, w = Components::LightFalloff
    vec4 SpotShadow;       // x = cos(inner), y = cos(outer), z = castShadows, w = shadowSoftness
};

layout(std430, set = 0, binding = 3) readonly buffer Lights
{
    SpriteLight uLights[];
};

// Mirrors SpriteShadowSegment in Shadow2D.h (std430, 32 bytes).
struct SpriteShadowSegment
{
    vec4 Endpoints; // (ax, ay, bx, by) relative to view origin
    vec4 Params;    // (minZ, maxZ, opacity, flags)
};

layout(std430, set = 0, binding = 4) readonly buffer ShadowSegments
{
    SpriteShadowSegment uShadows[];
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
const int kLightSpot = 2;
const int kLightAmbient = 3;
const int kFalloffPhysicalInverseSquare = 0;
const int kFalloffLinear = 1;
const float PI = 3.14159265359;
const float kRayEpsilon = 0.0001;
const float kParallelEpsilon = 0.000001;
const float kDirectionalRayLength = 1000.0;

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

bool RaySegmentIntersect2D(vec2 origin, vec2 target, vec2 segA, vec2 segB)
{
    const vec2 r = target - origin;
    const vec2 s = segB - segA;
    const float denom = r.x * s.y - r.y * s.x;
    if (abs(denom) < kParallelEpsilon)
        return false;
    const vec2 qp = segA - origin;
    const float t = (qp.x * s.y - qp.y * s.x) / denom;
    const float u = (qp.x * r.y - qp.y * r.x) / denom;
    return t > kRayEpsilon && t < 1.0 - kRayEpsilon && u >= 0.0 && u <= 1.0;
}

float TraceVisibilitySingleRay(vec2 receiverXY, float receiverZ, vec2 targetXY, uint shadowCount)
{
    float visibility = 1.0;
    for (uint i = 0u; i < shadowCount; ++i)
    {
        const SpriteShadowSegment seg = uShadows[i];
        if (receiverZ < seg.Params.x || receiverZ > seg.Params.y)
            continue;
        const float opacity = clamp(seg.Params.z, 0.0, 1.0);
        if (opacity <= 0.0)
            continue;
        if (RaySegmentIntersect2D(receiverXY, targetXY, seg.Endpoints.xy, seg.Endpoints.zw))
        {
            visibility *= (1.0 - opacity);
            if (visibility <= kRayEpsilon)
                return 0.0;
        }
    }
    return visibility;
}

float ShadowVisibility2D(vec2 receiverXY, float receiverZ, SpriteLight light, int type)
{
    const uint shadowCount = uPush.Batch.y;
    if (light.SpotShadow.z < 0.5 || shadowCount == 0u)
        return 1.0;

    vec2 targetXY = light.PositionType.xy;
    vec2 toLight = vec2(0.0);
    const bool isDirectional = (type != kLightPoint && type != kLightSpot);
    if (isDirectional)
    {
        const vec2 dirXY = light.DirectionFalloff.xy;
        const float len = length(dirXY);
        if (len < kParallelEpsilon)
            return 1.0;
        toLight = -dirXY / len;
        targetXY = receiverXY + toLight * kDirectionalRayLength;
        return TraceVisibilitySingleRay(receiverXY, receiverZ, targetXY, shadowCount);
    }

    const vec2 delta = light.PositionType.xy - receiverXY;
    const float dist = length(delta);
    if (dist < kParallelEpsilon)
        return 1.0;
    toLight = delta / dist;

    const float softness = max(0.0, light.SpotShadow.w);
    if (softness <= kRayEpsilon)
        return TraceVisibilitySingleRay(receiverXY, receiverZ, targetXY, shadowCount);

    const vec2 perp = vec2(-toLight.y, toLight.x);
    float sum = 0.0;
    sum += TraceVisibilitySingleRay(receiverXY, receiverZ, targetXY - perp * softness, shadowCount);
    sum += TraceVisibilitySingleRay(receiverXY, receiverZ, targetXY - perp * (softness * 0.5), shadowCount);
    sum += TraceVisibilitySingleRay(receiverXY, receiverZ, targetXY, shadowCount);
    sum += TraceVisibilitySingleRay(receiverXY, receiverZ, targetXY + perp * (softness * 0.5), shadowCount);
    sum += TraceVisibilitySingleRay(receiverXY, receiverZ, targetXY + perp * softness, shadowCount);
    return sum * 0.2;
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
        if (type == kLightPoint || type == kLightSpot)
        {
            const vec3 delta = light.PositionType.xyz - vPosition;
            const float distanceSquared = dot(delta, delta);
            const float range = max(light.ColorRange.w, 0.0001);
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

            if (type == kLightSpot)
            {
                const float cosTheta = dot(-L, normalize(light.DirectionFalloff.xyz));
                const float cosInner = light.SpotShadow.x;
                const float cosOuter = light.SpotShadow.y;
                attenuation *= smoothstep(cosOuter, max(cosInner, cosOuter + 0.0001), cosTheta);
            }
        }
        else
        {
            L = -normalize(light.DirectionFalloff.xyz);
        }
        if (attenuation <= 0.0)
            continue;
        const float shadow = ShadowVisibility2D(vPosition.xy, vPosition.z, light, type);
        irradiance += light.ColorRange.rgb * max(dot(N, L), 0.0) * attenuation * shadow;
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
