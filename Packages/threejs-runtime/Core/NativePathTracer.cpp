#include "NativePathTracer.h"

#include "Logger/Logger.h"
#include "Mathematics/Interpolation.h"

#include "Rendering/Materials/Shader/ShaderCompileService.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace GameEngine::ThreeJsRuntime
{

namespace
{

uint32_t AlignUpU32(uint32_t v, uint32_t a)
{
    return (a <= 1u) ? v : ((v + a - 1u) / a) * a;
}

void InvertMat4ColMajor(const float m[16], float out[16])
{
    float inv[16]{};
    inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] + m[9] * m[7] * m[14] +
             m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
    inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] - m[8] * m[7] * m[14] -
             m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
    inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] + m[8] * m[7] * m[13] +
             m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
    inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] - m[8] * m[6] * m[13] -
              m[12] * m[5] * m[10] + m[12] * m[6] * m[9];

    inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] - m[9] * m[3] * m[14] -
             m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
    inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] + m[8] * m[3] * m[14] +
             m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
    inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] - m[8] * m[3] * m[13] -
             m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
    inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] + m[8] * m[2] * m[13] +
              m[12] * m[1] * m[10] - m[12] * m[2] * m[9];

    inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] + m[5] * m[3] * m[14] +
             m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
    inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] - m[4] * m[3] * m[14] -
             m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
    inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] + m[4] * m[3] * m[13] +
              m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
    inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] - m[4] * m[2] * m[13] -
              m[12] * m[1] * m[6] + m[12] * m[2] * m[5];

    inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] - m[5] * m[3] * m[10] -
             m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
    inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] + m[4] * m[3] * m[10] +
             m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
    inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] - m[4] * m[3] * m[9] -
              m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
    inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] + m[4] * m[2] * m[9] +
              m[8] * m[1] * m[6] - m[8] * m[2] * m[5];

    const float det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    if (std::fabs(det) < 1e-12f)
    {
        for (int i = 0; i < 16; ++i)
            out[i] = (i % 5 == 0) ? 1.0f : 0.0f;
        return;
    }
    const float invDet = 1.0f / det;
    for (int i = 0; i < 16; ++i)
        out[i] = inv[i] * invDet;
}

void MulMat4ColMajor(const float a[16], const float b[16], float out[16])
{
    for (int col = 0; col < 4; ++col)
    {
        for (int row = 0; row < 4; ++row)
        {
            out[col * 4 + row] = a[0 * 4 + row] * b[col * 4 + 0] + a[1 * 4 + row] * b[col * 4 + 1] +
                                 a[2 * 4 + row] * b[col * 4 + 2] + a[3 * 4 + row] * b[col * 4 + 3];
        }
    }
}

