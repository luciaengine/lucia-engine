// Clean-room World Distance Field (WDF) clipmap sampling and cone/shadow trace helpers.
// Expects the includer to declare:
//   struct WdfCascade { vec4 minAndVoxelSize; vec4 centerAndExtent; };
//   WdfCascadesSSBO { WdfCascade cascades[]; } wdfCascades;
//   WorldDFBufferSSBO { uint distances[]; } worldDF; (packed half2 pairs along X)

float ge_ReadWdfVoxel(uint cascadeIdx, uint res, ivec3 c) {
    ivec3 clamped = clamp(c, ivec3(0), ivec3(int(res) - 1));
    uint stride = res * res * res;
    uint idx = cascadeIdx * stride + uint(clamped.z) * (res * res) + uint(clamped.y) * res + uint(clamped.x);
    vec2 pair = unpackHalf2x16(worldDF.distances[idx >> 1u]);
    return ((idx & 1u) == 0u) ? pair.x : pair.y;
}

vec2 ge_ReadWdfPairX(uint rowBase, uint i0x, uint i1x, bool alignedX, bool sameX) {
    if (alignedX)
        return unpackHalf2x16(worldDF.distances[(rowBase + i0x) >> 1u]);
    uint idx0 = rowBase + i0x;
    vec2 p0 = unpackHalf2x16(worldDF.distances[idx0 >> 1u]);
    float d0 = ((idx0 & 1u) == 0u) ? p0.x : p0.y;
    if (sameX)
        return vec2(d0, d0);
    // Odd i0x with i1x == i0x + 1: d0 is high half of p0, d1 is low half of next uint word.
    vec2 p1 = unpackHalf2x16(worldDF.distances[(idx0 + 1u) >> 1u]);
    return vec2(d0, p1.x);
}

float ge_SampleWdfCascade(vec3 worldPos, uint cascadeIdx, uint res) {
    WdfCascade cas = wdfCascades.cascades[cascadeIdx];
    float voxelSize = max(cas.minAndVoxelSize.w, 1e-4);
    vec3 g = (worldPos - cas.minAndVoxelSize.xyz) / voxelSize - vec3(0.5);
    vec3 gClamped = clamp(g, vec3(0.0), vec3(float(res - 1u) - 1e-4));
    ivec3 i0 = ivec3(floor(gClamped));
    ivec3 i1 = min(i0 + ivec3(1), ivec3(int(res) - 1));
    vec3 f = clamp(gClamped - vec3(i0), vec3(0.0), vec3(1.0));

    uint resSq = res * res;
    uint casBase = cascadeIdx * (resSq * res);
    uint i0x = uint(i0.x);
    uint i1x = uint(i1.x);
    // Uniform paired half2 X-loads halve SSBO reads & unpacks for even i0x and clamped borders.
    bool sameX = (i0x == i1x);
    bool alignedX = ((i0x & 1u) == 0u) && (i1x == i0x + 1u);

    uint r00 = casBase + uint(i0.z) * resSq + uint(i0.y) * res;
    uint r10 = casBase + uint(i0.z) * resSq + uint(i1.y) * res;
    uint r01 = casBase + uint(i1.z) * resSq + uint(i0.y) * res;
    uint r11 = casBase + uint(i1.z) * resSq + uint(i1.y) * res;

    vec2 p00 = ge_ReadWdfPairX(r00, i0x, i1x, alignedX, sameX);
    vec2 p10 = ge_ReadWdfPairX(r10, i0x, i1x, alignedX, sameX);
    vec2 p01 = ge_ReadWdfPairX(r01, i0x, i1x, alignedX, sameX);
    vec2 p11 = ge_ReadWdfPairX(r11, i0x, i1x, alignedX, sameX);

    float dx00 = mix(p00.x, p00.y, f.x);
    float dx10 = mix(p10.x, p10.y, f.x);
    float dx01 = mix(p01.x, p01.y, f.x);
    float dx11 = mix(p11.x, p11.y, f.x);
    float dxy0 = mix(dx00, dx10, f.y);
    float dxy1 = mix(dx01, dx11, f.y);
    return mix(dxy0, dxy1, f.z);
}

