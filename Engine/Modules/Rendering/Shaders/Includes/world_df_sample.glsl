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

float ge_SampleWdfCascade(vec3 worldPos, uint cascadeIdx, uint res) {
    WdfCascade cas = wdfCascades.cascades[cascadeIdx];
    float voxelSize = max(cas.minAndVoxelSize.w, 1e-4);
    vec3 g = (worldPos - cas.minAndVoxelSize.xyz) / voxelSize - vec3(0.5);
    vec3 gClamped = clamp(g, vec3(0.0), vec3(float(res - 1u) - 1e-4));
    ivec3 i0 = ivec3(floor(gClamped));
    ivec3 i1 = min(i0 + ivec3(1), ivec3(int(res) - 1));
    vec3 f = clamp(gClamped - vec3(i0), vec3(0.0), vec3(1.0));

    float d000 = ge_ReadWdfVoxel(cascadeIdx, res, ivec3(i0.x, i0.y, i0.z));
    float d100 = ge_ReadWdfVoxel(cascadeIdx, res, ivec3(i1.x, i0.y, i0.z));
    float d010 = ge_ReadWdfVoxel(cascadeIdx, res, ivec3(i0.x, i1.y, i0.z));
    float d110 = ge_ReadWdfVoxel(cascadeIdx, res, ivec3(i1.x, i1.y, i0.z));
    float d001 = ge_ReadWdfVoxel(cascadeIdx, res, ivec3(i0.x, i0.y, i1.z));
    float d101 = ge_ReadWdfVoxel(cascadeIdx, res, ivec3(i1.x, i0.y, i1.z));
    float d011 = ge_ReadWdfVoxel(cascadeIdx, res, ivec3(i0.x, i1.y, i1.z));
    float d111 = ge_ReadWdfVoxel(cascadeIdx, res, ivec3(i1.x, i1.y, i1.z));

    float dx00 = mix(d000, d100, f.x);
    float dx10 = mix(d010, d110, f.x);
    float dx01 = mix(d001, d101, f.x);
    float dx11 = mix(d011, d111, f.x);
    float dxy0 = mix(dx00, dx10, f.y);
    float dxy1 = mix(dx01, dx11, f.y);
    return mix(dxy0, dxy1, f.z);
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