uint64_t FnvMixBytes(uint64_t h, const void* ptr, size_t len)
{
    const auto* p = static_cast<const uint8_t*>(ptr);
    for (size_t i = 0; i < len; ++i)
    {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

struct alignas(16) GpuPtParams
{
    float InvViewProj[16]{};
    float CameraPos[4]{};
    float PrevViewProj[16]{};
    float PrevCameraPos[4]{};
    float SkyAndBg[4]{};
    float AmbientAndExposure[4]{};
    float ScalarParams[4]{}; // x = skyIntensity, y = radianceClamp, z = skyMode, w = 0
    float SunDir[4]{};       // xyz = normalized sun dir, w = 0
    float LensParams[4]{};   // x = aperture, y = focusDistance, z = envMapIntensity, w = 0
    uint32_t Dims[4]{};      // Width, Height, RowStridePixels, InstanceCount
    uint32_t TraceCfg[4]{};  // LightCount, MaxBounces, SamplesPerPixel, FrameIndex
    uint32_t Flags[4]{};     // HardReset, Accumulate, DenoiseEnabled, CameraMoved
    uint32_t ExtraCfg[4]{};  // x = envTexSlotPlus1, y = 0, z = 0, w = 0
};

struct alignas(16) GpuPtDenoiseParams
{
    uint32_t Dims[4]{};   // Width, Height, RowStridePixels, StepSize
    uint32_t Flags[4]{};  // IsFirstPass, IsFinalPass, PassIndex, CameraMoved
    float Params[4]{};    // Exposure, DenoiseStrength, 0, 0
};

struct alignas(16) GpuPtInstance
{
    float Model[16]{};
    float Normal[16]{};
    float Albedo[4]{};
    float EmissiveAndRoughness[4]{};
    float MetalAndExtra[4]{}; // x = metalness, y = transmission, z = ior, w = alphaCutoff
    float UvRow0[4]{};        // m00, m01, tx, doubleSided (0/1)
    float UvRow1[4]{};        // m10, m11, ty, 0
    float ClearcoatAndAtten[4]{}; // x = clearcoat, y = clearcoatRoughness, z = normalScale, w = attenuationDistance
    float AttenuationRgb[4]{};    // xyz = attenuationColor, w = 0
    uint32_t Offsets[4]{};        // VertexOffset, IndexOffset, TriangleCount, AlbedoSlotPlus1 (0 = none)
    uint32_t MapSlots[4]{};       // x = normalSlotPlus1, y = roughnessSlotPlus1, z = metalnessSlotPlus1, w = emissiveSlotPlus1
};

struct alignas(16) GpuPtVertex
{
    float Pos[4]{};  // xyz = pos, w = u
    float Norm[4]{}; // xyz = norm, w = v
};

struct alignas(16) GpuPtLight
{
    float PosOrDir[4]{};     // xyz = pos or to-light dir, w = range
    float ColorAndType[4]{}; // rgb = color * intensity, w = type (0=dir,1=point,2=spot,3=rect)
    float DirAndCone[4]{};   // spot emit dir + cosOuterCone, or rect normal + width
    float Extra[4]{};        // spot w=cosInnerCone; rect xyz=up, w=height
};

struct alignas(16) GpuPtTexDesc
{
    uint32_t Offset = 0;
    uint32_t Width = 1;
    uint32_t Height = 1;
    uint32_t FlipY = 0;
};

static constexpr const char* kPathTracerComputeGlsl = R"GLSL(
#version 460
#extension GL_EXT_ray_query : require

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

layout(set = 0, binding = 0) uniform accelerationStructureEXT uTlas;

layout(std140, set = 0, binding = 1) uniform PtParams
{
    mat4 uInvViewProj;
    vec4 uCameraPos;
    mat4 uPrevViewProj;
    vec4 uPrevCameraPos;
    vec4 uSkyAndBg;          // xyz = bg rgb, w = hasBg
    vec4 uAmbientAndExposure;// xyz = ambient rgb, w = exposure
    vec4 uScalarParams;      // x = skyIntensity, y = radianceClamp, z = skyMode
    vec4 uSunDir;            // xyz = normalized sun dir
    vec4 uLensParams;        // x = aperture, y = focusDistance, z = envMapIntensity, w = 0
    uvec4 uDims;             // x = width, y = height, z = rowStridePixels, w = instanceCount
    uvec4 uTraceCfg;         // x = lightCount, y = maxBounces, z = spp, w = frameIndex
    uvec4 uFlags;            // x = hardReset, y = accumulate, z = denoiseEnabled, w = cameraMoved
    uvec4 uExtraCfg;         // x = envTexSlotPlus1, y = 0, z = 0, w = 0
};

struct GpuInstance
{
    mat4 model;
    mat4 normalMat;
    vec4 albedo;
    vec4 emissiveAndRoughness;
    vec4 metalAndExtra;      // x = metalness, y = transmission, z = ior, w = alphaCutoff
    vec4 uvRow0;             // m00, m01, tx, doubleSided
    vec4 uvRow1;             // m10, m11, ty, 0
    vec4 clearcoatAndAtten;  // x = clearcoat, y = clearcoatRoughness, z = normalScale, w = attenuationDistance
    vec4 attenuationRgb;     // xyz = attenuationColor, w = 0
    uvec4 offsets;           // x = vertexOffset, y = indexOffset, z = triCount, w = albedoSlotPlus1
    uvec4 mapSlots;          // x = normalSlotPlus1, y = roughnessSlotPlus1, z = metalnessSlotPlus1, w = emissiveSlotPlus1
};

struct GpuVertex
{
    vec4 pos;  // xyz = position, w = u
    vec4 norm; // xyz = normal, w = v
};

struct GpuLight
{
    vec4 posOrDir;
    vec4 colorAndType;
    vec4 dirAndCone;
    vec4 extra;
};

layout(std430, set = 0, binding = 2) readonly buffer PtInstances { GpuInstance ge_ptInstances[]; };
layout(std430, set = 0, binding = 3) readonly buffer PtVertices  { GpuVertex   ge_ptVertices[]; };
layout(std430, set = 0, binding = 4) readonly buffer PtIndices   { uint        ge_ptIndices[]; };
layout(std430, set = 0, binding = 5) readonly buffer PtLights    { GpuLight    ge_ptLights[]; };
layout(std430, set = 0, binding = 6) writeonly buffer PtAccum       { vec4        ge_ptAccum[]; };
layout(std430, set = 0, binding = 7) writeonly buffer PtOutput      { uint        ge_ptOutput[]; };
layout(std430, set = 0, binding = 8) writeonly buffer PtGuide       { vec4        ge_ptGuide[]; };
layout(std430, set = 0, binding = 9) readonly  buffer PtPrevAccum   { vec4        ge_ptPrevAccum[]; };
layout(std430, set = 0, binding = 10) readonly buffer PtPrevGuide   { vec4        ge_ptPrevGuide[]; };
layout(std430, set = 0, binding = 11) readonly buffer PtPrevMoments { vec4        ge_ptPrevMoments[]; };
layout(std430, set = 0, binding = 12) writeonly buffer PtMoments    { vec4        ge_ptMoments[]; };
layout(std430, set = 0, binding = 13) readonly  buffer PtTexels     { uint        ge_ptTexels[]; };
layout(std430, set = 0, binding = 14) readonly  buffer PtTexDescs   { uvec4       ge_ptTexDescs[]; };

const float kPi = 3.14159265359;

float Luminance(vec3 c)
{
    return dot(c, vec3(0.2126, 0.7152, 0.0722));
}

uint PcgHash(uint v)
{
    uint state = v * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

float Rand01(inout uint rng)
{
    rng = PcgHash(rng);
    return float(rng & 0x00FFFFFFu) / 16777216.0;
}

void BuildOrthonormalBasis(vec3 n, out vec3 t, out vec3 b)
{
    vec3 up = abs(n.z) < 0.999 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
    t = normalize(cross(up, n));
    b = cross(n, t);
}

vec3 SampleCosineHemisphere(vec3 n, float u1, float u2)
{
    float r = sqrt(u1);
    float phi = 2.0 * kPi * u2;
    vec3 local = vec3(r * cos(phi), r * sin(phi), sqrt(max(0.0, 1.0 - u1)));
    vec3 t, b;
    BuildOrthonormalBasis(n, t, b);
    return normalize(t * local.x + b * local.y + n * local.z);
}

vec3 SampleGgxHalf(vec3 n, float roughness, float u1, float u2)
{
    float a = max(0.02, roughness * roughness);
    float a2 = a * a;
    float phi = 2.0 * kPi * u2;
    float cosTheta = sqrt((1.0 - u1) / max(1e-5, 1.0 + (a2 - 1.0) * u1));
    float sinTheta = sqrt(max(0.0, 1.0 - cosTheta * cosTheta));
    vec3 local = vec3(sinTheta * cos(phi), sinTheta * sin(phi), cosTheta);
    vec3 t, b;
    BuildOrthonormalBasis(n, t, b);
    return normalize(t * local.x + b * local.y + n * local.z);
}

float DistributionGgx(float nDotH, float roughness)
{
    float a = max(0.02, roughness * roughness);
    float a2 = a * a;
    float d = nDotH * nDotH * (a2 - 1.0) + 1.0;
    return a2 / max(1e-5, kPi * d * d);
}

float GeometrySmith(float nDotV, float nDotL, float roughness)
{
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    float gv = nDotV / max(1e-5, nDotV * (1.0 - k) + k);
    float gl = nDotL / max(1e-5, nDotL * (1.0 - k) + k);
    return gv * gl;
}

vec3 FresnelSchlick(float cosTheta, vec3 F0)
{
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

vec3 SrgbToLinear(vec3 c)
{
    return pow(clamp(c, 0.0, 1.0), vec3(2.2));
}

vec4 UnpackRgba8(uint packed)
{
    return vec4(
        float(packed & 0xFFu),
        float((packed >> 8u) & 0xFFu),
        float((packed >> 16u) & 0xFFu),
        float((packed >> 24u) & 0xFFu)) / 255.0;
}

vec4 SamplePtTextureLinear(uint slotPlus1, vec2 uv)
{
    uvec4 desc = ge_ptTexDescs[slotPlus1 - 1u];
    uint w = max(1u, desc.y);
    uint h = max(1u, desc.z);
    vec2 fuv = fract(uv);
    if (desc.w != 0u)
        fuv.y = 1.0 - fuv.y;
    float fx = fuv.x * float(w) - 0.5;
    float fy = fuv.y * float(h) - 0.5;
    int x0 = int(floor(fx));
    int y0 = int(floor(fy));
    float tx = fract(fx);
    float ty = fract(fy);
    int x1 = (x0 + 1 + int(w)) % int(w);
    int y1 = (y0 + 1 + int(h)) % int(h);
    x0 = (x0 + int(w)) % int(w);
    y0 = (y0 + int(h)) % int(h);
    vec4 c00 = UnpackRgba8(ge_ptTexels[desc.x + uint(y0) * w + uint(x0)]);
    vec4 c10 = UnpackRgba8(ge_ptTexels[desc.x + uint(y0) * w + uint(x1)]);
    vec4 c01 = UnpackRgba8(ge_ptTexels[desc.x + uint(y1) * w + uint(x0)]);
    vec4 c11 = UnpackRgba8(ge_ptTexels[desc.x + uint(y1) * w + uint(x1)]);
    return mix(mix(c00, c10, tx), mix(c01, c11, tx), ty);
}

vec4 SamplePtTexture(uint slotPlus1, vec2 uv)
{
    vec4 rgba = SamplePtTextureLinear(slotPlus1, uv);
    return vec4(SrgbToLinear(rgba.rgb), rgba.a);
}

vec3 SamplePtTextureEquirect(uint slotPlus1, vec3 dir)
{
    vec3 d = normalize(dir);
    float u = atan(d.z, d.x) / (2.0 * kPi) + 0.5;
    float v = acos(clamp(d.y, -1.0, 1.0)) / kPi;
    return SamplePtTexture(slotPlus1, vec2(u, v)).rgb;
}

vec3 EvalSky(vec3 dir)
{
    if (uExtraCfg.x > 0u)
        return SamplePtTextureEquirect(uExtraCfg.x, dir) * max(0.05, uLensParams.z);
    float intensity = max(0.05, uScalarParams.x);
    uint mode = uint(uScalarParams.z + 0.5);
    if (mode == 1u || (mode == 0u && uSkyAndBg.w > 0.5))
        return uSkyAndBg.xyz * intensity;
    if (mode == 2u)
    {
        vec3 sunD = normalize(uSunDir.xyz);
        float cosTheta = max(dot(dir, sunD), 0.0);
        float horizon = pow(1.0 - clamp(abs(dir.y), 0.0, 1.0), 3.0);
        vec3 zenith = vec3(0.09, 0.25, 0.62);
        vec3 haze = vec3(0.62, 0.72, 0.86);
        vec3 ground = vec3(0.08, 0.09, 0.11);
        vec3 rayleigh = dir.y >= 0.0 ? mix(zenith, haze, horizon) : mix(haze, ground, clamp(-dir.y * 3.0, 0.0, 1.0));
        float mie = pow(cosTheta, 24.0) * 0.45 + pow(cosTheta, 768.0) * 14.0;
        vec3 sunCol = vec3(1.0, 0.94, 0.82);
        return (rayleigh + sunCol * mie) * intensity;
    }
    vec3 ground = vec3(0.08, 0.09, 0.10);
    vec3 horizon = vec3(0.45, 0.56, 0.72);
    vec3 zenith = vec3(0.14, 0.28, 0.58);
    vec3 sky = dir.y >= 0.0 ? mix(horizon, zenith, pow(dir.y, 0.65)) : mix(horizon, ground, clamp(-dir.y * 2.5, 0.0, 1.0));
    return sky * intensity;
}

bool TraceShadowRay(vec3 origin, vec3 dir, float maxDist)
{
    if (uDims.w == 0u)
        return false;
    rayQueryEXT srq;
    rayQueryInitializeEXT(srq, uTlas, gl_RayFlagsOpaqueEXT | gl_RayFlagsTerminateOnFirstHitEXT,
                          0xFFu, origin, 0.002, dir, maxDist);
    while (rayQueryProceedEXT(srq)) { }
    return rayQueryGetIntersectionTypeEXT(srq, true) != gl_RayQueryCommittedIntersectionNoneEXT;
}

vec3 AcesTonemap(vec3 x)
{
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

vec3 LinearToSrgb(vec3 c)
{
    return pow(clamp(c, 0.0, 1.0), vec3(1.0 / 2.2));
}

void main()
{
    if (gl_GlobalInvocationID.x >= uDims.x || gl_GlobalInvocationID.y >= uDims.y)
        return;

    uint pxIdx = gl_GlobalInvocationID.y * uDims.x + gl_GlobalInvocationID.x;
    uint outIdx = gl_GlobalInvocationID.y * uDims.z + gl_GlobalInvocationID.x;

    uint seed = pxIdx * 1973u + uTraceCfg.w * 9277u + 26699u;
    uint spp = max(1u, uTraceCfg.z);
    uint maxBounces = max(1u, uTraceCfg.y);

    vec3 frameRadiance = vec3(0.0);
    vec3 gHitPos = vec3(0.0);
    vec3 gNormal = vec3(0.0);
    float gDepth = -1.0;
    vec3 gAlbedo = vec3(0.0);
    float gRoughness = 1.0;
    bool gRecorded = false;

    for (uint s = 0u; s < spp; ++s)
    {
        float jx = (spp > 1u || uFlags.y != 0u) ? (Rand01(seed) - 0.5) : 0.0;
        float jy = (spp > 1u || uFlags.y != 0u) ? (Rand01(seed) - 0.5) : 0.0;
        vec2 uv = (vec2(gl_GlobalInvocationID.xy) + vec2(0.5 + jx, 0.5 + jy)) / vec2(uDims.xy);
        vec2 ndc = vec2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);

        vec4 pNear = uInvViewProj * vec4(ndc, -1.0, 1.0);
        vec4 pFar  = uInvViewProj * vec4(ndc,  1.0, 1.0);
        pNear.xyz /= pNear.w;
        pFar.xyz  /= pFar.w;

        vec3 ro = pNear.xyz;
        vec3 rd = normalize(pFar.xyz - pNear.xyz);

        // Thin-lens depth of field when aperture > 0
        if (uLensParams.x > 1e-5 && uLensParams.y > 1e-3)
        {
            vec4 cNear = uInvViewProj * vec4(0.0, 0.0, -1.0, 1.0);
            vec4 cFar = uInvViewProj * vec4(0.0, 0.0, 1.0, 1.0);
            vec4 rNear = uInvViewProj * vec4(1.0, 0.0, -1.0, 1.0);
            vec4 uNear = uInvViewProj * vec4(0.0, 1.0, -1.0, 1.0);
            cNear.xyz /= cNear.w;
            cFar.xyz /= cFar.w;
            rNear.xyz /= rNear.w;
            uNear.xyz /= uNear.w;
            vec3 camFwd = normalize(cFar.xyz - cNear.xyz);
            vec3 camRight = normalize(rNear.xyz - cNear.xyz);
            vec3 camUp = normalize(uNear.xyz - cNear.xyz);
            float diskR = sqrt(Rand01(seed)) * uLensParams.x;
            float diskTheta = 2.0 * kPi * Rand01(seed);
            float focalT = uLensParams.y / max(0.05, dot(rd, camFwd));
            vec3 focusPoint = ro + rd * focalT;
            ro += camRight * (diskR * cos(diskTheta)) + camUp * (diskR * sin(diskTheta));
            rd = normalize(focusPoint - ro);
        }

        vec3 throughput = vec3(1.0);
        vec3 sampleRad = vec3(0.0);
        uint alphaSkips = 0u;

        uint bounce = 0u;
        for (uint step = 0u; step < maxBounces + 8u && bounce < maxBounces; ++step)
        {
            if (uDims.w == 0u)
            {
                if (!gRecorded)
                    gRecorded = true;
                sampleRad += throughput * EvalSky(rd);
                break;
            }

            rayQueryEXT rq;
            rayQueryInitializeEXT(rq, uTlas, gl_RayFlagsOpaqueEXT, 0xFFu, ro, 0.0015, rd, 10000.0);
            while (rayQueryProceedEXT(rq)) { }

            if (rayQueryGetIntersectionTypeEXT(rq, true) == gl_RayQueryCommittedIntersectionNoneEXT)
            {
                if (!gRecorded)
                    gRecorded = true;
                sampleRad += throughput * EvalSky(rd);
                break;
            }

            float hitT = rayQueryGetIntersectionTEXT(rq, true);
            uint instIdx = uint(rayQueryGetIntersectionInstanceCustomIndexEXT(rq, true));
            uint primIdx = uint(rayQueryGetIntersectionPrimitiveIndexEXT(rq, true));
            vec2 bary = rayQueryGetIntersectionBarycentricsEXT(rq, true);
            bool frontFace = rayQueryGetIntersectionFrontFaceEXT(rq, true);

            GpuInstance inst = ge_ptInstances[instIdx];
            uint vBase = inst.offsets.x;
            uint iBase = inst.offsets.y + primIdx * 3u;

            uint i0 = ge_ptIndices[iBase + 0u];
            uint i1 = ge_ptIndices[iBase + 1u];
            uint i2 = ge_ptIndices[iBase + 2u];

            GpuVertex gv0 = ge_ptVertices[vBase + i0];
            GpuVertex gv1 = ge_ptVertices[vBase + i1];
            GpuVertex gv2 = ge_ptVertices[vBase + i2];

            float b0 = 1.0 - bary.x - bary.y;
            vec3 localN = normalize(gv0.norm.xyz * b0 + gv1.norm.xyz * bary.x + gv2.norm.xyz * bary.y);
            mat3 nMat = mat3(inst.normalMat[0].xyz, inst.normalMat[1].xyz, inst.normalMat[2].xyz);
            vec3 N = normalize(nMat * localN);

            vec3 p0 = (inst.model * vec4(gv0.pos.xyz, 1.0)).xyz;
            vec3 p1 = (inst.model * vec4(gv1.pos.xyz, 1.0)).xyz;
            vec3 p2 = (inst.model * vec4(gv2.pos.xyz, 1.0)).xyz;
            vec3 geomN = normalize(cross(p1 - p0, p2 - p0));
            bool hitFront = dot(geomN, -rd) >= 0.0;
            if (!hitFront)
                geomN = -geomN;
            if (dot(N, geomN) < 0.0)
                N = -N;

            vec3 hitPos = p0 * b0 + p1 * bary.x + p2 * bary.y;
            vec3 V = -rd;

            vec2 uv0Raw = vec2(gv0.pos.w, gv0.norm.w);
            vec2 uv1Raw = vec2(gv1.pos.w, gv1.norm.w);
            vec2 uv2Raw = vec2(gv2.pos.w, gv2.norm.w);
            vec2 uv0 = vec2(inst.uvRow0.x * uv0Raw.x + inst.uvRow0.y * uv0Raw.y + inst.uvRow0.z,
                            inst.uvRow1.x * uv0Raw.x + inst.uvRow1.y * uv0Raw.y + inst.uvRow1.z);
            vec2 uv1 = vec2(inst.uvRow0.x * uv1Raw.x + inst.uvRow0.y * uv1Raw.y + inst.uvRow0.z,
                            inst.uvRow1.x * uv1Raw.x + inst.uvRow1.y * uv1Raw.y + inst.uvRow1.z);
            vec2 uv2 = vec2(inst.uvRow0.x * uv2Raw.x + inst.uvRow0.y * uv2Raw.y + inst.uvRow0.z,
                            inst.uvRow1.x * uv2Raw.x + inst.uvRow1.y * uv2Raw.y + inst.uvRow1.z);
            vec2 uv = uv0 * b0 + uv1 * bary.x + uv2 * bary.y;

            if (inst.mapSlots.x > 0u)
            {
                vec3 e1 = p1 - p0;
                vec3 e2 = p2 - p0;
                vec2 duv1 = uv1 - uv0;
                vec2 duv2 = uv2 - uv0;
                float detUv = duv1.x * duv2.y - duv2.x * duv1.y;
                if (abs(detUv) > 1e-8)
                {
                    float invDetUv = 1.0 / detUv;
                    vec3 rawT = (e1 * duv2.y - e2 * duv1.y) * invDetUv;
                    vec3 rawB = (e2 * duv1.x - e1 * duv2.x) * invDetUv;
                    vec3 orthoT = rawT - N * dot(N, rawT);
                    if (dot(orthoT, orthoT) > 1e-8)
                    {
                        vec3 T = normalize(orthoT);
                        float handed = dot(cross(N, T), rawB) < 0.0 ? -1.0 : 1.0;
                        vec3 B = normalize(cross(N, T)) * handed;
                        vec3 nSample = SamplePtTextureLinear(inst.mapSlots.x, uv).xyz * 2.0 - 1.0;
                        nSample.xy *= inst.clearcoatAndAtten.z;
                        vec3 mappedN = T * nSample.x + B * nSample.y + N * nSample.z;
                        if (dot(mappedN, mappedN) > 1e-8)
                        {
                            N = normalize(mappedN);
                            if (dot(N, geomN) < 0.0)
                                N = normalize(N - geomN * dot(N, geomN) + geomN * 0.05);
                        }
                    }
                }
            }

            vec3 albedo = clamp(inst.albedo.rgb, vec3(0.0), vec3(1.0));
            float texAlpha = inst.albedo.a;
            if (inst.offsets.w > 0u)
            {
                vec4 texel = SamplePtTexture(inst.offsets.w, uv);
                albedo *= texel.rgb;
                texAlpha *= texel.a;
            }
            float alphaCutoff = inst.metalAndExtra.w;
            if (alphaCutoff > 0.0 && texAlpha < alphaCutoff && alphaSkips < 8u)
            {
                ro = hitPos + rd * 0.0025;
                ++alphaSkips;
                continue;
            }
            uint activeBounce = bounce++;

            vec3 emissive = inst.emissiveAndRoughness.rgb;
            if (inst.mapSlots.w > 0u)
                emissive *= SamplePtTexture(inst.mapSlots.w, uv).rgb;
            float roughness = clamp(inst.emissiveAndRoughness.w, 0.04, 1.0);
            if (inst.mapSlots.y > 0u)
                roughness = clamp(roughness * SamplePtTextureLinear(inst.mapSlots.y, uv).g, 0.04, 1.0);
            float metalness = clamp(inst.metalAndExtra.x, 0.0, 1.0);
            if (inst.mapSlots.z > 0u)
                metalness = clamp(metalness * SamplePtTextureLinear(inst.mapSlots.z, uv).b, 0.0, 1.0);
            float clearcoat = clamp(inst.clearcoatAndAtten.x, 0.0, 1.0);
            float ccRough = clamp(inst.clearcoatAndAtten.y, 0.04, 1.0);
            float transmission = clamp(inst.metalAndExtra.y, 0.0, 1.0);
            float ior = max(1.01, inst.metalAndExtra.z);
            vec3 F0 = mix(vec3(0.04), albedo, metalness);

            if (!gRecorded)
            {
                gHitPos = hitPos;
                gNormal = N;
                gDepth = length(hitPos - uCameraPos.xyz);
                gAlbedo = albedo;
                float emissivePeak = max(emissive.r, max(emissive.g, emissive.b));
                gRoughness = (emissivePeak > 0.05) ? 0.0 : roughness;
                gRecorded = true;
            }

            sampleRad += throughput * emissive;

            // Dielectric glass branch (Schlick Fresnel reflection vs Snell refraction + Beer-Lambert volume)
            if (transmission > 0.01)
            {
                if (!hitFront && inst.clearcoatAndAtten.w > 1e-4)
                {
                    vec3 sigmaA = -log(max(inst.attenuationRgb.rgb, vec3(1e-4))) / inst.clearcoatAndAtten.w;
                    throughput *= exp(-sigmaA * hitT);
                }
                float eta = hitFront ? (1.0 / ior) : ior;
                float cosI = clamp(dot(N, V), 0.0, 1.0);
                float f0Scalar = (1.0 - ior) / (1.0 + ior);
                f0Scalar = f0Scalar * f0Scalar;
                float reflProb = f0Scalar + (1.0 - f0Scalar) * pow(1.0 - cosI, 5.0);
                vec3 refrDir = refract(-V, N, eta);
                bool tir = dot(refrDir, refrDir) < 1e-6;
                if (tir || Rand01(seed) < reflProb)
                {
                    vec3 roughN = SampleGgxHalf(N, roughness * 0.35, Rand01(seed), Rand01(seed));
                    rd = normalize(reflect(-V, roughN));
                    ro = hitPos + geomN * 0.0025;
                }
                else
                {
                    vec3 tint = mix(vec3(1.0), albedo, hitFront ? transmission * 0.5 : transmission);
                    throughput *= tint;
                    rd = normalize(refrDir);
                    ro = hitPos - geomN * 0.0025;
                }
                continue;
            }

            // Ambient fill
            sampleRad += throughput * albedo * (1.0 - metalness) * uAmbientAndExposure.xyz * 0.25;

            // Direct lighting with hardware ray-traced shadows
            uint lCount = uTraceCfg.x;
            for (uint li = 0u; li < lCount; ++li)
            {
                GpuLight lt = ge_ptLights[li];
                vec3 L;
                float maxDist = 10000.0;
                float atten = 1.0;
                uint lType = uint(lt.colorAndType.w + 0.5);
                if (lType == 0u)
                {
                    L = normalize(lt.posOrDir.xyz);
                }
                else if (lType == 1u)
                {
                    vec3 toL = lt.posOrDir.xyz - hitPos;
                    float dist2 = max(1e-4, dot(toL, toL));
                    maxDist = sqrt(dist2);
                    L = toL / maxDist;
                    atten = 1.0 / dist2;
                    if (lt.posOrDir.w > 0.0 && maxDist > lt.posOrDir.w)
                        continue;
                }
                else if (lType == 2u)
                {
                    vec3 toL = lt.posOrDir.xyz - hitPos;
                    float dist2 = max(1e-4, dot(toL, toL));
                    maxDist = sqrt(dist2);
                    L = toL / maxDist;
                    if (lt.posOrDir.w > 0.0 && maxDist > lt.posOrDir.w)
                        continue;
                    float cosAng = dot(-L, normalize(lt.dirAndCone.xyz));
                    float cosOuter = lt.dirAndCone.w;
                    float cosInner = max(cosOuter + 0.001, lt.extra.w);
                    float cone = clamp((cosAng - cosOuter) / (cosInner - cosOuter), 0.0, 1.0);
                    if (cone <= 0.0)
                        continue;
                    atten = cone / dist2;
                }
                else
                {
                    vec3 lightN = normalize(lt.dirAndCone.xyz);
                    vec3 lightUp = normalize(lt.extra.xyz);
                    vec3 lightRight = normalize(cross(lightUp, lightN));
                    float uRect = (Rand01(seed) - 0.5) * max(0.01, lt.dirAndCone.w);
                    float vRect = (Rand01(seed) - 0.5) * max(0.01, lt.extra.w);
                    vec3 samplePt = lt.posOrDir.xyz + lightRight * uRect + lightUp * vRect;
                    vec3 toL = samplePt - hitPos;
                    float dist2 = max(1e-4, dot(toL, toL));
                    maxDist = sqrt(dist2);
                    L = toL / maxDist;
                    float cosLight = dot(-L, lightN);
                    if (cosLight <= 0.0)
                        continue;
                    float area = max(0.001, lt.dirAndCone.w * lt.extra.w);
                    atten = (cosLight * area) / (dist2 * kPi);
                }

                float nDotL = dot(N, L);
                if (nDotL <= 0.0)
                    continue;

                if (TraceShadowRay(hitPos + geomN * 0.0025, L, maxDist - 0.003))
                    continue;

                vec3 H = normalize(V + L);
                float nDotV = max(1e-4, dot(N, V));
                float nDotH = max(0.0, dot(N, H));
                float vDotH = max(0.0, dot(V, H));

                vec3 F = FresnelSchlick(vDotH, F0);
                float D = DistributionGgx(nDotH, roughness);
                float G = GeometrySmith(nDotV, nDotL, roughness);
                vec3 spec = (D * G * F) / max(1e-4, 4.0 * nDotV * nDotL);
                vec3 kD = (vec3(1.0) - F) * (1.0 - metalness);
                vec3 brdf = kD * (albedo / kPi) + spec;
                if (clearcoat > 0.01)
                {
                    vec3 ccF = FresnelSchlick(vDotH, vec3(0.04));
                    float ccD = DistributionGgx(nDotH, ccRough);
                    float ccG = GeometrySmith(nDotV, nDotL, ccRough);
                    vec3 ccSpec = (ccD * ccG * ccF) / max(1e-4, 4.0 * nDotV * nDotL);
                    brdf = brdf * (1.0 - clearcoat * ccF.r) + clearcoat * ccSpec;
                }

                sampleRad += throughput * brdf * lt.colorAndType.rgb * nDotL * atten;
            }

            // Sample next bounce direction
            float nDotV = max(1e-4, dot(N, V));
            vec3 Fv = FresnelSchlick(nDotV, F0);
            float ccProb = clearcoat > 0.01
                               ? clamp(clearcoat * (0.04 + 0.96 * pow(clamp(1.0 - nDotV, 0.0, 1.0), 5.0)), 0.0, 0.85)
                               : 0.0;
            float specProb = clamp(mix(0.15, 0.9, max(Fv.r, max(Fv.g, Fv.b))), 0.1, 0.95);
            float uLayer = Rand01(seed);
            float uChoice = Rand01(seed);
            float u1 = Rand01(seed);
            float u2 = Rand01(seed);

            if (ccProb > 0.0 && uLayer < ccProb)
            {
                vec3 H = SampleGgxHalf(N, ccRough, u1, u2);
                vec3 nextDir = reflect(-V, H);
                float nDotL = dot(N, nextDir);
                if (nDotL <= 0.0)
                    break;
                float nDotH = max(1e-4, dot(N, H));
                float vDotH = max(1e-4, dot(V, H));
                vec3 ccF = FresnelSchlick(vDotH, vec3(0.04));
                float ccG = GeometrySmith(nDotV, nDotL, ccRough);
                throughput *= (clearcoat * ccF * ccG * vDotH) / max(1e-4, nDotV * nDotH * ccProb);
                rd = nextDir;
            }
            else
            {
                if (ccProb > 0.0)
                    throughput *= (1.0 - ccProb);
                if (uChoice < specProb)
                {
                    vec3 H = SampleGgxHalf(N, roughness, u1, u2);
                    vec3 nextDir = reflect(-V, H);
                    float nDotL = dot(N, nextDir);
                    if (nDotL <= 0.0)
                        break;
                    float nDotH = max(1e-4, dot(N, H));
                    float vDotH = max(1e-4, dot(V, H));
                    vec3 F = FresnelSchlick(vDotH, F0);
                    float G = GeometrySmith(nDotV, nDotL, roughness);
                    throughput *= (F * G * vDotH) / max(1e-4, nDotV * nDotH * specProb);
                    rd = nextDir;
                }
                else
                {
                    vec3 nextDir = SampleCosineHemisphere(N, u1, u2);
                    vec3 kD = (vec3(1.0) - Fv) * (1.0 - metalness);
                    throughput *= kD * albedo / max(1e-4, 1.0 - specProb);
                    rd = nextDir;
                }
            }

            ro = hitPos + geomN * 0.0025;

            if (activeBounce >= 2u)
            {
                float p = clamp(max(throughput.r, max(throughput.g, throughput.b)), 0.05, 0.95);
                if (Rand01(seed) > p)
                    break;
                throughput /= p;
            }
        }

        float radClamp = max(1.0, uScalarParams.y);
        frameRadiance += clamp(sampleRad, vec3(0.0), vec3(radClamp));
    }

    frameRadiance /= float(spp);
    float curLum = Luminance(frameRadiance);

    vec3 outMean = frameRadiance;
    float outCount = 1.0;
    float outM1 = curLum;
    float outM2 = curLum * curLum;

    if (uFlags.x == 0u && uFlags.y != 0u && gDepth > 0.0)
    {
        if (uFlags.w == 0u)
        {
            vec4 prevAccum = ge_ptPrevAccum[pxIdx];
            vec4 prevMom = ge_ptPrevMoments[pxIdx];
            outCount = max(1.0, prevAccum.a + 1.0);
            float alpha = 1.0 / outCount;
            outMean = mix(prevAccum.rgb, frameRadiance, alpha);
            float mAlpha = max(alpha, 0.05);
            outM1 = mix(prevMom.x, curLum, mAlpha);
            outM2 = mix(prevMom.y, curLum * curLum, mAlpha);
        }
        else
        {
            vec4 prevClip = uPrevViewProj * vec4(gHitPos, 1.0);
            if (prevClip.w > 1e-4)
            {
                vec2 prevNdc = prevClip.xy / prevClip.w;
                vec2 prevUv = vec2(prevNdc.x * 0.5 + 0.5, 0.5 - prevNdc.y * 0.5);
                if (prevUv.x >= 0.0 && prevUv.x <= 1.0 && prevUv.y >= 0.0 && prevUv.y <= 1.0)
                {
                    float expectedPrevDepth = length(gHitPos - uPrevCameraPos.xyz);
                    vec2 prevPx = prevUv * vec2(uDims.xy) - vec2(0.5);
                    ivec2 basePx = ivec2(floor(prevPx));
                    vec2 frac = fract(prevPx);
                    float bWeights[4] = float[4](
                        (1.0 - frac.x) * (1.0 - frac.y),
                        frac.x * (1.0 - frac.y),
                        (1.0 - frac.x) * frac.y,
                        frac.x * frac.y
                    );
                    ivec2 bOffsets[4] = ivec2[4](ivec2(0, 0), ivec2(1, 0), ivec2(0, 1), ivec2(1, 1));
                    float depthTol = max(0.06 * expectedPrevDepth, 0.05);

                    vec3 histRgb = vec3(0.0);
                    float histCount = 0.0;
                    vec2 histMoments = vec2(0.0);
                    float totalW = 0.0;

                    for (int ti = 0; ti < 4; ++ti)
                    {
                        ivec2 q = basePx + bOffsets[ti];
                        if (q.x < 0 || q.y < 0 || q.x >= int(uDims.x) || q.y >= int(uDims.y))
                            continue;
                        uint qIdx = uint(q.y) * uDims.x + uint(q.x);
                        vec4 pg0 = ge_ptPrevGuide[qIdx * 2u + 0u];
                        vec4 pg1 = ge_ptPrevGuide[qIdx * 2u + 1u];
                        if (pg0.w <= 0.0 ||
                            dot(gNormal, pg0.xyz) <= 0.88 ||
                            abs(expectedPrevDepth - pg0.w) > depthTol ||
                            length(gAlbedo - pg1.xyz) >= 0.18 ||
                            abs(gRoughness - pg1.w) >= 0.25)
                            continue;

                        float w = bWeights[ti];
                        vec4 pa = ge_ptPrevAccum[qIdx];
                        vec4 pm = ge_ptPrevMoments[qIdx];
                        histRgb += pa.rgb * w;
                        histCount += pa.a * w;
                        histMoments += pm.xy * w;
                        totalW += w;
                    }

                    if (totalW <= 1e-4)
                    {
                        ivec2 centerPx = clamp(ivec2(round(prevPx)), ivec2(0), ivec2(uDims.xy) - ivec2(1));
                        float wideTol = max(0.08 * expectedPrevDepth, 0.08);
                        for (int dy = -1; dy <= 1; ++dy)
                        {
                            for (int dx = -1; dx <= 1; ++dx)
                            {
                                ivec2 q = centerPx + ivec2(dx, dy);
                                if (q.x < 0 || q.y < 0 || q.x >= int(uDims.x) || q.y >= int(uDims.y))
                                    continue;
                                uint qIdx = uint(q.y) * uDims.x + uint(q.x);
                                vec4 pg0 = ge_ptPrevGuide[qIdx * 2u + 0u];
                                vec4 pg1 = ge_ptPrevGuide[qIdx * 2u + 1u];
                                if (pg0.w <= 0.0 ||
                                    dot(gNormal, pg0.xyz) <= 0.88 ||
                                    abs(expectedPrevDepth - pg0.w) > wideTol ||
                                    length(gAlbedo - pg1.xyz) >= 0.18 ||
                                    abs(gRoughness - pg1.w) >= 0.25)
                                    continue;
                                vec4 pa = ge_ptPrevAccum[qIdx];
                                vec4 pm = ge_ptPrevMoments[qIdx];
                                histRgb += pa.rgb;
                                histCount += pa.a;
                                histMoments += pm.xy;
                                totalW += 1.0;
                            }
                        }
                        if (totalW > 1e-4)
                        {
                            histRgb /= totalW;
                            histCount = min(histCount / totalW, 4.0);
                            histMoments /= totalW;
                            totalW = 1.0;
                        }
                    }

                    if (totalW > 1e-4)
                    {
                        histRgb /= totalW;
                        histCount /= totalW;
                        histMoments /= totalW;

                        float maxHist = mix(3.0, 20.0, smoothstep(0.06, 0.35, gRoughness));
                        outCount = clamp(histCount + 1.0, 1.0, maxHist);
                        float alpha = 1.0 / outCount;

                        if (histCount >= 3.0)
                        {
                            float histLum = max(histMoments.x, 0.05);
                            float histStd = sqrt(max(0.0, histMoments.y - histMoments.x * histMoments.x));
                            float fireflyCap = histLum + max(4.0 * histStd, 1.5 * histLum + 0.5);
                            if (curLum > fireflyCap && curLum > 1e-4)
                            {
                                frameRadiance *= (fireflyCap / curLum);
                                curLum = fireflyCap;
                            }
                        }

                        outMean = mix(histRgb, frameRadiance, alpha);
                        float mAlpha = max(alpha, 0.12);
                        outM1 = mix(histMoments.x, curLum, mAlpha);
                        outM2 = mix(histMoments.y, curLum * curLum, mAlpha);
                    }
                }
            }
        }
    }

    ge_ptAccum[pxIdx] = vec4(outMean, outCount);
    ge_ptMoments[pxIdx] = vec4(outM1, outM2, outCount, 0.0);

    ge_ptGuide[pxIdx * 2u + 0u] = vec4(gNormal, gDepth);
    ge_ptGuide[pxIdx * 2u + 1u] = vec4(gAlbedo, gRoughness);

    if (uFlags.z == 0u)
    {
        vec3 mapped;
        if (uExtraCfg.y == 1u)
        {
            if (gDepth > 0.0)
            {
                float d = clamp(1.0 / (1.0 + gDepth * 0.05), 0.15, 1.0);
                mapped = vec3(0.08 * d, 0.85 * d, 0.55 * d);
            }
            else
            {
                mapped = vec3(0.06, 0.10, 0.18);
            }
        }
        else if (uExtraCfg.y == 2u)
        {
            mapped = (gDepth > 0.0) ? clamp(gNormal * 0.5 + 0.5, 0.0, 1.0) : vec3(0.05, 0.05, 0.08);
        }
        else if (uExtraCfg.y == 3u)
        {
            mapped = (gDepth > 0.0) ? clamp(gAlbedo, 0.0, 1.0) : vec3(0.05, 0.05, 0.08);
        }
        else
        {
            vec3 avg = outMean * max(0.05, uAmbientAndExposure.w);
            mapped = LinearToSrgb(AcesTonemap(avg));
        }
        uint r = uint(clamp(mapped.r, 0.0, 1.0) * 255.0 + 0.5);
        uint g = uint(clamp(mapped.g, 0.0, 1.0) * 255.0 + 0.5);
        uint b = uint(clamp(mapped.b, 0.0, 1.0) * 255.0 + 0.5);
        ge_ptOutput[outIdx] = (255u << 24u) | (b << 16u) | (g << 8u) | r;
    }
}
)GLSL";

static constexpr const char* kPathTracerDenoiseComputeGlsl = R"GLSL(
#version 460

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

layout(std140, set = 0, binding = 0) uniform PtDenoiseParams
{
    uvec4 uDims;   // x = width, y = height, z = rowStridePixels, w = stepSize
    uvec4 uFlags;  // x = isFirstPass, y = isFinalPass, z = passIndex, w = cameraMoved
    vec4  uParams; // x = exposure, y = denoiseStrength, z = 0, w = 0
};

layout(std430, set = 0, binding = 1) readonly buffer PtDenoiseIn  { vec4 ge_dnIn[]; };
layout(std430, set = 0, binding = 2) readonly buffer PtGuide      { vec4 ge_dnGuide[]; };
layout(std430, set = 0, binding = 3) writeonly buffer PtDenoiseOut { vec4 ge_dnOut[]; };
layout(std430, set = 0, binding = 4) writeonly buffer PtOutput    { uint ge_dnOutput[]; };
layout(std430, set = 0, binding = 5) readonly buffer PtMoments    { vec4 ge_dnMoments[]; };

float Luminance(vec3 c)
{
    return dot(c, vec3(0.2126, 0.7152, 0.0722));
}

float ReadDepthClamped(ivec2 coord, ivec2 dims)
{
    ivec2 c = clamp(coord, ivec2(0), dims - ivec2(1));
    uint idx = uint(c.y * dims.x + c.x);
    return ge_dnGuide[idx * 2u].w;
}

float EstimateSpatialVariance(ivec2 p, ivec2 dims, vec3 cN, vec3 cAlbedo)
{
    float sumL = 0.0;
    float sumL2 = 0.0;
    float cnt = 0.0;
    for (int dy = -1; dy <= 1; ++dy)
    {
        for (int dx = -1; dx <= 1; ++dx)
        {
            ivec2 q = p + ivec2(dx, dy);
            if (q.x < 0 || q.y < 0 || q.x >= dims.x || q.y >= dims.y)
                continue;
            uint qIdx = uint(q.y * dims.x + q.x);
            vec4 qg0 = ge_dnGuide[qIdx * 2u + 0u];
            vec4 qg1 = ge_dnGuide[qIdx * 2u + 1u];
            if (qg0.w > 0.0 && dot(cN, qg0.xyz) > 0.88 && length(cAlbedo - qg1.xyz) < 0.18)
            {
                float lum = Luminance(ge_dnIn[qIdx].rgb);
                sumL += lum;
                sumL2 += lum * lum;
                cnt += 1.0;
            }
        }
    }
    if (cnt < 2.0)
        return 0.25;
    float mean = sumL / cnt;
    return max(0.0, (sumL2 / cnt) - mean * mean);
}

vec3 AcesTonemap(vec3 x)
{
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

vec3 LinearToSrgb(vec3 c)
{
    return pow(clamp(c, 0.0, 1.0), vec3(1.0 / 2.2));
}

void main()
{
    if (gl_GlobalInvocationID.x >= uDims.x || gl_GlobalInvocationID.y >= uDims.y)
        return;

    ivec2 dims = ivec2(uDims.xy);
    ivec2 p = ivec2(gl_GlobalInvocationID.xy);
    uint pxIdx = uint(p.y * dims.x + p.x);
    uint outIdx = uint(p.y * int(uDims.z) + p.x);

    vec3 cColor = ge_dnIn[pxIdx].rgb;
    vec4 cg0 = ge_dnGuide[pxIdx * 2u + 0u];
    vec4 cg1 = ge_dnGuide[pxIdx * 2u + 1u];
    vec3 cN = cg0.xyz;
    float cDepth = cg0.w;
    vec3 cAlbedo = cg1.xyz;
    float cRough = cg1.w;

    vec4 mom = ge_dnMoments[pxIdx];
    float histLen = max(1.0, mom.z);

    float cVar = 0.0;
    if (cDepth > 0.0)
    {
        if (uFlags.x != 0u)
        {
            float temporalVar = max(0.0, mom.y - mom.x * mom.x);
            if (histLen < 4.0)
            {
                float spatialVar = EstimateSpatialVariance(p, dims, cN, cAlbedo);
                cVar = mix(spatialVar, temporalVar, clamp((histLen - 1.0) / 3.0, 0.0, 1.0));
            }
            else
            {
                cVar = temporalVar;
            }
        }
        else
        {
            const float kG[2] = float[2](0.25, 0.125);
            float sumV = 0.0;
            float sumW = 0.0;
            for (int dy = -1; dy <= 1; ++dy)
            {
                for (int dx = -1; dx <= 1; ++dx)
                {
                    ivec2 q = clamp(p + ivec2(dx, dy), ivec2(0), dims - ivec2(1));
                    uint qIdx = uint(q.y * dims.x + q.x);
                    float w = kG[abs(dx)] * kG[abs(dy)];
                    sumV += ge_dnIn[qIdx].a * w;
                    sumW += w;
                }
            }
            cVar = sumV / max(1e-5, sumW);
        }
    }

    vec3 filtered = cColor;
    float outVar = cVar;

    if (cDepth > 0.0 && uParams.y > 1e-4)
    {
        if (uFlags.x != 0u && cRough > 0.22 && histLen < 6.0)
        {
            const ivec2 cardOffsets[4] = ivec2[4](ivec2(-1, 0), ivec2(1, 0), ivec2(0, -1), ivec2(0, 1));
            float sumCardLum = 0.0;
            uint validCard = 0u;
            for (int ci = 0; ci < 4; ++ci)
            {
                ivec2 qp = p + cardOffsets[ci];
                if (qp.x < 0 || qp.y < 0 || qp.x >= dims.x || qp.y >= dims.y)
                    continue;
                uint qIdx = uint(qp.y * dims.x + qp.x);
                vec4 qg0 = ge_dnGuide[qIdx * 2u + 0u];
                vec4 qg1 = ge_dnGuide[qIdx * 2u + 1u];
                if (qg0.w > 0.0 && dot(cN, qg0.xyz) > 0.9 && length(cAlbedo - qg1.xyz) < 0.15)
                {
                    sumCardLum += Luminance(ge_dnIn[qIdx].rgb);
                    validCard++;
                }
            }
            if (validCard >= 3u)
            {
                float cLumCard = Luminance(cColor);
                float avgCardLum = sumCardLum / float(validCard);
                float maxAllowed = 3.0 * avgCardLum + 0.5;
                if (cLumCard > maxAllowed && cLumCard > 1e-4)
                    cColor *= (maxAllowed / cLumCard);
            }
        }

        float zL = ReadDepthClamped(p - ivec2(1, 0), dims);
        float zR = ReadDepthClamped(p + ivec2(1, 0), dims);
        float zD = ReadDepthClamped(p - ivec2(0, 1), dims);
        float zU = ReadDepthClamped(p + ivec2(0, 1), dims);

        float dZx = (zL > 0.0 && zR > 0.0) ? (0.5 * abs(zR - zL))
                  : (zL > 0.0)             ? abs(cDepth - zL)
                  : (zR > 0.0)             ? abs(zR - cDepth)
                                           : (0.02 * cDepth);
        float dZy = (zD > 0.0 && zU > 0.0) ? (0.5 * abs(zU - zD))
                  : (zD > 0.0)             ? abs(cDepth - zD)
                  : (zU > 0.0)             ? abs(zU - cDepth)
                                           : (0.02 * cDepth);

        float cLum = Luminance(cColor);
        float staticTaper = (uFlags.w == 0u && histLen > 16.0) ? (1.0 / sqrt(max(1.0, histLen * 0.12))) : 1.0;
        float disocBoost = mix(2.2, 1.0, clamp((histLen - 1.0) / 6.0, 0.0, 1.0));
        float stdDev = sqrt(max(cVar, 0.0));
        float sigmaL = max(0.05, (2.2 * stdDev + 0.16 * (cLum + 0.1)) * uParams.y * disocBoost * staticTaper);

        if (cRough < 0.22)
        {
            if (uFlags.x != 0u && cRough >= 0.02 && histLen < 12.0)
            {
                vec3 sumColor = cColor;
                float sumW = 1.0;
                float sumV = cVar;
                for (int dy = -1; dy <= 1; ++dy)
                {
                    for (int dx = -1; dx <= 1; ++dx)
                    {
                        if (dx == 0 && dy == 0)
                            continue;
                        ivec2 q = p + ivec2(dx, dy);
                        if (q.x < 0 || q.y < 0 || q.x >= dims.x || q.y >= dims.y)
                            continue;
                        uint qIdx = uint(q.y * dims.x + q.x);
                        vec4 qg0 = ge_dnGuide[qIdx * 2u + 0u];
                        vec4 qg1 = ge_dnGuide[qIdx * 2u + 1u];
                        float nDot = dot(cN, qg0.xyz);
                        if (qg0.w <= 0.0 || nDot <= 0.96 || abs(cRough - qg1.w) > 0.12)
                            continue;
                        vec3 qColor = ge_dnIn[qIdx].rgb;
                        float qLum = Luminance(qColor);
                        float wN = exp(-max(0.0, 1.0 - nDot) / 0.015);
                        float expectedDz = abs(float(dx)) * dZx + abs(float(dy)) * dZy + 0.01 * cDepth + 0.005;
                        float wZ = exp(-abs(cDepth - qg0.w) / max(1e-4, expectedDz * 2.0));
                        float wL = exp(-abs(cLum - qLum) / max(0.08, sigmaL * 0.75));
                        float w = wN * wZ * wL * 0.65;
                        sumColor += qColor * w;
                        sumV += ge_dnIn[qIdx].a * w * w;
                        sumW += w;
                    }
                }
                filtered = sumColor / sumW;
                outVar = sumV / max(1e-6, sumW * sumW);
            }
            else if (cRough >= 0.12)
            {
                const float kKernel[3] = float[3](3.0 / 8.0, 1.0 / 4.0, 1.0 / 16.0);
                int stepSize = int(max(1u, uDims.w));
                float wCenter = kKernel[0] * kKernel[0];
                vec3 sumColor = cColor * wCenter;
                float sumWeight = wCenter;
                float sumVar = cVar * wCenter * wCenter;
                float specScale = smoothstep(0.10, 0.24, cRough);

                for (int dy = -2; dy <= 2; ++dy)
                {
                    for (int dx = -2; dx <= 2; ++dx)
                    {
                        if (dx == 0 && dy == 0)
                            continue;
                        ivec2 q = p + ivec2(dx, dy) * stepSize;
                        if (q.x < 0 || q.y < 0 || q.x >= dims.x || q.y >= dims.y)
                            continue;
                        uint qIdx = uint(q.y * dims.x + q.x);
                        vec4 qg0 = ge_dnGuide[qIdx * 2u + 0u];
                        vec4 qg1 = ge_dnGuide[qIdx * 2u + 1u];
                        if (qg0.w <= 0.0 || qg1.w < 0.10)
                            continue;
                        float kW = kKernel[abs(dx)] * kKernel[abs(dy)];
                        vec4 qIn = ge_dnIn[qIdx];
                        float qLum = Luminance(qIn.rgb);
                        float wN = exp(-max(0.0, 1.0 - dot(cN, qg0.xyz)) / 0.03);
                        float expectedDz = abs(float(dx * stepSize)) * dZx + abs(float(dy * stepSize)) * dZy + 0.015 * cDepth + 0.005;
                        float wZ = exp(-abs(cDepth - qg0.w) / max(1e-4, expectedDz * 2.5));
                        float wA = exp(-length(cAlbedo - qg1.xyz) / 0.12);
                        float wL = exp(-abs(cLum - qLum) / max(0.04, sigmaL * specScale));
                        float w = kW * wN * wZ * wA * wL * specScale;
                        sumColor += qIn.rgb * w;
                        sumVar += qIn.a * w * w;
                        sumWeight += w;
                    }
                }
                filtered = sumColor / max(1e-6, sumWeight);
                outVar = sumVar / max(1e-6, sumWeight * sumWeight);
            }
        }
        else
        {
            const float kKernel[3] = float[3](3.0 / 8.0, 1.0 / 4.0, 1.0 / 16.0);
            int stepSize = int(max(1u, uDims.w));
            float wCenter = kKernel[0] * kKernel[0];
            vec3 sumColor = cColor * wCenter;
            float sumWeight = wCenter;
            float sumVar = cVar * wCenter * wCenter;

            for (int dy = -2; dy <= 2; ++dy)
            {
                for (int dx = -2; dx <= 2; ++dx)
                {
                    if (dx == 0 && dy == 0)
                        continue;

                    ivec2 q = p + ivec2(dx, dy) * stepSize;
                    if (q.x < 0 || q.y < 0 || q.x >= dims.x || q.y >= dims.y)
                        continue;

                    uint qIdx = uint(q.y * dims.x + q.x);
                    vec4 qg0 = ge_dnGuide[qIdx * 2u + 0u];
                    vec4 qg1 = ge_dnGuide[qIdx * 2u + 1u];
                    float qDepth = qg0.w;
                    float qSpec = smoothstep(0.10, 0.24, qg1.w);
                    if (qDepth <= 0.0 || qSpec <= 1e-3)
                        continue;

                    float kW = kKernel[abs(dx)] * kKernel[abs(dy)];
                    vec4 qIn = ge_dnIn[qIdx];
                    float qLum = Luminance(qIn.rgb);

                    float wN = exp(-max(0.0, 1.0 - dot(cN, qg0.xyz)) / 0.05);
                    float expectedDz = abs(float(dx * stepSize)) * dZx + abs(float(dy * stepSize)) * dZy + 0.015 * cDepth + 0.005;
                    float wZ = exp(-abs(cDepth - qDepth) / max(1e-4, expectedDz * 2.5));
                    float wA = exp(-length(cAlbedo - qg1.xyz) / 0.12);
                    float wL = exp(-abs(cLum - qLum) / sigmaL);

                    float w = kW * wN * wZ * wA * wL * qSpec;
                    sumColor += qIn.rgb * w;
                    sumVar += qIn.a * w * w;
                    sumWeight += w;
                }
            }

            filtered = sumColor / max(1e-6, sumWeight);
            outVar = sumVar / max(1e-6, sumWeight * sumWeight);
        }
    }

    ge_dnOut[pxIdx] = vec4(filtered, outVar);

    if (uFlags.y != 0u)
    {
        vec3 mapped = LinearToSrgb(AcesTonemap(filtered * max(0.05, uParams.x)));
        uint r = uint(clamp(mapped.r, 0.0, 1.0) * 255.0 + 0.5);
        uint g = uint(clamp(mapped.g, 0.0, 1.0) * 255.0 + 0.5);
        uint b = uint(clamp(mapped.b, 0.0, 1.0) * 255.0 + 0.5);
        ge_dnOutput[outIdx] = (255u << 24u) | (b << 16u) | (g << 8u) | r;
    }
}
)GLSL";

} // namespace

NativePathTracer::~NativePathTracer()
{
    Shutdown();
}

bool NativePathTracer::Initialize(Rendering::IDevice* device, const std::filesystem::path& shaderCacheRoot)
{
    Shutdown();
    m_Device = device;
    if (!m_Device)
        return false;
    m_ShaderCacheRoot = shaderCacheRoot;
    if (m_ShaderCacheRoot.empty())
        m_ShaderCacheRoot = std::filesystem::temp_directory_path() / "lucia_threejs_shader_cache";

    if (m_Device->GetCapabilities().supportsRayQuery)
        m_AsBackend = m_Device->GetAccelerationStructureBackend();
    return true;
}

void NativePathTracer::Shutdown()
{
    if (m_Device)
    {
        for (auto& [id, g] : m_Geometries)
        {
            if (g.Blas.IsValid() && m_AsBackend)
                m_AsBackend->DestroyBlas(g.Blas);
            if (g.BlasVertexBuf.IsValid())
                m_Device->DestroyBuffer(g.BlasVertexBuf);
            if (g.BlasIndexBuf.IsValid())
                m_Device->DestroyBuffer(g.BlasIndexBuf);
        }
        m_Geometries.clear();
        m_GeomOffsets.clear();

        if (m_TlasSlot.IsValid() && m_AsBackend)
        {
            m_AsBackend->ReleaseTlasSlot(m_TlasSlot);
            m_TlasSlot = {};
        }

        for (RingSlot& r : m_Rings)
        {
            for (uint32_t p = 0; p < kMaxDenoisePasses; ++p)
            {
                if (r.DenoiseDescSet[p].IsValid())
                    m_Device->DestroyDescriptorSet(r.DenoiseDescSet[p]);
                if (r.DenoiseParamsUbo[p].IsValid())
                    m_Device->DestroyBuffer(r.DenoiseParamsUbo[p]);
            }
            if (r.DescSet.IsValid())
                m_Device->DestroyDescriptorSet(r.DescSet);
            if (r.ParamsUbo.IsValid())
                m_Device->DestroyBuffer(r.ParamsUbo);
            if (r.InstanceTlasBuf.IsValid())
                m_Device->DestroyBuffer(r.InstanceTlasBuf);
            if (r.PtInstancesBuf.IsValid())
                m_Device->DestroyBuffer(r.PtInstancesBuf);
            if (r.PtLightsBuf.IsValid())
                m_Device->DestroyBuffer(r.PtLightsBuf);
            r = {};
        }

        if (m_GlobalVerticesBuf.IsValid()) m_Device->DestroyBuffer(m_GlobalVerticesBuf);
        if (m_GlobalIndicesBuf.IsValid()) m_Device->DestroyBuffer(m_GlobalIndicesBuf);
        if (m_GlobalTexelsBuf.IsValid()) m_Device->DestroyBuffer(m_GlobalTexelsBuf);
        if (m_GlobalTexDescsBuf.IsValid()) m_Device->DestroyBuffer(m_GlobalTexDescsBuf);
        for (int slot = 0; slot < 2; ++slot)
        {
            if (m_AccumBuf[slot].IsValid()) m_Device->DestroyBuffer(m_AccumBuf[slot]);
            if (m_GuideBuf[slot].IsValid()) m_Device->DestroyBuffer(m_GuideBuf[slot]);
            if (m_MomentsBuf[slot].IsValid()) m_Device->DestroyBuffer(m_MomentsBuf[slot]);
        }
        if (m_DenoisePingBuf.IsValid()) m_Device->DestroyBuffer(m_DenoisePingBuf);
        if (m_DenoisePongBuf.IsValid()) m_Device->DestroyBuffer(m_DenoisePongBuf);
        if (m_OutputRgbaBuf.IsValid()) m_Device->DestroyBuffer(m_OutputRgbaBuf);
        if (m_Pipeline.IsValid()) m_Device->DestroyPipeline(m_Pipeline);
        if (m_DenoisePipeline.IsValid()) m_Device->DestroyPipeline(m_DenoisePipeline);
    }

    m_GlobalVerticesBuf = {}; m_GlobalVerticesCap = 0;
    m_GlobalIndicesBuf = {}; m_GlobalIndicesCap = 0;
    m_GlobalTexelsBuf = {}; m_GlobalTexelsCap = 0;
    m_GlobalTexDescsBuf = {}; m_GlobalTexDescsCap = 0;
    m_Textures.clear();
    m_TexIdToSlot.clear();
    m_TexBuffersDirty = true;
    m_TextureRevision = 0;
    for (int slot = 0; slot < 2; ++slot)
    {
        m_AccumBuf[slot] = {}; m_AccumCap[slot] = 0;
        m_GuideBuf[slot] = {}; m_GuideCap[slot] = 0;
        m_MomentsBuf[slot] = {}; m_MomentsCap[slot] = 0;
    }
    m_DenoisePingBuf = {}; m_DenoisePingCap = 0;
    m_DenoisePongBuf = {}; m_DenoisePongCap = 0;
    m_OutputRgbaBuf = {}; m_OutputRgbaCap = 0;
    m_Pipeline = {};
    m_DenoisePipeline = {};
    m_PipelineInitAttempted = false;
    m_PipelineReady = false;
    m_MeshBuffersDirty = true;
    m_HistoryIndex = 0;
    m_HasPrevCamera = false;
    m_LastSceneHash = 0;
    m_LastCameraHash = 0;
    m_AccumulatedSamples = 0;
    m_FrameIndex = 0;
    m_AsBackend = nullptr;
    m_Device = nullptr;
}

bool NativePathTracer::IsSupported() const
{
    return m_Device && m_Device->GetCapabilities().supportsRayQuery && m_AsBackend != nullptr;
}

void NativePathTracer::ResetAccumulation()
{
    m_AccumulatedSamples = 0;
    m_LastSceneHash = 0;
    m_LastCameraHash = 0;
    m_HasPrevCamera = false;
}

bool NativePathTracer::EnsureUploadBuffer(Rendering::BufferHandle& buf, size_t& cap, size_t neededBytes,
                                          uint32_t usage, const char* debugName)
{
    if (!m_Device)
        return false;
    const size_t minBytes = std::max<size_t>(neededBytes, 64u);
    if (buf.IsValid() && cap >= minBytes)
        return true;
    if (buf.IsValid())
        m_Device->DestroyBuffer(buf);
    Rendering::BufferDesc bd{};
    bd.size = minBytes;
    bd.usage = usage;
    bd.memoryUsage = Rendering::BufferMemoryUsage::Upload;
    bd.debugName = debugName;
    buf = m_Device->CreateBuffer(bd);
    cap = buf.IsValid() ? minBytes : 0u;
    return buf.IsValid();
}

bool NativePathTracer::EnsureInitialized()
{
    if (m_PipelineInitAttempted)
        return m_PipelineReady;
    m_PipelineInitAttempted = true;
    if (!IsSupported())
        return false;

    std::error_code ec;
    std::filesystem::create_directories(m_ShaderCacheRoot, ec);

    Rendering::ShaderProgramCompileRequest req{};
    req.debugName = "ThreeJs.PathTracer";
    req.cacheRoot = m_ShaderCacheRoot;
    req.Target.Spirv = Rendering::SpirvTarget::Spirv_1_6;

    Rendering::ShaderStageCompileSpec csSpec{};
    csSpec.stage = "cs";
    csSpec.sourcePath = "ThreeJs.PathTracer.v4.comp";
    csSpec.inlineSource = kPathTracerComputeGlsl;
    req.stages = {csSpec};

    std::string err;
    Rendering::ShaderProgramCompileResult compiled{};
    if (!Rendering::ShaderCompileService::CompileProgramToCache(req, Rendering::ShaderSourceKind::SpirV, compiled, &err))
    {
        Logger::Log::Warning("[ThreeJsPathTracer] Compute shader compile failed: {}", err);
        return false;
    }

    m_Set0Layout = {};
    m_Set0Layout.debugName = "ThreeJs.PathTracerSet0";
    m_Set0Layout.bindings = {
        {0, Rendering::DescriptorType::AccelerationStructure, 1, Rendering::kShaderStageCompute, "uTlas"},
        {1, Rendering::DescriptorType::UniformBuffer, 1, Rendering::kShaderStageCompute, "PtParams"},
        {2, Rendering::DescriptorType::StorageBuffer, 1, Rendering::kShaderStageCompute, "PtInstances"},
        {3, Rendering::DescriptorType::StorageBuffer, 1, Rendering::kShaderStageCompute, "PtVertices"},
        {4, Rendering::DescriptorType::StorageBuffer, 1, Rendering::kShaderStageCompute, "PtIndices"},
        {5, Rendering::DescriptorType::StorageBuffer, 1, Rendering::kShaderStageCompute, "PtLights"},
        {6, Rendering::DescriptorType::StorageBuffer, 1, Rendering::kShaderStageCompute, "PtAccum"},
        {7, Rendering::DescriptorType::StorageBuffer, 1, Rendering::kShaderStageCompute, "PtOutputRgba8"},
        {8, Rendering::DescriptorType::StorageBuffer, 1, Rendering::kShaderStageCompute, "PtGuide"},
        {9, Rendering::DescriptorType::StorageBuffer, 1, Rendering::kShaderStageCompute, "PtPrevAccum"},
        {10, Rendering::DescriptorType::StorageBuffer, 1, Rendering::kShaderStageCompute, "PtPrevGuide"},
        {11, Rendering::DescriptorType::StorageBuffer, 1, Rendering::kShaderStageCompute, "PtPrevMoments"},
        {12, Rendering::DescriptorType::StorageBuffer, 1, Rendering::kShaderStageCompute, "PtMoments"},
        {13, Rendering::DescriptorType::StorageBuffer, 1, Rendering::kShaderStageCompute, "PtTexels"},
        {14, Rendering::DescriptorType::StorageBuffer, 1, Rendering::kShaderStageCompute, "PtTexDescs"},
    };

    Rendering::PipelineDesc pd{};
    pd.type = Rendering::PipelineType::Compute;
    pd.computeShader = compiled.stageBytes.at("cs");
    pd.descriptorSetLayouts = {m_Set0Layout};
    pd.debugName = "ThreeJs.PathTracerPipeline";
    m_Pipeline = m_Device->CreatePipeline(pd);
    if (!m_Pipeline.IsValid())
    {
        Logger::Log::Warning("[ThreeJsPathTracer] CreatePipeline failed.");
        return false;
    }

    // Optional temporal SVGF A-Trous denoiser compute pipeline (degrades cleanly to raw output if shader compilation fails)
    {
        Rendering::ShaderProgramCompileRequest dReq{};
        dReq.debugName = "ThreeJs.PathTracerDenoise";
        dReq.cacheRoot = m_ShaderCacheRoot;
        dReq.Target.Spirv = Rendering::SpirvTarget::Spirv_1_6;

        Rendering::ShaderStageCompileSpec dCs{};
        dCs.stage = "cs";
        dCs.sourcePath = "ThreeJs.PathTracerDenoise.v2.comp";
        dCs.inlineSource = kPathTracerDenoiseComputeGlsl;
        dReq.stages = {dCs};

        std::string dErr;
        Rendering::ShaderProgramCompileResult dCompiled{};
        if (Rendering::ShaderCompileService::CompileProgramToCache(dReq, Rendering::ShaderSourceKind::SpirV, dCompiled,
                                                                   &dErr))
        {
            m_DenoiseSet0Layout = {};
            m_DenoiseSet0Layout.debugName = "ThreeJs.PathTracerDenoiseSet0";
            m_DenoiseSet0Layout.bindings = {
                {0, Rendering::DescriptorType::UniformBuffer, 1, Rendering::kShaderStageCompute, "PtDenoiseParams"},
                {1, Rendering::DescriptorType::StorageBuffer, 1, Rendering::kShaderStageCompute, "PtDenoiseIn"},
                {2, Rendering::DescriptorType::StorageBuffer, 1, Rendering::kShaderStageCompute, "PtGuide"},
                {3, Rendering::DescriptorType::StorageBuffer, 1, Rendering::kShaderStageCompute, "PtDenoiseOut"},
                {4, Rendering::DescriptorType::StorageBuffer, 1, Rendering::kShaderStageCompute, "PtOutputRgba8"},
                {5, Rendering::DescriptorType::StorageBuffer, 1, Rendering::kShaderStageCompute, "PtMoments"},
            };

            Rendering::PipelineDesc dpd{};
            dpd.type = Rendering::PipelineType::Compute;
            dpd.computeShader = dCompiled.stageBytes.at("cs");
            dpd.descriptorSetLayouts = {m_DenoiseSet0Layout};
            dpd.debugName = "ThreeJs.PathTracerDenoisePipeline";
            m_DenoisePipeline = m_Device->CreatePipeline(dpd);
            if (!m_DenoisePipeline.IsValid())
                Logger::Log::Warning("[ThreeJsPathTracer] CreatePipeline for denoiser failed.");
        }
        else
        {
            Logger::Log::Warning("[ThreeJsPathTracer] Denoiser compute shader compile failed: {}", dErr);
        }
    }

    m_TlasSlot = m_AsBackend->AcquireTlasSlot("ThreeJs.PathTracer");
    if (!m_TlasSlot.IsValid())
    {
        Logger::Log::Warning("[ThreeJsPathTracer] AcquireTlasSlot failed.");
        return false;
    }

    for (RingSlot& r : m_Rings)
    {
        Rendering::DescriptorSetDesc dsd{};
        dsd.layout = m_Set0Layout;
        dsd.debugName = "ThreeJs.PathTracerSet";
        r.DescSet = m_Device->CreateDescriptorSet(dsd);

        Rendering::BufferDesc ub{};
        ub.size = sizeof(GpuPtParams);
        ub.usage = static_cast<uint32_t>(Rendering::BufferUsage::Uniform);
        ub.memoryUsage = Rendering::BufferMemoryUsage::Upload;
        ub.debugName = "ThreeJs.PtParams";
        r.ParamsUbo = m_Device->CreateBuffer(ub);

        if (m_DenoisePipeline.IsValid())
        {
            for (uint32_t p = 0; p < kMaxDenoisePasses; ++p)
            {
                Rendering::DescriptorSetDesc ddsd{};
                ddsd.layout = m_DenoiseSet0Layout;
                ddsd.debugName = "ThreeJs.PathTracerDenoiseSet";
                r.DenoiseDescSet[p] = m_Device->CreateDescriptorSet(ddsd);

                Rendering::BufferDesc dub{};
                dub.size = sizeof(GpuPtDenoiseParams);
                dub.usage = static_cast<uint32_t>(Rendering::BufferUsage::Uniform);
                dub.memoryUsage = Rendering::BufferMemoryUsage::Upload;
                dub.debugName = "ThreeJs.PtDenoiseParams";
                r.DenoiseParamsUbo[p] = m_Device->CreateBuffer(dub);
            }
        }
    }

    m_PipelineReady = true;
    return true;
}

void NativePathTracer::UpsertGeometry(uint32_t geomId, const PathTraceGeometryData& data)
{
    if (!IsSupported())
        return;

    const size_t vertCount = data.Positions.size() / 3u;
    if (vertCount == 0u)
        return;

    auto& entry = m_Geometries[geomId];
    if (entry.GeometryId == geomId && entry.Version == data.Version && entry.VertexCount == vertCount)
        return;

    const bool hadEntry = (entry.GeometryId == geomId && entry.VertexCount > 0u && !entry.Indices.empty());
    std::vector<uint32_t> newIndices;
    if (!data.Indices.empty())
    {
        newIndices = data.Indices;
    }
    else
    {
        const uint32_t triVerts = static_cast<uint32_t>((vertCount / 3u) * 3u);
        newIndices.resize(triVerts);
        for (uint32_t i = 0; i < triVerts; ++i)
            newIndices[i] = i;
    }
    const uint32_t newTriCount = static_cast<uint32_t>(newIndices.size() / 3u);
    if (newTriCount == 0u)
        return;
    newIndices.resize(static_cast<size_t>(newTriCount) * 3u);

    const bool sameTopology =
        hadEntry && entry.VertexCount == static_cast<uint32_t>(vertCount) &&
        entry.Indices.size() == newIndices.size() &&
        std::memcmp(entry.Indices.data(), newIndices.data(), newIndices.size() * sizeof(uint32_t)) == 0;

    entry.GeometryId = geomId;
    entry.Version = data.Version;
    entry.VertexCount = static_cast<uint32_t>(vertCount);
    entry.Indices = std::move(newIndices);
    entry.TriangleCount = newTriCount;

    const bool hasNormals = (data.Normals.size() >= vertCount * 3u);
    const bool hasUvs = (data.Uvs.size() >= vertCount * 2u);
    entry.PackedVertices.assign(vertCount * 8u, 0.0f);
    for (size_t i = 0; i < vertCount; ++i)
    {
        entry.PackedVertices[i * 8u + 0u] = data.Positions[i * 3u + 0u];
        entry.PackedVertices[i * 8u + 1u] = data.Positions[i * 3u + 1u];
        entry.PackedVertices[i * 8u + 2u] = data.Positions[i * 3u + 2u];
        entry.PackedVertices[i * 8u + 3u] = hasUvs ? data.Uvs[i * 2u + 0u] : 0.0f;
        if (hasNormals)
        {
            entry.PackedVertices[i * 8u + 4u] = data.Normals[i * 3u + 0u];
            entry.PackedVertices[i * 8u + 5u] = data.Normals[i * 3u + 1u];
            entry.PackedVertices[i * 8u + 6u] = data.Normals[i * 3u + 2u];
        }
        entry.PackedVertices[i * 8u + 7u] = hasUvs ? data.Uvs[i * 2u + 1u] : 0.0f;
    }

    if (!hasNormals)
    {
        // Compute flat-accumulated smooth normals cleanly when geometry omits normals
        for (uint32_t t = 0; t < entry.TriangleCount; ++t)
        {
            const uint32_t i0 = entry.Indices[t * 3u + 0u];
            const uint32_t i1 = entry.Indices[t * 3u + 1u];
            const uint32_t i2 = entry.Indices[t * 3u + 2u];
            if (i0 >= vertCount || i1 >= vertCount || i2 >= vertCount)
                continue;
            const float* p0 = &entry.PackedVertices[i0 * 8u];
            const float* p1 = &entry.PackedVertices[i1 * 8u];
            const float* p2 = &entry.PackedVertices[i2 * 8u];
            const float e1[3] = {p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]};
            const float e2[3] = {p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2]};
            const float nx = e1[1] * e2[2] - e1[2] * e2[1];
            const float ny = e1[2] * e2[0] - e1[0] * e2[2];
            const float nz = e1[0] * e2[1] - e1[1] * e2[0];
            for (uint32_t vi : {i0, i1, i2})
            {
                entry.PackedVertices[vi * 8u + 4u] += nx;
                entry.PackedVertices[vi * 8u + 5u] += ny;
                entry.PackedVertices[vi * 8u + 6u] += nz;
            }
        }
        for (size_t i = 0; i < vertCount; ++i)
        {
            float* n = &entry.PackedVertices[i * 8u + 4u];
            const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (len > 1e-6f)
            {
                n[0] /= len;
                n[1] /= len;
                n[2] /= len;
            }
            else
            {
                n[0] = 0.0f;
                n[1] = 1.0f;
                n[2] = 0.0f;
            }
        }
    }

    std::vector<float> compactPos(vertCount * 3u);
    for (size_t i = 0; i < vertCount; ++i)
    {
        compactPos[i * 3u + 0u] = entry.PackedVertices[i * 8u + 0u];
        compactPos[i * 3u + 1u] = entry.PackedVertices[i * 8u + 1u];
        compactPos[i * 3u + 2u] = entry.PackedVertices[i * 8u + 2u];
    }

    if (sameTopology && entry.Blas.IsValid() && entry.BlasDesc.AllowUpdate && entry.BlasVertexBuf.IsValid())
    {
        m_Device->UpdateBuffer(entry.BlasVertexBuf, 0, compactPos.size() * sizeof(float), compactPos.data());
        entry.NeedsUpdate = true;
        ++m_InPlaceRefitCount;
    }
    else
    {
        if (sameTopology && entry.Blas.IsValid() && !entry.BlasDesc.AllowUpdate)
            entry.IsDynamic = true;

        if (entry.Blas.IsValid())
        {
            m_AsBackend->DestroyBlas(entry.Blas);
            entry.Blas = {};
        }
        if (entry.BlasVertexBuf.IsValid())
            m_Device->DestroyBuffer(entry.BlasVertexBuf);
        if (entry.BlasIndexBuf.IsValid())
            m_Device->DestroyBuffer(entry.BlasIndexBuf);

        const uint32_t asUsage = static_cast<uint32_t>(Rendering::BufferUsage::AccelerationStructureBuildInput |
                                                       Rendering::BufferUsage::ShaderDeviceAddress |
                                                       Rendering::BufferUsage::Storage);

        Rendering::BufferDesc vbd{};
        vbd.size = std::max<size_t>(compactPos.size() * sizeof(float), 64u);
        vbd.usage = asUsage;
        vbd.memoryUsage = Rendering::BufferMemoryUsage::Upload;
        vbd.debugName = "ThreeJs.BlasVerts";
        entry.BlasVertexBuf = m_Device->CreateBuffer(vbd);
        if (entry.BlasVertexBuf.IsValid())
            m_Device->UpdateBuffer(entry.BlasVertexBuf, 0, compactPos.size() * sizeof(float), compactPos.data());

        Rendering::BufferDesc ibd{};
        ibd.size = std::max<size_t>(entry.Indices.size() * sizeof(uint32_t), 64u);
        ibd.usage = asUsage;
        ibd.memoryUsage = Rendering::BufferMemoryUsage::Upload;
        ibd.debugName = "ThreeJs.BlasIndices";
        entry.BlasIndexBuf = m_Device->CreateBuffer(ibd);
        if (entry.BlasIndexBuf.IsValid())
            m_Device->UpdateBuffer(entry.BlasIndexBuf, 0, entry.Indices.size() * sizeof(uint32_t), entry.Indices.data());

        if (entry.BlasVertexBuf.IsValid() && entry.BlasIndexBuf.IsValid())
        {
            Rendering::BlasTriangleGeometry bg{};
            bg.VertexAddress = m_Device->GetBufferDeviceAddress(entry.BlasVertexBuf);
            bg.VertexStrideBytes = 3u * sizeof(float);
            bg.MaxVertex = static_cast<uint32_t>(vertCount - 1u);
            bg.IndexAddress = m_Device->GetBufferDeviceAddress(entry.BlasIndexBuf);
            bg.IndexCount = static_cast<uint32_t>(entry.Indices.size());
            bg.IndexKind = Rendering::IndexType::Uint32;
            bg.AllowUpdate = entry.IsDynamic;
            bg.AllowCompaction = !entry.IsDynamic && (entry.TriangleCount >= kMinCompactionTriangles);
            entry.BlasDesc = bg;
            entry.Blas = m_AsBackend->CreateBlas(bg);
            entry.NeedsBuild = entry.Blas.IsValid();
            entry.NeedsUpdate = false;
        }
    }

    if (sameTopology && !m_MeshBuffersDirty && m_GlobalVerticesBuf.IsValid())
    {
        if (const auto offIt = m_GeomOffsets.find(geomId); offIt != m_GeomOffsets.end())
        {
            const size_t byteOffset = static_cast<size_t>(offIt->second.first) * 8u * sizeof(float);
            const size_t byteSize = entry.PackedVertices.size() * sizeof(float);
            if (byteOffset + byteSize <= m_GlobalVerticesCap)
            {
                m_Device->UpdateBuffer(m_GlobalVerticesBuf, byteOffset, byteSize, entry.PackedVertices.data());
                ++m_IncrementalVertexUploadCount;
                ResetAccumulation();
                return;
            }
        }
    }

    m_MeshBuffersDirty = true;
    ResetAccumulation();
}

