// Point and spot light paths through smooth, closed dielectrics. Store
// incident flux separately from the ordinary outgoing radiance estimates.
// Odd cache tags belong to PtRadCacheHash. Even nonzero tags store flux.
const float kPtPhotonCell = 0.075;

bool PtTraceCaustics()
{
    return (uFlags.z & 132u) == 132u && uNonAmbientCount > 0u &&
           uTraceCfg.x >= 3u && uDims.z > 0u;
}

uint PtFluxTag(ivec3 cell, uint face)
{
    // Mix signed axes independently. Mirrored coordinates otherwise collide
    // under successive xor/multiply steps, producing a second light patch.
    uint key = PcgHash(uint(cell.x) ^ PcgHash(uint(cell.y)));
    key = PcgHash(key ^ uint(cell.z));
    return max(2u, PcgHash(key ^ face) & ~1u);
}

void PtDepositFlux(vec3 pos, vec3 normal, vec3 flux)
{
    uint face = PtDominantFace(normal);
    ivec3 cell = ivec3(floor(pos / kPtPhotonCell + 0.5));
    uint tag = PtFluxTag(cell, face);
    uint start = (tag ^ (tag >> 16u)) & kRadCacheMask;
    for (uint probe = 0u; probe < 4u; ++probe)
    {
        uint slot = (start + probe) & kRadCacheMask;
        uint old = atomicCompSwap(ge_ptRadCache[slot].KeyAndFrameRgb.x, 0u, tag);
        if (old != 0u && old != tag)
            continue;
        uvec3 q = uvec3(clamp(flux * 1024.0 + 0.5, vec3(0.0), vec3(65535.0)));
        atomicAdd(ge_ptRadCache[slot].KeyAndFrameRgb.y, q.x);
        atomicAdd(ge_ptRadCache[slot].KeyAndFrameRgb.z, q.y);
        atomicAdd(ge_ptRadCache[slot].KeyAndFrameRgb.w, q.z);
        atomicAdd(ge_ptRadCache[slot].FrameCountMeta.x, 1u);
        atomicExchange(ge_ptRadCache[slot].FrameCountMeta.y, uCacheIndex);
        return;
    }
}

void PtEmitPhoton(uint index)
{
    uint budget = min(32768u, uDims.x * uDims.y);
    if (!PtTraceCaustics() || index >= budget)
        return;

    uint seed = index * 1973u + uTraceCfg.z * 9277u + 44119u;
    GE_PTLight light = ge_ptLights[min(uint(Rand01(seed) * float(uDims.w)), uDims.w - 1u)];
    if ((light.DirAndType.w != 1.0 && light.DirAndType.w != 2.0) ||
        light.SpotAndShadow.w < 0.5 || light.ColorAndFalloff.w != 0.0)
        return;
    float z = 2.0 * (float(index) + Rand01(seed)) / float(budget) - 1.0;
    float phi = 6.2831853 * Rand01(seed);
    vec3 dir = vec3(sqrt(max(0.0, 1.0 - z * z)) * vec2(cos(phi), sin(phi)), z);
    // 4 pi steradians divided by the Lambertian pi and projected cell area.
    vec3 flux = light.ColorAndFalloff.rgb * (4.0 * float(uDims.w) / (float(budget) * kPtPhotonCell * kPtPhotonCell));
    if (light.DirAndType.w == 2.0)
        flux *= smoothstep(light.SpotAndShadow.y, max(light.SpotAndShadow.x, light.SpotAndShadow.y + 1e-4),
                           dot(dir, light.DirAndType.xyz));
    vec3 origin = light.PosAndRange.xyz;
    float range = light.PosAndRange.w;
    float travel = 0.0;
    for (int step = 0; step < 3; ++step)
    {
        GE_HitSurface h;
        bool water;
        if (travel + 0.004 >= range || !PtTraceClosestHit(origin, dir, 0.002, range - travel, h, water) || water)
            return;
        travel += h.HitT;
        if (step == 2)
        {
            if (h.TransWeight > 0.01 || h.Surf.Metalness > 0.95 || h.EmissivePeak > 0.0)
                return;
            float fade = 1.0 - travel * travel / (range * range);
            PtDepositFlux(h.HitPos, h.GeomN, flux * (fade * fade));
            return;
        }
        if (h.TransWeight <= 0.01 || h.Surf.Roughness > 0.12 || h.FrontFace != (step == 0))
            return;
        if (step == 1 && h.AttenDist > 1e-4)
            flux *= pow(h.AttenColor, vec3(h.HitT / h.AttenDist));
        float r = (h.Ior - 1.0) / (h.Ior + 1.0);
        float cosI = clamp(dot(-dir, h.Surf.N), 0.0, 1.0);
        flux *= h.TransColor * (h.TransWeight * (1.0 - r * r) * (1.0 - pow(1.0 - cosI, 5.0)));
        dir = refract(dir, h.Surf.N, step == 0 ? 1.0 / h.Ior : h.Ior);
        if (dot(dir, dir) < 0.5 || dot(dir, h.GeomN) >= 0.0)
            return;
        origin = h.HitPos - h.GeomN * 0.003;
    }
}

vec3 PtReceiveFlux(GE_HitSurface h, uint seed)
{
    if (!PtTraceCaustics() || (uFlags.w & 2u) != 0u || h.Surf.Metalness > 0.95 || h.EmissivePeak > 0.0)
        return vec3(0.0);
    uint face = PtDominantFace(h.GeomN);
    vec3 n, t, b;
    PtFaceBasis(face, n, t, b);
    // Stochastic bilinear lookup in the dominant plane. Only read the
    // resolved previous-frame flux, never this dispatch's atomic deposits.
    seed ^= 0x7f4a7c15u;
    vec3 jitter = t * (Rand01(seed) - 0.5);
    jitter += b * (Rand01(seed) - 0.5);
    ivec3 cell = ivec3(floor(h.HitPos / kPtPhotonCell + 0.5 + jitter));
    uint tag = PtFluxTag(cell, face);
    uint start = (tag ^ (tag >> 16u)) & kRadCacheMask;
    for (uint probe = 0u; probe < 4u; ++probe)
    {
        uint slot = (start + probe) & kRadCacheMask;
        uint key = atomicAdd(ge_ptRadCache[slot].KeyAndFrameRgb.x, 0u);
        if (key == 0u)
            break;
        if (key == tag)
            return ge_ptRadCache[slot].MeanAndShortR.rgb * h.Surf.Albedo *
                   ((1.0 - h.Surf.Metalness) * abs(dot(n, h.GeomN)));
    }
    return vec3(0.0);
}
