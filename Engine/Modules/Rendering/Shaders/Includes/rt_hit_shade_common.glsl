#ifndef GE_RT_HIT_SHADE_COMMON_GLSL
#define GE_RT_HIT_SHADE_COMMON_GLSL

// Shared ray-tracing hit-shading utilities across hardware ray-query passes
// (DDGI, RTAO, RT Reflections, Path Tracing).

const float GE_RT_PI = 3.14159265358979323846;

vec3 GE_RtBarycentricWeights(vec2 bary)
{
    return vec3(max(0.0, 1.0 - bary.x - bary.y), bary.x, bary.y);
}

vec3 GE_RtInterpolateVec3(vec3 v0, vec3 v1, vec3 v2, vec2 bary)
{
    vec3 w = GE_RtBarycentricWeights(bary);
    return v0 * w.x + v1 * w.y + v2 * w.z;
}

vec2 GE_RtInterpolateVec2(vec2 v0, vec2 v1, vec2 v2, vec2 bary)
{
    vec3 w = GE_RtBarycentricWeights(bary);
    return v0 * w.x + v1 * w.y + v2 * w.z;
}

vec3 GE_RtTransformNormalWS(mat4 objectToWorld, vec3 localNormal)
{
    mat3 normalMat = transpose(inverse(mat3(objectToWorld)));
    return normalize(normalMat * localNormal);
}

vec3 GE_RtFresnelSchlick(float cosTheta, vec3 F0)
{
    float m = clamp(1.0 - cosTheta, 0.0, 1.0);
    float m2 = m * m;
    return F0 + (vec3(1.0) - F0) * (m2 * m2 * m);
}

float GE_RtDistributionGGX(float NdotH, float roughness)
{
    float a = max(roughness * roughness, 1e-4);
    float a2 = a * a;
    float denom = NdotH * NdotH * (a2 - 1.0) + 1.0;
    return a2 / max(GE_RT_PI * denom * denom, 1e-6);
}

float GE_RtGeometrySmithGGX(float NdotV, float NdotL, float roughness)
{
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    float ggxV = NdotV / max(NdotV * (1.0 - k) + k, 1e-5);
    float ggxL = NdotL / max(NdotL * (1.0 - k) + k, 1e-5);
    return ggxV * ggxL;
}

vec3 GE_RtEvaluateDirectPBR(vec3 N,
                            vec3 V,
                            vec3 L,
                            vec3 baseColor,
                            float metallic,
                            float roughness,
                            vec3 lightRadiance)
{
    float NdotL = max(dot(N, L), 0.0);
    if (NdotL <= 0.0) return vec3(0.0);

    float NdotV = max(dot(N, V), 1e-4);
    vec3 H = normalize(V + L);
    float NdotH = max(dot(N, H), 0.0);
    float VdotH = max(dot(V, H), 0.0);

    vec3 F0 = mix(vec3(0.04), baseColor, clamp(metallic, 0.0, 1.0));
    vec3 F = GE_RtFresnelSchlick(VdotH, F0);
    float D = GE_RtDistributionGGX(NdotH, roughness);
    float G = GE_RtGeometrySmithGGX(NdotV, NdotL, roughness);

    vec3 specular = (D * G * F) / max(4.0 * NdotV * NdotL, 1e-5);
    vec3 kD = (vec3(1.0) - F) * (1.0 - clamp(metallic, 0.0, 1.0));
    vec3 diffuse = kD * baseColor / GE_RT_PI;
    return (diffuse + specular) * lightRadiance * NdotL;
}

#endif // GE_RT_HIT_SHADE_COMMON_GLSL
