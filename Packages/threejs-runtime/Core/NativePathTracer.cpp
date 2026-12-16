#include "NativePathTracer.h"

#include "Logger/Logger.h"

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
    float SkyAndBg[4]{};
    float AmbientAndExposure[4]{};
    float ScalarParams[4]{};
    uint32_t Dims[4]{};      // Width, Height, RowStridePixels, InstanceCount
    uint32_t TraceCfg[4]{};  // LightCount, MaxBounces, SamplesPerPixel, FrameIndex
    uint32_t Flags[4]{};     // ResetAccum, Accumulate, 0, 0
};

struct alignas(16) GpuPtInstance
{
    float Model[16]{};
    float Normal[16]{};
    float Albedo[4]{};
    float EmissiveAndRoughness[4]{};
    float MetalAndExtra[4]{};
    uint32_t Offsets[4]{}; // VertexOffset, IndexOffset, TriangleCount, 0
};

struct alignas(16) GpuPtVertex
{
    float Pos[4]{};
    float Norm[4]{};
};

struct alignas(16) GpuPtLight
{
    float PosOrDir[4]{};
    float ColorAndType[4]{};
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
    vec4 uSkyAndBg;          // xyz = bg rgb, w = hasBg
    vec4 uAmbientAndExposure;// xyz = ambient rgb, w = exposure
    vec4 uScalarParams;      // x = skyIntensity
    uvec4 uDims;             // x = width, y = height, z = rowStridePixels, w = instanceCount
    uvec4 uTraceCfg;         // x = lightCount, y = maxBounces, z = spp, w = frameIndex
    uvec4 uFlags;            // x = resetAccum, y = accumulate, z = 0, w = 0
};

struct GpuInstance
{
    mat4 model;
    mat4 normalMat;
    vec4 albedo;
    vec4 emissiveAndRoughness;
    vec4 metalAndExtra;
    uvec4 offsets; // x = vertexOffset, y = indexOffset, z = triCount
};

struct GpuVertex
{
    vec4 pos;
    vec4 norm;
};

struct GpuLight
{
    vec4 posOrDir;
    vec4 colorAndType;
};

layout(std430, set = 0, binding = 2) readonly buffer PtInstances { GpuInstance ge_ptInstances[]; };
layout(std430, set = 0, binding = 3) readonly buffer PtVertices  { GpuVertex   ge_ptVertices[]; };
layout(std430, set = 0, binding = 4) readonly buffer PtIndices   { uint        ge_ptIndices[]; };
layout(std430, set = 0, binding = 5) readonly buffer PtLights    { GpuLight    ge_ptLights[]; };
layout(std430, set = 0, binding = 6) buffer PtAccum              { vec4        ge_ptAccum[]; };
layout(std430, set = 0, binding = 7) writeonly buffer PtOutput   { uint        ge_ptOutput[]; };

const float kPi = 3.14159265359;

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

