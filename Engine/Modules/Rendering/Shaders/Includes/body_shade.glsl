// Ground-grid capsule ambient occlusion helpers.
// Matches Engine/Modules/Rendering/Source/Core/BodyShadeGrid.cpp.
// Adapted from RaySynapse engine/device/shaders/body-shade.slang
// (MIT License, Copyright (c) 2026 georgevibing and contributors,
//  https://github.com/georgevibing/raysynapse/tree/d1572622bc64f60a27dc20725aca8b873c279552).

#ifndef GE_BODY_SHADE_GLSL
#define GE_BODY_SHADE_GLSL

const float kBodyShadePi = 3.14159265359;
const uint kBodyShadeHeaderWords = 16u;
const uint kBodyShadeBodyWords = 16u;
const uint kBodyShadeCapsuleWords = 8u;

float BodyShadeSegmentDistance(vec3 a, vec3 b, vec3 p)
{
    vec3 axis = b - a;
    float aa = dot(axis, axis);
    float t = aa > 1e-8 ? clamp(dot(p - a, axis) / aa, 0.0, 1.0) : 0.0;
    return distance(p, a + axis * t);
}

float BodyShadeHiddenSky(vec3 a, vec3 b, float radius, vec3 p, vec3 n)
{
    vec3 axis = b - a;
    vec3 d = a - p;
    float len = length(axis);
    vec3 u = len > 1e-4 ? axis / len : vec3(0.0);
    float along = dot(d, u);
    vec3 nearest = d + u * clamp(-along, 0.0, len);
    float dist = max(length(nearest), 1e-4);
    float ball = max(0.0, dot(n, nearest) / dist) * min(1.0, (radius * radius) / (dist * dist));
    if (len <= 1e-4)
        return ball;

    vec3 across = d - along * u;
    float h = max(length(across), radius);
    float A = dot(n, across);
    float B = dot(n, u);
    float low = along - 0.5 * radius;
    float high = along + len + 0.5 * radius;
    if (B > 1e-4)
        low = max(low, -A / B);
    else if (B < -1e-4)
        high = min(high, -A / B);
    else if (A <= 0.0)
        return ball;
    if (high <= low)
        return ball;

    float h2 = h * h;
    float ql = h2 + low * low;
    float qh = h2 + high * high;
    float slab =
        (A * ((high / qh - low / ql) + (atan(high / h) - atan(low / h)) / h) / h2 +
         B * (1.0 / ql - 1.0 / qh)) *
        radius * h / kBodyShadePi;
    return clamp(max(slab, ball), 0.0, 1.0);
}

#endif // GE_BODY_SHADE_GLSL