NativePathTracerStats NativePathTracer::GetStats() const
{
    NativePathTracerStats stats{};
    stats.Supported = IsSupported();
    stats.GeometryCount = static_cast<uint32_t>(m_Geometries.size());
    stats.AccumulatedSamples = m_AccumulatedSamples;
    stats.DiagnosticMode = m_LastDiagnosticMode;
    stats.CompactedBlasCount = m_AsBackend ? m_AsBackend->GetCompactedBlasCount() : 0u;
    stats.InPlaceRefitCount = m_InPlaceRefitCount;
    stats.IncrementalVertexUploadCount = m_IncrementalVertexUploadCount;
    return stats;
}

void NativePathTracer::RemoveGeometry(uint32_t geomId)
{
    const auto it = m_Geometries.find(geomId);
    if (it == m_Geometries.end())
        return;
    if (it->second.Blas.IsValid() && m_AsBackend)
        m_AsBackend->DestroyBlas(it->second.Blas);
    if (m_Device)
    {
        if (it->second.BlasVertexBuf.IsValid())
            m_Device->DestroyBuffer(it->second.BlasVertexBuf);
        if (it->second.BlasIndexBuf.IsValid())
            m_Device->DestroyBuffer(it->second.BlasIndexBuf);
    }
    m_Geometries.erase(it);
    m_GeomOffsets.erase(geomId);
    m_MeshBuffersDirty = true;
    ResetAccumulation();
}