vec3 EvalSky(vec3 dir)
{
    if (uSkyAndBg.w > 0.5)
        return uSkyAndBg.xyz * max(0.05, uScalarParams.x);
    float t = clamp(dir.y * 0.5 + 0.5, 0.0, 1.0);
    vec3 ground = vec3(0.08, 0.09, 0.10);
    vec3 horizon = vec3(0.45, 0.56, 0.72);
    vec3 zenith = vec3(0.14, 0.28, 0.58);
    vec3 sky = dir.y >= 0.0 ? mix(horizon, zenith, pow(dir.y, 0.65)) : mix(horizon, ground, clamp(-dir.y * 2.5, 0.0, 1.0));
    return sky * max(0.05, uScalarParams.x);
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

        vec3 throughput = vec3(1.0);
        vec3 sampleRad = vec3(0.0);

        for (uint bounce = 0u; bounce < maxBounces; ++bounce)
        {
            if (uDims.w == 0u)
            {
                sampleRad += throughput * EvalSky(rd);
                break;
            }

            rayQueryEXT rq;
            rayQueryInitializeEXT(rq, uTlas, gl_RayFlagsOpaqueEXT, 0xFFu, ro, 0.0015, rd, 10000.0);
            while (rayQueryProceedEXT(rq)) { }

            if (rayQueryGetIntersectionTypeEXT(rq, true) == gl_RayQueryCommittedIntersectionNoneEXT)
            {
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
            if (dot(geomN, -rd) < 0.0)
                geomN = -geomN;
            if (!frontFace || dot(N, geomN) < 0.0)
                N = -N;

            vec3 hitPos = p0 * b0 + p1 * bary.x + p2 * bary.y;
            vec3 V = -rd;

            vec3 albedo = clamp(inst.albedo.rgb, vec3(0.0), vec3(1.0));
            vec3 emissive = inst.emissiveAndRoughness.rgb;
            float roughness = clamp(inst.emissiveAndRoughness.w, 0.04, 1.0);
            float metalness = clamp(inst.metalAndExtra.x, 0.0, 1.0);
            vec3 F0 = mix(vec3(0.04), albedo, metalness);

            sampleRad += throughput * emissive;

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
                if (lt.colorAndType.w < 0.5)
                {
                    L = normalize(lt.posOrDir.xyz);
                }
                else
                {
                    vec3 toL = lt.posOrDir.xyz - hitPos;
                    float dist2 = max(1e-4, dot(toL, toL));
                    maxDist = sqrt(dist2);
                    L = toL / maxDist;
                    atten = 1.0 / dist2;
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

                sampleRad += throughput * brdf * lt.colorAndType.rgb * nDotL * atten;
            }

            // Sample next bounce direction
            float nDotV = max(1e-4, dot(N, V));
            vec3 Fv = FresnelSchlick(nDotV, F0);
            float specProb = clamp(mix(0.15, 0.9, max(Fv.r, max(Fv.g, Fv.b))), 0.1, 0.95);
            float uChoice = Rand01(seed);
            float u1 = Rand01(seed);
            float u2 = Rand01(seed);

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

            ro = hitPos + geomN * 0.0025;

            if (bounce >= 2u)
            {
                float p = clamp(max(throughput.r, max(throughput.g, throughput.b)), 0.05, 0.95);
                if (Rand01(seed) > p)
                    break;
                throughput /= p;
            }
        }

        frameRadiance += clamp(sampleRad, vec3(0.0), vec3(64.0));
    }

    frameRadiance /= float(spp);

    vec4 prev = (uFlags.x != 0u || uFlags.y == 0u) ? vec4(0.0) : ge_ptAccum[pxIdx];
    vec3 sumRgb = prev.rgb + frameRadiance;
    float count = prev.a + 1.0;
    ge_ptAccum[pxIdx] = vec4(sumRgb, count);

    vec3 avg = (sumRgb / max(1.0, count)) * max(0.05, uAmbientAndExposure.w);
    vec3 mapped = LinearToSrgb(AcesTonemap(avg));
    uint r = uint(clamp(mapped.r, 0.0, 1.0) * 255.0 + 0.5);
    uint g = uint(clamp(mapped.g, 0.0, 1.0) * 255.0 + 0.5);
    uint b = uint(clamp(mapped.b, 0.0, 1.0) * 255.0 + 0.5);
    ge_ptOutput[outIdx] = (255u << 24u) | (b << 16u) | (g << 8u) | r;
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
        if (m_AccumBuf.IsValid()) m_Device->DestroyBuffer(m_AccumBuf);
        if (m_OutputRgbaBuf.IsValid()) m_Device->DestroyBuffer(m_OutputRgbaBuf);
        if (m_Pipeline.IsValid()) m_Device->DestroyPipeline(m_Pipeline);
    }

    m_GlobalVerticesBuf = {}; m_GlobalVerticesCap = 0;
    m_GlobalIndicesBuf = {}; m_GlobalIndicesCap = 0;
    m_AccumBuf = {}; m_AccumCap = 0;
    m_OutputRgbaBuf = {}; m_OutputRgbaCap = 0;
    m_Pipeline = {};
    m_PipelineInitAttempted = false;
    m_PipelineReady = false;
    m_MeshBuffersDirty = true;
    m_LastFrameHash = 0;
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
    m_LastFrameHash = 0;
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
    csSpec.sourcePath = "ThreeJs.PathTracer.comp";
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

    entry.GeometryId = geomId;
    entry.Version = data.Version;
    entry.VertexCount = static_cast<uint32_t>(vertCount);

    if (!data.Indices.empty())
    {
        entry.Indices = data.Indices;
    }
    else
    {
        const uint32_t triVerts = static_cast<uint32_t>((vertCount / 3u) * 3u);
        entry.Indices.resize(triVerts);
        for (uint32_t i = 0; i < triVerts; ++i)
            entry.Indices[i] = i;
    }
    entry.TriangleCount = static_cast<uint32_t>(entry.Indices.size() / 3u);
    if (entry.TriangleCount == 0u)
        return;
    entry.Indices.resize(static_cast<size_t>(entry.TriangleCount) * 3u);

    const bool hasNormals = (data.Normals.size() >= vertCount * 3u);
    entry.PackedVertices.assign(vertCount * 8u, 0.0f);
    for (size_t i = 0; i < vertCount; ++i)
    {
        entry.PackedVertices[i * 8u + 0u] = data.Positions[i * 3u + 0u];
        entry.PackedVertices[i * 8u + 1u] = data.Positions[i * 3u + 1u];
        entry.PackedVertices[i * 8u + 2u] = data.Positions[i * 3u + 2u];
        entry.PackedVertices[i * 8u + 3u] = 1.0f;
        if (hasNormals)
        {
            entry.PackedVertices[i * 8u + 4u] = data.Normals[i * 3u + 0u];
            entry.PackedVertices[i * 8u + 5u] = data.Normals[i * 3u + 1u];
            entry.PackedVertices[i * 8u + 6u] = data.Normals[i * 3u + 2u];
        }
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

    std::vector<float> compactPos(vertCount * 3u);
    for (size_t i = 0; i < vertCount; ++i)
    {
        compactPos[i * 3u + 0u] = entry.PackedVertices[i * 8u + 0u];
        compactPos[i * 3u + 1u] = entry.PackedVertices[i * 8u + 1u];
        compactPos[i * 3u + 2u] = entry.PackedVertices[i * 8u + 2u];
    }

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
        bg.AllowUpdate = false;
        entry.BlasDesc = bg;
        entry.Blas = m_AsBackend->CreateBlas(bg);
        entry.NeedsBuild = entry.Blas.IsValid();
    }

    m_MeshBuffersDirty = true;
    ResetAccumulation();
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
    const size_t accumBytes = static_cast<size_t>(width) * static_cast<size_t>(height) * 4u * sizeof(float);
    if (!m_AccumBuf.IsValid() || m_AccumCap < accumBytes)
    {
        if (m_AccumBuf.IsValid())
            m_Device->DestroyBuffer(m_AccumBuf);
        Rendering::BufferDesc ab{};
        ab.size = std::max<size_t>(accumBytes, 64u);
        ab.usage = static_cast<uint32_t>(Rendering::BufferUsage::Storage);
        ab.memoryUsage = Rendering::BufferMemoryUsage::DeviceLocal;
        ab.debugName = "ThreeJs.PtAccum";
        m_AccumBuf = m_Device->CreateBuffer(ab);
        m_AccumCap = m_AccumBuf.IsValid() ? ab.size : 0u;
        ResetAccumulation();
    }

    const size_t outBytes = static_cast<size_t>(rowStridePixels) * static_cast<size_t>(height) * sizeof(uint32_t);
    if (!m_OutputRgbaBuf.IsValid() || m_OutputRgbaCap < outBytes)
    {
        if (m_OutputRgbaBuf.IsValid())
            m_Device->DestroyBuffer(m_OutputRgbaBuf);
        Rendering::BufferDesc ob{};
        ob.size = std::max<size_t>(outBytes, 64u);
        ob.usage = static_cast<uint32_t>(Rendering::BufferUsage::Storage | Rendering::BufferUsage::TransferSrc);
        ob.memoryUsage = Rendering::BufferMemoryUsage::DeviceLocal;
        ob.debugName = "ThreeJs.PtOutputRgba8";
        m_OutputRgbaBuf = m_Device->CreateBuffer(ob);
        m_OutputRgbaCap = m_OutputRgbaBuf.IsValid() ? ob.size : 0u;
    }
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
    EnsureAccumAndOutputBuffers(dstW, dstH, rowStridePixels);
    if (!m_AccumBuf.IsValid() || !m_OutputRgbaBuf.IsValid())
        return false;

    std::vector<Rendering::BlasBuildRequest> blasBuilds;
    for (auto& [id, g] : m_Geometries)
    {
        if (g.NeedsBuild && g.Blas.IsValid())
        {
            if (m_AsBackend->ReserveBlasScratch(g.Blas))
            {
                blasBuilds.push_back({g.Blas, g.BlasDesc, false});
                g.NeedsBuild = false;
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
        gi.Offsets[0] = oit->second.first;
        gi.Offsets[1] = oit->second.second;
        gi.Offsets[2] = git->second.TriangleCount;
        gpuInstances.push_back(gi);
    }

    const uint32_t instanceCount = static_cast<uint32_t>(tlasInstances.size());
    if (!blasBuilds.empty())
    {
        m_AsBackend->RecordPreBuildBarrier(cmd);
        m_AsBackend->RecordBlasBuildBatch(cmd, blasBuilds);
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

    // Hash camera + scene state for progressive accumulation reset
    uint64_t h = 14695981039346656037ull;
    h = FnvMixBytes(h, &dstW, sizeof(dstW));
    h = FnvMixBytes(h, &dstH, sizeof(dstH));
    h = FnvMixBytes(h, frame.ViewMatrix, sizeof(frame.ViewMatrix));
    h = FnvMixBytes(h, frame.ProjectionMatrix, sizeof(frame.ProjectionMatrix));
    h = FnvMixBytes(h, &settings.MaxBounces, sizeof(settings.MaxBounces));
    h = FnvMixBytes(h, &settings.SkyIntensity, sizeof(settings.SkyIntensity));
    h = FnvMixBytes(h, frame.BackgroundRgb, sizeof(frame.BackgroundRgb));
    h = FnvMixBytes(h, &frame.HasBackground, sizeof(frame.HasBackground));
    h = FnvMixBytes(h, gpuInstances.data(), instBytes);
    h = FnvMixBytes(h, gpuLights.data(), lightBytes);

    const bool resetAccum = (!settings.Accumulate || m_AccumulatedSamples == 0u || h != m_LastFrameHash);
    if (resetAccum)
    {
        m_LastFrameHash = h;
        m_AccumulatedSamples = 0u;
    }

    const uint32_t spp = std::max(1u, settings.SamplesPerPixel);
    float viewProj[16]{};
    MulMat4ColMajor(frame.ProjectionMatrix, frame.ViewMatrix, viewProj);

    GpuPtParams params{};
    InvertMat4ColMajor(viewProj, params.InvViewProj);
    std::memcpy(params.CameraPos, frame.CameraPosition, sizeof(params.CameraPos));
    params.SkyAndBg[0] = frame.BackgroundRgb[0];
    params.SkyAndBg[1] = frame.BackgroundRgb[1];
    params.SkyAndBg[2] = frame.BackgroundRgb[2];
    params.SkyAndBg[3] = frame.HasBackground ? 1.0f : 0.0f;
    params.AmbientAndExposure[0] = frame.AmbientRgb[0];
    params.AmbientAndExposure[1] = frame.AmbientRgb[1];
    params.AmbientAndExposure[2] = frame.AmbientRgb[2];
    params.AmbientAndExposure[3] = settings.Exposure;
    params.ScalarParams[0] = settings.SkyIntensity;
    params.Dims[0] = dstW;
    params.Dims[1] = dstH;
    params.Dims[2] = rowStridePixels;
    params.Dims[3] = instanceCount;
    params.TraceCfg[0] = static_cast<uint32_t>(frame.Lights.size());
    params.TraceCfg[1] = std::max(1u, settings.MaxBounces);
    params.TraceCfg[2] = spp;
    params.TraceCfg[3] = ++m_FrameIndex;
    params.Flags[0] = resetAccum ? 1u : 0u;
    params.Flags[1] = settings.Accumulate ? 1u : 0u;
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
    m_Device->UpdateStorageBufferBinding(ring.DescSet, 6, m_AccumBuf, 0, m_AccumCap);
    m_Device->UpdateStorageBufferBinding(ring.DescSet, 7, m_OutputRgbaBuf, 0, m_OutputRgbaCap);

    cmd.SetPipeline(m_Pipeline);
    cmd.BindDescriptorSet(0, ring.DescSet, m_Pipeline);
    cmd.Dispatch((dstW + 7u) / 8u, (dstH + 7u) / 8u, 1u);

    cmd.Barrier(Rendering::ResourceBarrier::CreateBufferBarrier(
        m_OutputRgbaBuf, Rendering::ResourceState::UnorderedAccess, Rendering::ResourceState::CopySource));

    const size_t copyBytes = static_cast<size_t>(rowPitchBytes) * static_cast<size_t>(dstH);
    cmd.CopyBufferToTextureSubresource(m_OutputRgbaBuf, dstTex, 0u, 0u, dstW, dstH, 0u, rowPitchBytes, 1u, copyBytes,
                                       0u, 0u, dstState);
    dstState = Rendering::ResourceState::CopyDest;

    m_AccumulatedSamples = settings.Accumulate ? (m_AccumulatedSamples + spp) : spp;
    return true;
}

} // namespace GameEngine::ThreeJsRuntime
