// Clean-room compute software rasterizer for Virtual Shadow Map meshlets (opaque and alpha-masked).
// Each workgroup processes one VsmSwWorkItemGPU (<= 128 triangles): vertices are
// transformed collaboratively into shared memory against the target page's render-origin
// relative light projection, then triangles are subpixel-rasterized into a flat
// uint32 Reverse-Z depth scratch buffer using lock-free atomicMax (0u == kClearFar).

layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;

#include "Includes/cluster_lod_vis_common.glsl"
#ifdef GE_VSM_SW_BINDLESS
#include "Includes/bindless_textures.glsl"
#endif

const uint kVsmSwWorkItemFlagTwoSided = 1u;
const uint kVsmSwWorkItemFlagAlphaMasked = 2u;

struct VsmSwPageViewGPU
{
    mat4 viewProjRel;   // 64B: render-origin relative light view-projection for this page
    uvec4 tileAndFlags; // 16B: x=physicalTile, y=pageSlot, z=depthClamp(!=0), w=reserved
    vec4 depthBias;     // 16B: x=constantBias (<=0 Reverse-Z), y=slopeBias (<=0), z=maxSpanTexels, w=reserved
};

struct VsmSwWorkItemGPU
{
    uint instanceIndex;
    uint clusterIndex;
    uint pageSlot;
    uint flags; // bit 0: twoSided, bit 1: alphaMasked, bits 16..31: materialIndex
};

struct VsmSwDispatchStateGPU
{
    uint itemCount;
    uint capacity;
    uint pageSlotCount;
    uint reserved;
};

struct ClusterLODVisMaterialGPU
{
    vec4 baseColorAndAlpha;
    vec4 emissiveAndRoughness;
    vec4 metallicAoAndFlags;
    vec4 uvScaleOffset;
    vec4 coatAndTransmission;
    vec4 sheenColorAndRoughness;
    vec4 subsurfaceColorAndThickness;
    uvec4 textureIndices; // x = albedoTexIdx, w low byte = samplerPresetIdx
};

layout(set = 0, binding = 0, std430) readonly buffer PageViewsBlock
{
    VsmSwPageViewGPU pageViews[];
};

layout(set = 0, binding = 1, std430) readonly buffer InstancesBlock
{
    ClusterLODInstanceGPU instances[];
};

layout(set = 0, binding = 2, std430) readonly buffer ClustersBlock
{
    ClusterLODClusterGPU clusters[];
};

layout(set = 0, binding = 3, std430) readonly buffer VerticesBlock
{
    ClusterLODVertexGPU vertices[];
};

layout(set = 0, binding = 4, std430) readonly buffer IndicesBlock
{
    uint indices[];
};

layout(set = 0, binding = 5, std430) readonly buffer WorkItemsBlock
{
    VsmSwWorkItemGPU workItems[];
};

layout(set = 0, binding = 6, std430) readonly buffer DispatchStateBlock
{
    VsmSwDispatchStateGPU state;
};

layout(set = 0, binding = 7, std430) buffer DepthScratchBlock
{
    uint depthBits[];
};

layout(set = 0, binding = 8, std430) readonly buffer MaterialsBlock
{
    ClusterLODVisMaterialGPU materials[];
};

layout(push_constant) uniform VsmSwRasterPC
{
    uint pageTexels;
    uint maxWorkItems;
    uint materialCount;
    uint useBindless;
} pc;

shared vec4 sTexel[GE_CLOD_MAX_CLUSTER_VERTICES]; // xyz = (px, py, ndcZ), w = clipW
shared vec2 sUv[GE_CLOD_MAX_CLUSTER_VERTICES];

int EdgeFixed(ivec2 a, ivec2 b, ivec2 p)
{
    return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
}

int TopLeftFillBias(ivec2 a, ivec2 b)
{
    // In Y-down coordinates with CCW normalized winding (signed area > 0), keep top and left edges exact.
    bool isTopEdge = (a.y == b.y) && (b.x < a.x);
    bool isLeftEdge = (b.y > a.y);
    return (isTopEdge || isLeftEdge) ? 0 : -1;
}