void NativePathTracer::UpsertTexture(uint32_t texId, uint32_t width, uint32_t height, const uint8_t* rgba8,
                                     bool flipY)
{
    if (!IsSupported() || texId == 0u || width == 0u || height == 0u || !rgba8)
        return;

    uint32_t dstW = width;
    uint32_t dstH = height;
    if (dstW > kMaxPtTextureDim || dstH > kMaxPtTextureDim)
    {
        const float scale = static_cast<float>(kMaxPtTextureDim) / static_cast<float>(std::max(dstW, dstH));
        dstW = std::max(1u, static_cast<uint32_t>(std::round(static_cast<float>(dstW) * scale)));
        dstH = std::max(1u, static_cast<uint32_t>(std::round(static_cast<float>(dstH) * scale)));
    }

    PtTextureEntry entry{};
    entry.Width = dstW;
    entry.Height = dstH;
    entry.FlipY = flipY;
    entry.PackedRgba.resize(static_cast<size_t>(dstW) * static_cast<size_t>(dstH));

    for (uint32_t y = 0; y < dstH; ++y)
    {
        const uint32_t sy = std::min(height - 1u, (y * height) / dstH);
        for (uint32_t x = 0; x < dstW; ++x)
        {
            const uint32_t sx = std::min(width - 1u, (x * width) / dstW);
            const size_t srcOff = (static_cast<size_t>(sy) * width + sx) * 4u;
            const uint32_t r = rgba8[srcOff + 0u];
            const uint32_t g = rgba8[srcOff + 1u];
            const uint32_t b = rgba8[srcOff + 2u];
            const uint32_t a = rgba8[srcOff + 3u];
            entry.PackedRgba[static_cast<size_t>(y) * dstW + x] = (a << 24u) | (b << 16u) | (g << 8u) | r;
        }
    }

    m_Textures[texId] = std::move(entry);
    m_TexBuffersDirty = true;
    ++m_TextureRevision;
    ResetAccumulation();
}

