#ifndef GE_RESTIR_SPECULAR_COMMON_GLSL
#define GE_RESTIR_SPECULAR_COMMON_GLSL

const float kSpecPi = 3.14159265359;

struct RestirSpecularReservoirGPU
{
    vec4 hitPosAndDist;
    vec4 hitNormalAndValid;
    vec4 radianceAndWeightSum;
    float targetPdf;
    float unbiasedWeightW;
    uint sampleCountM;
    uint flags;
};

struct RestirSpecularParamsData
{
    mat4 viewProj;
    vec4 cameraPosAndBaseCellSize;
    vec4 skyRadianceAndMaxDist;
    vec4 traceParams;
    vec4 reuseParams;
    uvec4 counts;
    mat4 invViewProj;
    mat4 prevInvViewProj;
    vec4 prevCameraPosAndFlags;
    vec4 depthFlags;
};

uint GE_SpecHash(uint v)
{
    v = (v ^ 61u) ^ (v >> 16u);
    v *= 9u;
    v = v ^ (v >> 4u);
    v *= 0x27d4eb2du;
    v = v ^ (v >> 15u);
    return v;
}

uint GE_SpecSeed(uvec2 pixel, uint frameIndex, uint salt)
{
    return GE_SpecHash(pixel.x * 1973u + pixel.y * 9277u + frameIndex * 26699u + salt);
}

float GE_SpecRand01(inout uint state)
{
    state ^= state << 13u;
    state ^= state >> 17u;
    state ^= state << 5u;
    return float(state & 0x00FFFFFFu) / 16777216.0;
}

void GE_SpecBuildBasis(vec3 N, out vec3 T, out vec3 B)
{
    vec3 up = (abs(N.z) < 0.999) ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
    T = normalize(cross(up, N));
    B = cross(N, T);
}

vec3 GE_SpecSampleGgxVndf(vec3 vLocal, float alpha, float u1, float u2)
{
    float safeAlpha = max(alpha, 1e-4);
    vec3 vH = normalize(vec3(safeAlpha * vLocal.x, safeAlpha * vLocal.y, max(vLocal.z, 1e-4)));

    float lenSq = vH.x * vH.x + vH.y * vH.y;
    vec3 t1 = (lenSq > 0.0) ? vec3(-vH.y, vH.x, 0.0) / sqrt(lenSq) : vec3(1.0, 0.0, 0.0);
    vec3 t2 = cross(vH, t1);

    float r = sqrt(clamp(u1, 0.0, 0.999999));
    float phi = 2.0 * kSpecPi * u2;
    float diskX = r * cos(phi);
    float diskY = r * sin(phi);
    float s = 0.5 * (1.0 + vH.z);
    diskY = (1.0 - s) * sqrt(max(0.0, 1.0 - diskX * diskX)) + s * diskY;

    vec3 nH = diskX * t1 + diskY * t2 + sqrt(max(0.0, 1.0 - diskX * diskX - diskY * diskY)) * vH;
    return normalize(vec3(safeAlpha * nH.x, safeAlpha * nH.y, max(0.0, nH.z)));
}

vec3 GE_SpecEvalGgxBrdf(vec3 V, vec3 L, vec3 N, vec3 albedo, float metallic, float roughness)
{
    float ndotv = dot(N, V);
    float ndotl = dot(N, L);
    if (ndotv <= 1e-4 || ndotl <= 1e-4)
        return vec3(0.0);

    vec3 hSum = V + L;
    float hLen = length(hSum);
    if (hLen < 1e-5)
        return vec3(0.0);
    vec3 H = hSum / hLen;

    float ndoth = max(dot(N, H), 0.0);
    float vdoth = max(dot(V, H), 0.0);
    float a = max(roughness * roughness, 1e-3);
    float a2 = a * a;

    float denom = ndoth * ndoth * (a2 - 1.0) + 1.0;
    float D = a2 / max(kSpecPi * denom * denom, 1e-7);

    float lambdaV = ndotl * sqrt(max(0.0, (ndotv - a2 * ndotv) * ndotv + a2));
    float lambdaL = ndotv * sqrt(max(0.0, (ndotl - a2 * ndotl) * ndotl + a2));
    float Vis = 0.5 / max(lambdaV + lambdaL, 1e-6);

    vec3 f0 = mix(vec3(0.04), max(albedo, vec3(0.0)), clamp(metallic, 0.0, 1.0));
    float oneMinus = 1.0 - clamp(vdoth, 0.0, 1.0);
    float oneMinus5 = oneMinus * oneMinus * oneMinus * oneMinus * oneMinus;
    vec3 F = f0 + (vec3(1.0) - f0) * oneMinus5;

    return F * (D * Vis);
}

