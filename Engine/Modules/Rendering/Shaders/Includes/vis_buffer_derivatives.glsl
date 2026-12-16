#ifndef GE_VIS_BUFFER_DERIVATIVES_GLSL
#define GE_VIS_BUFFER_DERIVATIVES_GLSL

#include "cluster_lod_vis_common.glsl"

struct GE_VisBarycentrics
{
    vec3 b;
    vec3 dbdx;
    vec3 dbdy;
    float dDepthDx;
    float dDepthDy;
};

GE_VisBarycentrics GE_VisComputeBarycentricsAndDerivatives(
    vec4 c0, vec4 c1, vec4 c2, vec2 viewport, vec2 pixelCenter)
{
    GE_VisBarycentrics res;
    const float w0 = max(c0.w, 1e-5);
    const float w1 = max(c1.w, 1e-5);
    const float w2 = max(c2.w, 1e-5);

    const vec2 s0 = GE_ClusterNdcToPixel(c0.xy / w0, viewport);
    const vec2 s1 = GE_ClusterNdcToPixel(c1.xy / w1, viewport);
    const vec2 s2 = GE_ClusterNdcToPixel(c2.xy / w2, viewport);

    const float area2 = (s1.x - s0.x) * (s2.y - s0.y) - (s1.y - s0.y) * (s2.x - s0.x);
    const float invArea = abs(area2) > 1e-6 ? (1.0 / area2) : 0.0;

    const float l0 = ((s2.x - s1.x) * (pixelCenter.y - s1.y) - (s2.y - s1.y) * (pixelCenter.x - s1.x)) * invArea;
    const float l1 = ((s0.x - s2.x) * (pixelCenter.y - s2.y) - (s0.y - s2.y) * (pixelCenter.x - s2.x)) * invArea;
    const float l2 = 1.0 - l0 - l1;

    const float dl0dx = -(s2.y - s1.y) * invArea;
    const float dl0dy = (s2.x - s1.x) * invArea;
    const float dl1dx = -(s0.y - s2.y) * invArea;
    const float dl1dy = (s0.x - s2.x) * invArea;
    const float dl2dx = -(dl0dx + dl1dx);
    const float dl2dy = -(dl0dy + dl1dy);

    const float invW0 = 1.0 / w0;
    const float invW1 = 1.0 / w1;
    const float invW2 = 1.0 / w2;

    const vec3 pw = vec3(l0 * invW0, l1 * invW1, l2 * invW2);
    const float sumInvW = pw.x + pw.y + pw.z;
    const float scale = abs(sumInvW) > 1e-8 ? (1.0 / sumInvW) : 1.0;

    res.b = pw * scale;

    const vec3 dpwdx = vec3(dl0dx * invW0, dl1dx * invW1, dl2dx * invW2);
    const vec3 dpwdy = vec3(dl0dy * invW0, dl1dy * invW1, dl2dy * invW2);
    const float dSumDx = dpwdx.x + dpwdx.y + dpwdx.z;
    const float dSumDy = dpwdy.x + dpwdy.y + dpwdy.z;

    res.dbdx = (dpwdx - res.b * dSumDx) * scale;
    res.dbdy = (dpwdy - res.b * dSumDy) * scale;

    const float z0 = c0.z / w0;
    const float z1 = c1.z / w1;
    const float z2 = c2.z / w2;
    res.dDepthDx = dl0dx * z0 + dl1dx * z1 + dl2dx * z2;
    res.dDepthDy = dl0dy * z0 + dl1dy * z1 + dl2dy * z2;
    return res;
}

#endif // GE_VIS_BUFFER_DERIVATIVES_GLSL