void NativePathTracer::RemoveTexture(uint32_t texId)
{
    const auto it = m_Textures.find(texId);
    if (it == m_Textures.end())
        return;
    m_Textures.erase(it);
    m_TexIdToSlot.erase(texId);
    m_TexBuffersDirty = true;
    ++m_TextureRevision;
    ResetAccumulation();
}

void NativePathTracer::RebuildGlobalTextureBuffersIfDirty()
{
    if (!m_TexBuffersDirty)
        return;
    m_TexBuffersDirty = false;
    m_TexIdToSlot.clear();

    std::vector<uint32_t> packedTexels;
    std::vector<GpuPtTexDesc> descs;
    descs.reserve(std::max<size_t>(1u, m_Textures.size()));

    std::vector<uint32_t> sortedIds;
    sortedIds.reserve(m_Textures.size());
    for (const auto& [id, _] : m_Textures)
        sortedIds.push_back(id);
    std::sort(sortedIds.begin(), sortedIds.end());

    for (uint32_t id : sortedIds)
    {
        const PtTextureEntry& t = m_Textures.at(id);
        GpuPtTexDesc d{};
        d.Offset = static_cast<uint32_t>(packedTexels.size());
        d.Width = std::max(1u, t.Width);
        d.Height = std::max(1u, t.Height);
        d.FlipY = t.FlipY ? 1u : 0u;
        m_TexIdToSlot[id] = static_cast<uint32_t>(descs.size());
        descs.push_back(d);
        packedTexels.insert(packedTexels.end(), t.PackedRgba.begin(), t.PackedRgba.end());
    }

    if (packedTexels.empty())
        packedTexels.push_back(0xFFFFFFFFu);
    if (descs.empty())
        descs.push_back(GpuPtTexDesc{0u, 1u, 1u, 0u});

    const size_t texelBytes = packedTexels.size() * sizeof(uint32_t);
    const size_t descBytes = descs.size() * sizeof(GpuPtTexDesc);
    if (EnsureUploadBuffer(m_GlobalTexelsBuf, m_GlobalTexelsCap, texelBytes,
                           static_cast<uint32_t>(Rendering::BufferUsage::Storage), "ThreeJs.PtTexels"))
    {
        m_Device->UpdateBuffer(m_GlobalTexelsBuf, 0, texelBytes, packedTexels.data());
    }
    if (EnsureUploadBuffer(m_GlobalTexDescsBuf, m_GlobalTexDescsCap, descBytes,
                           static_cast<uint32_t>(Rendering::BufferUsage::Storage), "ThreeJs.PtTexDescs"))
    {
        m_Device->UpdateBuffer(m_GlobalTexDescsBuf, 0, descBytes, descs.data());
    }
}