float GE_SpecPdfGgxVndf(vec3 V, vec3 H, vec3 N, float roughness)
{
    float ndotv = max(dot(N, V), 1e-4);
    float ndoth = max(dot(N, H), 0.0);
    float a = max(roughness * roughness, 1e-3);
    float a2 = a * a;

    float denom = ndoth * ndoth * (a2 - 1.0) + 1.0;
    float D = a2 / max(kSpecPi * denom * denom, 1e-7);
    float g1V = (2.0 * ndotv) / max(ndotv + sqrt(max(0.0, a2 + (1.0 - a2) * ndotv * ndotv)), 1e-6);
    return (g1V * D) / (4.0 * ndotv);
}

float GE_SpecLuminance(vec3 c)
{
    return dot(max(c, vec3(0.0)), vec3(0.2126, 0.7152, 0.0722));
}

RestirSpecularReservoirGPU GE_SpecEmptyReservoir()
{
    RestirSpecularReservoirGPU r;
    r.hitPosAndDist = vec4(0.0);
    r.hitNormalAndValid = vec4(0.0);
    r.radianceAndWeightSum = vec4(0.0);
    r.targetPdf = 0.0;
    r.unbiasedWeightW = 0.0;
    r.sampleCountM = 0u;
    r.flags = 0u;
    return r;
}

bool GE_SpecUpdateReservoir(
    inout RestirSpecularReservoirGPU r,
    vec4 hitPosDist,
    vec4 hitNormValid,
    vec3 radiance,
    float weight,
    float targetPdf,
    uint flags,
    inout uint rng)
{
    r.sampleCountM += 1u;
    if (weight <= 0.0)
        return false;
    r.radianceAndWeightSum.w += weight;
    if (GE_SpecRand01(rng) * r.radianceAndWeightSum.w <= weight)
    {
        r.hitPosAndDist = hitPosDist;
        r.hitNormalAndValid = hitNormValid;
        r.radianceAndWeightSum.rgb = radiance;
        r.targetPdf = targetPdf;
        r.flags = flags;
        return true;
    }
    return false;
}

void GE_SpecFinalizeReservoir(inout RestirSpecularReservoirGPU r)
{
    r.unbiasedWeightW =
        (r.targetPdf > 1e-7 && r.sampleCountM > 0u)
            ? (r.radianceAndWeightSum.w / (float(r.sampleCountM) * r.targetPdf))
            : 0.0;
}

float GE_SpecJacobian(vec3 curPos, vec3 neighborPos, vec3 hitPos, vec3 hitNormal, float clampMax)
{
    vec3 toCur = hitPos - curPos;
    vec3 toNeigh = hitPos - neighborPos;
    float dCurSq = max(dot(toCur, toCur), 1e-6);
    float dNeighSq = max(dot(toNeigh, toNeigh), 1e-6);
    vec3 dCur = toCur / sqrt(dCurSq);
    vec3 dNeigh = toNeigh / sqrt(dNeighSq);

    float cosCur = max(abs(dot(hitNormal, -dCur)), 1e-3);
    float cosNeigh = max(abs(dot(hitNormal, -dNeigh)), 1e-3);
    float j = (cosCur * dNeighSq) / (cosNeigh * dCurSq);
    return clamp(j, 0.0, clampMax);
}

#endif // GE_RESTIR_SPECULAR_COMMON_GLSL