void main()
{
    uint itemCount = min(state.itemCount, pc.maxWorkItems);
    uint itemIdx = gl_WorkGroupID.x;
    if (itemIdx >= itemCount)
        return;

    VsmSwWorkItemGPU work = workItems[itemIdx];
    if (work.pageSlot >= state.pageSlotCount)
        return;

    VsmSwPageViewGPU pageView = pageViews[work.pageSlot];
    ClusterLODInstanceGPU inst = instances[work.instanceIndex];
    ClusterLODClusterGPU cluster = clusters[work.clusterIndex];

    uint pageTexels = max(pc.pageTexels, 1u);
    vec2 viewport = vec2(float(pageTexels), float(pageTexels));
    uint pageArea = pageTexels * pageTexels;
    uint scratchBase = work.pageSlot * pageArea;

    uint vertOffset = cluster.geomRange.x;
    uint vertCount = min(cluster.geomRange.y, GE_CLOD_MAX_CLUSTER_VERTICES);
    for (uint v = gl_LocalInvocationIndex; v < vertCount; v += 64u)
    {
        ClusterLODVertexGPU vert = vertices[vertOffset + v];
        vec3 posObj = vert.posU.xyz;
        sUv[v] = vec2(vert.posU.w, vert.normalV.w);
        vec4 worldPos = inst.modelMatrix * vec4(posObj, 1.0);
        vec4 clip = pageView.viewProjRel * vec4(worldPos.xyz, 1.0);
        if (clip.w <= 1.0e-5)
        {
            sTexel[v] = vec4(0.0, 0.0, 0.0, -1.0);
        }
        else
        {
            vec3 ndc = clip.xyz / clip.w;
            sTexel[v] = vec4(GE_ClusterNdcToPixel(ndc.xy, viewport), ndc.z, clip.w);
        }
    }
    barrier();

    uint triCount = min(cluster.geomRange.w, GE_CLOD_MAX_CLUSTER_TRIANGLES);
    bool twoSided = (inst.boundsScaleFlags.y > 0.5) || ((work.flags & kVsmSwWorkItemFlagTwoSided) != 0u);
    bool alphaMasked = (work.flags & kVsmSwWorkItemFlagAlphaMasked) != 0u;
    uint matCount = max(pc.materialCount, 1u);
    uint matIdx = min(work.flags >> 16u, matCount - 1u);
    bool depthClamp = pageView.tileAndFlags.z != 0u;
    float maxSpanTexels = pageView.depthBias.z > 0.0 ? min(pageView.depthBias.z, GE_CLOD_MAX_EXTENT_PX) : 64.0;

    for (uint tri = gl_LocalInvocationIndex; tri < triCount; tri += 64u)
    {
        uint idxBase = cluster.geomRange.z + tri * 3u;
        uint i0 = indices[idxBase + 0u];
        uint i1 = indices[idxBase + 1u];
        uint i2 = indices[idxBase + 2u];
        if (i0 >= vertCount || i1 >= vertCount || i2 >= vertCount)
            continue;

        vec4 v0 = sTexel[i0];
        vec4 v1 = sTexel[i1];
        vec4 v2 = sTexel[i2];
        vec2 uv0 = sUv[i0];
        vec2 uv1 = sUv[i1];
        vec2 uv2 = sUv[i2];
        if (min(v0.w, min(v1.w, v2.w)) <= 0.0)
            continue;

        if (!depthClamp && min(v0.z, min(v1.z, v2.z)) > 1.0)
            continue;
        if (max(v0.z, max(v1.z, v2.z)) < 0.0)
            continue;

        float area2 = (v1.x - v0.x) * (v2.y - v0.y) - (v1.y - v0.y) * (v2.x - v0.x);
        // Y-down pixel coordinates flip clip-space Y-up CCW winding to negative signed area.
        if (!twoSided && area2 >= 0.0)
            continue;
        if (abs(area2) < 1.0e-5)
            continue;
        if (area2 < 0.0)
        {
            vec4 tmp = v1;
            v1 = v2;
            v2 = tmp;
            vec2 tmpUv = uv1;
            uv1 = uv2;
            uv2 = tmpUv;
            area2 = -area2;
        }

        vec2 triMin = min(v0.xy, min(v1.xy, v2.xy));
        vec2 triMax = max(v0.xy, max(v1.xy, v2.xy));
        if (max(triMax.x - triMin.x, triMax.y - triMin.y) > maxSpanTexels)
            continue;
        if (triMax.x < 0.0 || triMax.y < 0.0 || triMin.x >= float(pageTexels) || triMin.y >= float(pageTexels))
            continue;

        int x0 = clamp(int(floor(triMin.x)), 0, int(pageTexels) - 1);
        int y0 = clamp(int(floor(triMin.y)), 0, int(pageTexels) - 1);
        int x1 = clamp(int(floor(triMax.x)), 0, int(pageTexels) - 1);
        int y1 = clamp(int(floor(triMax.y)), 0, int(pageTexels) - 1);
        if (x0 > x1 || y0 > y1)
            continue;

        vec2 anchor = vec2(float(x0), float(y0));
        ivec2 a = ivec2(round((v0.xy - anchor) * GE_CLOD_SUBPIXEL));
        ivec2 b = ivec2(round((v1.xy - anchor) * GE_CLOD_SUBPIXEL));
        ivec2 c = ivec2(round((v2.xy - anchor) * GE_CLOD_SUBPIXEL));

        int bias0 = TopLeftFillBias(b, c);
        int bias1 = TopLeftFillBias(c, a);
        int bias2 = TopLeftFillBias(a, b);
        int triAreaFixed = EdgeFixed(a, b, c);
        if (triAreaFixed <= 0)
            continue;
        float invAreaFixed = 1.0 / float(triAreaFixed);

        float dx1 = v1.x - v0.x;
        float dy1 = v1.y - v0.y;
        float dz1 = v1.z - v0.z;
        float dx2 = v2.x - v0.x;
        float dy2 = v2.y - v0.y;
        float dz2 = v2.z - v0.z;
        float invArea2 = 1.0 / area2;
        float dzdx = (dz1 * dy2 - dz2 * dy1) * invArea2;
        float dzdy = (dx1 * dz2 - dx2 * dz1) * invArea2;
        float slopeBias = pageView.depthBias.x + pageView.depthBias.y * (abs(dzdx) + abs(dzdy));

        for (int y = y0; y <= y1; ++y)
        {
            for (int x = x0; x <= x1; ++x)
            {
                ivec2 p = ivec2((x - x0) * GE_CLOD_SUBPIXEL_I + 128,
                                (y - y0) * GE_CLOD_SUBPIXEL_I + 128);
                int w0 = EdgeFixed(b, c, p);
                int w1 = EdgeFixed(c, a, p);
                int w2 = EdgeFixed(a, b, p);
                if ((w0 + bias0) >= 0 && (w1 + bias1) >= 0 && (w2 + bias2) >= 0)
                {
                    float bw0 = float(w0) * invAreaFixed;
                    float bw1 = float(w1) * invAreaFixed;
                    float bw2 = float(w2) * invAreaFixed;
                    if (alphaMasked)
                    {
                        ClusterLODVisMaterialGPU mat = materials[matIdx];
                        float alpha = mat.baseColorAndAlpha.a;
#ifdef GE_VSM_SW_BINDLESS
                        if (pc.useBindless != 0u && mat.textureIndices.x != 0xFFFFFFFFu)
                        {
                            vec2 uv = uv0 * bw0 + uv1 * bw1 + uv2 * bw2;
                            uv = uv * mat.uvScaleOffset.xy + mat.uvScaleOffset.zw;
                            uint samplerIdx = mat.textureIndices.w & 0xFFu;
                            alpha *= textureLod(GE_BTEX(mat.textureIndices.x, samplerIdx), uv, 0.0).a;
                        }
#endif
                        if (alpha < mat.metallicAoAndFlags.z)
                            continue;
                    }
                    float rawZ = v0.z * bw0 + v1.z * bw1 + v2.z * bw2 + slopeBias;
                    if (!depthClamp && (rawZ < 0.0 || rawZ > 1.0))
                        continue;
                    float z = clamp(rawZ, 0.0, 1.0);
                    uint depthWord = floatBitsToUint(z);
                    if (depthWord != 0u)
                    {
                        uint px = scratchBase + uint(y) * pageTexels + uint(x);
                        atomicMax(depthBits[px], depthWord);
                    }
                }
            }
        }
    }
}