void NativePathTracer::RebuildGlobalMeshBuffersIfDirty()
{
    if (!m_MeshBuffersDirty)
        return;
    m_MeshBuffersDirty = false;
    m_GeomOffsets.clear();

    size_t totalFloats = 0;
    size_t totalIndices = 0;
    for (const auto& [id, g] : m_Geometries)
    {
        totalFloats += g.PackedVertices.size();
        totalIndices += g.Indices.size();
    }

    std::vector<float> mergedVerts;
    mergedVerts.reserve(std::max<size_t>(totalFloats, 8u));
    std::vector<uint32_t> mergedIndices;
    mergedIndices.reserve(std::max<size_t>(totalIndices, 3u));

    for (const auto& [id, g] : m_Geometries)
    {
        const uint32_t vOff = static_cast<uint32_t>(mergedVerts.size() / 8u);
        const uint32_t iOff = static_cast<uint32_t>(mergedIndices.size());
        m_GeomOffsets[id] = {vOff, iOff};
        mergedVerts.insert(mergedVerts.end(), g.PackedVertices.begin(), g.PackedVertices.end());
        mergedIndices.insert(mergedIndices.end(), g.Indices.begin(), g.Indices.end());
    }

    if (mergedVerts.empty())
        mergedVerts.resize(8u, 0.0f);
    if (mergedIndices.empty())
        mergedIndices.resize(3u, 0u);

    const size_t vbBytes = mergedVerts.size() * sizeof(float);
    const size_t ibBytes = mergedIndices.size() * sizeof(uint32_t);
    if (EnsureUploadBuffer(m_GlobalVerticesBuf, m_GlobalVerticesCap, vbBytes,
                           static_cast<uint32_t>(Rendering::BufferUsage::Storage), "ThreeJs.PtVertices"))
    {
        m_Device->UpdateBuffer(m_GlobalVerticesBuf, 0, vbBytes, mergedVerts.data());
    }
    if (EnsureUploadBuffer(m_GlobalIndicesBuf, m_GlobalIndicesCap, ibBytes,
                           static_cast<uint32_t>(Rendering::BufferUsage::Storage), "ThreeJs.PtIndices"))
    {
        m_Device->UpdateBuffer(m_GlobalIndicesBuf, 0, ibBytes, mergedIndices.data());
    }
}

