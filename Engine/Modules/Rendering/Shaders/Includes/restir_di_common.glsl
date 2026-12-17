#ifndef GE_RESTIR_DI_COMMON_GLSL
#define GE_RESTIR_DI_COMMON_GLSL

#include "Includes/world_pos_depth.glsl"

const uint kRestirInvalidLight = 0xFFFFFFFFu;

struct RestirLight
{
#include "light_packed_fields.glsl"
};

struct RestirReservoir
{
    uint lightIndex;
    uint sampleCountM;
    float weightSum;
    float targetPdf;
    float unbiasedWeightW;
    float samplePosX;
    float samplePosY;
    float samplePosZ;
};

RestirReservoir GE_RestirEmptyReservoir()
{
    RestirReservoir r;
    r.lightIndex = kRestirInvalidLight;
    r.sampleCountM = 0u;
    r.weightSum = 0.0;
    r.targetPdf = 0.0;
    r.unbiasedWeightW = 0.0;
    r.samplePosX = 0.0;
    r.samplePosY = 0.0;
    r.samplePosZ = 0.0;
    return r;
}

uint GE_RestirPcgNext(inout uint state)
{
    state = state * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

float GE_RestirRand01(inout uint state)
{
    return float(GE_RestirPcgNext(state) & 0x00FFFFFFu) / 16777216.0;
}

uint GE_RestirSeed(uvec2 pixel, uint frameIndex, uint salt)
{
    uint s = (pixel.x * 1973u) ^ (pixel.y * 9277u) ^ (frameIndex * 26699u) ^ salt;
    GE_RestirPcgNext(s);
    return s;
}

vec3 GE_RestirEvalBrdf(vec3 normal, vec3 viewDir, vec3 lightDir, vec3 albedo, float metallic, float roughness,
                       bool enableSpecular)
{
    const float met = clamp(metallic, 0.0, 1.0);
    const vec3 diffuse = albedo * (1.0 - met) * 0.318309886;
    if (!enableSpecular)
        return diffuse;

    const float NdotV = max(dot(normal, viewDir), 1e-4);
    const float NdotL = max(dot(normal, lightDir), 1e-4);
    const vec3 H = normalize(viewDir + lightDir);
    const float NdotH = max(dot(normal, H), 0.0);
    const float VdotH = max(dot(viewDir, H), 0.0);

    const float rough = clamp(roughness, 0.04, 1.0);
    const float a = rough * rough;
    const float a2 = a * a;
    const float denomD = (NdotH * NdotH) * (a2 - 1.0) + 1.0;
    const float D = a2 / max(3.14159265 * denomD * denomD, 1e-5);

    const float r1 = rough + 1.0;
    const float k = (r1 * r1) * 0.125;
    const float gV = NdotV / (NdotV * (1.0 - k) + k);
    const float gL = NdotL / (NdotL * (1.0 - k) + k);
    const float G = gV * gL;

    const vec3 F0 = mix(vec3(0.04), albedo, met);
    const vec3 F = F0 + (1.0 - F0) * pow(1.0 - VdotH, 5.0);
    const vec3 spec = (D * G * F) / max(4.0 * NdotV * NdotL, 1e-4);
    return diffuse * (vec3(1.0) - F) + spec;
}

vec3 GE_RestirSafeRight(vec3 normal, vec3 authoredRight)
{
    vec3 right = authoredRight - normal * dot(authoredRight, normal);
    if (dot(right, right) < 1e-5)
    {
        const vec3 fallback = (abs(normal.y) < 0.95) ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
        return normalize(cross(fallback, normal));
    }
    return normalize(right);
}

vec3 GE_RestirEvalAreaSample(vec3 samplePos, vec3 emitterNormal, bool oneSided, float sourceArea, float sampleWeight,
                             RestirLight light, vec3 pos, vec3 normal, vec3 viewDir, vec3 albedo, float metallic,
                             float roughness, bool enableSpecular)
{
    const vec3 toLight = samplePos - pos;
    const float distSq = dot(toLight, toLight);
    const float dist = sqrt(max(distSq, 1e-6));
    const vec3 L = toLight / dist;
    const float ndotl = max(dot(normal, L), 0.0);
    if (ndotl <= 0.0)
        return vec3(0.0);

    float facing = 1.0;
    if (oneSided)
    {
        facing = dot(-L, emitterNormal);
        if (facing <= 0.0)
            return vec3(0.0);
    }

    float atten = 1.0 / (distSq + 1e-3);
    if (light.posRange.w > 0.0)
    {
        const float r = dist / light.posRange.w;
        if (r >= 1.0)
            return vec3(0.0);
        const float r2 = r * r;
        const float w = clamp(1.0 - r2 * r2, 0.0, 1.0);
        atten *= w * w;
    }

    const vec3 brdf = GE_RestirEvalBrdf(normal, viewDir, L, albedo, metallic, roughness, enableSpecular);
    return light.colorAreaWidth.rgb * (light.dirIntensity.w * atten * ndotl * facing * max(sourceArea, 0.001) * sampleWeight) * brdf;
}

vec3 GE_RestirEvalLightPbr(RestirLight light, vec3 pos, vec3 normal, vec3 viewDir, vec3 albedo, float metallic,
                           float roughness, bool enableSpecular)
{
    if (light.meta.w == 0u || light.dirIntensity.w <= 0.0)
        return vec3(0.0);

    if (light.meta.x == 4u)
    {
        const vec3 center = light.posRange.xyz;
        const vec3 dirLen = light.dirIntensity.xyz;
        const vec3 emitN = (dot(dirLen, dirLen) > 1e-6) ? normalize(dirLen) : vec3(0.0, -1.0, 0.0);
        const vec3 right = GE_RestirSafeRight(emitN, light.areaRight.xyz);
        const vec3 up = normalize(cross(emitN, right));
        const uint shape = light.meta.z;
        const float width = max(light.colorAreaWidth.w, 0.001);
        const float height = max(light.areaParams.x, 0.001);
        const float radius = max(light.areaParams.y, 0.001);

        vec3 total = vec3(0.0);
        if (shape == 0u)
        {
            const float hx = 0.5 * width * 0.57735026919;
            const float hy = 0.5 * height * 0.57735026919;
            const float area = width * height;
            total += GE_RestirEvalAreaSample(center - right * hx - up * hy, emitN, true, area, 0.25, light, pos, normal, viewDir, albedo, metallic, roughness, enableSpecular);
            total += GE_RestirEvalAreaSample(center + right * hx - up * hy, emitN, true, area, 0.25, light, pos, normal, viewDir, albedo, metallic, roughness, enableSpecular);
            total += GE_RestirEvalAreaSample(center - right * hx + up * hy, emitN, true, area, 0.25, light, pos, normal, viewDir, albedo, metallic, roughness, enableSpecular);
            total += GE_RestirEvalAreaSample(center + right * hx + up * hy, emitN, true, area, 0.25, light, pos, normal, viewDir, albedo, metallic, roughness, enableSpecular);
        }
        else if (shape == 1u)
        {
            const float r = radius * 0.70710678118;
            const float area = 3.14159265 * radius * radius;
            total += GE_RestirEvalAreaSample(center, emitN, true, area, 0.20, light, pos, normal, viewDir, albedo, metallic, roughness, enableSpecular);
            total += GE_RestirEvalAreaSample(center + right * r, emitN, true, area, 0.20, light, pos, normal, viewDir, albedo, metallic, roughness, enableSpecular);
            total += GE_RestirEvalAreaSample(center - right * r, emitN, true, area, 0.20, light, pos, normal, viewDir, albedo, metallic, roughness, enableSpecular);
            total += GE_RestirEvalAreaSample(center + up * r, emitN, true, area, 0.20, light, pos, normal, viewDir, albedo, metallic, roughness, enableSpecular);
            total += GE_RestirEvalAreaSample(center - up * r, emitN, true, area, 0.20, light, pos, normal, viewDir, albedo, metallic, roughness, enableSpecular);
        }
        else if (shape == 2u)
        {
            const float area = 4.0 * 3.14159265 * radius * radius;
            total += GE_RestirEvalAreaSample(center + right * radius, emitN, false, area, 1.0 / 6.0, light, pos, normal, viewDir, albedo, metallic, roughness, enableSpecular);
            total += GE_RestirEvalAreaSample(center - right * radius, emitN, false, area, 1.0 / 6.0, light, pos, normal, viewDir, albedo, metallic, roughness, enableSpecular);
            total += GE_RestirEvalAreaSample(center + up * radius, emitN, false, area, 1.0 / 6.0, light, pos, normal, viewDir, albedo, metallic, roughness, enableSpecular);
            total += GE_RestirEvalAreaSample(center - up * radius, emitN, false, area, 1.0 / 6.0, light, pos, normal, viewDir, albedo, metallic, roughness, enableSpecular);
            total += GE_RestirEvalAreaSample(center + emitN * radius, emitN, false, area, 1.0 / 6.0, light, pos, normal, viewDir, albedo, metallic, roughness, enableSpecular);
            total += GE_RestirEvalAreaSample(center - emitN * radius, emitN, false, area, 1.0 / 6.0, light, pos, normal, viewDir, albedo, metallic, roughness, enableSpecular);
        }
        else
        {
            const float halfH = 0.5 * height;
            const float area = 2.0 * 3.14159265 * radius * height;
            total += GE_RestirEvalAreaSample(center + right * radius - up * halfH, emitN, false, area, 0.25, light, pos, normal, viewDir, albedo, metallic, roughness, enableSpecular);
            total += GE_RestirEvalAreaSample(center - right * radius - up * halfH, emitN, false, area, 0.25, light, pos, normal, viewDir, albedo, metallic, roughness, enableSpecular);
            total += GE_RestirEvalAreaSample(center + right * radius + up * halfH, emitN, false, area, 0.25, light, pos, normal, viewDir, albedo, metallic, roughness, enableSpecular);
            total += GE_RestirEvalAreaSample(center - right * radius + up * halfH, emitN, false, area, 0.25, light, pos, normal, viewDir, albedo, metallic, roughness, enableSpecular);
        }
        return total;
    }

    if (light.meta.x != 1u && light.meta.x != 2u)
        return vec3(0.0);

    const vec3 toLight = light.posRange.xyz - pos;
    const float distSq = dot(toLight, toLight);
    const float dist = sqrt(max(distSq, 1e-6));
    const vec3 L = toLight / dist;
    const float ndotl = max(dot(normal, L), 0.0);
    if (ndotl <= 0.0)
        return vec3(0.0);

    float atten = 1.0 / (distSq + 1e-3);
    if (light.posRange.w > 0.0)
    {
        const float r = dist / light.posRange.w;
        if (r >= 1.0)
            return vec3(0.0);
        const float r2 = r * r;
        const float w = clamp(1.0 - r2 * r2, 0.0, 1.0);
        atten *= w * w;
    }

    if (light.meta.x == 2u)
    {
        const float cosTheta = dot(-L, normalize(light.dirIntensity.xyz));
        const float cosOut = light.spotParams.x;
        const float cosIn = light.areaParams.w;
        atten *= clamp((cosTheta - cosOut) / max(cosIn - cosOut, 1e-4), 0.0, 1.0);
    }

    const vec3 brdf = GE_RestirEvalBrdf(normal, viewDir, L, albedo, metallic, roughness, enableSpecular);
    return light.colorAreaWidth.rgb * (light.dirIntensity.w * atten * ndotl) * brdf;
}

vec3 GE_RestirEvalLight(RestirLight light, vec3 pos, vec3 normal, vec3 albedo, float metallic)
{
    return GE_RestirEvalLightPbr(light, pos, normal, normal, albedo, metallic, 0.5, false);
}

float GE_RestirTargetPdf(vec3 radiance)
{
    return dot(max(radiance, vec3(0.0)), vec3(0.2126, 0.7152, 0.0722));
}

bool GE_RestirUpdate(inout RestirReservoir r, uint lightIdx, vec3 samplePos, float weight, float targetPdf,
                     inout uint rng)
{
    r.sampleCountM += 1u;
    if (weight <= 0.0)
        return false;
    r.weightSum += weight;
    if (GE_RestirRand01(rng) * r.weightSum <= weight)
    {
        r.lightIndex = lightIdx;
        r.targetPdf = targetPdf;
        r.samplePosX = samplePos.x;
        r.samplePosY = samplePos.y;
        r.samplePosZ = samplePos.z;
        return true;
    }
    return false;
}

void GE_RestirFinalize(inout RestirReservoir r)
{
    r.unbiasedWeightW =
        (r.targetPdf > 1e-7 && r.sampleCountM > 0u) ? (r.weightSum / (float(r.sampleCountM) * r.targetPdf)) : 0.0;
}

bool GE_RestirSurfaceCompatible(vec3 curPos, vec3 curN, float curZ, vec4 prevWorldDepth, vec4 prevNormRough)
{
    if (curZ <= 0.0 || prevWorldDepth.w <= 0.0)
        return false;
    const float relDepthDiff = abs(prevWorldDepth.w - curZ) / max(curZ, 1e-3);
    if (relDepthDiff > 0.1)
        return false;
    const float nLen = length(prevNormRough.xyz);
    if (nLen < 0.1)
        return false;
    return dot(prevNormRough.xyz / nLen, curN) > 0.9;
}

float GE_RestirTraceScreenShadow(
    sampler2D worldPosDepthTex,
    mat4 viewProj,
    vec3 origin,
    vec3 normal,
    vec3 lightPos,
    float maxDist,
    float thickness,
    uint steps,
    mat4 invViewProj,
    vec3 cameraPos,
    bool useDepth)
{
    const vec3 toLight = lightPos - origin;
    const float lightDist = length(toLight);
    if (lightDist < 1e-3)
        return 1.0;

    const vec3 dir = toLight / lightDist;
    const float safeThick = max(thickness, 0.05);
    const float tStart = max(safeThick * 0.6, 0.08);
    const float marchLimit = min(lightDist - safeThick * 0.5, max(maxDist, tStart));
    if (marchLimit <= tStart)
        return 1.0;

    const uint stepCount = clamp(steps, 4u, 32u);
    const float dt = (marchLimit - tStart) / float(stepCount);
    const vec3 rayOrigin = origin + normal * 0.02;

    for (uint i = 0u; i < stepCount; ++i)
    {
        const float t = tStart + (float(i) + 0.5) * dt;
        const vec3 marchPos = rayOrigin + dir * t;
        const vec4 clip = viewProj * vec4(marchPos, 1.0);
        if (clip.w <= 1e-4)
            continue;

        const vec2 uv = (clip.xy / clip.w) * 0.5 + vec2(0.5);
        if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0)
            continue;

        const vec4 surfPos = GE_SampleWorldPosDepthUV(worldPosDepthTex, uv, invViewProj, cameraPos, useDepth);
        if (surfPos.w > 0.0 && length(surfPos.xyz - marchPos) < safeThick)
        {
            const float proj = dot(surfPos.xyz - origin, dir);
            if (proj > tStart * 0.5 && proj < lightDist - safeThick * 0.35)
                return 0.0;
        }
    }
    return 1.0;
}

#endif // GE_RESTIR_DI_COMMON_GLSL