bool ge_IsInOuterWdfFade(vec3 worldPos, uint cascadeCount) {
    if (cascadeCount == 0u)
        return true;
    uint outerIdx = cascadeCount - 1u;
    WdfCascade cas = wdfCascades.cascades[outerIdx];
    float voxelSize = max(cas.minAndVoxelSize.w, 1e-4);
    float safeExtent = cas.centerAndExtent.w - 1.5 * voxelSize;
    vec3 rel = abs(worldPos - cas.centerAndExtent.xyz);
    float edgeDist = safeExtent - max(rel.x, max(rel.y, rel.z));
    return edgeDist < (2.0 * voxelSize);
}

bool ge_SampleWorldDF(vec3 worldPos, uint cascadeCount, uint res, float maxDist,
                      out float outDist, out float outVoxelSize) {
    for (uint c = 0u; c < cascadeCount; ++c) {
        WdfCascade cas = wdfCascades.cascades[c];
        float voxelSize = max(cas.minAndVoxelSize.w, 1e-4);
        float margin = 1.5 * voxelSize;
        vec3 rel = abs(worldPos - cas.centerAndExtent.xyz);
        float safeExtent = cas.centerAndExtent.w - margin;
        if (all(lessThanEqual(rel, vec3(safeExtent)))) {
            float d = ge_SampleWdfCascade(worldPos, c, res);
            // Smoothly blend outer 2 voxels into coarser cascade to hide clipmap boundaries.
            if (c + 1u < cascadeCount) {
                float blendBand = 2.0 * voxelSize;
                float edgeDist = safeExtent - max(rel.x, max(rel.y, rel.z));
                float t = clamp(edgeDist / max(blendBand, 1e-4), 0.0, 1.0);
                if (t < 1.0) {
                    float dCoarse = ge_SampleWdfCascade(worldPos, c + 1u, res);
                    d = mix(dCoarse, d, t);
                }
            } else {
                // Fade outermost cascade edge smoothly toward maxDist to prevent hard box clipping.
                float blendBand = 2.0 * voxelSize;
                float edgeDist = safeExtent - max(rel.x, max(rel.y, rel.z));
                float t = clamp(edgeDist / max(blendBand, 1e-4), 0.0, 1.0);
                d = mix(maxDist, d, t);
            }
            outDist = d;
            outVoxelSize = voxelSize;
            return true;
        }
    }
    outDist = maxDist;
    outVoxelSize = wdfCascades.cascades[max(cascadeCount, 1u) - 1u].minAndVoxelSize.w;
    return false;
}

float ge_TraceWorldDFShadow(vec3 origin, vec3 dir, float tStart, float maxDist,
                            float lightTanAngle, uint cascadeCount, uint res, float sdfMaxDist) {
    float vis = 1.0;
    float t = tStart;
    float tanAngle = max(lightTanAngle, 0.005);
    float prevD = 0.0;
    float prevStep = 0.0;
    float omega = 1.25; // Keinert et al. safe over-relaxation when clear of occluders
    const uint kMaxSteps = 32u;
    for (uint step = 0u; step < kMaxSteps && t < maxDist; ++step) {
        vec3 p = origin + dir * t;
        float d = sdfMaxDist;
        float voxelSize = 0.25;
        if (!ge_SampleWorldDF(p, cascadeCount, res, sdfMaxDist, d, voxelSize))
            break;

        // If over-relaxation jumped past a potential tangent surface, step back once conservatively.
        if (prevStep > 0.0 && omega > 1.0 && prevStep > (prevD + max(d, 0.0))) {
            t -= prevStep;
            omega = 1.0;
            t += max(prevD * 0.85, 0.35 * voxelSize);
            prevStep = 0.0;
            continue;
        }

        // Early out when nearest possible occluder lies beyond the remaining ray segment.
        if (d > (maxDist - t))
            break;

        float coneRadius = max(t * tanAngle, 0.25 * voxelSize);
        if (d < 0.0 && (t > tStart + 0.35 * voxelSize || d < -0.5 * voxelSize))
            return 0.0;

        float stepVis = (d < 0.0) ? clamp(1.0 + d / max(0.5 * voxelSize, 1e-4), 0.0, 1.0)
                                  : clamp(d / coneRadius, 0.0, 1.0);
        vis = min(vis, stepVis);
        if (vis < 0.005)
            return 0.0;

        float minStep = 0.35 * voxelSize;
        bool safeRelax = (d > coneRadius) && (d >= prevD * 0.85);
        float factor = safeRelax ? omega : 0.85;
        float stepLen = max(d * factor, minStep);
        prevD = max(d, 0.0);
        prevStep = safeRelax ? stepLen : 0.0;
        t += stepLen;
    }
    return clamp(vis, 0.0, 1.0);
}