void NativePathTracer::EnsureAccumAndOutputBuffers(uint32_t width, uint32_t height, uint32_t rowStridePixels)
{
    auto ensureDeviceStorage = [this](Rendering::BufferHandle& buf, size_t& cap, size_t bytes, uint32_t usage,
                                      const char* debugName, bool* resized = nullptr) {
        if (buf.IsValid() && cap >= bytes)
            return;
        if (buf.IsValid())
            m_Device->DestroyBuffer(buf);
        Rendering::BufferDesc bd{};
        bd.size = std::max<size_t>(bytes, 64u);
        bd.usage = usage;
        bd.memoryUsage = Rendering::BufferMemoryUsage::DeviceLocal;
        bd.debugName = debugName;
        buf = m_Device->CreateBuffer(bd);
        cap = buf.IsValid() ? bd.size : 0u;
        if (resized)
            *resized = true;
    };

    const size_t accumBytes = static_cast<size_t>(width) * static_cast<size_t>(height) * 4u * sizeof(float);
    bool accumResized = false;
    const char* accumNames[2] = {"ThreeJs.PtAccum0", "ThreeJs.PtAccum1"};
    const char* guideNames[2] = {"ThreeJs.PtGuide0", "ThreeJs.PtGuide1"};
    const char* momNames[2] = {"ThreeJs.PtMoments0", "ThreeJs.PtMoments1"};
    for (int slot = 0; slot < 2; ++slot)
    {
        ensureDeviceStorage(m_AccumBuf[slot], m_AccumCap[slot], accumBytes,
                            static_cast<uint32_t>(Rendering::BufferUsage::Storage), accumNames[slot], &accumResized);
        ensureDeviceStorage(m_GuideBuf[slot], m_GuideCap[slot], accumBytes * 2u,
                            static_cast<uint32_t>(Rendering::BufferUsage::Storage), guideNames[slot], &accumResized);
        ensureDeviceStorage(m_MomentsBuf[slot], m_MomentsCap[slot], accumBytes,
                            static_cast<uint32_t>(Rendering::BufferUsage::Storage), momNames[slot], &accumResized);
    }
    if (accumResized)
        ResetAccumulation();

    ensureDeviceStorage(m_DenoisePingBuf, m_DenoisePingCap, accumBytes,
                        static_cast<uint32_t>(Rendering::BufferUsage::Storage), "ThreeJs.PtDenoisePing");
    ensureDeviceStorage(m_DenoisePongBuf, m_DenoisePongCap, accumBytes,
                        static_cast<uint32_t>(Rendering::BufferUsage::Storage), "ThreeJs.PtDenoisePong");

    const size_t outBytes = static_cast<size_t>(rowStridePixels) * static_cast<size_t>(height) * sizeof(uint32_t);
    ensureDeviceStorage(m_OutputRgbaBuf, m_OutputRgbaCap, outBytes,
                        static_cast<uint32_t>(Rendering::BufferUsage::Storage | Rendering::BufferUsage::TransferSrc),
                        "ThreeJs.PtOutputRgba8");
}

