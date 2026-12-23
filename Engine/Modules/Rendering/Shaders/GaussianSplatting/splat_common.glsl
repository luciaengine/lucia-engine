// Shared 3D Gaussian Splatting GPU data layouts, quaternion utilities, and procedural noise helpers.
// Included by splat generators, stackable Splat Shader Modifiers, projection, and sorting passes.

#ifndef GE_SPLAT_COMMON_GLSL
#define GE_SPLAT_COMMON_GLSL

const float GE_SPLAT_SH_C0 = 0.28209479177387814;

struct GaussianRaw
{
    vec4 posOpacity;   // xyz local position, w linear opacity
    vec4 scalePad;     // xyz linear scale, w = uintBitsToFloat(regionIdx)
    vec4 rotQuat;      // w, x, y, z unit quaternion
    vec4 shDcPad;      // xyz f_dc_0..2, w = sun rim/translucency mask [0..1]
};

struct ProjectedSplatGPU
{
    vec2 centerPx;
    vec2 conicAB;      // conic.x, conic.y
    vec4 colorOpacity; // rgb, opacity
    float conicC;
    float radiusPx;
    float reverseZDepth;
    float pad;
};

struct SplatIndirectArgs
{
    // Offset 0: DrawIndirectCommand
    uint vertexCount;
    uint instanceCount;
    uint firstVertex;
    uint firstInstance;
    // Offset 16: DispatchIndirectCommand for radix hist / scatter
    uint sortGroupsX;
    uint sortGroupsY;
    uint sortGroupsZ;
    uint visibleCount;
    // Offset 32: DispatchIndirectCommand for radix scan_blocks / scan_apply
    uint scanGroupsX;
    uint scanGroupsY;
    uint scanGroupsZ;
    uint totalHistEntries;
};

vec3 GeSplatLinearColorToShDc(vec3 linearColor)
{
    return (linearColor - vec3(0.5)) / GE_SPLAT_SH_C0;
}

vec3 GeSplatShDcToLinearColor(vec3 shDc)
{
    return max(vec3(0.5) + shDc * GE_SPLAT_SH_C0, vec3(0.0));
}

// Quaternion representation throughout 3DGS buffers is (w, x, y, z).
vec4 GeSplatQuatMul(vec4 a, vec4 b)
{
    return vec4(
        a.x * b.x - a.y * b.y - a.z * b.z - a.w * b.w,
        a.x * b.y + a.y * b.x + a.z * b.w - a.w * b.z,
        a.x * b.z - a.y * b.w + a.z * b.x + a.w * b.y,
        a.x * b.w + a.y * b.z - a.z * b.y + a.w * b.x
    );
}

vec4 GeSplatQuatFromAxisAngle(vec3 axis, float angleRad)
{
    float halfAngle = 0.5 * angleRad;
    float s = sin(halfAngle);
    return vec4(cos(halfAngle), axis.x * s, axis.y * s, axis.z * s);
}

uint GeSplatPcHash(uint v)
{
    uint state = v * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

float GeSplatHash01(uint seed)
{
    return float(GeSplatPcHash(seed) & 0x00FFFFFFu) * (1.0 / 16777216.0);
}

float GeSplatValueNoise2D(vec2 p)
{
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);

    ivec2 ii = ivec2(i);
    uint h00 = GeSplatPcHash(uint(ii.x * 1664525 + ii.y * 1013904223));
    uint h10 = GeSplatPcHash(uint((ii.x + 1) * 1664525 + ii.y * 1013904223));
    uint h01 = GeSplatPcHash(uint(ii.x * 1664525 + (ii.y + 1) * 1013904223));
    uint h11 = GeSplatPcHash(uint((ii.x + 1) * 1664525 + (ii.y + 1) * 1013904223));

    float a = float(h00 & 0xFFFFu) * (1.0 / 65535.0);
    float b = float(h10 & 0xFFFFu) * (1.0 / 65535.0);
    float c = float(h01 & 0xFFFFu) * (1.0 / 65535.0);
    float d = float(h11 & 0xFFFFu) * (1.0 / 65535.0);

    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

float GeSplatFbm2D(vec2 p)
{
    float value = 0.0;
    float amp = 0.5;
    mat2 rot = mat2(0.80, -0.60, 0.60, 0.80);
    for (int i = 0; i < 4; ++i)
    {
        value += amp * GeSplatValueNoise2D(p);
        p = rot * p * 2.02 + vec2(17.13, 9.47);
        amp *= 0.5;
    }
    return value;
}

#endif // GE_SPLAT_COMMON_GLSL
