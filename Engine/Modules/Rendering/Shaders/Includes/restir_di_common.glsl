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

vec3 GE_RestirEvalLight(RestirLight light, vec3 pos, vec3 normal, vec3 albedo, float metallic)
{
    if (light.meta.w == 0u || light.dirIntensity.w <= 0.0)
        return vec3(0.0);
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

    const vec3 diffuse = albedo * (1.0 - clamp(metallic, 0.0, 1.0)) * 0.318309886;
    return light.colorAreaWidth.rgb * (light.dirIntensity.w * atten * ndotl) * diffuse;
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