bool NativePathTracer::RecordFrame(Rendering::CommandList& cmd, const WebGLPathTracingSettings& settings,
                                   const PathTraceFrameDesc& frame, Rendering::TextureHandle dstTex,
                                   Rendering::ResourceState& dstState, uint32_t dstW, uint32_t dstH)
{
    if (!EnsureInitialized() || !dstTex.IsValid() || dstW == 0u || dstH == 0u)
        return false;

    const uint32_t rowAlign = std::max(1u, m_Device->GetCapabilities().textureCopyRowPitchAlignment);
    const uint32_t rowPitchBytes = AlignUpU32(dstW * 4u, rowAlign);
    const uint32_t rowStridePixels = rowPitchBytes / 4u;

    m_AsBackend->CollectGarbage();
    RebuildGlobalMeshBuffersIfDirty();
    RebuildGlobalTextureBuffersIfDirty();
    EnsureAccumAndOutputBuffers(dstW, dstH, rowStridePixels);
    if (!m_AccumBuf[0].IsValid() || !m_AccumBuf[1].IsValid() || !m_GuideBuf[0].IsValid() || !m_GuideBuf[1].IsValid() ||
        !m_MomentsBuf[0].IsValid() || !m_MomentsBuf[1].IsValid() || !m_DenoisePingBuf.IsValid() ||
        !m_DenoisePongBuf.IsValid() || !m_OutputRgbaBuf.IsValid())
    {
        return false;
    }

    std::vector<Rendering::BlasCompactionOp> pendingCompactions;
    m_AsBackend->PreparePendingCompactions(pendingCompactions);

    std::vector<Rendering::BlasBuildRequest> blasBuilds;
    for (auto& [id, g] : m_Geometries)
    {
        if ((g.NeedsBuild || g.NeedsUpdate) && g.Blas.IsValid())
        {
            if (m_AsBackend->ReserveBlasScratch(g.Blas))
            {
                const bool preferUpdate = (!g.NeedsBuild && g.NeedsUpdate && g.BlasDesc.AllowUpdate);
                blasBuilds.push_back({g.Blas, g.BlasDesc, preferUpdate});
                g.NeedsBuild = false;
                g.NeedsUpdate = false;
            }
        }
    }

    std::vector<Rendering::TlasInstanceData> tlasInstances;
    std::vector<GpuPtInstance> gpuInstances;
    tlasInstances.reserve(frame.Instances.size());
    gpuInstances.reserve(frame.Instances.size());

    for (const PathTraceInstance& inst : frame.Instances)
    {
        const auto git = m_Geometries.find(inst.GeometryId);
        const auto oit = m_GeomOffsets.find(inst.GeometryId);
        if (git == m_Geometries.end() || oit == m_GeomOffsets.end() || !git->second.Blas.IsValid())
            continue;
        const uint64_t blasAddr = m_AsBackend->GetBlasDeviceAddress(git->second.Blas);
        if (blasAddr == 0u)
            continue;

        const uint32_t customIdx = static_cast<uint32_t>(tlasInstances.size());
        Rendering::TlasInstanceData ti{};
        // Transpose column-major ModelMatrix into row-major 3x4 transform
        ti.Transform[0] = inst.ModelMatrix[0];  ti.Transform[1] = inst.ModelMatrix[4];
        ti.Transform[2] = inst.ModelMatrix[8];  ti.Transform[3] = inst.ModelMatrix[12];
        ti.Transform[4] = inst.ModelMatrix[1];  ti.Transform[5] = inst.ModelMatrix[5];
        ti.Transform[6] = inst.ModelMatrix[9];  ti.Transform[7] = inst.ModelMatrix[13];
        ti.Transform[8] = inst.ModelMatrix[2];  ti.Transform[9] = inst.ModelMatrix[6];
        ti.Transform[10] = inst.ModelMatrix[10]; ti.Transform[11] = inst.ModelMatrix[14];
        ti.CustomIndexAndMask = (customIdx & 0x00FFFFFFu) | (0xFFu << 24u);
        ti.SbtOffsetAndFlags = (Rendering::kTlasInstanceFlagTriangleFacingCullDisable << 24u);
        ti.BlasAddress = blasAddr;
        tlasInstances.push_back(ti);

        GpuPtInstance gi{};
        std::memcpy(gi.Model, inst.ModelMatrix, sizeof(gi.Model));
        std::memcpy(gi.Normal, inst.NormalMatrix, sizeof(gi.Normal));
        std::memcpy(gi.Albedo, inst.Albedo, sizeof(gi.Albedo));
        gi.EmissiveAndRoughness[0] = inst.Emissive[0];
        gi.EmissiveAndRoughness[1] = inst.Emissive[1];
        gi.EmissiveAndRoughness[2] = inst.Emissive[2];
        gi.EmissiveAndRoughness[3] = inst.Roughness;
        gi.MetalAndExtra[0] = inst.Metalness;
        auto resolveTexSlot = [&](uint32_t texId) -> uint32_t {
            if (texId == 0u)
                return 0u;
            if (const auto tit = m_TexIdToSlot.find(texId); tit != m_TexIdToSlot.end())
                return tit->second + 1u;
            return 0u;
        };
        gi.MetalAndExtra[1] = Math::Clamp01(inst.Transmission);
        gi.MetalAndExtra[2] = std::max(1.01f, inst.Ior);
        gi.MetalAndExtra[3] = std::max(0.0f, inst.AlphaCutoff);
        gi.UvRow0[0] = inst.UvMatrix[0];
        gi.UvRow0[1] = inst.UvMatrix[1];
        gi.UvRow0[2] = inst.UvMatrix[2];
        gi.UvRow0[3] = inst.DoubleSided ? 1.0f : 0.0f;
        gi.UvRow1[0] = inst.UvMatrix[3];
        gi.UvRow1[1] = inst.UvMatrix[4];
        gi.UvRow1[2] = inst.UvMatrix[5];
        gi.UvRow1[3] = 0.0f;
        gi.ClearcoatAndAtten[0] = Math::Clamp01(inst.Clearcoat);
        gi.ClearcoatAndAtten[1] = std::clamp(inst.ClearcoatRoughness, 0.04f, 1.0f);
        gi.ClearcoatAndAtten[2] = inst.NormalScale;
        gi.ClearcoatAndAtten[3] = std::max(0.0f, inst.AttenuationDistance);
        gi.AttenuationRgb[0] = Math::Clamp01(inst.AttenuationColor[0]);
        gi.AttenuationRgb[1] = Math::Clamp01(inst.AttenuationColor[1]);
        gi.AttenuationRgb[2] = Math::Clamp01(inst.AttenuationColor[2]);
        gi.AttenuationRgb[3] = 0.0f;
        gi.Offsets[0] = oit->second.first;
        gi.Offsets[1] = oit->second.second;
        gi.Offsets[2] = git->second.TriangleCount;
        gi.Offsets[3] = resolveTexSlot(inst.AlbedoTexId);
        gi.MapSlots[0] = resolveTexSlot(inst.NormalTexId);
        gi.MapSlots[1] = resolveTexSlot(inst.RoughnessTexId);
        gi.MapSlots[2] = resolveTexSlot(inst.MetalnessTexId);
        gi.MapSlots[3] = resolveTexSlot(inst.EmissiveTexId);
        gpuInstances.push_back(gi);
    }

    const uint32_t instanceCount = static_cast<uint32_t>(tlasInstances.size());
    if (!blasBuilds.empty() || !pendingCompactions.empty())
    {
        m_AsBackend->RecordPreBuildBarrier(cmd);
        if (!blasBuilds.empty())
            m_AsBackend->RecordBlasBuildBatch(cmd, blasBuilds);
        if (!pendingCompactions.empty())
            m_AsBackend->RecordBlasCompactions(cmd, pendingCompactions);
    }

    RingSlot& ring = m_Rings[m_RingCursor];
    m_RingCursor = (m_RingCursor + 1u) % kRingCount;

    if (instanceCount > 0u)
    {
        if (!m_AsBackend->PrepareTlas(m_TlasSlot, instanceCount))
            return false;
        const size_t tlasBytes = tlasInstances.size() * sizeof(Rendering::TlasInstanceData);
        const uint32_t asUsage = static_cast<uint32_t>(Rendering::BufferUsage::AccelerationStructureBuildInput |
                                                       Rendering::BufferUsage::ShaderDeviceAddress |
                                                       Rendering::BufferUsage::Storage);
        if (!EnsureUploadBuffer(ring.InstanceTlasBuf, ring.InstanceTlasCap, tlasBytes, asUsage,
                                "ThreeJs.PtTlasInstances"))
        {
            return false;
        }
        m_Device->UpdateBuffer(ring.InstanceTlasBuf, 0, tlasBytes, tlasInstances.data());
        m_AsBackend->RecordTlasBuild(cmd, m_TlasSlot, ring.InstanceTlasBuf, 0u, instanceCount);
    }
    else
    {
        // Maintain a valid built TLAS slot with 0 instances so Metal/Vulkan descriptor binding remains valid
        if (!m_AsBackend->PrepareTlas(m_TlasSlot, 1u))
            return false;
        const uint32_t asUsage = static_cast<uint32_t>(Rendering::BufferUsage::AccelerationStructureBuildInput |
                                                       Rendering::BufferUsage::ShaderDeviceAddress |
                                                       Rendering::BufferUsage::Storage);
        if (!EnsureUploadBuffer(ring.InstanceTlasBuf, ring.InstanceTlasCap, sizeof(Rendering::TlasInstanceData), asUsage,
                                "ThreeJs.PtTlasEmpty"))
        {
            return false;
        }
        m_AsBackend->RecordTlasBuild(cmd, m_TlasSlot, ring.InstanceTlasBuf, 0u, 0u);
    }

    if (gpuInstances.empty())
        gpuInstances.emplace_back();
    const size_t instBytes = gpuInstances.size() * sizeof(GpuPtInstance);
    if (!EnsureUploadBuffer(ring.PtInstancesBuf, ring.PtInstancesCap, instBytes,
                            static_cast<uint32_t>(Rendering::BufferUsage::Storage), "ThreeJs.PtInstances"))
    {
        return false;
    }
    m_Device->UpdateBuffer(ring.PtInstancesBuf, 0, instBytes, gpuInstances.data());

    std::vector<GpuPtLight> gpuLights;
    gpuLights.reserve(std::max<size_t>(1u, frame.Lights.size()));
    for (const PathTraceLight& l : frame.Lights)
    {
        GpuPtLight gl{};
        std::memcpy(gl.PosOrDir, l.PositionOrDir, sizeof(gl.PosOrDir));
        gl.ColorAndType[0] = l.ColorAndIntensity[0] * l.ColorAndIntensity[3];
        gl.ColorAndType[1] = l.ColorAndIntensity[1] * l.ColorAndIntensity[3];
        gl.ColorAndType[2] = l.ColorAndIntensity[2] * l.ColorAndIntensity[3];
        gl.ColorAndType[3] = static_cast<float>(l.Type);
        std::memcpy(gl.DirAndCone, l.DirAndCone, sizeof(gl.DirAndCone));
        std::memcpy(gl.Extra, l.Extra, sizeof(gl.Extra));
        gpuLights.push_back(gl);
    }
    if (gpuLights.empty())
        gpuLights.emplace_back();
    const size_t lightBytes = gpuLights.size() * sizeof(GpuPtLight);
    if (!EnsureUploadBuffer(ring.PtLightsBuf, ring.PtLightsCap, lightBytes,
                            static_cast<uint32_t>(Rendering::BufferUsage::Storage), "ThreeJs.PtLights"))
    {
        return false;
    }
    m_Device->UpdateBuffer(ring.PtLightsBuf, 0, lightBytes, gpuLights.data());

    const bool runDenoise =
        settings.DiagnosticMode == 0u && settings.Denoise && settings.DenoiseStrength > 1e-4f && m_DenoisePipeline.IsValid();
    m_LastDiagnosticMode = settings.DiagnosticMode;

    // Split scene hash vs camera hash: scene edits hard-reset; camera movement uses temporal reprojection
    uint64_t sceneHash = 14695981039346656037ull;
    sceneHash = FnvMixBytes(sceneHash, &dstW, sizeof(dstW));
    sceneHash = FnvMixBytes(sceneHash, &dstH, sizeof(dstH));
    sceneHash = FnvMixBytes(sceneHash, &settings.MaxBounces, sizeof(settings.MaxBounces));
    sceneHash = FnvMixBytes(sceneHash, &settings.SkyIntensity, sizeof(settings.SkyIntensity));
    sceneHash = FnvMixBytes(sceneHash, &settings.RadianceClamp, sizeof(settings.RadianceClamp));
    sceneHash = FnvMixBytes(sceneHash, &settings.SkyMode, sizeof(settings.SkyMode));
    sceneHash = FnvMixBytes(sceneHash, settings.SunDir, sizeof(settings.SunDir));
    sceneHash = FnvMixBytes(sceneHash, &settings.Aperture, sizeof(settings.Aperture));
    sceneHash = FnvMixBytes(sceneHash, &settings.FocusDistance, sizeof(settings.FocusDistance));
    sceneHash = FnvMixBytes(sceneHash, &settings.DiagnosticMode, sizeof(settings.DiagnosticMode));
    sceneHash = FnvMixBytes(sceneHash, &frame.EnvMapTexId, sizeof(frame.EnvMapTexId));
    sceneHash = FnvMixBytes(sceneHash, &frame.EnvMapIntensity, sizeof(frame.EnvMapIntensity));
    sceneHash = FnvMixBytes(sceneHash, &m_TextureRevision, sizeof(m_TextureRevision));
    sceneHash = FnvMixBytes(sceneHash, frame.BackgroundRgb, sizeof(frame.BackgroundRgb));
    sceneHash = FnvMixBytes(sceneHash, &frame.HasBackground, sizeof(frame.HasBackground));
    sceneHash = FnvMixBytes(sceneHash, gpuInstances.data(), instBytes);
    sceneHash = FnvMixBytes(sceneHash, gpuLights.data(), lightBytes);

    uint64_t cameraHash = 14695981039346656037ull;
    cameraHash = FnvMixBytes(cameraHash, frame.ViewMatrix, sizeof(frame.ViewMatrix));
    cameraHash = FnvMixBytes(cameraHash, frame.ProjectionMatrix, sizeof(frame.ProjectionMatrix));

    const bool hardReset = (!settings.Accumulate || !m_HasPrevCamera || m_AccumulatedSamples == 0u ||
                            sceneHash != m_LastSceneHash || (!runDenoise && cameraHash != m_LastCameraHash));
    const bool cameraMoved = (!hardReset && cameraHash != m_LastCameraHash);
    if (hardReset)
        m_AccumulatedSamples = 0u;

    const uint32_t prevSlot = m_HistoryIndex & 1u;
    const uint32_t curSlot = prevSlot ^ 1u;

    const uint32_t spp = std::max(1u, settings.SamplesPerPixel);
    float viewProj[16]{};
    MulMat4ColMajor(frame.ProjectionMatrix, frame.ViewMatrix, viewProj);

    GpuPtParams params{};
    InvertMat4ColMajor(viewProj, params.InvViewProj);
    std::memcpy(params.CameraPos, frame.CameraPosition, sizeof(params.CameraPos));
    std::memcpy(params.PrevViewProj, m_HasPrevCamera ? m_PrevViewProj : viewProj, sizeof(params.PrevViewProj));
    std::memcpy(params.PrevCameraPos, m_HasPrevCamera ? m_PrevCameraPos : frame.CameraPosition,
                sizeof(params.PrevCameraPos));
    params.SkyAndBg[0] = frame.BackgroundRgb[0];
    params.SkyAndBg[1] = frame.BackgroundRgb[1];
    params.SkyAndBg[2] = frame.BackgroundRgb[2];
    params.SkyAndBg[3] = frame.HasBackground ? 1.0f : 0.0f;
    params.AmbientAndExposure[0] = frame.AmbientRgb[0];
    params.AmbientAndExposure[1] = frame.AmbientRgb[1];
    params.AmbientAndExposure[2] = frame.AmbientRgb[2];
    params.AmbientAndExposure[3] = settings.Exposure;
    params.ScalarParams[0] = settings.SkyIntensity;
    params.ScalarParams[1] = std::max(1.0f, settings.RadianceClamp);
    params.ScalarParams[2] = static_cast<float>(settings.SkyMode);
    params.ScalarParams[3] = 0.0f;
    const float sunLen = std::sqrt(settings.SunDir[0] * settings.SunDir[0] +
                                   settings.SunDir[1] * settings.SunDir[1] +
                                   settings.SunDir[2] * settings.SunDir[2]);
    if (sunLen > 1e-5f)
    {
        params.SunDir[0] = settings.SunDir[0] / sunLen;
        params.SunDir[1] = settings.SunDir[1] / sunLen;
        params.SunDir[2] = settings.SunDir[2] / sunLen;
    }
    else
    {
        params.SunDir[0] = 0.4f;
        params.SunDir[1] = 0.8f;
        params.SunDir[2] = 0.3f;
    }
    params.SunDir[3] = 0.0f;
    uint32_t envSlotPlus1 = 0u;
    if (frame.EnvMapTexId != 0u)
    {
        if (const auto eit = m_TexIdToSlot.find(frame.EnvMapTexId); eit != m_TexIdToSlot.end())
            envSlotPlus1 = eit->second + 1u;
    }
    params.LensParams[0] = std::max(0.0f, settings.Aperture);
    params.LensParams[1] = std::max(0.05f, settings.FocusDistance);
    params.LensParams[2] = std::max(0.0f, frame.EnvMapIntensity);
    params.LensParams[3] = 0.0f;
    params.Dims[0] = dstW;
    params.Dims[1] = dstH;
    params.Dims[2] = rowStridePixels;
    params.Dims[3] = instanceCount;
    params.TraceCfg[0] = static_cast<uint32_t>(frame.Lights.size());
    params.TraceCfg[1] = std::max(1u, settings.MaxBounces);
    params.TraceCfg[2] = spp;
    params.TraceCfg[3] = ++m_FrameIndex;
    params.Flags[0] = hardReset ? 1u : 0u;
    params.Flags[1] = settings.Accumulate ? 1u : 0u;
    params.Flags[2] = runDenoise ? 1u : 0u;
    params.Flags[3] = cameraMoved ? 1u : 0u;
    params.ExtraCfg[0] = envSlotPlus1;
    params.ExtraCfg[1] = settings.DiagnosticMode;
    params.ExtraCfg[2] = 0u;
    params.ExtraCfg[3] = 0u;
    m_Device->UpdateBuffer(ring.ParamsUbo, 0, sizeof(params), &params);

    Rendering::DescriptorSetUpdate tlasUpd{};
    tlasUpd.binding = 0;
    tlasUpd.type = Rendering::DescriptorType::AccelerationStructure;
    tlasUpd.accelerationStructures = {m_TlasSlot};
    m_Device->UpdateDescriptorSet(ring.DescSet, tlasUpd);

    m_Device->UpdateBufferBinding(ring.DescSet, 1, ring.ParamsUbo, 0, sizeof(params));
    m_Device->UpdateStorageBufferBinding(ring.DescSet, 2, ring.PtInstancesBuf, 0, instBytes);
    m_Device->UpdateStorageBufferBinding(ring.DescSet, 3, m_GlobalVerticesBuf, 0, m_GlobalVerticesCap);
    m_Device->UpdateStorageBufferBinding(ring.DescSet, 4, m_GlobalIndicesBuf, 0, m_GlobalIndicesCap);
    m_Device->UpdateStorageBufferBinding(ring.DescSet, 5, ring.PtLightsBuf, 0, lightBytes);
    m_Device->UpdateStorageBufferBinding(ring.DescSet, 6, m_AccumBuf[curSlot], 0, m_AccumCap[curSlot]);
    m_Device->UpdateStorageBufferBinding(ring.DescSet, 7, m_OutputRgbaBuf, 0, m_OutputRgbaCap);
    m_Device->UpdateStorageBufferBinding(ring.DescSet, 8, m_GuideBuf[curSlot], 0, m_GuideCap[curSlot]);
    m_Device->UpdateStorageBufferBinding(ring.DescSet, 9, m_AccumBuf[prevSlot], 0, m_AccumCap[prevSlot]);
    m_Device->UpdateStorageBufferBinding(ring.DescSet, 10, m_GuideBuf[prevSlot], 0, m_GuideCap[prevSlot]);
    m_Device->UpdateStorageBufferBinding(ring.DescSet, 11, m_MomentsBuf[prevSlot], 0, m_MomentsCap[prevSlot]);
    m_Device->UpdateStorageBufferBinding(ring.DescSet, 12, m_MomentsBuf[curSlot], 0, m_MomentsCap[curSlot]);
    m_Device->UpdateStorageBufferBinding(ring.DescSet, 13, m_GlobalTexelsBuf, 0, m_GlobalTexelsCap);
    m_Device->UpdateStorageBufferBinding(ring.DescSet, 14, m_GlobalTexDescsBuf, 0, m_GlobalTexDescsCap);

    cmd.SetPipeline(m_Pipeline);
    cmd.BindDescriptorSet(0, ring.DescSet, m_Pipeline);
    cmd.Dispatch((dstW + 7u) / 8u, (dstH + 7u) / 8u, 1u);

    if (runDenoise)
    {
        cmd.Barrier(Rendering::ResourceBarrier::CreateBufferBarrier(
            m_AccumBuf[curSlot], Rendering::ResourceState::UnorderedAccess, Rendering::ResourceState::UnorderedAccess));
        cmd.Barrier(Rendering::ResourceBarrier::CreateBufferBarrier(
            m_GuideBuf[curSlot], Rendering::ResourceState::UnorderedAccess, Rendering::ResourceState::UnorderedAccess));
        cmd.Barrier(Rendering::ResourceBarrier::CreateBufferBarrier(
            m_MomentsBuf[curSlot], Rendering::ResourceState::UnorderedAccess, Rendering::ResourceState::UnorderedAccess));

        const uint32_t passCount = std::clamp(settings.DenoiseIterations, 1u, kMaxDenoisePasses);
        const float denoiseStrength = std::clamp(settings.DenoiseStrength, 0.0f, 2.0f);
        cmd.SetPipeline(m_DenoisePipeline);

        for (uint32_t p = 0; p < passCount; ++p)
        {
            const bool isFirst = (p == 0u);
            const bool isFinal = (p + 1u == passCount);
            const bool evenPass = (p % 2u == 0u);

            const Rendering::BufferHandle inBuf =
                isFirst ? m_AccumBuf[curSlot] : (evenPass ? m_DenoisePongBuf : m_DenoisePingBuf);
            const size_t inCap =
                isFirst ? m_AccumCap[curSlot] : (evenPass ? m_DenoisePongCap : m_DenoisePingCap);
            const Rendering::BufferHandle outBuf = evenPass ? m_DenoisePingBuf : m_DenoisePongBuf;
            const size_t outCap = evenPass ? m_DenoisePingCap : m_DenoisePongCap;

            GpuPtDenoiseParams dp{};
            dp.Dims[0] = dstW;
            dp.Dims[1] = dstH;
            dp.Dims[2] = rowStridePixels;
            dp.Dims[3] = 1u << p;
            dp.Flags[0] = isFirst ? 1u : 0u;
            dp.Flags[1] = isFinal ? 1u : 0u;
            dp.Flags[2] = p;
            dp.Flags[3] = cameraMoved ? 1u : 0u;
            dp.Params[0] = settings.Exposure;
            dp.Params[1] = denoiseStrength;
            m_Device->UpdateBuffer(ring.DenoiseParamsUbo[p], 0, sizeof(dp), &dp);

            m_Device->UpdateBufferBinding(ring.DenoiseDescSet[p], 0, ring.DenoiseParamsUbo[p], 0, sizeof(dp));
            m_Device->UpdateStorageBufferBinding(ring.DenoiseDescSet[p], 1, inBuf, 0, inCap);
            m_Device->UpdateStorageBufferBinding(ring.DenoiseDescSet[p], 2, m_GuideBuf[curSlot], 0, m_GuideCap[curSlot]);
            m_Device->UpdateStorageBufferBinding(ring.DenoiseDescSet[p], 3, outBuf, 0, outCap);
            m_Device->UpdateStorageBufferBinding(ring.DenoiseDescSet[p], 4, m_OutputRgbaBuf, 0, m_OutputRgbaCap);
            m_Device->UpdateStorageBufferBinding(ring.DenoiseDescSet[p], 5, m_MomentsBuf[curSlot], 0,
                                                 m_MomentsCap[curSlot]);

            cmd.BindDescriptorSet(0, ring.DenoiseDescSet[p], m_DenoisePipeline);
            cmd.Dispatch((dstW + 7u) / 8u, (dstH + 7u) / 8u, 1u);

            if (!isFinal)
            {
                cmd.Barrier(Rendering::ResourceBarrier::CreateBufferBarrier(
                    outBuf, Rendering::ResourceState::UnorderedAccess, Rendering::ResourceState::UnorderedAccess));
            }
        }
    }

    cmd.Barrier(Rendering::ResourceBarrier::CreateBufferBarrier(
        m_OutputRgbaBuf, Rendering::ResourceState::UnorderedAccess, Rendering::ResourceState::CopySource));

    const size_t copyBytes = static_cast<size_t>(rowPitchBytes) * static_cast<size_t>(dstH);
    cmd.CopyBufferToTextureSubresource(m_OutputRgbaBuf, dstTex, 0u, 0u, dstW, dstH, 0u, rowPitchBytes, 1u, copyBytes,
                                       0u, 0u, dstState);
    dstState = Rendering::ResourceState::CopyDest;

    m_HistoryIndex = curSlot;
    std::memcpy(m_PrevViewProj, viewProj, sizeof(m_PrevViewProj));
    std::memcpy(m_PrevCameraPos, frame.CameraPosition, sizeof(m_PrevCameraPos));
    m_HasPrevCamera = true;
    m_LastSceneHash = sceneHash;
    m_LastCameraHash = cameraHash;
    if (!settings.Accumulate)
        m_AccumulatedSamples = spp;
    else if (cameraMoved)
        m_AccumulatedSamples = 1u;
    else
        m_AccumulatedSamples += spp;
    return true;
}

} // namespace GameEngine::ThreeJsRuntime
