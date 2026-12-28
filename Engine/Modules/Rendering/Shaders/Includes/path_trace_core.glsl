#ifndef GE_PATH_TRACE_CORE_GLSL
#define GE_PATH_TRACE_CORE_GLSL

#include "Includes/bindless_textures.glsl"
#include "Includes/surface_io.glsl"
#include "Includes/standard_pbr.glsl"
#include "Includes/gltf_physical_map_slots.glsl"
#include "Includes/material_param_lanes.glsl"

#define GE_EXPOSURE_HISTORY_BINDING 9
#define GE_EXPOSURE_HISTORY_NAME uExposure
#include "Includes/exposure_history.glsl"

#include "Includes/path_trace_guide.glsl"
#include "Includes/octahedral_normal.glsl"
#include "Includes/owen_sobol.glsl"
#include "Includes/ray_mesh_geometry.glsl"

struct GE_PTInstance
{
#include "Includes/gpu_instance_fields.glsl"
};

struct GE_PTMaterialData
{
#define GE_FIELD(type, name) type name;
#include "Includes/material_params.glsl"
#undef GE_FIELD
    uint TextureIndices[12];
    vec4 TextureST[12];
    vec4 TextureST2[12];
    uint SamplerIndices[2];
    uint NormalVarianceIndex;
    uint AlbedoCoverageKept;
    uint VirtualMaterialBundleId;
    uint HeightMaxSlabIndex; // bindless index of the height map's 64x64 max-height slab (white when none)
};
#include "Includes/material_row_index.glsl"

struct GE_PTLight
{
    vec4 PosAndRange;       // xyz = positionWS, w = range
    vec4 DirAndType;        // xyz = normalized forward directionWS, w = type (0=Dir,1=Point,2=Spot,3=Ambient,4=Area)
    vec4 ColorAndFalloff;   // rgb = linear color * intensity, w = falloffMode
    vec4 SpotAndShadow;     // x = cosInner, y = cosOuter, z = decay, w = castsShadows
    vec4 RightAndWidth;     // xyz = rightWS, w = areaWidth (or radius when UpAndHeight.w < 0)
    vec4 UpAndHeight;       // xyz = upWS, w = areaHeight (< 0 encodes Disk of radius RightAndWidth.w)
};

struct GE_PTEmissiveTri
{
    vec4 V0AndArea;         // xyz = v0WS, w = triangle world area
    vec4 E1AndPad;          // xyz = v1WS - v0WS, w = editor hidden
    vec4 E2AndPad;          // xyz = v2WS - v0WS, w = 0
    vec4 EmissiveAndCdf;    // rgb = scene-linear emissive radiance, w = cumulative CDF in (0, 1]
};

layout(set = 0, binding = 0) uniform accelerationStructureEXT uTlas;

layout(std140, set = 0, binding = 1) uniform PathTraceParams
{
    mat4 uInvProj;       // clip -> view (reverse-Z, LH)
    mat4 uInvView;       // view -> world
    vec3 uCameraPos;
    uint uCacheIndex;    // shared cache age, independent of per-view sample sequences
    mat4 uPrevViewProj;  // previous world -> previous clip (reverse-Z, LH)
    vec3 uPrevCameraPos; // previous world eye
    uint uDefaultWhite;
    vec4 uScalarParams;  // x = skyIntensity, y = radianceClamp, z = hasSkyCube (>0.5), w = totalEmissiveWeight
    uvec4 uDims;         // x = width, y = height, z = tlasInstanceCount, w = lightCount
    uvec4 uTraceCfg;     // x = maxBounces, y = spp, z = frameIndex, w = emissiveTriCount
    uvec4 uFlags;        // x = hardReset, y = accumulate, z = denoise(bit0) | hasEnvCdf(bit1), w = motionFlags
    uvec4 uExtraCounts;  // x = skinnedRowMapCount, y = flat normal index + 1 (0 disables bindless), z = materialFlagCount, w = skyCubeMaxMip
    uvec4 uPrevDims;     // x = prevTraceW, y = prevTraceH, z = fullW, w = fullH
    vec4 uCameraPosRel;  // xyz = camera pos relative to render origin, w = hasHeightFog (>0.5)
    vec4 uTerrainBoundsXZ;    // xy = cornerXZ, zw = authoredSizeXZ
    vec4 uTerrainHeightRange; // x = worldOriginY, y = heightScale, z = worldMinY, w = worldMaxY
    uvec4 uTerrainTextures;   // x = heightIdx, y = normalIdx, z = colorIdx, w = flags (1=active,2=normH,4=normTex,8=colTex)
    vec4 uWaterPlane;         // x = waterY, y = roughness, z = ior, w = waterEnabled (>0.5)
    vec4 uWaterScatter;       // rgb = scatterTint, w = absorptionScale
    vec4 uWaterWaveParams;    // x = timeSec, y = waveAmp, z = waveFreq, w = foamStrength
    vec3 uAmbient;
    uint uNonAmbientCount;
    vec4 uTransmissionBounds; // world center and radius, zero when empty, negative when unbounded
    vec4 uWaveShape;
    uvec4 uWaveCounts;
    vec4 uWaves[32];
    vec4 uWaveLayers[7];
    vec4 uOceanExtinction; // RGB extinction per meter, w = ocean optics enabled
    vec4 uOceanBody;       // RGB sky scatter albedo, w = reflection strength
    vec4 uOceanShallow;    // RGB near-surface tint, w = depth fog start
    vec4 uOceanInscatter;  // enabled, strength, phase g, depth fog end (0 = automatic)
};

layout(std430, set = 0, binding = 2) readonly buffer PTInstanceBuffer
{
    GE_PTInstance ge_ptInstances[];
};

layout(std430, set = 0, binding = 3) readonly buffer PTMaterialBuffer
{
    GE_PTMaterialData ge_ptMaterials[];
};

layout(std430, set = 0, binding = 4) readonly buffer PTMeshGeometryBuffer
{
    GE_MeshGeometryDesc ge_ptMeshGeometry[];
};

layout(std430, set = 0, binding = 5) readonly buffer PTLightBuffer
{
    GE_PTLight ge_ptLights[];
};

layout(std430, set = 0, binding = 6) buffer PTAccumBuffer
{
    uvec4 ge_ptAccum[];
};

layout(std430, set = 0, binding = 7) buffer PTGuideBuffer
{
    GE_PTGuide ge_ptGuide[];
};

layout(set = 0, binding = 8) uniform sampler2D uSourceHdr;
// binding = 9 declared by exposure_history.glsl (uExposure)
layout(set = 0, binding = 10) uniform samplerCube uSkyIrradiance;
layout(set = 0, binding = 11, rgba16f) uniform writeonly image2D uOutputHdr;

layout(std430, set = 0, binding = 12) readonly buffer PTPrevAccumBuffer
{
    uvec4 ge_ptPrevAccum[];
};

layout(std430, set = 0, binding = 13) readonly buffer PTPrevGuideBuffer
{
    GE_PTGuide ge_ptPrevGuide[];
};

layout(std430, set = 0, binding = 14) readonly buffer PTPrevMomentsBuffer
{
    uvec4 ge_ptPrevMoments[];
};

layout(std430, set = 0, binding = 15) buffer PTMomentsBuffer
{
    uvec4 ge_ptMoments[];
};

#ifdef GE_PT_WF_RESOLVE
layout(constant_id = 1) const uint kPtMotionHistory = 0u;
layout(constant_id = 3) const uint kPtOpaqueVisibility = 0u;
#else
const uint kPtMotionHistory = 0u;
#ifdef GE_PT_OPAQUE_GEOMETRY
const uint kPtOpaqueVisibility = 1u;
#else
const uint kPtOpaqueVisibility = 0u;
#endif
#endif

// Read and write formats can differ on the first frame of a turn or a stop.
// The moments buffer already holds both sample counts.
vec4 PtPreviousColor(uint pixel, uint lobe)
{
    if (kPtMotionHistory != 0u || (uFlags.z & 16384u) != 0u)
        return vec4(PtMotionRgb(ge_ptPrevAccum[pixel], lobe), unpackHalf2x16(ge_ptPrevMoments[pixel][lobe]).x);
    return uintBitsToFloat(ge_ptPrevAccum[pixel * 2u + lobe]);
}

void PtStoreColor(uint pixel, vec4 diffuse, vec4 specular)
{
    if (kPtMotionHistory != 0u || (uFlags.z & 8192u) != 0u)
        ge_ptAccum[pixel] = uvec4(PtPackMotionRgb(diffuse.rgb), PtPackMotionRgb(specular.rgb));
    else
    {
        ge_ptAccum[pixel * 2u] = floatBitsToUint(diffuse);
        ge_ptAccum[pixel * 2u + 1u] = floatBitsToUint(specular);
    }
}

// Store both lobes' counts and gradients together. Ray generation and
// coarse filters can skip the plane of first and second luminance moments.
vec4 PtPreviousMoments(uint pixel, uint lobe)
{
    uvec4 data = ge_ptPrevMoments[pixel];
    if (kPtMotionHistory != 0u || (uFlags.z & 16384u) != 0u)
        return vec4(PtMotionMoments(data[2u + lobe]), unpackHalf2x16(data[lobe]));
    vec4 meta = uintBitsToFloat(data);
    vec4 values = uintBitsToFloat(ge_ptPrevMoments[uPrevDims.x * uPrevDims.y + pixel]);
    return lobe == 0u ? vec4(values.xy, meta.xy) : vec4(values.zw, meta.zw);
}

void PtStoreMoments(uint pixel, vec4 diffuse, vec4 specular)
{
    if (kPtMotionHistory != 0u || (uFlags.z & 8192u) != 0u)
    {
        ge_ptMoments[pixel] = uvec4(packHalf2x16(vec2(min(diffuse.z, 65504.0), diffuse.w)),
                                    packHalf2x16(vec2(min(specular.z, 65504.0), specular.w)),
                                    PtPackStatistics(diffuse.xy), PtPackStatistics(specular.xy));
        return;
    }
    ge_ptMoments[pixel] = floatBitsToUint(vec4(diffuse.zw, specular.zw));
    ge_ptMoments[uDims.x * uDims.y + pixel] = floatBitsToUint(vec4(diffuse.xy, specular.xy));
}

layout(std430, set = 0, binding = 16) readonly buffer PTSkinnedRowMapBuffer
{
    uint ge_ptSkinnedRowMap[];
};

layout(std430, set = 0, binding = 17) readonly buffer PTSkinnedGeomRowsBuffer
{
    GE_MeshGeometryDesc ge_ptSkinnedGeomRows[];
};

layout(std430, set = 0, binding = 18) readonly buffer PTEmissiveTriBuffer
{
    GE_PTEmissiveTri ge_ptEmissiveTris[];
};

layout(std430, set = 0, binding = 19) readonly buffer PTMaterialFlagsBuffer
{
    uint ge_ptMaterialFlags[];
};

// Rand01 produces exact multiples of 2^-24 in [0,1). Store both numerators
// unchanged. Their high bytes hold the candidate count and deferred age.
struct GE_PTReservoir
{
    uint Key;
    float Weight;
    uvec2 SampleAndCounts;
};

const uint kPtDeferredFrame = 1u << 24u;

GE_PTReservoir PtLightReservoir(uint key, vec2 uv, float count, float weight)
{
    uvec2 packed = uvec2(uv * 16777216.0);
    packed.x |= uint(count) << 24u;
    return GE_PTReservoir(key, weight, packed);
}

vec2 PtLightUv(GE_PTReservoir reservoir)
{
    return vec2(reservoir.SampleAndCounts & 0x00ffffffu) / 16777216.0;
}

layout(std430, set = 0, binding = 20) readonly buffer PTPrevReservoirBuffer
{
    GE_PTReservoir ge_ptPrevReservoirs[];
};

layout(std430, set = 0, binding = 21) buffer PTReservoirBuffer
{
    GE_PTReservoir ge_ptReservoirs[];
};

layout(std430, set = 0, binding = 22) readonly buffer PTEnvCdfBuffer
{
    float ge_ptEnvCdf[];
};

struct GE_PTGiReservoir
{
    vec4 PosAndM;   // xyz = bounce-1 world pos, w = M
    vec4 NormAndW;  // xyz = bounce-1 geom normal, w = W
    vec4 RadAndCnt; // rgb = bounce-1 outgoing radiance L_in, w = validFlag (>0.5)
};

// Only the persistent copy uses this layout. A temporal merge contributes
// integer sample counts up to 24. Zero marks an empty record. Two 13-bit
// octahedral axes use an even scale so axis-aligned normals remain exact.
struct GE_PTStoredGi
{
    vec4 PosWeight;
    uvec4 RadianceMeta;
};

GE_PTStoredGi PtPackGi(vec3 pos, float count, vec3 normal, float weight, vec3 radiance)
{
    uvec2 oct = uvec2(round(GE_OctEncode(normal) * 8190.0));
    uint meta = (uint(count) << 26u) | (oct.x << 13u) | oct.y;
    return GE_PTStoredGi(vec4(pos, weight), uvec4(floatBitsToUint(radiance), meta));
}

GE_PTGiReservoir PtUnpackGi(GE_PTStoredGi record)
{
    uint meta = record.RadianceMeta.w;
    vec3 normal = GE_OctDecode(vec2((meta >> 13u) & 8191u, meta & 8191u) * (1.0 / 8190.0));
    return GE_PTGiReservoir(vec4(record.PosWeight.xyz, float(meta >> 26u)),
                            vec4(normal, record.PosWeight.w),
                            vec4(uintBitsToFloat(record.RadianceMeta.xyz), meta != 0u ? 1.0 : 0.0));
}

#include "path_trace_cache_entry.glsl"

layout(std430, set = 0, binding = 23) readonly buffer PTPrevGiReservoirBuffer
{
    GE_PTStoredGi ge_ptPrevGiReservoirs[];
};

layout(std430, set = 0, binding = 24) buffer PTGiReservoirBuffer
{
    GE_PTStoredGi ge_ptGiReservoirs[];
};

layout(std430, set = 0, binding = 25) buffer PTRadianceCacheBuffer
{
    GE_PTRadCacheEntry ge_ptRadCache[];
};

layout(set = 0, binding = 26) uniform sampler2D uSceneDepth;
layout(set = 0, binding = 27) uniform sampler2D uMotionVectors;
layout(set = 0, binding = 28) uniform sampler2D uNormalRoughness;
layout(std430, set = 0, binding = 29) readonly buffer PTPrevSkinnedVertexAddrBuffer
{
    uint64_t ge_ptPrevSkinnedVertexAddr[];
};
layout(std140, set = 0, binding = 30) uniform HeightFogParamsBlock
{
#include "Includes/height_fog_params_fields.glsl"
} HeightFogParams;
layout(set = 0, binding = 31) uniform sampler2D ge_ptSkyBackdrop;
#define GE_HEIGHT_FOG_BACKDROP ge_ptSkyBackdrop
#include "Includes/height_fog_term.glsl"
#include "Includes/path_trace_outdoor.glsl"

#define GE_VIRTUAL_MATERIAL_TEXTURES 1
#define GE_VIRTUAL_MATERIAL_TABLE_BINDING 40
#define GE_VIRTUAL_MATERIAL_COLOR_POOL_BINDING 41
#define GE_VIRTUAL_MATERIAL_NORMAL_POOL_BINDING 42
#define GE_VIRTUAL_MATERIAL_ORM_POOL_BINDING 43
#define GE_VIRTUAL_MATERIAL_SAMPLER_BINDING 44
#include "Includes/virtual_material_lookup.glsl"

void GE_PTApplyVirtualMaterial(uint row, vec2 uv0, bool hasTangentFrame,
                               vec3 tangentT, vec3 tangentB, vec3 baseN, vec3 geomN,
                               inout vec3 N, inout vec4 albedoSample, inout vec4 mrSample,
                               inout float aoFactor)
{
    if (ge_ptMaterials[row].VirtualMaterialBundleId == 0u)
        return;
    const uint baseWord = GE_VirtualMaterialFindBundleBaseWord(ge_ptMaterials[row].VirtualMaterialBundleId);
    if (baseWord == kGE_VirtualMaterialNoPage)
        return;
    const uint mipCount = ge_virtualMaterialTable[baseWord + 0u];
    if (mipCount == 0u)
        return;
    const float tailLod = float(mipCount - 1u);
    const vec2 vmUv = GE_TransformUV(uv0, ge_ptMaterials[row].TextureST[0], ge_ptMaterials[row].TextureST2[0]);
    const GE_VirtualMaterialSample sampled = GE_VirtualMaterialSampleBound(baseWord, vmUv, tailLod);
    if (sampled.FineLayer == kGE_VirtualMaterialNoPage)
        return;
    albedoSample = sampled.Color;
    mrSample.g = sampled.Orm.g;
    mrSample.b = sampled.Orm.b;
    aoFactor = clamp(sampled.Orm.r, 0.0, 1.0);
    if (hasTangentFrame)
    {
        const vec3 tsN = GE_DecodeTangentNormal(sampled.Normal);
        const vec3 mappedN = normalize(tangentT * tsN.x + tangentB * tsN.y + baseN * tsN.z);
        if (dot(mappedN, geomN) > 0.0)
            N = mappedN;
    }
}

vec3 PtApplyHeightFog(vec3 sceneLin, vec3 rd, float hitDepth, vec2 uv, float coverage)
{
    if (uCameraPosRel.w > 0.5 && HeightFogParams.intensity > 1e-5 && hitDepth > 0.0)
    {
        vec3 fogScat = vec3(0.0);
        float fogTrans = 1.0;
        GE_HeightFogSurface(uCameraPosRel.xyz, rd, hitDepth, uv, fogScat, fogTrans);
        return max(vec3(0.0), sceneLin * fogTrans + fogScat * coverage);
    }
    return sceneLin;
}

vec3 PtOctDecode(vec2 f)
{
    vec2 e = f * 2.0 - 1.0;
    vec3 n = vec3(e, 1.0 - abs(e.x) - abs(e.y));
    float t = max(-n.z, 0.0);
    n.x += (n.x >= 0.0) ? -t : t;
    n.y += (n.y >= 0.0) ? -t : t;
    return normalize(n);
}

layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer GE_PTFloats
{
    float values[];
};
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer GE_PTIndices16Packed
{
    uint values[];
};
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer GE_PTIndices32
{
    uint values[];
};

const float kPi = 3.14159265359;
const uint kNoAttrOffset = 0xFFFFFFFFu;
// Full material support unless the uploaded flag table permits a smaller mask.
layout(constant_id = 0) const uint kPtMaterialMask = 0xFFFFFFFFu;
layout(constant_id = 2) const uint kPtMeshOnly = 0u;
const uint kMatFlagTransmission = 1u << 0;
const uint kMatFlagClearCoat    = 1u << 1;
const uint kMatFlagCoatNormal   = 1u << 2;
const uint kMatFlagSheen        = 1u << 3;
const uint kMatFlagFuzz         = 1u << 4;
const uint kMatFlagIridescence  = 1u << 5;
const uint kMatFlagSubsurface   = 1u << 6;
const uint kMatFlagGltfPhysical = 1u << 7;
const uint kMatFlagAnisotropy   = 1u << 8;
const uint kMatFlagTransmissionThick = 1u << 9;
const uint kMatFlagGltfUV1 = 1u << 10;
const uint kInvalidLightKey     = 0xFFFFFFFFu;
const uint kEmissiveLightBit    = 0x80000000u;
const uint kRadCacheEntries     = 65536u;
const uint kRadCacheMask        = kRadCacheEntries - 1u;

#ifndef GE_PT_RT_PIPELINE
shared GE_PTReservoir s_WgRes[32];
shared vec4 s_WgPosD[32];
shared vec4 s_WgNormR[32];
shared vec4 s_WgDiffAl[32];
shared GE_PTGiReservoir s_WgGiRes[32];
shared vec4 s_WgDiffOut[32];
shared vec4 s_WgSpecOut[32];
shared vec4 s_WgSpecAl[32];
#endif

struct GE_SurfacePbr
{
    vec3 N;
    vec3 CoatN;
    vec3 Albedo;
    float Metalness;
    float Roughness;
    vec3 F0;
    float ClearCoat;
    float CoatRough;
    float CoatDarkening;
    vec3 CoatF0;
    vec3 CoatColor;
    float SheenWeight;
    vec3 SheenColor;
    float SheenRough;
    float FuzzWeight;
    vec3 FuzzColor;
    float FuzzRough;
    float IridescenceWeight;
    float IridescenceThickness;
    float IridescenceIor;
    vec3 AnisotropyT;
    vec3 AnisotropyB;
    vec2 AnisotropyAlpha;
};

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

// Rotate cache refresh at 8x4 tile granularity so whole Wave32 groups exit
// together on a cache hit instead of diverging per 2x2 quad.
uint PtRefreshPhase(uint pixel)
{
    uvec2 xy = uvec2(pixel % uDims.x, pixel / uDims.x);
    uint tile = (xy.x >> 3u) + (xy.y >> 2u) * ((uDims.x + 7u) >> 3u);
    return PcgHash(tile) & 3u;
}

float Rand01(inout uint rng)
{
    rng = PcgHash(rng);
    return float(rng & 0x00FFFFFFu) / 16777216.0;
}

float PtIgNoise(vec2 xy)
{
    vec3 magic = vec3(0.06711056, 0.00583715, 52.9829189);
    return fract(magic.z * fract(dot(xy, magic.xy)));
}

vec2 PtBlueNoise2D(ivec2 p, uint frameIdx, uint sampleDim)
{
    uint seqIdx = (frameIdx * 17u + sampleDim * 5u) & 4095u;
    vec2 r2 = fract(vec2(0.7548776662, 0.5698402909) * float(seqIdx + 1u));
    // Translating the same scalar gradient on both axes concentrates
    // hemisphere samples along diagonals. Rotate each dimension separately.
    uint pixel = uint(p.x) + uint(p.y) * uDims.x;
    uint bits = PcgHash(pixel ^ (sampleDim * 0x9e3779b9u));
    return fract(r2 + vec2(bits & 65535u, bits >> 16u) * (1.0 / 65536.0));
}

vec2 PtOwenSobol2D(ivec2 p, uint frameIdx, uint sampleDim)
{
    uint seed = GE_OwenSobolSeed(uvec2(max(p, ivec2(0))), 0u, sampleDim);
    return GE_SampleOwenSobol2D(frameIdx, seed);
}

float PtBlueNoise1D(ivec2 p, uint frameIdx, uint sampleDim)
{
    uint seqIdx = (frameIdx * 19u + sampleDim * 7u) & 4095u;
    float phi = fract(0.61803398875 * float(seqIdx + 1u));
    uint pixel = uint(p.x) + uint(p.y) * uDims.x;
    uint h = PcgHash(pixel ^ (sampleDim * 0x85ebca6bu + 0x9e3779b9u));
    float shift = float(h & 0x00FFFFFFu) * (1.0 / 16777216.0);
    return fract(phi + shift);
}

uint PtDominantFace(vec3 n)
{
    vec3 an = abs(n);
    return (an.x >= an.y && an.x >= an.z) ? ((n.x >= 0.0) ? 0u : 1u)
         : (an.y >= an.z)                 ? ((n.y >= 0.0) ? 2u : 3u)
                                          : ((n.z >= 0.0) ? 4u : 5u);
}

void PtFaceBasis(uint nFace, out vec3 faceN, out vec3 faceT, out vec3 faceB)
{
    if (nFace == 0u)
    {
        faceN = vec3(1.0, 0.0, 0.0);
        faceT = vec3(0.0, 1.0, 0.0);
        faceB = vec3(0.0, 0.0, 1.0);
    }
    else if (nFace == 1u)
    {
        faceN = vec3(-1.0, 0.0, 0.0);
        faceT = vec3(0.0, 0.0, 1.0);
        faceB = vec3(0.0, 1.0, 0.0);
    }
    else if (nFace == 2u)
    {
        faceN = vec3(0.0, 1.0, 0.0);
        faceT = vec3(0.0, 0.0, 1.0);
        faceB = vec3(1.0, 0.0, 0.0);
    }
    else if (nFace == 3u)
    {
        faceN = vec3(0.0, -1.0, 0.0);
        faceT = vec3(1.0, 0.0, 0.0);
        faceB = vec3(0.0, 0.0, 1.0);
    }
    else if (nFace == 4u)
    {
        faceN = vec3(0.0, 0.0, 1.0);
        faceT = vec3(1.0, 0.0, 0.0);
        faceB = vec3(0.0, 1.0, 0.0);
    }
    else
    {
        faceN = vec3(0.0, 0.0, -1.0);
        faceT = vec3(0.0, 1.0, 0.0);
        faceB = vec3(1.0, 0.0, 0.0);
    }
}

vec2 PtHemiOctEncode(vec3 localDir)
{
    float s = max(abs(localDir.x) + abs(localDir.y) + max(localDir.z, 0.0), 1e-6);
    vec2 p = localDir.xy / s;
    vec2 o = vec2(p.x + p.y, p.x - p.y);
    return clamp(o * 0.5 + 0.5, vec2(0.0), vec2(0.999999));
}

vec3 PtHemiOctDecode(vec2 uv, out float invJacobian)
{
    vec2 o = uv * 2.0 - 1.0;
    vec2 p = vec2(o.x + o.y, o.x - o.y) * 0.5;
    float z = max(0.0, 1.0 - abs(p.x) - abs(p.y));
    vec3 q = vec3(p.x, p.y, z);
    float qLenSq = max(dot(q, q), 1e-6);
    invJacobian = 0.5 * qLenSq * sqrt(qLenSq);
    return q * inversesqrt(qLenSq);
}

float PtHemiOctInvJacobian(vec3 localDir)
{
    float s = max(abs(localDir.x) + abs(localDir.y) + max(localDir.z, 0.0), 1e-6);
    float qLen = 1.0 / s;
    return 0.5 * qLen * qLen * qLen;
}

// Mix signed axes independently. Consecutive xor/multiply steps give
// mirrored cells the same tag, so opposite walls can share a lighting sample.
uint PtCellHash(ivec3 cell)
{
    uint key = PcgHash(uint(cell.x) ^ PcgHash(uint(cell.y)));
    return PcgHash(key ^ uint(cell.z));
}

uint PtRadCacheHash(ivec3 cell, uint nFace, int level)
{
    uint key = PcgHash(PtCellHash(cell) ^ nFace);
    return PcgHash(key ^ uint(level)) | 1u;
}

void PtRadCacheComputeLevelBand(vec3 posWS, out int level0, out int level1, out float blend)
{
    float distCam = length(posWS - uCameraPos.xyz);
    float fLevel = clamp(log2(max(distCam * 0.25, 1.0)), 0.0, 6.0);
    level0 = int(floor(fLevel));
    float frac = fLevel - float(level0);
    if (level0 < 6 && frac > 0.85)
    {
        level1 = level0 + 1;
        blend = clamp((frac - 0.85) / 0.15, 0.0, 1.0);
    }
    else
    {
        level1 = level0;
        blend = 0.0;
    }
}

void PtRadCacheLocateLevel(
    vec3 posWS,
    vec3 geomN,
    int level,
    out uint outSlotStart,
    out uint outTag,
    out uint outNFace)
{
    // Keep approximately the same number of traced samples per surface cell.
    // Quantize the footprint so minor changes to the render extent preserve history.
    uint footprint = uint(round(16.0 * float(uPrevDims.z) / float(uDims.x)));
    float cellSize = 0.25 * float(1 << clamp(level, 0, 6)) * (float(footprint) / 16.0);
    float nLenSq = dot(geomN, geomN);
    vec3 safeN = (nLenSq > 1e-6) ? (geomN * inversesqrt(nLenSq)) : vec3(0.0, 1.0, 0.0);
    vec3 biasedPos = posWS + safeN * (0.04 * cellSize);
    uint nFace = PtDominantFace(safeN);
    vec3 squish = vec3(1.0);
    if (nFace < 2u)
        squish.x = 2.0;
    else if (nFace < 4u)
        squish.y = 2.0;
    else
        squish.z = 2.0;
    ivec3 cell = ivec3(floor((biasedPos * squish) / cellSize));
    uint h = PtRadCacheHash(cell, nFace, level);
    outSlotStart = h & kRadCacheMask;
    // Separate grids sharing a slot without changing the odd radiance tag.
    outTag = h ^ ((footprint - 16u) << 16u);
    outNFace = nFace;
}

void PtRadCacheLocate(vec3 posWS, vec3 geomN, out uint outSlotStart, out uint outTag)
{
    int level0, level1;
    float blend;
    PtRadCacheComputeLevelBand(posWS, level0, level1, blend);
    uint nFace = 0u;
    PtRadCacheLocateLevel(posWS, geomN, level0, outSlotStart, outTag, nFace);
}

bool PtRadCacheQueryLevel(vec3 posWS, vec3 geomN, int level, out vec3 outRad, out uint outCount)
{
    outRad = vec3(0.0);
    outCount = 0u;
    uint slot0, tag, nFace;
    PtRadCacheLocateLevel(posWS, geomN, level, slot0, tag, nFace);
    for (uint probe = 0u; probe < 2u; ++probe)
    {
        uint slot = (slot0 + probe) & kRadCacheMask;
        uvec4 kr = ge_ptRadCache[slot].KeyAndFrameRgb;
        if (kr.x == tag)
        {
            uvec4 km = ge_ptRadCache[slot].FrameCountMeta;
            if (km.z > 0u)
            {
                outRad = ge_ptRadCache[slot].MeanAndShortR.rgb;
                outCount = km.z;
                return true;
            }
            if (km.x > 0u)
            {
                outRad = vec3(kr.yzw) / (1024.0 * float(km.x));
                outCount = km.x;
                return true;
            }
            return false;
        }
    }
    return false;
}

bool PtRadCacheQuery(vec3 posWS, vec3 geomN, out vec3 outRad, out uint outCount)
{
    outRad = vec3(0.0);
    outCount = 0u;
    int level0, level1;
    float blend;
    PtRadCacheComputeLevelBand(posWS, level0, level1, blend);

    vec3 rad0 = vec3(0.0);
    uint cnt0 = 0u;
    bool hit0 = PtRadCacheQueryLevel(posWS, geomN, level0, rad0, cnt0);
    if (blend > 0.0 && level1 != level0)
    {
        vec3 rad1 = vec3(0.0);
        uint cnt1 = 0u;
        bool hit1 = PtRadCacheQueryLevel(posWS, geomN, level1, rad1, cnt1);
        if (hit0 && hit1)
        {
            outRad = mix(rad0, rad1, blend);
            outCount = max(cnt0, cnt1);
            return true;
        }
        if (hit1)
        {
            outRad = rad1;
            outCount = cnt1;
            return true;
        }
    }
    if (hit0)
    {
        outRad = rad0;
        outCount = cnt0;
        return true;
    }
    if (level0 < 6 && (level1 == level0 || blend <= 0.0))
    {
        if (PtRadCacheQueryLevel(posWS, geomN, level0 + 1, outRad, outCount))
            return true;
    }
    return false;
}

// Surface snapshots live much longer than path guiding entries. Give
// colliding receivers more slots without changing the guiding table.
const uint kSurfaceProbes = 6u;
#include "path_trace_cache_slot.glsl"

void PtInsertLighting(uint base, uint slot0, uint tag, vec3 clampedRad)
{
    uint slot = PtClaimCacheSlot(base, slot0, tag, base == kRadCacheEntries ? kSurfaceProbes : 2u);
    if (slot == 0xffffffffu)
        return;
    if (ge_ptRadCache[slot].FrameCountMeta.x < 256u)
    {
        vec3 q = clampedRad * 1024.0;
        atomicAdd(ge_ptRadCache[slot].KeyAndFrameRgb.y, uint(q.r + 0.5));
        atomicAdd(ge_ptRadCache[slot].KeyAndFrameRgb.z, uint(q.g + 0.5));
        atomicAdd(ge_ptRadCache[slot].KeyAndFrameRgb.w, uint(q.b + 0.5));
        atomicAdd(ge_ptRadCache[slot].FrameCountMeta.x, 1u);
    }
    ge_ptRadCache[slot].FrameCountMeta.y = uCacheIndex;
}

void PtRadCacheInsertLevel(vec3 posWS, vec3 geomN, int level, vec3 clampedRad)
{
    uint slot0, tag, nFace;
    PtRadCacheLocateLevel(posWS, geomN, level, slot0, tag, nFace);
    PtInsertLighting(0u, slot0, tag, clampedRad);
}

void PtRadCacheInsert(vec3 posWS, vec3 geomN, vec3 radLout)
{
    if (any(isnan(radLout)) || any(isinf(radLout)))
        return;
    vec3 clamped = clamp(radLout, vec3(0.0), vec3(min(64.0, max(1.0, uScalarParams.y))));
    int level0, level1;
    float blend;
    PtRadCacheComputeLevelBand(posWS, level0, level1, blend);
    PtRadCacheInsertLevel(posWS, geomN, level0, clamped);
    if (level1 != level0)
        PtRadCacheInsertLevel(posWS, geomN, level1, clamped);
}

void PtRadCacheSplatGuideLevel(vec3 posWS, vec3 geomN, int level, vec3 dirWS, vec3 clampedRad, float samplePdf)
{
    uint slot0, tag, nFace;
    PtRadCacheLocateLevel(posWS, geomN, level, slot0, tag, nFace);
    vec3 faceN, faceT, faceB;
    PtFaceBasis(nFace, faceN, faceT, faceB);
    vec3 localDir = vec3(dot(dirWS, faceT), dot(dirWS, faceB), dot(dirWS, faceN));
    if (localDir.z <= 1e-4)
        return;

    vec2 uv = PtHemiOctEncode(localDir);
    int cx = clamp(int(floor(uv.x * 4.0)), 0, 3);
    int cy = clamp(int(floor(uv.y * 4.0)), 0, 3);
    uint bin = uint(cy) * 4u + uint(cx);

    float lum = Luminance(clampedRad);
    float w = clamp((lum * localDir.z) / max(samplePdf, 0.08), 0.0, 64.0);
    uint q = uint(w * 64.0 + 0.5);
    if (q == 0u)
        return;

    uint slot = PtClaimCacheSlot(0u, slot0, tag, 2u);
    if (slot == 0xffffffffu)
        return;
    if (ge_ptRadCache[slot].FrameCountMeta.w < 4096u)
    {
        atomicAdd(ge_ptRadCache[slot].GuideBins[bin], q);
        atomicAdd(ge_ptRadCache[slot].FrameCountMeta.w, 1u);
    }
    ge_ptRadCache[slot].FrameCountMeta.y = uCacheIndex;
}

void PtRadCacheSplatGuide(vec3 posWS, vec3 geomN, vec3 dirWS, vec3 radLin, float samplePdf)
{
    if ((uFlags.z & 4u) == 0u || any(isnan(radLin)) || any(isinf(radLin)))
        return;
    vec3 clamped = clamp(radLin, vec3(0.0), vec3(min(64.0, max(1.0, uScalarParams.y))));
    if (Luminance(clamped) <= 1e-5)
        return;
    int level0, level1;
    float blend;
    PtRadCacheComputeLevelBand(posWS, level0, level1, blend);
    PtRadCacheSplatGuideLevel(posWS, geomN, level0, dirWS, clamped, samplePdf);
    if (level1 != level0)
        PtRadCacheSplatGuideLevel(posWS, geomN, level1, dirWS, clamped, samplePdf);
}

bool PtFindRadCacheSlotForLevel(vec3 posWS, vec3 geomN, int level, out uint outSlot, out uint outNFace)
{
    uint slot0, tag, nFace;
    PtRadCacheLocateLevel(posWS, geomN, level, slot0, tag, nFace);
    for (uint probe = 0u; probe < 2u; ++probe)
    {
        uint slot = (slot0 + probe) & kRadCacheMask;
        uint existing = ge_ptRadCache[slot].KeyAndFrameRgb.x;
        if (existing == tag)
        {
            outSlot = slot;
            outNFace = nFace;
            return true;
        }
    }
    return false;
}

bool ComputePrevUv(vec2 curFullUv, vec3 prevHitPosWS, out vec2 outPrevUv)
{
    if ((uFlags.z & 64u) != 0u)
    {
        vec4 mv = textureLod(uMotionVectors, curFullUv, 0.0);
        if (mv.a > 0.5 && abs(mv.x) < 50.0 && abs(mv.y) < 50.0)
        {
            outPrevUv = curFullUv - mv.xy;
            return all(greaterThanEqual(outPrevUv, vec2(0.0))) && all(lessThanEqual(outPrevUv, vec2(1.0)));
        }
    }
    vec4 prevClip = uPrevViewProj * vec4(prevHitPosWS, 1.0);
    if (prevClip.w <= 1e-4)
        return false;
    vec2 pNdc = prevClip.xy / prevClip.w;
    outPrevUv = vec2(pNdc.x * 0.5 + 0.5, 0.5 - pNdc.y * 0.5);
    return all(greaterThanEqual(outPrevUv, vec2(0.0))) && all(lessThanEqual(outPrevUv, vec2(1.0)));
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

// Match the material minimum of 0.04 in perceptual roughness. GGX uses
// its square as alpha for both sampling and the distribution used by MIS.
float PtGgxAlpha(float roughness)
{
    return max(0.0016, roughness * roughness);
}

vec3 SampleGgxHalf(vec3 n, float roughness, float u1, float u2)
{
    // Match the delta classification used for emissive hits and MIS. A
    // stochastic half vector here broadens polished reflections during motion.
    if (roughness <= 0.045)
        return n;
    float a = PtGgxAlpha(roughness);
    float a2 = a * a;
    float phi = 2.0 * kPi * u2;
    float invDenom = 1.0 / ((1.0 - u1) + a2 * u1);
    float cosTheta = sqrt((1.0 - u1) * invDenom);
    float sinTheta = sqrt(a2 * u1 * invDenom);
    vec3 local = vec3(sinTheta * cos(phi), sinTheta * sin(phi), cosTheta);
    vec3 t, b;
    BuildOrthonormalBasis(n, t, b);
    return normalize(t * local.x + b * local.y + n * local.z);
}

float DistributionGgx(float nDotH, float roughness)
{
    float a = PtGgxAlpha(roughness);
    float a2 = a * a;
    // Keep the alpha term near normal incidence. Clamping the squared
    // denominator flattens the highlight and breaks PDF normalization.
    float cos2 = min(nDotH * nDotH, 1.0);
    float d = (1.0 - cos2) + a2 * cos2;
    return a2 / (kPi * d * d);
}

float PtBaseDistribution(GE_SurfacePbr s, vec3 H, float nDotH)
{
    if (s.AnisotropyAlpha.x <= 0.0)
        return DistributionGgx(nDotH, s.Roughness);
    return GE_D_GGX_Aniso(s.AnisotropyAlpha.x, s.AnisotropyAlpha.y,
                         dot(s.AnisotropyT, H), dot(s.AnisotropyB, H), nDotH);
}

vec3 PtSampleBaseHalf(GE_SurfacePbr s, float u1, float u2)
{
    if (s.AnisotropyAlpha.x <= 0.0)
        return SampleGgxHalf(s.N, s.Roughness, u1, u2);
    // Stretch an isotropically sampled slope by the two anisotropic alphas.
    float phi = 2.0 * kPi * u2;
    vec2 slope = sqrt(u1 / max(1e-6, 1.0 - u1)) * vec2(cos(phi), sin(phi)) * s.AnisotropyAlpha;
    return normalize(s.N + s.AnisotropyT * slope.x + s.AnisotropyB * slope.y);
}

float PtBaseReflectionPdf(GE_SurfacePbr s, vec3 H, float nDotH, float vDotH)
{
    return PtBaseDistribution(s, H, nDotH) * nDotH / max(1e-4, 4.0 * vDotH);
}

float GeometrySmith(float nDotV, float nDotL, float roughness)
{
    // Use the same height-correlated masking for light and BSDF samples.
    // The visibility function already includes the Cook-Torrance denominator.
    return 4.0 * nDotV * nDotL * GE_V_SmithGGX(nDotV, nDotL, PtGgxAlpha(roughness));
}

float PtAnisotropicVisibility(GE_SurfacePbr s, vec3 V, vec3 L, float nDotV, float nDotL)
{
    return GE_V_SmithGGX_Aniso(s.AnisotropyAlpha.x, s.AnisotropyAlpha.y,
                             dot(s.AnisotropyT, V), dot(s.AnisotropyB, V),
                             dot(s.AnisotropyT, L), dot(s.AnisotropyB, L), nDotV, nDotL);
}

vec3 FresnelSchlick(float cosTheta, vec3 F0)
{
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

// Energy-conserving rough-dielectric multi-scattering compensation (>= 1.0, Ess * factor <= 1.0).
float PtDielectricMultiScatterCompensation(float f0, float directionalAlbedo, float roughness)
{
    float clampedF0 = clamp(f0, 0.0, 1.0);
    float safeE = clamp(directionalAlbedo, 1e-3, 1.0);
    float roughWeight = clamp(roughness, 0.0, 1.0);
    float compensation = 1.0 + clampedF0 * (1.0 / safeE - 1.0);
    float blended = mix(1.0, compensation, roughWeight * roughWeight);
    return clamp(blended, 1.0, 1.0 / safeE);
}

float LocalLightAttenuation(float dist, float range, float decay, float falloffMode)
{
    uint mode = uint(clamp(floor(falloffMode + 0.5), 0.0, 3.0));
    if (mode == 1u)
        return max(1.0 - dist / max(range, 0.001), 0.0);
    float distNorm = dist / max(range, 0.001);
    float rangeAtten = max(1.0 - distNorm * distNorm, 0.0);
    rangeAtten *= rangeAtten;
    if (mode == 2u)
        return rangeAtten;
    float safeDist = max(dist, 1.0);
    if (mode == 3u)
    {
        if (decay > 0.01)
            rangeAtten /= pow(safeDist, decay * 0.5);
        return rangeAtten;
    }
    return rangeAtten / (safeDist * safeDist);
}

uint FetchIndex(GE_MeshGeometryDesc mesh, uint indexInMesh)
{
    uint idx = mesh.FirstIndex + indexInMesh;
    if (mesh.IndexKind == 0u)
    {
        GE_PTIndices16Packed ib = GE_PTIndices16Packed(mesh.IndexAddress);
        uint packed = ib.values[idx >> 1u];
        return (idx & 1u) == 0u ? (packed & 0xFFFFu) : (packed >> 16u);
    }
    GE_PTIndices32 ib = GE_PTIndices32(mesh.IndexAddress);
    return ib.values[idx];
}

vec3 FetchPosition(GE_MeshGeometryDesc mesh, uint poolVertexIndex)
{
    GE_PTFloats vb = GE_PTFloats(mesh.VertexAddress);
    uint strideFloats = max(mesh.VertexStrideBytes / 4u, 3u);
    uint base = poolVertexIndex * strideFloats;
    return vec3(vb.values[base + 0u], vb.values[base + 1u], vb.values[base + 2u]);
}

vec3 FetchNormal(GE_MeshGeometryDesc mesh, uint poolVertexIndex)
{
    GE_PTFloats vb = GE_PTFloats(mesh.VertexAddress);
    uint strideFloats = max(mesh.VertexStrideBytes / 4u, 6u);
    uint base = poolVertexIndex * strideFloats + mesh.NormalOffsetBytes / 4u;
    return vec3(vb.values[base + 0u], vb.values[base + 1u], vb.values[base + 2u]);
}

vec2 FetchUV0(GE_MeshGeometryDesc mesh, uint poolVertexIndex)
{
    GE_PTFloats vb = GE_PTFloats(mesh.VertexAddress);
    uint strideFloats = max(mesh.VertexStrideBytes / 4u, 3u);
    uint base = poolVertexIndex * strideFloats + mesh.UV0OffsetBytes / 4u;
    return vec2(vb.values[base + 0u], vb.values[base + 1u]);
}

GE_MeshGeometryDesc FetchMeshDesc(uint instIdx, uint meshIndex)
{
    if (instIdx < uExtraCounts.x)
    {
        uint skinnedRow = ge_ptSkinnedRowMap[instIdx];
        if (skinnedRow != 0xFFFFFFFFu)
            return ge_ptSkinnedGeomRows[skinnedRow];
    }
    return ge_ptMeshGeometry[meshIndex];
}

// Pass the clamped row index so each hit reads only the fields it needs.
vec4 SampleMatSlotLod(uint row, uint slot, vec2 uv0, vec4 fallback, float lod)
{
#ifdef GE_NO_BINDLESS_TEXTURES
    return fallback;
#else
    if (uExtraCounts.y == 0u || ge_ptMaterials[row].TextureIndices[slot] == 0u)
        return fallback;
    vec2 uv = GE_TransformUV(uv0, ge_ptMaterials[row].TextureST[slot], ge_ptMaterials[row].TextureST2[slot]);
    uint smp = (ge_ptMaterials[row].SamplerIndices[(slot >> 3) & 1u] >> ((slot & 7u) * 4u)) & 0xFu;
    return textureLod(GE_BTEX(ge_ptMaterials[row].TextureIndices[slot], smp), uv, lod);
#endif
}

vec4 SampleMatSlot(uint row, uint slot, vec2 uv0, vec4 fallback)
{
    return SampleMatSlotLod(row, slot, uv0, fallback, 0.0);
}

mat3 PtInstanceNormalMatrix(uint index)
{
    return mat3(ge_ptInstances[index].normalMatrixCol0.xyz, ge_ptInstances[index].normalMatrixCol1.xyz,
                ge_ptInstances[index].normalMatrixCol2.xyz);
}

bool PtHasGltfMap(uint row, uint slot, bool hasUV0, bool hasUV1)
{
#ifdef GE_NO_BINDLESS_TEXTURES
    return false;
#else
    return slot != 0u && slot < 12u && uExtraCounts.y != 0u &&
           ge_ptMaterials[row].TextureIndices[slot] != 0u &&
           (ge_ptMaterials[row].TextureST[slot].w == 1.0 ? hasUV1 : hasUV0);
#endif
}

vec4 PtSampleGltfMap(uint row, uint slot, vec2 uv0, vec2 uv1, bool hasUV0, bool hasUV1)
{
    if (!PtHasGltfMap(row, slot, hasUV0, hasUV1))
        return vec4(1.0);
    vec2 uv = ge_ptMaterials[row].TextureST[slot].w == 1.0 ? uv1 : uv0;
    return SampleMatSlot(row, slot, uv, vec4(1.0));
}

vec2 FetchUV1(GE_PTFloats stream, uint localVertexIndex)
{
    uint base = localVertexIndex * 2u;
    return vec2(stream.values[base], stream.values[base + 1u]);
}

bool TestAlphaCutoutAt(uint instIdx, uint primIdx, vec2 bary)
{
    uint row = GE_MATERIAL_ROW_INDEX(ge_ptMaterials, ge_ptInstances[instIdx].materialIndex);
    float cutoff = clamp(ge_ptMaterials[row].uParams[4].y, 0.01, 0.99);

    GE_MeshGeometryDesc mesh = FetchMeshDesc(instIdx, ge_ptInstances[instIdx].meshIndex);
    bool hasUV = (mesh.UV0OffsetBytes != kNoAttrOffset) && (mesh.UV0OffsetBytes + 8u <= mesh.VertexStrideBytes);
    float alpha = ge_ptMaterials[row].uParams[0].a;
    if (hasUV && uExtraCounts.y != 0u && ge_ptMaterials[row].TextureIndices[0] != 0u)
    {
        uint i0 = FetchIndex(mesh, primIdx * 3u + 0u);
        uint i1 = FetchIndex(mesh, primIdx * 3u + 1u);
        uint i2 = FetchIndex(mesh, primIdx * 3u + 2u);
        float b0 = 1.0 - bary.x - bary.y;
        vec2 uv0 = FetchUV0(mesh, mesh.FirstVertex + i0) * b0 +
                   FetchUV0(mesh, mesh.FirstVertex + i1) * bary.x +
                   FetchUV0(mesh, mesh.FirstVertex + i2) * bary.y;
        alpha *= SampleMatSlot(row, 0u, uv0, vec4(1.0)).a;
    }
    return alpha >= cutoff;
}

#ifndef GE_PT_RT_PIPELINE
bool TestAlphaCutoutCandidate(rayQueryEXT rq)
{
    uint instIdx = uint(rayQueryGetIntersectionInstanceCustomIndexEXT(rq, false));
    uint primIdx = uint(rayQueryGetIntersectionPrimitiveIndexEXT(rq, false));
    vec2 bary = rayQueryGetIntersectionBarycentricsEXT(rq, false);
    return TestAlphaCutoutAt(instIdx, primIdx, bary);
}
#endif

// Match TraceVisibility in PathTracingService.
uint PtColorMask()
{
    return (uFlags.z & 262144u) != 0u ? 4u : 1u;
}

uint SelectEmissiveTriIndex(float u, uint triCount)
{
    // For short distributions, read the same four thresholds in every lane.
    // Count only thresholds strictly below u so ties pick the first match.
    if (triCount <= 16u)
    {
        uint count = 0u;
        for (uint i = 0u; i + 3u < triCount; i += 4u)
        {
            vec4 cut = vec4(ge_ptEmissiveTris[i].EmissiveAndCdf.w, ge_ptEmissiveTris[i + 1u].EmissiveAndCdf.w,
                            ge_ptEmissiveTris[i + 2u].EmissiveAndCdf.w, ge_ptEmissiveTris[i + 3u].EmissiveAndCdf.w);
            uvec4 passed = uvec4(greaterThan(vec4(u), cut));
            count += passed.x + passed.y + passed.z + passed.w;
        }
        for (uint i = triCount & ~3u; i < triCount; ++i)
            count += uint(u > ge_ptEmissiveTris[i].EmissiveAndCdf.w);
        return min(count, triCount - 1u);
    }

    uint lo = 0u;
    uint hi = triCount - 1u;
    while (lo < hi)
    {
        uint mid = (lo + hi) >> 1u;
        if (u <= ge_ptEmissiveTris[mid].EmissiveAndCdf.w)
            hi = mid;
        else
            lo = mid + 1u;
    }
    return lo;
}

vec3 EvalBounceSky(vec3 dir, float lobeRoughness)
{
    if (uScalarParams.z > 0.5)
    {
        float mip = clamp(lobeRoughness, 0.0, 1.0) * float(uExtraCounts.w);
        return max(vec3(0.0), textureLod(uSkyIrradiance, dir, mip).rgb) * max(0.05, uScalarParams.x);
    }
    vec3 ground = vec3(0.08, 0.09, 0.10);
    vec3 horizon = vec3(0.42, 0.54, 0.70);
    vec3 zenith = vec3(0.14, 0.28, 0.56);
    vec3 sky = dir.y >= 0.0
        ? mix(horizon, zenith, pow(clamp(dir.y, 0.0, 1.0), 0.65))
        : mix(horizon, ground, clamp(-dir.y * 2.5, 0.0, 1.0));
    return sky * max(0.05, uScalarParams.x);
}

#ifndef GE_PT_RT_NO_TRACE
bool PtTraceVisibility(vec3 origin, vec3 dir, float maxDist, uint visibilityMask)
{
    if (maxDist <= 0.004)
        return false;
    if (uDims.z > 0u)
    {
#ifdef GE_PT_RT_PIPELINE
        uint flags = gl_RayFlagsTerminateOnFirstHitEXT | gl_RayFlagsSkipClosestHitShaderEXT;
        if (kPtOpaqueVisibility != 0u)
            flags |= gl_RayFlagsOpaqueEXT;
        ge_ptShadowPayload.Occluded = 1u;
        traceRayEXT(uTlas, flags, visibilityMask, 0u, 0u, 1u, origin, 0.002, dir, maxDist, 1);
        if (ge_ptShadowPayload.Occluded != 0u)
            return true;
#else
        rayQueryEXT srq;
        if (kPtOpaqueVisibility != 0u)
        {
            rayQueryInitializeEXT(srq, uTlas, gl_RayFlagsOpaqueEXT | gl_RayFlagsTerminateOnFirstHitEXT,
                                  visibilityMask, origin, 0.002, dir, maxDist);
            rayQueryProceedEXT(srq);
        }
        else
        {
            rayQueryInitializeEXT(srq, uTlas, gl_RayFlagsTerminateOnFirstHitEXT,
                                  visibilityMask, origin, 0.002, dir, maxDist);
            while (rayQueryProceedEXT(srq))
            {
                if (rayQueryGetIntersectionTypeEXT(srq, false) == gl_RayQueryCandidateIntersectionTriangleEXT)
                {
                    if (TestAlphaCutoutCandidate(srq))
                        rayQueryConfirmIntersectionEXT(srq);
                }
            }
        }
        if (rayQueryGetIntersectionTypeEXT(srq, true) != gl_RayQueryCommittedIntersectionNoneEXT)
            return true;
#endif
    }
    return kPtMeshOnly == 0u && PtOccludedByOutdoor(origin, dir, maxDist);
}

bool TraceShadowRay(vec3 origin, vec3 dir, float maxDist)
{
    return PtTraceVisibility(origin, dir, maxDist, PtColorMask() << 1u);
}

// The visibility ray starts off the receiver. Aim from there so a grazing
// connection stops short of its sender. Evaluate the BSDF at the original hit.
bool PtGiOccluded(vec3 origin, vec3 sender)
{
    vec3 delta = sender - origin;
    float distanceToSender = length(delta);
    return distanceToSender > 0.009 && TraceShadowRay(origin, delta / distanceToSender, distanceToSender - 0.005);
}
#else
bool PtTraceVisibility(vec3 origin, vec3 dir, float maxDist, uint visibilityMask) { return false; }
bool TraceShadowRay(vec3 origin, vec3 dir, float maxDist) { return false; }
bool PtGiOccluded(vec3 origin, vec3 sender) { return false; }
#endif // !GE_PT_RT_NO_TRACE

#include "path_trace_segments.glsl"

vec3 EnvUvToDir(vec2 uv)
{
    float phi = (uv.x - 0.5) * (2.0 * kPi);
    float theta = clamp(uv.y, 0.0, 1.0) * kPi;
    float sinT = sin(theta);
    return vec3(sinT * sin(phi), cos(theta), sinT * cos(phi));
}

vec2 DirToEnvUv(vec3 d)
{
    float phi = atan(d.x, d.z);
    float u = fract(phi / (2.0 * kPi) + 0.5);
    float v = acos(clamp(d.y, -1.0, 1.0)) / kPi;
    return vec2(u, v);
}

float EnvPdf(vec3 dir)
{
    if ((uFlags.z & 2u) == 0u || uScalarParams.z <= 0.5)
        return 0.0;
    float totalW = ge_ptEnvCdf[2080];
    if (totalW <= 1e-6)
        return 0.0;
    vec2 uv = DirToEnvUv(normalize(dir));
    uint row = clamp(uint(uv.y * 32.0), 0u, 31u);
    uint col = clamp(uint(uv.x * 64.0), 0u, 63u);
    float prevRowCdf = (row == 0u) ? 0.0 : ge_ptEnvCdf[row - 1u];
    float pRow = max(0.0, ge_ptEnvCdf[row] - prevRowCdf);
    uint rowBase = 32u + row * 64u;
    float prevColCdf = (col == 0u) ? 0.0 : ge_ptEnvCdf[rowBase + col - 1u];
    float pCol = max(0.0, ge_ptEnvCdf[rowBase + col] - prevColCdf);
    float sinT = max(1e-4, sin(clamp(uv.y, 0.0, 1.0) * kPi));
    return (pRow * pCol) * (2048.0 / (2.0 * kPi * kPi * sinT));
}

// Read three independent boundaries per step to resolve two index bits.
// Strict comparisons preserve the first matching bin, including plateaus.
uint PtEnvBin(uint base, uint count, float u)
{
    uint bin = 0u;
    if (count == 32u)
    {
        bin = u > ge_ptEnvCdf[base + 15u] ? 16u : 0u;
        count = 16u;
    }
    for (uint stride = count >> 2u; stride > 0u; stride >>= 2u)
    {
        uint first = base + bin + stride - 1u;
        vec3 cuts = vec3(ge_ptEnvCdf[first], ge_ptEnvCdf[first + stride], ge_ptEnvCdf[first + 2u * stride]);
        uvec3 passed = uvec3(greaterThan(vec3(u), cuts));
        bin += (passed.x + passed.y + passed.z) * stride;
    }
    return bin;
}

bool SampleEnvMap(inout uint rng, out vec3 outDir, out float outPdf)
{
    outDir = vec3(0.0, 1.0, 0.0);
    outPdf = 0.0;
    if ((uFlags.z & 2u) == 0u || uScalarParams.z <= 0.5)
        return false;
    float totalW = ge_ptEnvCdf[2080];
    if (totalW <= 1e-6)
        return false;

    float uRow = Rand01(rng);
    float uCol = Rand01(rng);

    uint row = PtEnvBin(0u, 32u, uRow);
    float prevRowCdf = (row == 0u) ? 0.0 : ge_ptEnvCdf[row - 1u];
    float pRow = max(0.0, ge_ptEnvCdf[row] - prevRowCdf);
    float rowFrac = clamp((uRow - prevRowCdf) / max(1e-6, pRow), 0.0, 1.0);

    uint rowBase = 32u + row * 64u;
    uint col = PtEnvBin(rowBase, 64u, uCol);
    float prevColCdf = (col == 0u) ? 0.0 : ge_ptEnvCdf[rowBase + col - 1u];
    float pCol = max(0.0, ge_ptEnvCdf[rowBase + col] - prevColCdf);
    float colFrac = clamp((uCol - prevColCdf) / max(1e-6, pCol), 0.0, 1.0);

    vec2 uv = vec2((float(col) + colFrac) / 64.0, (float(row) + rowFrac) / 32.0);
    outDir = EnvUvToDir(uv);
    float sinT = max(1e-4, sin(clamp(uv.y, 0.0, 1.0) * kPi));
    outPdf = (pRow * pCol) * (2048.0 / (2.0 * kPi * kPi * sinT));
    return outPdf > 1e-6;
}

vec3 SampleIsotropicSphere(inout uint rng)
{
    float z = 1.0 - 2.0 * Rand01(rng);
    float r = sqrt(max(0.0, 1.0 - z * z));
    float phi = 2.0 * kPi * Rand01(rng);
    return vec3(r * cos(phi), z, r * sin(phi));
}

bool RunSubsurfaceWalk(vec3 entryPos, vec3 entryGeomN, vec3 inNormal, vec3 sssColor, float thickness,
                       inout uint rng, out vec3 exitPos, out vec3 exitN, inout vec3 throughput)
{
    if (uDims.z == 0u)
    {
        exitPos = entryPos;
        exitN = inNormal;
        return false;
    }
    vec3 walkRo = entryPos - entryGeomN * 0.004;
    vec3 walkRd = SampleCosineHemisphere(-inNormal, Rand01(rng), Rand01(rng));
    float sigmaT = 1.0 / max(0.02, thickness * 0.25);
    vec3 scatterAlbedo = clamp(sssColor, vec3(0.05), vec3(0.98));

#ifndef GE_PT_RT_NO_TRACE
    for (uint step = 0u; step < 6u; ++step)
    {
        float d = -log(max(1e-5, Rand01(rng))) / sigmaT;
        bool hasWalkHit = false;
        float hitDist = 0.0;
        uint instIdx = 0u;
        uint primIdx = 0u;
#ifdef GE_PT_RT_PIPELINE
        ge_ptPayload.HitKind = 0u;
        traceRayEXT(uTlas, gl_RayFlagsOpaqueEXT, PtColorMask(), 0u, 0u, 0u, walkRo, 0.002, walkRd, min(d, 50.0), 0);
        if (ge_ptPayload.HitKind != 0u)
        {
            hasWalkHit = true;
            hitDist = ge_ptPayload.HitT;
            instIdx = ge_ptPayload.InstIdx;
            primIdx = ge_ptPayload.PrimIdx;
        }
#else
        rayQueryEXT wrq;
        rayQueryInitializeEXT(wrq, uTlas, 0u, PtColorMask(), walkRo, 0.002, walkRd, min(d, 50.0));
        while (rayQueryProceedEXT(wrq))
        {
            if (rayQueryGetIntersectionTypeEXT(wrq, false) == gl_RayQueryCandidateIntersectionTriangleEXT)
                rayQueryConfirmIntersectionEXT(wrq);
        }
        if (rayQueryGetIntersectionTypeEXT(wrq, true) != gl_RayQueryCommittedIntersectionNoneEXT)
        {
            hasWalkHit = true;
            hitDist = rayQueryGetIntersectionTEXT(wrq, true);
            instIdx = uint(rayQueryGetIntersectionInstanceCustomIndexEXT(wrq, true));
            primIdx = uint(rayQueryGetIntersectionPrimitiveIndexEXT(wrq, true));
        }
#endif
        if (hasWalkHit)
        {
            GE_MeshGeometryDesc mesh = FetchMeshDesc(instIdx, ge_ptInstances[instIdx].meshIndex);
            mat3 nMat = PtInstanceNormalMatrix(instIdx);
            uint v0 = mesh.FirstVertex + FetchIndex(mesh, primIdx * 3u + 0u);
            uint v1 = mesh.FirstVertex + FetchIndex(mesh, primIdx * 3u + 1u);
            uint v2 = mesh.FirstVertex + FetchIndex(mesh, primIdx * 3u + 2u);
            vec3 cLocal = cross(FetchPosition(mesh, v1) - FetchPosition(mesh, v0),
                                FetchPosition(mesh, v2) - FetchPosition(mesh, v0));
            vec3 outN = length(cLocal) > 1e-12 ? normalize(nMat * cLocal) : -walkRd;
            if (dot(outN, walkRd) < 0.0)
                outN = -outN;
            exitPos = walkRo + walkRd * hitDist;
            exitN = outN;
            throughput *= scatterAlbedo;
            return true;
        }
        walkRo += walkRd * d;
        walkRd = SampleIsotropicSphere(rng);
        throughput *= scatterAlbedo;
    }
#endif // !GE_PT_RT_NO_TRACE
    exitPos = entryPos;
    exitN = inNormal;
    return true;
}

float DistributionCharlie(float nDotH, float roughness)
{
    float alpha = max(0.02, roughness * roughness);
    float invAlpha = 1.0 / alpha;
    float cos2h = nDotH * nDotH;
    float sin2h = max(1.0 - cos2h, 0.0078125);
    return (2.0 + invAlpha) * pow(sin2h, invAlpha * 0.5) / (2.0 * kPi);
}

float VisibilityCharlie(float nDotV, float nDotL)
{
    return 1.0 / max(1e-4, 4.0 * (nDotL + nDotV - nDotL * nDotV));
}

vec3 EvalThinFilmIridescence(float cosTheta, float filmThicknessNm, float filmIor, vec3 baseF0)
{
    float sin2Theta = max(0.0, 1.0 - cosTheta * cosTheta);
    float cosThetaFilm = sqrt(max(1e-4, 1.0 - sin2Theta / (filmIor * filmIor)));
    float opdNm = 2.0 * filmIor * max(0.0, filmThicknessNm) * cosThetaFilm;
    // Spectral phase shift across R(580nm), G(520nm), B(460nm)
    vec3 phase = (2.0 * kPi * opdNm) / vec3(580.0, 520.0, 460.0) + vec3(kPi);
    vec3 shift = 0.5 + 0.5 * cos(phase);
    vec3 peak = clamp(baseF0 * 0.6 + vec3(0.35), vec3(0.05), vec3(1.0));
    return mix(baseF0, peak * shift, 0.85);
}

void EvaluateBrdfSplit(GE_SurfacePbr s, vec3 V, vec3 L, out vec3 outDiff, out vec3 outSpec,
                       out float nDotH, out float vDotH)
{
    vec3 H = normalize(V + L);
    float nDotV = max(1e-4, dot(s.N, V));
    float nDotL = max(1e-4, dot(s.N, L));
    nDotH = max(0.0, dot(s.N, H));
    vDotH = max(0.0, dot(V, H));

    vec3 F = FresnelSchlick(vDotH, s.F0);
    if (s.IridescenceWeight > 1e-4)
    {
        vec3 Firid = EvalThinFilmIridescence(vDotH, s.IridescenceThickness, s.IridescenceIor, F);
        F = mix(F, Firid, s.IridescenceWeight);
    }

    float D = PtBaseDistribution(s, H, nDotH);
    vec3 baseSpec = s.AnisotropyAlpha.x > 0.0
        ? D * PtAnisotropicVisibility(s, V, L, nDotV, nDotL) * F
        : (D * GeometrySmith(nDotV, nDotL, s.Roughness) * F) / max(1e-4, 4.0 * nDotV * nDotL);
    if (s.Metalness < 1.0 && s.Roughness > 0.0)
    {
        vec2 dfg = GE_EnvBRDFApprox(nDotV, s.Roughness);
        float f0Max = max(s.F0.r, max(s.F0.g, s.F0.b));
        float dielectricMs = PtDielectricMultiScatterCompensation(f0Max, dfg.x + dfg.y, s.Roughness);
        baseSpec *= mix(1.0, dielectricMs, 1.0 - s.Metalness);
    }
    vec3 kD = (vec3(1.0) - F) * (1.0 - s.Metalness);
    vec3 baseDiff = kD * (s.Albedo / kPi);

    if (s.SheenWeight > 1e-4)
    {
        float Ds = DistributionCharlie(nDotH, s.SheenRough);
        float Vs = VisibilityCharlie(nDotV, nDotL);
        baseDiff += s.SheenColor * s.SheenWeight * Ds * Vs;
    }

    vec3 coatSpec = vec3(0.0);
    vec3 coatAtten = vec3(1.0);
    if (s.ClearCoat > 1e-4)
    {
        float cnDotV = max(1e-4, dot(s.CoatN, V));
        float cnDotL = max(0.0, dot(s.CoatN, L));
        if (cnDotL > 0.0)
        {
            float cnDotH = max(0.0, dot(s.CoatN, H));
            float Dc = DistributionGgx(cnDotH, s.CoatRough);
            float Gc = GeometrySmith(cnDotV, cnDotL, s.CoatRough);
            vec3 Fc = FresnelSchlick(vDotH, s.CoatF0) * s.ClearCoat;
            coatSpec = ((Dc * Gc * Fc) / max(1e-4, 4.0 * cnDotV * cnDotL)) * (cnDotL / nDotL);
            vec3 fcV = FresnelSchlick(cnDotV, s.CoatF0) * s.ClearCoat;
            coatAtten = mix(vec3(1.0), s.CoatColor * (vec3(1.0) - fcV), s.CoatDarkening * s.ClearCoat);
        }
        else
        {
            vec3 fcV = FresnelSchlick(cnDotV, s.CoatF0) * s.ClearCoat;
            coatAtten = mix(vec3(1.0), s.CoatColor * (vec3(1.0) - fcV), s.CoatDarkening * s.ClearCoat);
        }
    }

    outDiff = baseDiff * coatAtten;
    outSpec = baseSpec * coatAtten + coatSpec;

    if (s.FuzzWeight > 1e-4)
    {
        float Df = DistributionCharlie(nDotH, s.FuzzRough);
        float Vf = VisibilityCharlie(nDotV, nDotL);
        outDiff += s.FuzzColor * s.FuzzWeight * Df * Vf;
    }
}

// Keep the triangle's selection weight and solid-angle PDF with the draw.
// The direct estimator can then cross the visibility query without fetching
// the triangle and reconstructing its normal a second time.
float PtEmitterSample(uint triIdx, vec2 surfUv, vec3 hitPos, GE_SurfacePbr surf, vec3 V,
                      out vec3 outDir, out float outMaxDist, out vec3 outDiff, out vec3 outSpec,
                      out float areaLum, out float pdfNee)
{
    outDir = vec3(0.0, 1.0, 0.0);
    outMaxDist = 0.0;
    outDiff = vec3(0.0);
    outSpec = vec3(0.0);
    areaLum = 0.0;
    pdfNee = 0.0;
    GE_PTEmissiveTri tri = ge_ptEmissiveTris[triIdx];
    if (tri.E1AndPad.w != 0.0 && PtColorMask() == 4u)
        return 0.0;
    float su0 = sqrt(clamp(surfUv.x, 0.0, 1.0));
    float uB = 1.0 - su0;
    float vB = clamp(surfUv.y, 0.0, 1.0) * su0;
    vec3 lightPos = tri.V0AndArea.xyz + tri.E1AndPad.xyz * uB + tri.E2AndPad.xyz * vB;
    vec3 eCross = cross(tri.E1AndPad.xyz, tri.E2AndPad.xyz);
    float eLen = length(eCross);
    vec3 lightN = eLen > 1e-8 ? (eCross / eLen) : vec3(0.0, 1.0, 0.0);

    vec3 delta = lightPos - hitPos;
    float dist = length(delta);
    if (dist <= 0.01)
        return 0.0;
    vec3 L = delta / dist;
    float nDotL = dot(surf.N, L);
    float absCosL = abs(dot(lightN, -L));
    if (nDotL <= 0.0 || absCosL <= 1e-4)
        return 0.0;

    float nDotH, vDotH;
    vec3 brdfDiff, brdfSpec;
    EvaluateBrdfSplit(surf, V, L, brdfDiff, brdfSpec, nDotH, vDotH);
    float area = max(tri.V0AndArea.w, 1e-6);
    float geom = (area * absCosL) / max(dist * dist, 1e-4);
    outDiff = brdfDiff * tri.EmissiveAndCdf.rgb * nDotL * geom;
    outSpec = brdfSpec * tri.EmissiveAndCdf.rgb * nDotL * geom;
    outDir = L;
    outMaxDist = dist - 0.006;
    float lumE = max(1e-5, Luminance(tri.EmissiveAndCdf.rgb));
    areaLum = area * lumE;
    // The visibility ray stops short of the panel. The PDF uses its true distance.
    pdfNee = (lumE / max(uScalarParams.w, 1e-6)) * (dist * dist / absCosL);
    return Luminance(outDiff + outSpec);
}

float EvaluateLightSample(uint key, vec2 surfUv, vec3 hitPos, GE_SurfacePbr surf, vec3 V,
                          out vec3 outDir, out float outMaxDist, out vec3 outDiff, out vec3 outSpec)
{
    outDir = vec3(0.0, 1.0, 0.0);
    outMaxDist = 0.0;
    outDiff = vec3(0.0);
    outSpec = vec3(0.0);
    if (key == kInvalidLightKey)
        return 0.0;

    // PathTracingService selects analytic RIS only for fixed-position
    // lights with no area lights or emissive triangles.
#ifndef GE_PT_ANALYTIC_RIS
    if ((key & kEmissiveLightBit) != 0u)
    {
        uint triIdx = key & ~kEmissiveLightBit;
        if (triIdx >= uTraceCfg.w)
            return 0.0;
        float areaLum, pdfNee;
        return PtEmitterSample(triIdx, surfUv, hitPos, surf, V, outDir, outMaxDist, outDiff, outSpec, areaLum, pdfNee);
    }
#endif

    if (key >= uDims.w)
        return 0.0;
    // Reservoirs can test the same light at many different surfaces.
    // Reject out-of-range and back-facing samples before reading shading data.
    vec4 direction = ge_ptLights[key].DirAndType;
    uint type = uint(clamp(floor(direction.w + 0.5), 0.0, 4.0));
    if (type == 3u)
        return 0.0;

#ifndef GE_PT_ANALYTIC_RIS
    if (type == 4u)
    {
        vec3 lightPos = ge_ptLights[key].PosAndRange.xyz;
        vec4 rightAndWidth = ge_ptLights[key].RightAndWidth;
        vec4 upAndHeight = ge_ptLights[key].UpAndHeight;
        vec3 right = rightAndWidth.xyz;
        vec3 up = upAndHeight.xyz;
        float area = 1.0;
        if (upAndHeight.w < 0.0)
        {
            float r = max(0.01, rightAndWidth.w);
            float rad = r * sqrt(clamp(surfUv.x, 0.0, 1.0));
            float ang = 2.0 * kPi * clamp(surfUv.y, 0.0, 1.0);
            lightPos += right * (rad * cos(ang)) + up * (rad * sin(ang));
            area = kPi * r * r;
        }
        else
        {
            float w = max(0.01, rightAndWidth.w);
            float h = max(0.01, upAndHeight.w);
            lightPos += right * ((surfUv.x - 0.5) * w) + up * ((surfUv.y - 0.5) * h);
            area = w * h;
        }
        vec3 delta = lightPos - hitPos;
        float dist = length(delta);
        if (dist <= 0.01)
            return 0.0;
        vec3 L = delta / dist;
        float cosLight = dot(normalize(direction.xyz), -L);
        float nDotL = dot(surf.N, L);
        if (cosLight <= 0.0 || nDotL <= 0.0)
            return 0.0;

        float nDotH, vDotH;
        vec3 brdfDiff, brdfSpec;
        EvaluateBrdfSplit(surf, V, L, brdfDiff, brdfSpec, nDotH, vDotH);
        float geom = (area * cosLight) / max(dist * dist, 0.02);
        vec3 color = ge_ptLights[key].ColorAndFalloff.rgb;
        outDiff = brdfDiff * color * nDotL * geom;
        outSpec = brdfSpec * color * nDotL * geom;
        outDir = L;
        outMaxDist = dist - 0.005;
        return Luminance(outDiff + outSpec);
    }
#endif

    vec3 L;
    float maxDist = 10000.0;
    float dist = 0.0;
    float radius = 0.0;
    if (type == 0u)
    {
        L = normalize(-direction.xyz);
    }
    else
    {
        vec4 posAndRange = ge_ptLights[key].PosAndRange;
        vec3 delta = posAndRange.xyz - hitPos;
        radius = posAndRange.w;
        dist = length(delta);
        if (dist < 1e-4 || dist > radius)
            return 0.0;
        L = delta / dist;
        maxDist = dist - 0.004;
    }

    float nDotL = dot(surf.N, L);
    if (nDotL <= 0.0)
        return 0.0;

    vec4 colorAndFalloff = ge_ptLights[key].ColorAndFalloff;
    vec4 spotAndShadow = ge_ptLights[key].SpotAndShadow;
    float atten = 1.0;
    if (type != 0u)
    {
        atten = LocalLightAttenuation(dist, radius, spotAndShadow.z, colorAndFalloff.w);
        if (type == 2u)
        {
            float cosAngle = dot(normalize(direction.xyz), -L);
            atten *= smoothstep(spotAndShadow.y, max(spotAndShadow.x, spotAndShadow.y + 1e-4), cosAngle);
        }
        if (atten <= 1e-5)
            return 0.0;
    }

    float nDotH, vDotH;
    vec3 brdfDiff, brdfSpec;
    EvaluateBrdfSplit(surf, V, L, brdfDiff, brdfSpec, nDotH, vDotH);
    outDiff = brdfDiff * colorAndFalloff.rgb * nDotL * atten;
    outSpec = brdfSpec * colorAndFalloff.rgb * nDotL * atten;
    outDir = L;
    outMaxDist = (spotAndShadow.w > 0.5) ? maxDist : 0.0;
    return Luminance(outDiff + outSpec);
}

struct GE_HitSurface
{
    vec3 HitPos;
    vec3 PrevHitPos;
    vec3 GeomN;
    vec3 V;
    float HitT;
    bool FrontFace;
    bool IsOcean;
    GE_SurfacePbr Surf;
    vec3 Emissive;
    float EmissivePeak;
    float AoFactor;
    float Ior;
    vec3 TransColor;
    float TransWeight;
    vec3 AttenColor;
    float AttenDist;
    float AbsorptionLimit;
    float IridescenceF0Coat;
    vec3 Fv;
    vec3 FcV;
    float CoatProb;
    float SpecProb;
    float DiffProb;
    bool HasSss;
    vec3 SssColor;
    float SssThickness;
};

// The host reserves this mode for one unfiltered sample with direct light
// sampling. No reservoir, material guide or temporal lobe uses the split.
bool PtStandaloneEmitterPair()
{
    return (uFlags.z & 32768u) != 0u;
}

// For long standalone opaque paths, spend the last direct-light connection earlier,
// before roulette thins the paths. The final ray still sees emission and sky.
// Short paths retain direct lighting at their last receiver.
bool PtRedistributeLightSamples()
{
    return PtStandaloneEmitterPair() && uTraceCfg.x >= 5u;
}

// Two glass interfaces can consume the first two hits. Keep the next two
// segments and let the last opaque receiver connect to the lights.
bool PtUseRoulette(uint bounce, bool primaryGlass)
{
    if (bounce >= 1u && !primaryGlass && uTraceCfg.y == 1u && (uFlags.z & 1u) != 0u && uFlags.y != 0u)
        return true;
    return bounce >= 2u && !(bounce <= 3u && primaryGlass && PtRedistributeLightSamples());
}

// On bounce 1 keep high-throughput stationary paths alive and raise the
// survival floor so early accumulation avoids large throughput spikes.
float PtRouletteSurvival(uint bounce, vec3 throughput)
{
    float maxT = max(throughput.r, max(throughput.g, throughput.b));
    if (bounce == 1u)
    {
        if (uFlags.w == 0u && maxT >= 0.35)
            return 1.0;
        return clamp(maxT, uFlags.w == 0u ? 0.20 : 0.15, 0.95);
    }
    return clamp(maxT, 0.05, 0.95);
}

bool PtConnectLight(bool isFinalBounce, bool primaryGlass)
{
    return !isFinalBounce || primaryGlass || !PtRedistributeLightSamples();
}

// Both sides of the balance heuristic need the draw count at the
// vertex that sampled the light, including when a later ray hits it.
bool PtPairEmitterAt(uint bounce, bool sampleTookPrimarySpec)
{
    uint pairLimit = PtRedistributeLightSamples() ? (sampleTookPrimarySpec ? 4u : 2u) : 1u;
    // With direct sampling and denoising, pair the primary emitter draws
    // on camera motion. Newly visible pixels have no history to average.
    return (PtStandaloneEmitterPair() && bounce <= pairLimit) ||
           (bounce == 0u && uFlags.w == 1u && uFlags.y != 0u && uTraceCfg.y == 1u && (uFlags.z & 2049u) == 2049u);
}

float PtLightMisWeight(uint bounce, float lightPdf, float bsdfPdf)
{
    // At the last standalone connection no continuation can hit this light.
    if (PtRedistributeLightSamples() && bounce + 1u >= uTraceCfg.x)
        return 1.0;
    return lightPdf / max(1e-6, lightPdf + bsdfPdf);
}

// On a rough dielectric, the broad reflection overlaps the diffuse lobe.
// Sample one cosine ray for both. Set the probabilities before direct lighting
// so the light and continuation samples agree on the competing PDF.
void PtPreparePrimarySampling(inout GE_HitSurface hs)
{
    if (PtStandaloneEmitterPair() && hs.Surf.Roughness >= 0.75 && hs.Surf.Metalness == 0.0 && hs.TransWeight == 0.0 &&
        hs.CoatProb == 0.0 && hs.Surf.AnisotropyAlpha.x <= 0.0 && !hs.HasSss)
    {
        hs.SpecProb = 0.0;
        hs.DiffProb = 1.0;
    }
}

// These slots multiply material parameters by one when unassigned.
// A pending emissive map can be black, so only skip the white descriptor.
uint PtNonWhiteMap(uint index)
{
    return index == uDefaultWhite ? 0u : index;
}

GE_HitSurface UnpackHitSurfaceFromAttributes(float hitT, uint instIdx, uint primIdx, vec2 bary,
                                             vec3 ro, vec3 rd, bool primaryHit, bool diffuseBounce, float mipBias)
{
    GE_HitSurface hs;
    hs.IsOcean = false;
    hs.HitT = hitT;
    float sampleLod = 0.0;
    if (!primaryHit)
    {
        if (diffuseBounce)
            sampleLod = clamp(mipBias + log2(max(1.0, hs.HitT)), mipBias, 6.0);
        else if (mipBias > 0.0)
            sampleLod = clamp(log2(max(1.0, hs.HitT * mipBias)), 0.0, 5.0);
    }

    GE_MeshGeometryDesc mesh = FetchMeshDesc(instIdx, ge_ptInstances[instIdx].meshIndex);
    mat3 normalMat = PtInstanceNormalMatrix(instIdx);

    uint i0 = FetchIndex(mesh, primIdx * 3u + 0u);
    uint i1 = FetchIndex(mesh, primIdx * 3u + 1u);
    uint i2 = FetchIndex(mesh, primIdx * 3u + 2u);
    uint v0 = mesh.FirstVertex + i0;
    uint v1 = mesh.FirstVertex + i1;
    uint v2 = mesh.FirstVertex + i2;

    vec3 p0 = FetchPosition(mesh, v0);
    vec3 p1 = FetchPosition(mesh, v1);
    vec3 p2 = FetchPosition(mesh, v2);
    vec3 crossLocal = cross(p1 - p0, p2 - p0);
    vec3 geomNUnflipped = length(crossLocal) > 1e-12 ? normalize(normalMat * crossLocal) : vec3(0.0, 1.0, 0.0);
    hs.FrontFace = dot(geomNUnflipped, -rd) >= 0.0;
    hs.GeomN = hs.FrontFace ? geomNUnflipped : -geomNUnflipped;

    float b0 = 1.0 - bary.x - bary.y;
    vec3 N = hs.GeomN;
    if (mesh.NormalOffsetBytes != kNoAttrOffset &&
        mesh.NormalOffsetBytes >= 12u &&
        mesh.NormalOffsetBytes + 12u <= mesh.VertexStrideBytes)
    {
        vec3 n0 = FetchNormal(mesh, v0);
        vec3 n1 = FetchNormal(mesh, v1);
        vec3 n2 = FetchNormal(mesh, v2);
        vec3 nLocal = n0 * b0 + n1 * bary.x + n2 * bary.y;
        if (length(nLocal) > 1e-6)
        {
            N = normalize(normalMat * nLocal);
            if (dot(N, hs.GeomN) < 0.0)
                N = -N;
        }
    }

    uint materialIndex = ge_ptInstances[instIdx].materialIndex;
    uint row = GE_MATERIAL_ROW_INDEX(ge_ptMaterials, materialIndex);
    uint matFlags = (materialIndex < uExtraCounts.z) ? ge_ptMaterialFlags[materialIndex] : 0u;
    matFlags &= kPtMaterialMask;

    bool gltfPhysical = (matFlags & kMatFlagGltfPhysical) != 0u;
    // Constant materials need neither UV interpolation nor texture lookups.
    // glTF can still need the tangent frame with no base textures bound.
    // The built-in RGBA8 flat normal decodes 128 as a small positive tilt.
    // Preserve the interpolated normal on unassigned slots, even with other maps.
    uint flatNormal = uExtraCounts.y - 1u;
    uint normalMap = diffuseBounce ? 0u : ge_ptMaterials[row].TextureIndices[1];
    uint coatMap = diffuseBounce ? 0u : ge_ptMaterials[row].TextureIndices[5];
    bool sampleNormal = !diffuseBounce && normalMap != 0u && normalMap != flatNormal;
    uint maps = PtNonWhiteMap(ge_ptMaterials[row].TextureIndices[0]) | (sampleNormal ? normalMap : 0u) |
                PtNonWhiteMap(ge_ptMaterials[row].TextureIndices[2]) | PtNonWhiteMap(ge_ptMaterials[row].TextureIndices[3]) |
                (diffuseBounce ? 0u : PtNonWhiteMap(ge_ptMaterials[row].TextureIndices[4])) |
                (coatMap != flatNormal ? coatMap : 0u);
    bool needsUV = gltfPhysical || ge_ptMaterials[row].VirtualMaterialBundleId != 0u ||
                   (uExtraCounts.y != 0u && maps != 0u);
    bool hasUV = needsUV && (mesh.UV0OffsetBytes != kNoAttrOffset) && (mesh.UV0OffsetBytes + 8u <= mesh.VertexStrideBytes);
    vec2 uv0 = vec2(0.0);
    vec2 vertUv0 = vec2(0.0);
    vec2 vertUv1 = vec2(0.0);
    vec2 vertUv2 = vec2(0.0);
    if (hasUV)
    {
        vertUv0 = FetchUV0(mesh, v0);
        vertUv1 = FetchUV0(mesh, v1);
        vertUv2 = FetchUV0(mesh, v2);
        uv0 = vertUv0 * b0 + vertUv1 * bary.x + vertUv2 * bary.y;
    }

    hs.HitPos = ro + rd * hs.HitT;
    if (primaryHit)
    {
        vec3 pLocal = p0 * b0 + p1 * bary.x + p2 * bary.y;
        uint skinnedRow = (instIdx < uExtraCounts.x) ? ge_ptSkinnedRowMap[instIdx] : 0xFFFFFFFFu;
        vec3 pPrevLocal = pLocal;
        if (skinnedRow != 0xFFFFFFFFu)
        {
            uint64_t prevVertAddr = ge_ptPrevSkinnedVertexAddr[skinnedRow];
            if (prevVertAddr != 0ul)
            {
                GE_MeshGeometryDesc prevMesh = mesh;
                prevMesh.VertexAddress = prevVertAddr;
                vec3 pp0 = FetchPosition(prevMesh, v0);
                vec3 pp1 = FetchPosition(prevMesh, v1);
                vec3 pp2 = FetchPosition(prevMesh, v2);
                pPrevLocal = pp0 * b0 + pp1 * bary.x + pp2 * bary.y;
            }
        }
        mat4 prevTransform = ge_ptInstances[instIdx].prevTransform;
        bool hasPrevXform = (ge_ptInstances[instIdx].sectorPacked0 == 0u && ge_ptInstances[instIdx].sectorPacked1 == 0u &&
                             dot(prevTransform[0].xyz, prevTransform[0].xyz) > 1e-8);
        if (skinnedRow != 0xFFFFFFFFu)
        {
            hs.PrevHitPos = hasPrevXform ? (prevTransform * vec4(pPrevLocal, 1.0)).xyz
                                         : (ge_ptInstances[instIdx].transform * vec4(pPrevLocal, 1.0)).xyz;
        }
        else
        {
            hs.PrevHitPos = hasPrevXform ? (prevTransform * vec4(pLocal, 1.0)).xyz
                                         : hs.HitPos;
        }
    }
    else
    {
        hs.PrevHitPos = hs.HitPos;
    }
    hs.V = -rd;

    bool gltfAnisotropy = !diffuseBounce && gltfPhysical && (matFlags & kMatFlagAnisotropy) != 0u;
    uint gltfSlots0 = gltfPhysical ? uint(ge_ptMaterials[row].uUser0.x) : 0u;
    uint gltfSlots1 = gltfPhysical ? uint(ge_ptMaterials[row].uUser0.y) : 0u;
    bool hasUV1 = false;
    vec2 uv1 = vec2(0.0);
    vec2 edgeUV1A = vec2(0.0);
    vec2 edgeUV1B = vec2(0.0);
    if ((matFlags & kMatFlagGltfUV1) != 0u && uExtraCounts.y != 0u)
    {
        uint64_t uv1Address = mesh.UV1Address;
        if (uv1Address != 0ul)
        {
            GE_PTFloats stream = GE_PTFloats(uv1Address);
            vec2 firstUV = FetchUV1(stream, i0);
            edgeUV1A = FetchUV1(stream, i1) - firstUV;
            edgeUV1B = FetchUV1(stream, i2) - firstUV;
            uv1 = firstUV + edgeUV1A * bary.x + edgeUV1B * bary.y;
            hasUV1 = true;
        }
    }
    bool sampleCoatNormal = !diffuseBounce && coatMap != flatNormal && (matFlags & kMatFlagCoatNormal) != 0u &&
        (gltfPhysical ? PtHasGltfMap(row, 5u, hasUV, hasUV1) : coatMap != 0u);
    vec3 baseN = N;
    vec3 tangentT = vec3(0.0);
    vec3 tangentB = vec3(0.0);
    bool hasTangentFrame = false;
    bool virtualMaterial = ge_ptMaterials[row].VirtualMaterialBundleId != 0u;
    if (!diffuseBounce && hasUV && (gltfAnisotropy || (uExtraCounts.y != 0u && (sampleNormal || sampleCoatNormal || virtualMaterial))))
    {
        uint stSlot = sampleNormal || !sampleCoatNormal ? 1u : 5u;
        // The glTF surface rotates/scales the sampling coordinates while its tangent
        // basis remains the mesh basis. Reconstruct that basis from the original UVs.
        vec2 uvSt0 = gltfPhysical ? vertUv0 : GE_TransformUV(vertUv0, ge_ptMaterials[row].TextureST[stSlot], ge_ptMaterials[row].TextureST2[stSlot]);
        vec2 uvSt1 = gltfPhysical ? vertUv1 : GE_TransformUV(vertUv1, ge_ptMaterials[row].TextureST[stSlot], ge_ptMaterials[row].TextureST2[stSlot]);
        vec2 uvSt2 = gltfPhysical ? vertUv2 : GE_TransformUV(vertUv2, ge_ptMaterials[row].TextureST[stSlot], ge_ptMaterials[row].TextureST2[stSlot]);
        vec2 dUV1 = uvSt1 - uvSt0;
        vec2 dUV2 = uvSt2 - uvSt0;
        float det = dUV1.x * dUV2.y - dUV1.y * dUV2.x;
        if (abs(det) > 1e-8)
        {
            vec3 e1W = mat3(ge_ptInstances[instIdx].transform) * (p1 - p0);
            vec3 e2W = mat3(ge_ptInstances[instIdx].transform) * (p2 - p0);
            float invDet = 1.0 / det;
            vec3 T = (e1W * dUV2.y - e2W * dUV1.y) * invDet;
            vec3 B = (e2W * dUV1.x - e1W * dUV2.x) * invDet;
            T -= baseN * dot(baseN, T);
            if (length(T) > 1e-6)
            {
                tangentT = normalize(T);
                float handedness = dot(cross(baseN, tangentT), B) < 0.0 ? -1.0 : 1.0;
                tangentB = cross(baseN, tangentT) * (gltfPhysical ? -handedness : handedness);
                hasTangentFrame = true;
            }
        }
    }

    if (hasTangentFrame && sampleNormal)
    {
        vec3 tsN = GE_DecodeTangentNormal(SampleMatSlot(row, 1u, uv0, vec4(0.5, 0.5, 1.0, 1.0)));
        vec3 mappedN = normalize(tangentT * tsN.x + tangentB * tsN.y + baseN * tsN.z);
        if (dot(mappedN, hs.GeomN) > 0.0)
            N = mappedN;
    }

    vec3 coatN = N;
    if (sampleCoatNormal)
    {
        bool coatUsesUV1 = gltfPhysical && ge_ptMaterials[row].TextureST[5].w == 1.0;
        bool hasCoatFrame = hasTangentFrame;
        vec3 coatT = tangentT;
        vec3 coatB = tangentB;
        if (coatUsesUV1)
        {
            // Match the raster UV1 gradient and preserve the mesh tangent sign.
            vec3 e1W = mat3(ge_ptInstances[instIdx].transform) * (p1 - p0);
            vec3 e2W = mat3(ge_ptInstances[instIdx].transform) * (p2 - p0);
            float determinant = dot(baseN, cross(e1W, e2W));
            vec3 uv1T = (cross(e2W, baseN) * edgeUV1A.x + cross(baseN, e1W) * edgeUV1B.x) *
                        (determinant < 0.0 ? -1.0 : 1.0);
            uv1T -= baseN * dot(baseN, uv1T);
            if (dot(uv1T, uv1T) > 1e-20)
            {
                float handedness = dot(cross(baseN, tangentT), tangentB) < 0.0 ? -1.0 : 1.0;
                coatT = normalize(uv1T);
                coatB = cross(baseN, coatT) * handedness;
                hasCoatFrame = true;
            }
        }
        if (hasCoatFrame)
        {
            vec3 ctsN = GE_DecodeTangentNormal(SampleMatSlot(row, 5u, coatUsesUV1 ? uv1 : uv0,
                                                           vec4(0.5, 0.5, 1.0, 1.0)));
            if (gltfPhysical)
                ctsN.xy *= ge_ptMaterials[row].uUser0.w;
            vec3 mappedCN = normalize(coatT * ctsN.x + coatB * ctsN.y + baseN * ctsN.z);
            if (dot(mappedCN, hs.GeomN) > 0.0)
                coatN = mappedCN;
        }
    }

    vec4 albedoSample = hasUV ? SampleMatSlotLod(row, 0u, uv0, vec4(1.0), sampleLod) : vec4(1.0);
    vec4 mrSample = hasUV ? SampleMatSlotLod(row, 2u, uv0, vec4(1.0), sampleLod) : vec4(1.0);
    vec4 emSample = hasUV ? SampleMatSlotLod(row, 3u, uv0, vec4(1.0), sampleLod) : vec4(1.0);
    hs.AoFactor = (hasUV && !diffuseBounce) ? clamp(SampleMatSlot(row, 4u, uv0, vec4(1.0)).r, 0.0, 1.0) : 1.0;
    if (hasUV)
    {
        GE_PTApplyVirtualMaterial(row, uv0, hasTangentFrame, tangentT, tangentB, baseN,
                                  hs.GeomN, N, albedoSample, mrSample, hs.AoFactor);
    }

    vec3 albedo = clamp(ge_ptMaterials[row].uParams[0].rgb * albedoSample.rgb, vec3(0.0), vec3(1.0));
    vec4 metalRoughParams = ge_ptMaterials[row].uParams[1];
    float metalness = clamp(metalRoughParams.x * mrSample.b, 0.0, 1.0);
    float roughness = clamp(metalRoughParams.y * mrSample.g, 0.04, 1.0);
    vec4 emissionParams = ge_ptMaterials[row].uParams[19];
    hs.Emissive = emissionParams.rgb * emSample.rgb * (emissionParams.w * (1.0 / GE_EMISSION_PAPERWHITE_NITS));
    hs.EmissivePeak = max(hs.Emissive.r, max(hs.Emissive.g, hs.Emissive.b));

    vec4 iorsParams = ge_ptMaterials[row].uParams[15];
    float ior = clamp(iorsParams.x > 1.01 ? iorsParams.x : 1.5, 1.01, 2.5);
    hs.Ior = ior;
    float f0Dielectric = ((ior - 1.0) / (ior + 1.0));
    f0Dielectric *= f0Dielectric;
    vec4 specularParams = ge_ptMaterials[row].uParams[14];
    bool hasOpenPbrSpec = (dot(specularParams.rgb, vec3(1.0)) > 1e-4) || (specularParams.w > 1e-4);
    vec3 specTint = hasOpenPbrSpec ? clamp(specularParams.rgb, vec3(0.0), vec3(1.0)) : vec3(1.0);
    float specWeight = hasOpenPbrSpec ? clamp(specularParams.w, 0.0, 1.0) : 1.0;
    vec3 F0 = mix(clamp(specTint * f0Dielectric * specWeight, vec3(0.0), vec3(1.0)), albedo, metalness);

    vec4 transmissionParams = ge_ptMaterials[row].uParams[16];
    hs.TransColor = clamp(transmissionParams.rgb, vec3(0.0), vec3(1.0));
    bool allowTransmission = (matFlags & kMatFlagTransmission) != 0u;
    hs.TransWeight = allowTransmission ? (clamp(transmissionParams.w, 0.0, 1.0) * (1.0 - metalness)) : 0.0;
    vec4 attenuationParams = ge_ptMaterials[row].uParams[22];
    hs.AttenColor = clamp(attenuationParams.rgb, vec3(0.001), vec3(1.0));
    hs.AttenDist = attenuationParams.w;

    vec4 coatParams = ge_ptMaterials[row].uParams[10];
    float clearCoat = ((matFlags & kMatFlagClearCoat) != 0u) ? clamp(coatParams.x, 0.0, 1.0) : 0.0;
    float coatRough = clamp(coatParams.y, 0.04, 1.0);
    float coatDarkening = clamp(coatParams.z, 0.0, 1.0);
    float coatIor = clamp(iorsParams.y > 1.01 ? iorsParams.y : 1.5, 1.01, 2.5);
    float f0Coat = ((coatIor - 1.0) / (coatIor + 1.0));
    f0Coat *= f0Coat;
    vec4 coatTintParams = ge_ptMaterials[row].uParams[20];
    vec3 coatColor = (dot(coatTintParams.rgb, vec3(1.0)) > 1e-4)
        ? clamp(coatTintParams.rgb, vec3(0.0), vec3(1.0))
        : vec3(1.0);

    vec4 sheenParams = ge_ptMaterials[row].uParams[11];
    float sheenWeight = ((matFlags & kMatFlagSheen) != 0u && max(sheenParams.r, max(sheenParams.g, sheenParams.b)) > 1e-4) ? 1.0 : 0.0;
    vec3 sheenColor = clamp(sheenParams.rgb, vec3(0.0), vec3(1.0));
    float sheenRough = clamp(sheenParams.w > 0.01 ? sheenParams.w : 0.5, 0.05, 1.0);

    vec4 fuzzParams = ge_ptMaterials[row].uParams[21];
    float fuzzWeight = ((matFlags & kMatFlagFuzz) != 0u && max(fuzzParams.r, max(fuzzParams.g, fuzzParams.b)) > 1e-4) ? 1.0 : 0.0;
    vec3 fuzzColor = clamp(fuzzParams.rgb, vec3(0.0), vec3(1.0));
    float fuzzRough = clamp(fuzzParams.w > 0.01 ? fuzzParams.w : 0.5, 0.05, 1.0);

    vec4 iridescenceParams = ge_ptMaterials[row].uParams[18];
    float iridWeight = ((matFlags & kMatFlagIridescence) != 0u) ? clamp(iridescenceParams.z, 0.0, 1.0) : 0.0;
    float iridThickness = max(iridescenceParams.x, 0.0);
    float iridIor = clamp(iridescenceParams.y > 1.0 ? iridescenceParams.y : 1.3, 1.01, 2.5);

    hs.AbsorptionLimit = 3.402823e38;
    hs.Surf.AnisotropyT = vec3(0.0);
    hs.Surf.AnisotropyB = vec3(0.0);
    hs.Surf.AnisotropyAlpha = vec2(0.0);
    if (gltfPhysical)
    {
        if ((matFlags & kMatFlagSheen) != 0u)
        {
            sheenColor *= PtSampleGltfMap(row, GE_GltfMapSlot(gltfSlots0, 0u), uv0, uv1, hasUV, hasUV1).rgb;
            sheenWeight = max(sheenColor.r, max(sheenColor.g, sheenColor.b)) > 1e-4 ? 1.0 : 0.0;
            sheenRough = clamp(ge_ptMaterials[row].uParams[11].w *
                PtSampleGltfMap(row, GE_GltfMapSlot(gltfSlots0, 1u), uv0, uv1, hasUV, hasUV1).a, 0.05, 1.0);
        }
        if ((matFlags & kMatFlagClearCoat) != 0u)
        {
            clearCoat *= PtSampleGltfMap(row, GE_GltfMapSlot(gltfSlots0, 2u), uv0, uv1, hasUV, hasUV1).r;
            coatRough = clamp(ge_ptMaterials[row].uParams[10].y *
                PtSampleGltfMap(row, GE_GltfMapSlot(gltfSlots0, 3u), uv0, uv1, hasUV, hasUV1).g, 0.04, 1.0);
        }
        if (gltfAnisotropy && hasTangentFrame)
        {
            uint slot = GE_GltfMapSlot(gltfSlots0, 4u);
            float strength = ge_ptMaterials[row].uParams[12].x;
            float rotation = ge_ptMaterials[row].uParams[12].y;
            if (PtHasGltfMap(row, slot, hasUV, hasUV1))
            {
                vec3 aniso = PtSampleGltfMap(row, slot, uv0, uv1, hasUV, hasUV1).rgb;
                vec2 direction = aniso.rg * 2.0 - 1.0;
                strength *= aniso.b;
                if (dot(direction, direction) > 1e-8)
                    rotation += atan(direction.y, direction.x);
            }
            vec3 tangent = tangentT - N * dot(N, tangentT);
            if (strength > 1e-4 && dot(tangent, tangent) > 1e-8)
            {
                tangent = normalize(tangent);
                vec3 bitangent = cross(N, tangent) * (dot(cross(baseN, tangentT), tangentB) < 0.0 ? -1.0 : 1.0);
                float c = cos(rotation);
                float s = sin(rotation);
                hs.Surf.AnisotropyT = c * tangent + s * bitangent;
                hs.Surf.AnisotropyB = -s * tangent + c * bitangent;
                hs.Surf.AnisotropyAlpha = max(vec2(0.0025), roughness * roughness * vec2(1.0 + strength, 1.0 - strength));
            }
        }
        if ((matFlags & kMatFlagIridescence) != 0u)
        {
            iridWeight *= PtSampleGltfMap(row, GE_GltfMapSlot(gltfSlots1, 0u), uv0, uv1, hasUV, hasUV1).r;
            iridThickness = mix(ge_ptMaterials[row].uUser0.z, iridThickness,
                PtSampleGltfMap(row, GE_GltfMapSlot(gltfSlots1, 1u), uv0, uv1, hasUV, hasUV1).g);
        }
        if (allowTransmission)
            hs.TransWeight *= PtSampleGltfMap(row, GE_GltfMapSlot(gltfSlots1, 2u), uv0, uv1, hasUV, hasUV1).r;
        if ((matFlags & kMatFlagTransmissionThick) != 0u)
            hs.AbsorptionLimit = max(0.0, ge_ptMaterials[row].uParams[17].x *
                PtSampleGltfMap(row, GE_GltfMapSlot(gltfSlots1, 3u), uv0, uv1, hasUV, hasUV1).g);
    }

    hs.Surf.N = N;
    hs.Surf.CoatN = coatN;
    hs.Surf.Albedo = albedo;
    hs.Surf.Metalness = metalness;
    hs.Surf.Roughness = roughness;
    hs.Surf.F0 = F0;
    hs.Surf.ClearCoat = clearCoat;
    hs.Surf.CoatRough = coatRough;
    hs.Surf.CoatDarkening = coatDarkening;
    hs.Surf.CoatF0 = vec3(f0Coat);
    hs.Surf.CoatColor = coatColor;
    hs.Surf.SheenWeight = sheenWeight;
    hs.Surf.SheenColor = sheenColor;
    hs.Surf.SheenRough = sheenRough;
    hs.Surf.FuzzWeight = fuzzWeight;
    hs.Surf.FuzzColor = fuzzColor;
    hs.Surf.FuzzRough = fuzzRough;
    hs.Surf.IridescenceWeight = iridWeight;
    hs.Surf.IridescenceThickness = iridThickness;
    hs.Surf.IridescenceIor = iridIor;

    float nDotV = max(1e-4, dot(N, hs.V));
    hs.Fv = FresnelSchlick(nDotV, F0);
    if (iridWeight > 1e-4)
        hs.Fv = mix(hs.Fv, EvalThinFilmIridescence(nDotV, iridThickness, iridIor, hs.Fv), iridWeight);
    float cnDotV = max(1e-4, dot(coatN, hs.V));
    hs.FcV = FresnelSchlick(cnDotV, vec3(f0Coat)) * clearCoat;
    hs.CoatProb = (clearCoat > 1e-4) ? clamp(max(hs.FcV.r, max(hs.FcV.g, hs.FcV.b)), 0.05, 0.65) : 0.0;
    // Reserve more paths for a sharp coat. The mixture PDFs and throughput use this same probability.
    if (PtSegmentLighting() && clearCoat > 0.25 && coatRough < 0.05)
        hs.CoatProb = max(hs.CoatProb, 0.25 * clearCoat);
    float baseSpecProb = clamp(mix(0.15, 0.9, max(hs.Fv.r, max(hs.Fv.g, hs.Fv.b))), 0.1, 0.95);
    // On rough dielectrics the fixed reflection allowance oversamples a
    // weak lobe. Follow the strongest Fresnel channel, keeping a floor for
    // highlights and a diffuse share at grazing angles. The same probabilities
    // feed both the light MIS weights and the continuation throughput.
    if (PtRedistributeLightSamples() && roughness >= 0.75 && metalness == 0.0 && hs.TransWeight == 0.0)
        baseSpecProb = clamp(max(hs.Fv.r, max(hs.Fv.g, hs.Fv.b)), 0.06, 0.95);
    // Pure conductors have no diffuse lobe. Sampling it drops the reflected
    // hit, corrupting both its radiance and the reconstruction guides.
    if (metalness >= 1.0 && hs.Surf.SheenWeight <= 0.0 && hs.Surf.FuzzWeight <= 0.0)
        baseSpecProb = 1.0;
    hs.SpecProb = (1.0 - hs.CoatProb) * baseSpecProb;
    hs.DiffProb = 1.0 - hs.CoatProb - hs.SpecProb;

    vec4 subsurfaceParams = ge_ptMaterials[row].uParams[13];
    hs.SssColor = clamp(subsurfaceParams.rgb, vec3(0.0), vec3(1.0));
    hs.SssThickness = clamp(subsurfaceParams.w, 0.0, 10.0);
    hs.HasSss = ((matFlags & kMatFlagSubsurface) != 0u) && (hs.SssThickness > 1e-4) && ((1.0 - metalness) > 0.05);
    return hs;
}

#ifndef GE_PT_RT_PIPELINE
GE_HitSurface UnpackHitSurfaceOpts(rayQueryEXT rq, vec3 ro, vec3 rd, bool primaryHit, bool diffuseBounce, float mipBias)
{
    return UnpackHitSurfaceFromAttributes(
        rayQueryGetIntersectionTEXT(rq, true),
        uint(rayQueryGetIntersectionInstanceCustomIndexEXT(rq, true)),
        uint(rayQueryGetIntersectionPrimitiveIndexEXT(rq, true)),
        rayQueryGetIntersectionBarycentricsEXT(rq, true),
        ro, rd, primaryHit, diffuseBounce, mipBias);
}

GE_HitSurface UnpackHitSurface(rayQueryEXT rq, vec3 ro, vec3 rd)
{
    return UnpackHitSurfaceOpts(rq, ro, rd, true, false, 0.0);
}
#endif

// A polished interface already counts the emitter or sky on its delta
// reflection. Analytic lights still need their own explicit connection.
bool PtPrimarySpecNee(GE_HitSurface hs)
{
    return hs.TransWeight <= 0.01 || hs.Surf.Roughness > 0.045 ||
           (hs.CoatProb > 0.0 && hs.Surf.CoatRough > 0.045);
}

void EvalEnvNeeMis(GE_HitSurface hs, vec3 throughput, uint bounce, bool sampleTookPrimarySpec,
                   inout uint seed, inout vec3 sampleDiff, inout vec3 sampleSpec)
{
    vec3 envDir;
    float pdfEnv;
    if (!SampleEnvMap(seed, envDir, pdfEnv))
        return;
    float nDotL = dot(hs.Surf.N, envDir);
    if (nDotL <= 0.0)
        return;
    if (TraceShadowRay(hs.HitPos + hs.GeomN * 0.003, envDir, 10000.0))
        return;
    vec3 envRad = max(vec3(0.0), textureLod(uSkyIrradiance, envDir, 0.0).rgb) * max(0.05, uScalarParams.x);
    float nDotH, vDotH;
    vec3 brdfDiff, brdfSpec;
    EvaluateBrdfSplit(hs.Surf, hs.V, envDir, brdfDiff, brdfSpec, nDotH, vDotH);
    vec3 H = normalize(hs.V + envDir);
    float pdfSpec = PtBaseReflectionPdf(hs.Surf, H, nDotH, vDotH);
    float cnDotH = max(0.0, dot(hs.Surf.CoatN, H));
    float pdfCoat = DistributionGgx(cnDotH, hs.Surf.CoatRough) * cnDotH / max(1e-4, 4.0 * vDotH);
    float pdfDiff = nDotL / kPi;
    float pdfBsdf = hs.CoatProb * pdfCoat + hs.SpecProb * pdfSpec + hs.DiffProb * pdfDiff;
    float wMis = PtLightMisWeight(bounce, pdfEnv, pdfBsdf);
    float invPdfW = wMis / max(1e-6, pdfEnv);
    vec3 eDiff = throughput * brdfDiff * envRad * nDotL * invPdfW;
    vec3 eSpec = throughput * brdfSpec * envRad * nDotL * invPdfW;
    if (bounce == 0u)
    {
        sampleDiff += eDiff;
        if (PtPrimarySpecNee(hs))
            sampleSpec += eSpec;
    }
    else if (sampleTookPrimarySpec)
    {
        sampleSpec += eDiff + eSpec;
    }
    else
    {
        sampleDiff += eDiff + eSpec;
    }
}

bool PtCombineBounceEnv(uint bounce)
{
    return bounce >= 1u && uNonAmbientCount > 1u && uTraceCfg.y == 1u &&
           (uFlags.z & 3u) == 3u && uFlags.y != 0u && uTraceCfg.w == 0u &&
           !PtStandaloneEmitterPair();
}

// Evaluate one MIS-weighted environment NEE candidate without tracing visibility
// so RIS can share a single shadow ray between analytic lights and the environment.
bool PtSampleEnvCandidate(GE_HitSurface hs, uint bounce, inout uint seed,
                          out vec3 outDir, out vec3 outDiff, out vec3 outSpec, out float outWeight)
{
    outDir = vec3(0.0);
    outDiff = vec3(0.0);
    outSpec = vec3(0.0);
    outWeight = 0.0;
    vec3 envDir;
    float pdfEnv;
    if (!SampleEnvMap(seed, envDir, pdfEnv))
        return false;
    float nDotL = dot(hs.Surf.N, envDir);
    if (nDotL <= 0.0)
        return false;
    vec3 envRad = max(vec3(0.0), textureLod(uSkyIrradiance, envDir, 0.0).rgb) * max(0.05, uScalarParams.x);
    float nDotH, vDotH;
    vec3 brdfDiff, brdfSpec;
    EvaluateBrdfSplit(hs.Surf, hs.V, envDir, brdfDiff, brdfSpec, nDotH, vDotH);
    vec3 H = normalize(hs.V + envDir);
    float pdfSpec = PtBaseReflectionPdf(hs.Surf, H, nDotH, vDotH);
    float cnDotH = max(0.0, dot(hs.Surf.CoatN, H));
    float pdfCoat = DistributionGgx(cnDotH, hs.Surf.CoatRough) * cnDotH / max(1e-4, 4.0 * vDotH);
    float pdfDiff = nDotL / kPi;
    float pdfBsdf = hs.CoatProb * pdfCoat + hs.SpecProb * pdfSpec + hs.DiffProb * pdfDiff;
    float wMis = PtLightMisWeight(bounce, pdfEnv, pdfBsdf);
    float invPdfW = wMis / max(1e-6, pdfEnv);
    vec3 eDiff = brdfDiff * envRad * nDotL * invPdfW;
    vec3 eSpec = (bounce == 0u && !PtPrimarySpecNee(hs)) ? vec3(0.0) : (brdfSpec * envRad * nDotL * invPdfW);
    float w = Luminance(eDiff + eSpec);
    if (w <= 0.0)
        return false;
    outDir = envDir;
    outDiff = eDiff / w;
    outSpec = eSpec / w;
    outWeight = w;
    return true;
}

void PtAccumulateLocal(GE_HitSurface hs, vec3 throughput, uint bounce, bool sampleTookPrimarySpec,
                       uint li, vec2 lUv, inout vec3 sampleDiff, inout vec3 sampleSpec)
{
    vec3 lDir, lDiff, lSpec;
    float lDist;
    float targetPdf = EvaluateLightSample(li, lUv, hs.HitPos, hs.Surf, hs.V, lDir, lDist, lDiff, lSpec);
    if (targetPdf <= 0.0)
        return;
    if (lDist > 0.004 && TraceShadowRay(hs.HitPos + hs.GeomN * 0.003, lDir, lDist))
        return;
    if (bounce == 0u)
    {
        sampleDiff += throughput * lDiff;
        sampleSpec += throughput * lSpec;
    }
    else if (sampleTookPrimarySpec)
    {
        sampleSpec += throughput * (lDiff + lSpec);
    }
    else
    {
        sampleDiff += throughput * (lDiff + lSpec);
    }
}

bool PtFacesReceiver(uint index, vec3 receiver)
{
    GE_PTEmissiveTri tri = ge_ptEmissiveTris[index];
    vec3 normal = cross(tri.E1AndPad.xyz, tri.E2AndPad.xyz);
    return dot(normal, receiver - tri.V0AndArea.xyz) > 0.0;
}

void EvalExactNeeWithMode(GE_HitSurface hs, vec3 throughput, uint bounce, bool sampleTookPrimarySpec,
                          float prevRoughness, bool useBounceRis,
                          inout uint seed, inout vec3 sampleDiff, inout vec3 sampleSpec)
{
    // The standalone pair flag guarantees exactly one non-ambient light.
    // Preserve its two random draws even when the light ignores UV.
    if (PtStandaloneEmitterPair())
    {
        vec2 uv = vec2(Rand01(seed), Rand01(seed));
        PtAccumulateLocal(hs, throughput, bounce, sampleTookPrimarySpec, 0u, uv, sampleDiff, sampleSpec);
    }
    else if (useBounceRis && bounce >= 1u && uNonAmbientCount > 1u && uTraceCfg.y == 1u && (uFlags.z & 1u) != 0u)
    {
        // One-sample unbiased RIS for secondary bounces in real-time denoised 1-spp mode.
        float wSum = 0.0;
        vec3 winDir = vec3(0.0);
        float winDist = 0.0;
        vec3 winDiff = vec3(0.0);
        vec3 winSpec = vec3(0.0);
        for (uint li = 0u; li < uDims.w; ++li)
        {
            vec4 dirType = ge_ptLights[li].DirAndType;
            if (dirType.w == 3.0)
                continue;
            if (dirType.w == 0.0)
            {
                if (dot(hs.Surf.N, normalize(-dirType.xyz)) <= 0.0)
                    continue;
            }
            else if (dirType.w < 3.5)
            {
                vec4 posRange = ge_ptLights[li].PosAndRange;
                vec3 delta = posRange.xyz - hs.HitPos;
                float distSq = dot(delta, delta);
                if (distSq < 1e-8 || distSq > posRange.w * posRange.w || dot(hs.Surf.N, delta) <= 0.0)
                    continue;
            }
            vec2 lUv = (dirType.w >= 3.5) ? vec2(Rand01(seed), Rand01(seed)) : vec2(0.5);
            vec3 lDir, lDiff, lSpec;
            float lDist;
            float w = EvaluateLightSample(li, lUv, hs.HitPos, hs.Surf, hs.V, lDir, lDist, lDiff, lSpec);
            if (w <= 0.0)
                continue;
            wSum += w;
            if (Rand01(seed) * wSum < w)
            {
                winDir = lDir;
                winDist = lDist;
                winDiff = lDiff / w;
                winSpec = lSpec / w;
            }
        }
        if (PtCombineBounceEnv(bounce))
        {
            vec3 envDir, envDiff, envSpec;
            float envW;
            if (PtSampleEnvCandidate(hs, bounce, seed, envDir, envDiff, envSpec, envW))
            {
                wSum += envW;
                if (Rand01(seed) * wSum < envW)
                {
                    winDir = envDir;
                    winDist = 10000.0;
                    winDiff = envDiff;
                    winSpec = envSpec;
                }
            }
        }
        if (wSum > 0.0 && (winDist <= 0.004 || !TraceShadowRay(hs.HitPos + hs.GeomN * 0.003, winDir, winDist)))
        {
            vec3 contrib = throughput * (winDiff + winSpec) * wSum;
            if (sampleTookPrimarySpec)
                sampleSpec += contrib;
            else
                sampleDiff += contrib;
        }
    }
    else
    {
        // Different rays see different subsets of local lights. Compact each lane's
        // in-range lights in index order so a wave traces its first shadow rays together.
        // Directional, point and spot lights ignore UV. Advance the random stream
        // twice per non-ambient light, even when the candidate is rejected.
        bool compactLights = (uFlags.z & 1024u) != 0u;
        // A single mask keeps up to 64 lights in the same scan even when adjacent
        // rays hit different halves of the list. Larger lists use successive masks.
        uint64_t candidates = 0ul;
        uint base = 0u;
        uint next = 0u;
        while (next < uDims.w || candidates != 0u)
        {
            uint li;
            vec2 lUv = vec2(0.0);
            if (compactLights)
            {
                if (candidates == 0u)
                {
                    base = next;
                    uint end = min(base + 64u, uDims.w);
                    for (; next < end; ++next)
                    {
                        vec4 direction = ge_ptLights[next].DirAndType;
                        if (direction.w == 3.0)
                            continue;
                        seed = PcgHash(PcgHash(seed));
                        if (direction.w == 0.0)
                        {
                            if (dot(hs.Surf.N, normalize(-direction.xyz)) > 0.0)
                                candidates |= 1ul << (next - base);
                            continue;
                        }
                        vec4 light = ge_ptLights[next].PosAndRange;
                        vec3 delta = light.xyz - hs.HitPos;
                        float dist = length(delta);
                        if (dist >= 1e-4 && dist <= light.w && dot(hs.Surf.N, delta / dist) > 0.0)
                            candidates |= 1ul << (next - base);
                    }
                    if (candidates == 0u)
                        continue;
                }
                uint lo = uint(candidates);
                li = base + (lo != 0u ? uint(findLSB(lo)) : 32u + uint(findLSB(uint(candidates >> 32u))));
                candidates &= candidates - 1ul;
            }
            else
            {
                li = next++;
                if (ge_ptLights[li].DirAndType.w == 3.0)
                    continue;
                lUv = vec2(Rand01(seed), Rand01(seed));
            }
            PtAccumulateLocal(hs, throughput, bounce, sampleTookPrimarySpec, li, lUv, sampleDiff, sampleSpec);
        }
    }

#ifndef GE_PT_ANALYTIC_RIS
    if (uTraceCfg.w > 0u && uScalarParams.w > 1e-6)
    {
        // A half-period shift preserves the distribution of each draw. Average
        // both estimates without advancing the random stream for later bounces.
        bool balancedPair = PtPairEmitterAt(bounce, sampleTookPrimarySpec);
        bool motionPair = (bounce == 1u || bounce == 2u) && sampleTookPrimarySpec && prevRoughness < 0.06 &&
                          uTraceCfg.y == 1u && (uFlags.w & 1u) != 0u;
        bool foldBox = balancedPair && (uFlags.z & 65536u) != 0u;
        bool pair = (balancedPair || motionPair) && !foldBox;
        float pick = Rand01(seed);
        vec2 uv = vec2(Rand01(seed), Rand01(seed));
        for (uint i = 0u; i < (pair ? 2u : 1u); ++i)
        {
            uint triIdx = SelectEmissiveTriIndex(i == 0u ? pick : fract(pick + 0.5), uTraceCfg.w);
            vec2 tUv = i == 0u ? uv : fract(uv + 0.5);
            // Equal-area opposite triangles have the same selection probability.
            // Fold the hidden draw onto the visible face. Its doubled density
            // keeps the same MIS balance as two draws from the full box.
            float sampleWeight = (pair || foldBox) ? 0.5 : 1.0;
            if (foldBox && !PtFacesReceiver(triIdx, hs.HitPos))
            {
                uint opposite = triIdx ^ 2u;
                if (PtFacesReceiver(opposite, hs.HitPos))
                    triIdx = opposite;
                else
                    // Between the planes, keep the original two-sided draw.
                    sampleWeight = 1.0;
            }
            vec3 eDir, eDiff, eSpec;
            float eDist;
            float areaLum, pdfNee;
            if (PtEmitterSample(triIdx, tUv, hs.HitPos, hs.Surf, hs.V, eDir, eDist, eDiff, eSpec, areaLum, pdfNee) > 0.0)
            {
                if (eDist <= 0.004 || !TraceShadowRay(hs.HitPos + hs.GeomN * 0.003, eDir, eDist))
                {
                    float nDotL = max(1e-4, dot(hs.Surf.N, eDir));
                    // A cosine-only continuation still evaluates both BRDF lobes.
                    // Only the sampled direction distribution enters the MIS weight.
                    float pdfBsdf = hs.DiffProb * (nDotL / kPi);
                    if (hs.SpecProb > 0.0 || hs.CoatProb > 0.0)
                    {
                        vec3 H = normalize(hs.V + eDir);
                        float nDotH = max(0.0, dot(hs.Surf.N, H));
                        float vDotH = max(1e-4, dot(hs.V, H));
                        float pdfSpec = PtBaseReflectionPdf(hs.Surf, H, nDotH, vDotH);
                        float cnDotH = max(0.0, dot(hs.Surf.CoatN, H));
                        float pdfCoat = hs.CoatProb > 0.0
                            ? DistributionGgx(cnDotH, hs.Surf.CoatRough) * cnDotH / max(1e-4, 4.0 * vDotH)
                            : 0.0;
                        pdfBsdf += hs.CoatProb * pdfCoat + hs.SpecProb * pdfSpec;
                    }
                    pdfNee *= balancedPair ? 2.0 : 1.0;
                    float wMis = PtLightMisWeight(bounce, pdfNee, pdfBsdf);
                    float scale = sampleWeight * wMis * (uScalarParams.w / areaLum);
                    if (bounce == 0u)
                    {
                        sampleDiff += throughput * eDiff * scale;
                        if (PtPrimarySpecNee(hs))
                            sampleSpec += throughput * eSpec * scale;
                    }
                    else if (sampleTookPrimarySpec)
                    {
                        sampleSpec += throughput * (eDiff + eSpec) * scale;
                    }
                    else
                    {
                        sampleDiff += throughput * (eDiff + eSpec) * scale;
                    }
                }
            }
        }
    }
#endif
}

void EvalExactNee(GE_HitSurface hs, vec3 throughput, uint bounce, bool sampleTookPrimarySpec, float prevRoughness,
                  inout uint seed, inout vec3 sampleDiff, inout vec3 sampleSpec)
{
    EvalExactNeeWithMode(hs, throughput, bounce, sampleTookPrimarySpec, prevRoughness, true, seed, sampleDiff, sampleSpec);
}

bool PtSampleGuidedDiffuse(
    vec3 posWS,
    vec3 geomN,
    vec3 surfN,
    float uMix,
    vec2 u2,
    out vec3 outDir,
    out float outMixPdf)
{
    if ((uFlags.z & 4u) != 0u)
    {
        int level0, level1;
        float bandBlend;
        PtRadCacheComputeLevelBand(posWS, level0, level1, bandBlend);
        uint slot = 0u;
        uint nFace = 0u;
        bool hasSlot = PtFindRadCacheSlotForLevel(posWS, geomN, level0, slot, nFace);
        if (!hasSlot || ge_ptRadCache[slot].FrameCountMeta.w < 8u)
        {
            if (level0 < 6)
            {
                uint fallbackSlot = 0u;
                uint fallbackFace = 0u;
                if (PtFindRadCacheSlotForLevel(posWS, geomN, level0 + 1, fallbackSlot, fallbackFace) &&
                    ge_ptRadCache[fallbackSlot].FrameCountMeta.w >= 8u)
                {
                    slot = fallbackSlot;
                    nFace = fallbackFace;
                    hasSlot = true;
                }
            }
        }

        if (hasSlot)
        {
            uint guideCount = ge_ptRadCache[slot].FrameCountMeta.w;
            vec3 faceN, faceT, faceB;
            PtFaceBasis(nFace, faceN, faceT, faceB);
            if (guideCount >= 8u && dot(surfN, faceN) > 0.65)
            {
                vec4 r0 = vec4(
                    float(ge_ptRadCache[slot].GuideBins[0]),
                    float(ge_ptRadCache[slot].GuideBins[1]),
                    float(ge_ptRadCache[slot].GuideBins[2]),
                    float(ge_ptRadCache[slot].GuideBins[3]));
                vec4 r1 = vec4(
                    float(ge_ptRadCache[slot].GuideBins[4]),
                    float(ge_ptRadCache[slot].GuideBins[5]),
                    float(ge_ptRadCache[slot].GuideBins[6]),
                    float(ge_ptRadCache[slot].GuideBins[7]));
                vec4 r2 = vec4(
                    float(ge_ptRadCache[slot].GuideBins[8]),
                    float(ge_ptRadCache[slot].GuideBins[9]),
                    float(ge_ptRadCache[slot].GuideBins[10]),
                    float(ge_ptRadCache[slot].GuideBins[11]));
                vec4 r3 = vec4(
                    float(ge_ptRadCache[slot].GuideBins[12]),
                    float(ge_ptRadCache[slot].GuideBins[13]),
                    float(ge_ptRadCache[slot].GuideBins[14]),
                    float(ge_ptRadCache[slot].GuideBins[15]));

                float rawSum = dot(r0 + r1 + r2 + r3, vec4(1.0));
                if (rawSum > 1.0)
                {
                    float eps = max(rawSum * 0.002, 1.0);
                    r0 += vec4(eps);
                    r1 += vec4(eps);
                    r2 += vec4(eps);
                    r3 += vec4(eps);
                    float s0 = dot(r0, vec4(1.0));
                    float s1 = dot(r1, vec4(1.0));
                    float s2 = dot(r2, vec4(1.0));
                    float s3 = dot(r3, vec4(1.0));
                    float totalSum = s0 + s1 + s2 + s3;
                    float pGuide = clamp(float(guideCount - 8u) / 56.0, 0.0, 1.0) * 0.50;

                    if (uMix < pGuide)
                    {
                        float target = clamp(u2.x, 0.0, 0.999999) * totalSum;
                        int cy = 0;
                        vec4 row = r0;
                        float rowSum = s0;
                        float rowLocalU = 0.0;
                        if (target < s0)
                        {
                            cy = 0;
                            row = r0;
                            rowSum = s0;
                            rowLocalU = target / max(s0, 1e-6);
                        }
                        else if (target < s0 + s1)
                        {
                            cy = 1;
                            row = r1;
                            rowSum = s1;
                            rowLocalU = (target - s0) / max(s1, 1e-6);
                        }
                        else if (target < s0 + s1 + s2)
                        {
                            cy = 2;
                            row = r2;
                            rowSum = s2;
                            rowLocalU = (target - s0 - s1) / max(s2, 1e-6);
                        }
                        else
                        {
                            cy = 3;
                            row = r3;
                            rowSum = s3;
                            rowLocalU = (target - s0 - s1 - s2) / max(s3, 1e-6);
                        }

                        float colTarget = clamp(rowLocalU, 0.0, 0.999999) * rowSum;
                        int cx = 0;
                        float binW = row.x;
                        float cellU = 0.0;
                        if (colTarget < row.x)
                        {
                            cx = 0;
                            binW = row.x;
                            cellU = colTarget / max(row.x, 1e-6);
                        }
                        else if (colTarget < row.x + row.y)
                        {
                            cx = 1;
                            binW = row.y;
                            cellU = (colTarget - row.x) / max(row.y, 1e-6);
                        }
                        else if (colTarget < row.x + row.y + row.z)
                        {
                            cx = 2;
                            binW = row.z;
                            cellU = (colTarget - row.x - row.y) / max(row.z, 1e-6);
                        }
                        else
                        {
                            cx = 3;
                            binW = row.w;
                            cellU = (colTarget - row.x - row.y - row.z) / max(row.w, 1e-6);
                        }

                        vec2 cellUv = (vec2(float(cx), float(cy)) +
                                       vec2(clamp(cellU, 0.0, 0.9999), clamp(u2.y, 0.0, 0.9999))) * 0.25;
                        float invJac = 1.0;
                        vec3 localDir = PtHemiOctDecode(cellUv, invJac);
                        outDir = normalize(faceT * localDir.x + faceB * localDir.y + faceN * localDir.z);
                        float nDotOut = dot(surfN, outDir);
                        if (nDotOut <= 1e-4)
                            return false;
                        float pdfCos = nDotOut / kPi;
                        float pdfGuide = (binW / totalSum) * 16.0 * invJac;
                        outMixPdf = max(1e-4, (1.0 - pGuide) * pdfCos + pGuide * pdfGuide);
                        return true;
                    }

                    outDir = SampleCosineHemisphere(surfN, u2.x, u2.y);
                    float pdfCos = max(1e-4, dot(surfN, outDir)) / kPi;
                    if (pGuide > 0.0)
                    {
                        vec3 localDir = vec3(dot(outDir, faceT), dot(outDir, faceB), dot(outDir, faceN));
                        float pdfGuide = 0.0;
                        if (localDir.z > 1e-4)
                        {
                            vec2 uv = PtHemiOctEncode(localDir);
                            int cx = clamp(int(floor(uv.x * 4.0)), 0, 3);
                            int cy = clamp(int(floor(uv.y * 4.0)), 0, 3);
                            vec4 selRow = (cy == 0) ? r0 : ((cy == 1) ? r1 : ((cy == 2) ? r2 : r3));
                            float binW = (cx == 0) ? selRow.x
                                       : ((cx == 1) ? selRow.y : ((cx == 2) ? selRow.z : selRow.w));
                            pdfGuide = (binW / totalSum) * 16.0 * PtHemiOctInvJacobian(localDir);
                        }
                        outMixPdf = max(1e-4, (1.0 - pGuide) * pdfCos + pGuide * pdfGuide);
                    }
                    else
                    {
                        outMixPdf = pdfCos;
                    }
                    return true;
                }
            }
        }
    }

    outDir = SampleCosineHemisphere(surfN, u2.x, u2.y);
    outMixPdf = max(1e-4, dot(surfN, outDir)) / kPi;
    return true;
}

float PtInterfaceReflectance(float eta, float cosI, float cosT)
{
    vec2 incident = vec2(eta * cosI, cosI);
    vec2 transmitted = vec2(cosT, eta * cosT);
    vec2 amplitude = (incident - transmitted) / max(incident + transmitted, vec2(1e-6));
    return 0.5 * dot(amplitude, amplitude);
}

// A sampled mirror ray can see geometry and the sky cube, but cannot hit a
// directional light. Connect the primary ocean interface to the sun separately.
vec3 PtOceanSun(GE_HitSurface hs, uint pxIdx, uint sampleIndex)
{
    for (uint i = 0u; i < uDims.w; ++i)
    {
        GE_PTLight light = ge_ptLights[i];
        if (light.DirAndType.w >= 0.5 || dot(light.DirAndType.xyz, light.DirAndType.xyz) < 1e-8)
            continue;
        vec3 sun = -normalize(light.DirAndType.xyz);
        if (sun.y <= 0.0)
            continue;
        float nDotL = dot(hs.Surf.N, sun);
        if (nDotL <= 0.0)
            break;
        float nDotV = max(1e-4, dot(hs.Surf.N, hs.V));
        vec3 H = normalize(hs.V + sun);
        float cosI = clamp(dot(hs.V, H), 0.0, 1.0);
        float eta = 1.0 / hs.Ior;
        float Fr = PtInterfaceReflectance(eta, cosI, sqrt(1.0 - eta * eta * (1.0 - cosI * cosI)));
        float D = DistributionGgx(max(0.0, dot(hs.Surf.N, H)), hs.Surf.Roughness);
        float G = GeometrySmith(nDotV, nDotL, hs.Surf.Roughness);
        vec3 glint = light.ColorAndFalloff.rgb * (uOceanBody.w * Fr * D * G / (4.0 * nDotV));
        if (light.SpotAndShadow.w > 0.5)
        {
            // Trace every bright glint. Roulette the faint tails of the GGX
            // lobe so a distant sun need not cast a ray for every ocean pixel.
            float keep = min(1.0, 100.0 * Luminance(glint));
            uint draw = PcgHash(pxIdx ^ PcgHash(uTraceCfg.z * uTraceCfg.y + sampleIndex));
            if (float(draw & 65535u) * (1.0 / 65536.0) >= keep ||
                TraceShadowRay(hs.HitPos + hs.GeomN * 0.003, sun, 10000.0))
                break;
            glint /= keep;
        }
        return glint;
    }
    return vec3(0.0);
}

bool SampleNextBounceCoordWithDiffPdf(
    GE_HitSurface hs,
    uint bounce,
    ivec2 bnCoord,
    uint sampleIndex,
    inout uint seed,
    inout vec3 ro,
    inout vec3 rd,
    inout vec3 throughput,
    inout float prevBsdfPdf,
    inout bool prevWasDelta,
    inout float prevLobeRoughness,
    inout bool sampleTookPrimarySpec,
    inout vec3 sampleDiff,
    inout vec3 sampleSpec,
    inout uint nextQueueKind,
    out float outPureDiffPdf)
{
    outPureDiffPdf = 0.0;
    // Each camera sample reserves six dimensions, starting with pixel jitter.
    uint dimension = sampleIndex * 6u;
    float uTrans = (bounce == 0u) ? PtBlueNoise1D(bnCoord, uTraceCfg.z, dimension + 4u) : Rand01(seed);
    // At one sample per pixel, distribute rare glass exit events across neighbors.
    // Rotate the pixel grid and advance by sqrt(2)-1 to decorrelate from the
    // entry sample. Keep the RNG draws so later bounces use the same stream.
    bool smoothInterface = bounce == 1u && hs.TransWeight > 0.01 && hs.Surf.Roughness < 0.05 && uTraceCfg.y == 1u;
    if (smoothInterface)
        uTrans = fract(PtIgNoise(vec2(bnCoord.y, -bnCoord.x)) + fract(0.41421356 * float(uTraceCfg.z & 4095u)));
    // Give smooth transmission more of the standalone sample budget.
    // For weight t, draw the interface with probability t * (1.5 - t/2).
    // Dividing by each branch's probability ratio preserves both contributions.
    bool smoothEntry = bounce == 0u && hs.Surf.Roughness < 0.05 && hs.TransWeight > 0.01 &&
                       hs.FrontFace && PtRedistributeLightSamples();
    bool smoothExit = smoothInterface && !hs.FrontFace && PtRedistributeLightSamples();
    float pTransmission = hs.TransWeight;
    if (smoothEntry)
    {
        float gain = 0.5 * hs.TransWeight;
        pTransmission = hs.TransWeight * (1.5 - gain);
        throughput /= uTrans < pTransmission ? 1.5 - gain : 1.0 - gain;
    }
    else if (smoothExit)
    {
        // An opaque bounce here sends the path back inside the object.
        float mass = mix(0.25, 1.0, hs.TransWeight);
        pTransmission = hs.TransWeight / mass;
        throughput *= uTrans < pTransmission ? mass : 4.0 * mass;
    }
    if (hs.TransWeight > 0.01 && uTrans < pTransmission)
    {
        float eta = hs.FrontFace ? (1.0 / hs.Ior) : hs.Ior;
        vec2 microfacet = (bounce == 0u) ? PtBlueNoise2D(bnCoord, uTraceCfg.z, dimension + 3u)
                                         : vec2(Rand01(seed), Rand01(seed));
        vec3 H = (hs.Surf.Roughness < 0.05) ? hs.Surf.N
                                            : SampleGgxHalf(hs.Surf.N, hs.Surf.Roughness, microfacet.x, microfacet.y);
        // A grazing microfacet can send a reflection through the wave. Use
        // the resolved wave normal when that sample leaves the wrong medium.
        if (hs.IsOcean && dot(reflect(-hs.V, H), hs.GeomN) <= 0.0)
            H = hs.GeomN;
        else if (dot(hs.V, H) < 0.0)
            H = -H;
        float cosI = clamp(dot(hs.V, H), 0.0, 1.0);
        vec3 refrDir = refract(rd, H, eta);
        // Average the s and p power reflectances. Reuse the transmitted angle
        // from Snell's law so reflectance rises continuously at the critical angle.
        float cosT = max(0.0, -dot(refrDir, H));
        float Fr = PtInterfaceReflectance(eta, cosI, cosT);
        // The primary blue-noise dimensions share a temporal shift. Reusing the
        // accepted interval gives reflection its full probability TransWeight * Fr.
        float uFr = (bounce == 0u) ? uTrans / pTransmission : Rand01(seed);
        // At the smooth second hit, reserve the upper Fresnel fraction for
        // reflection. This groups reflection and opaque paths in one tail.
        if (smoothInterface)
            uFr = 1.0 - uTrans / pTransmission;
        // Internal reflection spends another bounce inside the medium.
        // Favor refraction when possible. Total internal reflection stays exact.
        if (smoothExit && cosT > 0.0)
        {
            float gain = 0.5 * Fr;
            Fr *= 0.5 + gain;
            throughput /= uFr < Fr ? 0.5 + gain : 1.0 + gain;
        }
        if (cosT == 0.0 || uFr < Fr)
        {
            rd = normalize(reflect(-hs.V, H));
            ro = hs.HitPos + hs.GeomN * 0.003;
            if (hs.IsOcean && cosT > 0.0)
                throughput *= uOceanBody.w;
        }
        else
        {
            rd = normalize(refrDir);
            ro = hs.HitPos - hs.GeomN * 0.003;
            throughput *= max(hs.TransColor, vec3(0.05));
        }
        prevWasDelta = (hs.Surf.Roughness < 0.06);
        prevBsdfPdf = 0.0;
        prevLobeRoughness = hs.Surf.Roughness;
        if (bounce == 0u)
            sampleTookPrimarySpec = true;
        nextQueueKind = 2u;
        return true;
    }

    float nDotV = max(1e-4, dot(hs.Surf.N, hs.V));
    float cnDotV = max(1e-4, dot(hs.Surf.CoatN, hs.V));
    float uChoice = (bounce == 0u) ? PtBlueNoise1D(bnCoord, uTraceCfg.z, dimension + 2u) : Rand01(seed);
    vec2 bnDir = (bounce == 0u) ? PtBlueNoise2D(bnCoord, uTraceCfg.z, dimension + 3u) : vec2(Rand01(seed), Rand01(seed));
    // Remap the rejected interval for the opaque lobe instead of using
    // another dimension with the same temporal shift as the entry draw.
    if (smoothEntry)
        uChoice = (uTrans - pTransmission) / max(1.0 - pTransmission, 1e-7);
    float u1 = bnDir.x;
    float u2 = bnDir.y;

    if (uChoice < hs.CoatProb)
    {
        vec3 H = SampleGgxHalf(hs.Surf.CoatN, hs.Surf.CoatRough, u1, u2);
        vec3 nextDir = reflect(-hs.V, H);
        float cnDotL = dot(hs.Surf.CoatN, nextDir);
        if (cnDotL <= 0.0)
            return false;
        float cnDotH = max(1e-4, dot(hs.Surf.CoatN, H));
        float vDotH = max(1e-4, dot(hs.V, H));
        vec3 Fc = FresnelSchlick(vDotH, hs.Surf.CoatF0) * hs.Surf.ClearCoat;
        float pdfCoat = DistributionGgx(cnDotH, hs.Surf.CoatRough) * cnDotH / max(1e-4, 4.0 * vDotH);
        float nDotH = max(0.0, dot(hs.Surf.N, H));
        float pdfSpec = PtBaseReflectionPdf(hs.Surf, H, nDotH, vDotH);
        float pdfDiff = max(0.0, dot(hs.Surf.N, nextDir)) / kPi;
        prevBsdfPdf = hs.CoatProb * pdfCoat + hs.SpecProb * pdfSpec + hs.DiffProb * pdfDiff;
        prevWasDelta = (hs.Surf.CoatRough <= 0.045);
        prevLobeRoughness = hs.Surf.CoatRough;
        if (bounce == 0u)
            sampleTookPrimarySpec = true;
        throughput *= (Fc * GeometrySmith(cnDotV, cnDotL, hs.Surf.CoatRough) * vDotH) / max(1e-4, cnDotV * cnDotH * hs.CoatProb);
        rd = nextDir;
        ro = hs.HitPos + hs.GeomN * 0.003;
        nextQueueKind = 1u;
        return true;
    }
    if (uChoice < hs.CoatProb + hs.SpecProb)
    {
        vec3 H = PtSampleBaseHalf(hs.Surf, u1, u2);
        vec3 nextDir = reflect(-hs.V, H);
        float nDotL = dot(hs.Surf.N, nextDir);
        if (nDotL <= 0.0)
            return false;
        float nDotH = max(1e-4, dot(hs.Surf.N, H));
        float vDotH = max(1e-4, dot(hs.V, H));
        vec3 F = FresnelSchlick(vDotH, hs.Surf.F0);
        if (hs.Surf.IridescenceWeight > 1e-4)
            F = mix(F, EvalThinFilmIridescence(vDotH, hs.Surf.IridescenceThickness, hs.Surf.IridescenceIor, F), hs.Surf.IridescenceWeight);
        float pdfSpec = PtBaseReflectionPdf(hs.Surf, H, nDotH, vDotH);
        float cnDotH = max(0.0, dot(hs.Surf.CoatN, H));
        float pdfCoat = hs.CoatProb > 0.0 ? DistributionGgx(cnDotH, hs.Surf.CoatRough) * cnDotH / max(1e-4, 4.0 * vDotH) : 0.0;
        float pdfDiff = nDotL / kPi;
        prevBsdfPdf = hs.CoatProb * pdfCoat + hs.SpecProb * pdfSpec + hs.DiffProb * pdfDiff;
        prevWasDelta = (hs.Surf.Roughness <= 0.045);
        prevLobeRoughness = hs.Surf.Roughness;
        if (bounce == 0u)
            sampleTookPrimarySpec = true;
        vec3 coatAtten = (hs.Surf.ClearCoat > 1e-4)
            ? mix(vec3(1.0), hs.Surf.CoatColor * (vec3(1.0) - hs.FcV), hs.Surf.CoatDarkening * hs.Surf.ClearCoat)
            : vec3(1.0);
        if (hs.Surf.AnisotropyAlpha.x > 0.0)
        {
            float visibility = PtAnisotropicVisibility(hs.Surf, hs.V, nextDir, nDotV, nDotL);
            throughput *= coatAtten * (F * (4.0 * visibility * nDotL * vDotH)) / max(1e-4, nDotH * hs.SpecProb);
        }
        else
            throughput *= coatAtten * (F * GeometrySmith(nDotV, nDotL, hs.Surf.Roughness) * vDotH) /
                          max(1e-4, nDotV * nDotH * hs.SpecProb);
        if (hs.Surf.Metalness < 1.0 && hs.Surf.Roughness > 0.0)
        {
            vec2 dfg = GE_EnvBRDFApprox(nDotV, hs.Surf.Roughness);
            float f0Max = max(hs.Surf.F0.r, max(hs.Surf.F0.g, hs.Surf.F0.b));
            float dielectricMs = PtDielectricMultiScatterCompensation(f0Max, dfg.x + dfg.y, hs.Surf.Roughness);
            throughput *= mix(1.0, dielectricMs, 1.0 - hs.Surf.Metalness);
        }
        rd = nextDir;
        ro = hs.HitPos + hs.GeomN * 0.003;
        nextQueueKind = 1u;
        return true;
    }

    vec3 coatAtten = (hs.Surf.ClearCoat > 1e-4)
        ? mix(vec3(1.0), hs.Surf.CoatColor * (vec3(1.0) - hs.FcV), hs.Surf.CoatDarkening * hs.Surf.ClearCoat)
        : vec3(1.0);
    vec3 kD = (vec3(1.0) - hs.Fv) * (1.0 - hs.Surf.Metalness);
    float aoBounce = (bounce == 0u) ? mix(1.0, hs.AoFactor, 0.75) : 1.0;

    if (hs.HasSss && Rand01(seed) < clamp(hs.SssThickness * 0.5, 0.2, 0.75))
    {
        float pSss = clamp(hs.SssThickness * 0.5, 0.2, 0.75);
        vec3 walkT = throughput * coatAtten * kD * aoBounce / max(1e-4, pSss * hs.DiffProb);
        vec3 exitPos = hs.HitPos;
        vec3 exitN = hs.Surf.N;
        if (RunSubsurfaceWalk(hs.HitPos, hs.GeomN, hs.Surf.N, hs.SssColor, hs.SssThickness, seed, exitPos, exitN, walkT))
        {
            GE_HitSurface exitHs = hs;
            exitHs.HitPos = exitPos;
            exitHs.GeomN = exitN;
            exitHs.Surf.N = exitN;
            exitHs.Surf.CoatN = exitN;
            exitHs.Surf.Albedo = max(hs.SssColor, vec3(0.05));
            exitHs.Surf.Roughness = 1.0;
            exitHs.Surf.Metalness = 0.0;
            exitHs.Surf.ClearCoat = 0.0;
            exitHs.Surf.SheenColor = vec3(0.0);
            exitHs.Surf.FuzzColor = vec3(0.0);
            exitHs.Surf.IridescenceWeight = 0.0;
            exitHs.V = exitN;
            exitHs.AoFactor = 1.0;
            EvalEnvNeeMis(exitHs, walkT, 1u, sampleTookPrimarySpec, seed, sampleDiff, sampleSpec);
            EvalExactNee(exitHs, walkT, 1u, sampleTookPrimarySpec, 1.0, seed, sampleDiff, sampleSpec);

            ro = exitPos + exitN * 0.004;
            rd = SampleCosineHemisphere(exitN, Rand01(seed), Rand01(seed));
            throughput = walkT * exitHs.Surf.Albedo;
            prevBsdfPdf = max(1e-4, dot(exitN, rd)) / kPi;
            prevWasDelta = false;
            prevLobeRoughness = 1.0;
            if (bounce == 0u)
                sampleTookPrimarySpec = (hs.TransWeight > 0.05);
            nextQueueKind = 2u;
            return true;
        }
    }

    vec3 nextDir = vec3(0.0);
    float mixPdf = 0.0;
    if (!PtSampleGuidedDiffuse(hs.HitPos, hs.GeomN, hs.Surf.N, Rand01(seed), vec2(u1, u2), nextDir, mixPdf))
        return false;
    float nDotL = max(1e-4, dot(hs.Surf.N, nextDir));
    vec3 H = normalize(hs.V + nextDir);
    float nDotH = max(0.0, dot(hs.Surf.N, H));
    float vDotH = max(1e-4, dot(hs.V, H));
    float pdfSpec = PtBaseReflectionPdf(hs.Surf, H, nDotH, vDotH);
    float cnDotH = max(0.0, dot(hs.Surf.CoatN, H));
    float pdfCoat = hs.CoatProb > 0.0 ? DistributionGgx(cnDotH, hs.Surf.CoatRough) * cnDotH / max(1e-4, 4.0 * vDotH) : 0.0;
    float pdfDiff = mixPdf;
    outPureDiffPdf = mixPdf;
    prevBsdfPdf = hs.CoatProb * pdfCoat + hs.SpecProb * pdfSpec + hs.DiffProb * pdfDiff;
    prevWasDelta = false;
    prevLobeRoughness = 1.0;
    if (bounce == 0u)
        sampleTookPrimarySpec = (hs.TransWeight > 0.05);
    if (bounce == 0u && hs.SpecProb == 0.0)
    {
        // The cosine factor cancels the cosine PDF. Only diffuse receives AO.
        vec3 diffuse, specular;
        EvaluateBrdfSplit(hs.Surf, hs.V, nextDir, diffuse, specular, nDotH, vDotH);
        throughput *= (diffuse * aoBounce + specular) * kPi;
    }
    else
        throughput *= coatAtten * kD * hs.Surf.Albedo * aoBounce * (nDotL / kPi) / max(1e-4, hs.DiffProb * pdfDiff);
    rd = nextDir;
    ro = hs.HitPos + hs.GeomN * 0.003;
    nextQueueKind = 0u;
    return true;
}

bool SampleNextBounceCoord(GE_HitSurface hs, uint bounce, ivec2 bnCoord, inout uint seed, inout vec3 ro, inout vec3 rd,
                           inout vec3 throughput, inout float prevBsdfPdf, inout bool prevWasDelta,
                           inout float prevLobeRoughness, inout bool sampleTookPrimarySpec,
                           inout vec3 sampleDiff, inout vec3 sampleSpec, inout uint nextQueueKind)
{
    float unusedPureDiffPdf = 0.0;
    return SampleNextBounceCoordWithDiffPdf(hs, bounce, bnCoord, 0u, seed, ro, rd, throughput, prevBsdfPdf,
                                            prevWasDelta, prevLobeRoughness, sampleTookPrimarySpec,
                                            sampleDiff, sampleSpec, nextQueueKind, unusedPureDiffPdf);
}

bool SampleNextBounce(GE_HitSurface hs, uint bounce, inout uint seed, inout vec3 ro, inout vec3 rd,
                      inout vec3 throughput, inout float prevBsdfPdf, inout bool prevWasDelta,
                      inout float prevLobeRoughness, inout bool sampleTookPrimarySpec,
                      inout vec3 sampleDiff, inout vec3 sampleSpec)
{
    uint unusedQueue = 0u;
#ifdef GE_PT_RT_PIPELINE
    ivec2 launchCoord = ivec2(gl_LaunchIDEXT.xy);
#else
    ivec2 launchCoord = ivec2(gl_GlobalInvocationID.xy);
#endif
    return SampleNextBounceCoord(hs, bounce, launchCoord, seed, ro, rd,
                                 throughput, prevBsdfPdf, prevWasDelta, prevLobeRoughness,
                                 sampleTookPrimarySpec, sampleDiff, sampleSpec, unusedQueue);
}

GE_HitSurface PtBuildOutdoorHitSurface(vec3 ro, vec3 rd, float hitT, vec3 hitN, vec3 hitAlbedo, bool isWater)
{
    GE_HitSurface hs;
    hs.HitPos = ro + rd * hitT;
    hs.PrevHitPos = hs.HitPos;
    hs.GeomN = (dot(hitN, -rd) >= 0.0) ? normalize(hitN) : -normalize(hitN);
    hs.V = -rd;
    hs.HitT = hitT;
    hs.FrontFace = isWater && uWaveShape.x > 0.0 ? dot(rd, hitN) <= 0.0 : rd.y <= 0.0;
    hs.IsOcean = isWater && uOceanExtinction.w > 0.5;
    hs.Emissive = vec3(0.0);
    hs.EmissivePeak = 0.0;
    hs.AoFactor = 1.0;
    hs.Surf.N = hs.GeomN;
    hs.Surf.CoatN = hs.GeomN;
    hs.Surf.Albedo = hitAlbedo;
    hs.Surf.Metalness = 0.0;
    hs.Surf.Roughness = isWater ? clamp(uWaterPlane.y, 0.01, 0.25) : 0.86;
    float ior = isWater ? max(uWaterPlane.z, 1.01) : 1.5;
    hs.Ior = ior;
    float f0 = (ior - 1.0) / (ior + 1.0);
    f0 *= f0;
    hs.Surf.F0 = vec3(f0);
    hs.Surf.ClearCoat = 0.0;
    hs.Surf.CoatRough = 0.08;
    hs.Surf.CoatDarkening = 0.0;
    hs.Surf.CoatF0 = vec3(0.04);
    hs.Surf.CoatColor = vec3(1.0);
    hs.Surf.SheenWeight = 0.0;
    hs.Surf.SheenColor = vec3(0.0);
    hs.Surf.SheenRough = 0.5;
    hs.Surf.FuzzWeight = 0.0;
    hs.Surf.FuzzColor = vec3(0.0);
    hs.Surf.FuzzRough = 0.5;
    hs.Surf.IridescenceWeight = 0.0;
    hs.Surf.IridescenceThickness = 0.0;
    hs.Surf.IridescenceIor = 1.3;
    hs.Surf.AnisotropyT = vec3(0.0);
    hs.Surf.AnisotropyB = vec3(0.0);
    hs.Surf.AnisotropyAlpha = vec2(0.0);
    // Ocean color is integrated over the actual underwater distance.
    hs.TransColor = hs.IsOcean ? vec3(1.0) : (isWater ? vec3(0.95, 0.99, 1.0) : vec3(0.0));
    hs.TransWeight = isWater ? 1.0 : 0.0;
    hs.AttenColor = clamp(uWaterScatter.rgb, vec3(0.01), vec3(0.99));
    hs.AttenDist = max(1.0 / max(uWaterScatter.w, 1e-4), 0.1);
    hs.AbsorptionLimit = 3.402823e38;
    hs.IridescenceF0Coat = 0.0;
    float nDotV = max(1e-4, dot(hs.Surf.N, hs.V));
    hs.Fv = FresnelSchlick(nDotV, hs.Surf.F0);
    hs.FcV = vec3(0.0);
    hs.CoatProb = 0.0;
    hs.SpecProb = isWater ? 0.95 : 0.15;
    hs.DiffProb = max(1e-3, 1.0 - hs.SpecProb);
    hs.HasSss = false;
    hs.SssColor = vec3(0.0);
    hs.SssThickness = 0.0;
    return hs;
}

#ifndef GE_PT_RT_NO_TRACE
// Unified closest-hit across TLAS triangles, CBT heightfield terrain, and displaced water.
bool PtTraceClosestHitInternal(vec3 ro, vec3 rd, float tMin, float tMax,
                               bool primaryHit, bool diffuseBounce, float mipBias,
                               out GE_HitSurface outHs, out bool outIsWater)
{
    outIsWater = false;
    float bestT = tMax;
    int hitKind = 0; // 0 = miss, 1 = TLAS, 2 = Terrain, 3 = Water
    float hitT = 0.0;
    uint hitInstIdx = 0u;
    uint hitPrimIdx = 0u;
    vec2 hitBary = vec2(0.0);
    if (uDims.z > 0u)
    {
#ifdef GE_PT_RT_PIPELINE
#ifdef GE_PT_OPAQUE_GEOMETRY
        uint rayFlags = gl_RayFlagsOpaqueEXT;
#else
        uint rayFlags = 0u;
#endif
        ge_ptPayload.HitKind = 0u;
#if defined(GE_PT_SER) && (GE_PT_SER != 0)
        hitObjectNV hitObj;
        hitObjectTraceRayNV(hitObj, uTlas, rayFlags, PtColorMask(), 0u, 0u, 0u,
                            ro, tMin, rd, tMax, 0);
        uint coherenceHint = 0u;
        if (hitObjectIsHitNV(hitObj))
        {
            uint inst = uint(hitObjectGetInstanceCustomIndexNV(hitObj));
            uint row = GE_MATERIAL_ROW_INDEX(ge_ptMaterials, ge_ptInstances[inst].materialIndex);
            coherenceHint = 1u | ((row & 0x7Fu) << 1u);
        }
        reorderThreadNV(hitObj, coherenceHint, 8u);
        hitObjectExecuteShaderNV(hitObj, 0);
#else
        traceRayEXT(uTlas, rayFlags, PtColorMask(), 0u, 0u, 0u, ro, tMin, rd, tMax, 0);
#endif
        if (ge_ptPayload.HitKind != 0u)
        {
            hitT = ge_ptPayload.HitT;
            hitInstIdx = ge_ptPayload.InstIdx;
            hitPrimIdx = ge_ptPayload.PrimIdx;
            hitBary = ge_ptPayload.Bary;
            bestT = hitT;
            hitKind = 1;
        }
#else
        rayQueryEXT rq;
#ifdef GE_PT_OPAQUE_GEOMETRY
        rayQueryInitializeEXT(rq, uTlas, gl_RayFlagsOpaqueEXT, PtColorMask(), ro, tMin, rd, tMax);
        rayQueryProceedEXT(rq);
#else
        rayQueryInitializeEXT(rq, uTlas, 0u, PtColorMask(), ro, tMin, rd, tMax);
        while (rayQueryProceedEXT(rq))
        {
            if (rayQueryGetIntersectionTypeEXT(rq, false) == gl_RayQueryCandidateIntersectionTriangleEXT)
            {
                if (TestAlphaCutoutCandidate(rq))
                    rayQueryConfirmIntersectionEXT(rq);
            }
        }
#endif
        if (rayQueryGetIntersectionTypeEXT(rq, true) != gl_RayQueryCommittedIntersectionNoneEXT)
        {
            hitT = rayQueryGetIntersectionTEXT(rq, true);
            hitInstIdx = uint(rayQueryGetIntersectionInstanceCustomIndexEXT(rq, true));
            hitPrimIdx = uint(rayQueryGetIntersectionPrimitiveIndexEXT(rq, true));
            hitBary = rayQueryGetIntersectionBarycentricsEXT(rq, true);
            bestT = hitT;
            hitKind = 1;
        }
#endif
    }

    float terrT = bestT;
    vec3 terrN = vec3(0.0, 1.0, 0.0);
    vec3 terrAlb = vec3(0.2);
    if (kPtMeshOnly == 0u && PtIntersectTerrainHeightfield(ro, rd, tMin, bestT, terrT, terrN, terrAlb))
    {
        bestT = terrT;
        hitKind = 2;
    }

    float waterT = bestT;
    vec3 waterN = vec3(0.0, 1.0, 0.0);
    if (kPtMeshOnly == 0u && PtIntersectOceanWater(ro, rd, tMin, bestT, waterT, waterN))
    {
        bestT = waterT;
        hitKind = 3;
    }

    if (hitKind == 0)
        return false;
    if (hitKind == 1)
    {
        outHs = UnpackHitSurfaceFromAttributes(hitT, hitInstIdx, hitPrimIdx, hitBary,
                                               ro, rd, primaryHit, diffuseBounce, mipBias);
        return true;
    }
    if (hitKind == 2)
    {
        outHs = PtBuildOutdoorHitSurface(ro, rd, terrT, terrN, terrAlb, false);
        return true;
    }
    outIsWater = true;
    outHs = PtBuildOutdoorHitSurface(ro, rd, waterT, waterN, vec3(1.0), true);
    return true;
}

bool PtTraceClosestHit(vec3 ro, vec3 rd, float tMin, float tMax,
                       out GE_HitSurface outHs, out bool outIsWater)
{
    return PtTraceClosestHitInternal(ro, rd, tMin, tMax, true, false, 0.0, outHs, outIsWater);
}

bool PtTraceClosestHitBounce(vec3 ro, vec3 rd, float tMin, float tMax,
                             bool diffuseBounce, float mipBias,
                             out GE_HitSurface outHs, out bool outIsWater)
{
    return PtTraceClosestHitInternal(ro, rd, tMin, tMax, false, diffuseBounce, mipBias, outHs, outIsWater);
}
#endif // !GE_PT_RT_NO_TRACE

float PtRestirEmissiveSpecMis(GE_HitSurface hs, uint rSelKey, vec3 selDir, float selDist)
{
    if ((rSelKey & kEmissiveLightBit) == 0u)
        return 1.0;
    if (hs.Surf.Roughness < 0.08)
        return 0.0;
    uint triIdx = rSelKey & ~kEmissiveLightBit;
    if (triIdx >= uTraceCfg.w || uScalarParams.w <= 1e-6)
        return 1.0;
    GE_PTEmissiveTri tri = ge_ptEmissiveTris[triIdx];
    float lumE = max(1e-5, Luminance(tri.EmissiveAndCdf.rgb));
    float absCosL = max(1e-4, abs(dot(normalize(cross(tri.E1AndPad.xyz, tri.E2AndPad.xyz)), -selDir)));
    float distSq = max((selDist + 0.006) * (selDist + 0.006), 1e-4);
    float pdfNee = (lumE / uScalarParams.w) * (distSq / absCosL);
    vec3 H = normalize(hs.V + selDir);
    float nDotH = max(0.0, dot(hs.Surf.N, H));
    float vDotH = max(1e-4, dot(hs.V, H));
    float pdfSpec = PtBaseReflectionPdf(hs.Surf, H, nDotH, vDotH);
    float cnDotH = max(0.0, dot(hs.Surf.CoatN, H));
    float pdfCoat = (hs.CoatProb > 0.0)
        ? (DistributionGgx(cnDotH, hs.Surf.CoatRough) * cnDotH / max(1e-4, 4.0 * vDotH))
        : 0.0;
    float pdfSpecCoat = hs.CoatProb * pdfCoat + hs.SpecProb * pdfSpec;
    return pdfNee / max(1e-6, pdfNee + pdfSpecCoat);
}

// A cleared raster depth can precede the first visible draw after a camera
// change. A false sky sample would persist as mixed silhouette coverage for
// the entire accumulation. Only skip the ray for a previously confirmed miss.
bool PtConfirmedSky(uint pixel)
{
    if (uFlags.x != 0u || uFlags.w != 0u || any(notEqual(uDims.xy, uPrevDims.xy)))
        return false;
    return ge_ptPrevGuide[pixel].Surface.w <= 0.0;
}

float PtPrimaryGuideDepth(GE_HitSurface hs, vec2 centerUv)
{
    vec3 offset = hs.HitPos - uCameraPos.xyz;
    float depth = length(offset);
    if (!hs.IsOcean || !PtUsesDirectFFT() || uInvProj[2].w == 0.0)
        return depth;

    // Fog uses the center ray. At the horizon even half a pixel of jitter
    // moves a hit hundreds of meters. Reproject the sampled wave height
    // onto that ray for the guide only, leaving path lengths untouched.
    float weight = smoothstep(4.0, 16.0, PtOceanFootprint(hs.HitPos.xz));
    if (weight <= 0.0)
        return depth;
    vec2 ndc = centerUv * vec2(2.0, -2.0) + vec2(-1.0, 1.0);
    vec3 view = (uInvProj * vec4(ndc, 1.0, 1.0)).xyz;
    float vertical = normalize(mat3(uInvView) * view).y;
    if (offset.y * vertical <= 0.0)
        return depth;
    return mix(depth, min(offset.y / vertical, 10000.0), weight);
}

float PtSpecularGuideRoughness(GE_HitSurface hs, bool glass)
{
    // At grazing angles a pixel averages many wave facets. Give the
    // denoiser a broader footprint without changing the sampled BSDF.
    if (hs.IsOcean && PtUsesDirectFFT())
        return mix(0.0, max(0.25, hs.Surf.Roughness), smoothstep(0.5, 2.0, PtOceanFootprint(hs.HitPos.xz)));
    if (glass || hs.EmissivePeak > 0.05)
        return 0.0;
    return mix(hs.Surf.Roughness, hs.Surf.CoatRough, clamp(hs.Surf.ClearCoat, 0.0, 1.0));
}

// A jittered pixel can sample several surfaces. Once coverage is mixed,
// average reflected radiance instead of applying the latest hit's albedo
// to the whole history. Negative gradient marks this until reprojection.
bool PtMixedCoverage(uint pixel, vec3 normal, float depth, vec3 diffuse, vec3 specular, float previousGradient,
                     bool filteredOcean)
{
    if ((uFlags.z & 16u) != 0u)
        return false; // Inactive checkerboard guides can be raster proxies.
    if (previousGradient < 0.0)
        return true;
    vec4 previous = ge_ptPrevGuide[pixel].Surface;
    // Two distant samples of the same ocean can differ greatly in depth.
    // Retain every other silhouette test, including the sky transition.
    vec2 guide = ge_ptPrevGuide[pixel].Material.HitAndRoughness;
    bool sameOcean = filteredOcean && guide.x < 0.0 && guide.y >= 0.22;
    // A crease can have continuous depth and identical albedo on both faces.
    return previous.w > 0.0 &&
           (dot(previous.xyz, normal) < 0.88 ||
            (!sameOcean && abs(previous.w - depth) > 0.05 * depth) ||
            distance(PtMaterialLobe(ge_ptPrevGuide[pixel].Material, 0u).rgb, diffuse) > 0.35 ||
            distance(PtMaterialLobe(ge_ptPrevGuide[pixel].Material, 1u).rgb, specular) > 0.35);
}

void PtAccumulateCoverage(vec3 current, inout vec3 albedo, vec4 previous, vec3 previousAlbedo,
                          out vec3 mean, out float count, out float m1, out float m2, out float gradient)
{
    count = previous.a + 1.0;
    mean = mix(previous.rgb * previousAlbedo, current * albedo, 1.0 / count);
    albedo = vec3(1.0);
    m1 = Luminance(mean);
    m2 = m1 * m1;
    gradient = -1.0;
}

// A jittered ray that misses a silhouette still contributes a sample. Track
// background coverage below the mixed-surface marker (-1). Keep the last
// foreground guide for fog and composite the current backdrop after lighting.
void PtAccumulateSilhouette(uint pixel, inout float depth, inout vec3 normal,
                            inout vec3 diffuse, inout vec3 specular,
                            inout vec3 diffMean, inout vec3 specMean,
                            inout float diffCount, inout float specCount,
                            inout float diffGrad, inout float specGrad)
{
    vec4 oldSurface = ge_ptPrevGuide[pixel].Surface;
    vec4 oldDiff = PtPreviousColor(pixel, 0u);
    bool miss = depth <= 0.0;
    bool wasSky = oldSurface.w <= 0.0;
    diffCount = oldDiff.a + 1.0;
    specCount = diffCount;
    if (miss && wasSky)
        return;

    float oldWeight = wasSky ? 1.0 : max(0.0, -PtPreviousMoments(pixel, 0u).w - 1.0);
    float alpha = 1.0 / diffCount;
    float sky = mix(oldWeight, miss ? 1.0 : 0.0, alpha);
    vec3 oldD = wasSky ? vec3(0.0) : oldDiff.rgb * PtMaterialLobe(ge_ptPrevGuide[pixel].Material, 0u).rgb;
    vec3 oldS = wasSky ? vec3(0.0) : PtPreviousColor(pixel, 1u).rgb * PtMaterialLobe(ge_ptPrevGuide[pixel].Material, 1u).rgb;
    diffMean = mix(oldD, miss ? vec3(0.0) : diffMean * diffuse, alpha);
    specMean = mix(oldS, miss ? vec3(0.0) : specMean * specular, alpha);
    diffuse = specular = vec3(1.0);
    diffGrad = specGrad = -1.0 - sky;
    if (miss)
    {
        depth = oldSurface.w;
        normal = oldSurface.xyz;
    }
}

void PtAccumulateStaticLobe(
    vec3 frameVal,
    float curLum,
    vec4 prevA,
    vec4 prevM,
    bool isSpec,
    out vec3 outMean,
    out float outCount,
    out float outM1,
    out float outM2)
{
    if (prevA.a >= 4.0)
    {
        float prevStd = sqrt(max(0.0, prevM.y - prevM.x * prevM.x));
        float cap = prevM.x + (isSpec ? max(10.0 * prevStd, 5.0 * prevM.x + 3.0)
                                      : max(6.0 * prevStd, 3.5 * prevM.x + 1.5));
        if (curLum > cap && curLum > 1e-4)
        {
            frameVal *= (cap / curLum);
            curLum = cap;
        }
    }
    outCount = max(1.0, prevA.a + 1.0);
    float alpha = 1.0 / outCount;
    outMean = mix(prevA.rgb, frameVal, alpha);
    float mAlpha = max(alpha, 0.05);
    outM1 = mix(prevM.x, curLum, mAlpha);
    outM2 = mix(prevM.y, curLum * curLum, mAlpha);
}

// The virtual hit was projected from the jittered first ray. History is
// indexed by pixel centers, so remove that offset before gathering it.
vec2 PtReflectionHistoryUv(vec2 ndc, ivec2 pixel)
{
    vec2 jitter = PtBlueNoise2D(pixel, uTraceCfg.z, 0u) - 0.5;
    return ndc * vec2(0.5, -0.5) + 0.5 - jitter / vec2(uDims.xy);
}

// A smooth surface can move across a reflected silhouette while its own
// depth stays constant. Reject unrelated paths before normalizing the gather.
float PtReflectionWeight(vec4 oldSurface, vec4 oldDiffuse, vec4 oldSpecular,
                         vec3 normal, vec3 tint, float roughness, float hitT, bool glass)
{
    if (roughness >= 0.22)
        return 1.0;
    if ((oldDiffuse.w < 0.0) != glass || distance(oldSpecular.rgb, tint) > 0.18)
        return 0.0;

    float bend = max(0.0, 1.0 - dot(normal, oldSurface.xyz));
    float weight = exp(-bend / (0.0015 + roughness * roughness));
    // A broad glossy lobe samples different reflectors even on a static surface.
    if (!glass && roughness < 0.06 && hitT > 0.0 && PtSegmentLighting())
    {
        // Curved mirrors can see a steep depth slope across adjacent rays.
        float tolerance = max(0.04, hitT * (0.06 + roughness));
        weight *= 1.0 - smoothstep(tolerance, 2.0 * tolerance, abs(oldDiffuse.w - hitT));
    }
    return weight;
}

// A matte or semi-rough receiver reached by a diffuse ray can use the persistent
// lighting estimate in real-time denoised mode. Rotate refresh by 8x4 tile so
// entire Wave32 groups take the same branch.
bool PtReuseDiffuseBounce(GE_HitSurface hit, uint bounce, bool specular, uint pixel)
{
    if (bounce != 1u || specular || (uFlags.z & 1u) == 0u || uFlags.w > 1u ||
        uFlags.x != 0u || uFlags.y == 0u || uTraceCfg.y != 1u || hit.Surf.Roughness < 0.55 ||
        hit.Surf.Metalness > 0.05 || hit.Surf.ClearCoat > 0.0 || hit.HasSss ||
        hit.Surf.SheenWeight > 0.0 || hit.Surf.FuzzWeight > 0.0 || PtSubmerged())
        return false;

    return PtRefreshPhase(pixel) != ((uTraceCfg.z >> 2u) & 3u);
}

// The first diffuse bounce has its own refresh phase above. At later
// bounces the refresh tile always traces, so it needs no cache probes.
bool PtTryCachedBounce(GE_HitSurface hit, uint bounce, uint sampleIndex, uint pixel,
                       bool reuseDiffuse, out vec3 radiance)
{
    if (!(hit.TransWeight <= 0.01 && hit.Surf.Roughness >= 0.35 && hit.EmissivePeak <= 0.05))
        return false;
    if (!reuseDiffuse && (bounce < 2u ||
        ((PtRefreshPhase(pixel) + uTraceCfg.z + bounce + sampleIndex) & 3u) == 0u))
        return false;

    uint count;
    if (!PtRadCacheQuery(hit.HitPos, hit.GeomN, radiance, count))
        return false;
    bool forceExtStop = uTraceCfg.x == 2u && uFlags.y != 0u;
    return reuseDiffuse ? count >= 32u : (count >= 6u || forceExtStop);
}

// A fixed 10 cm footprint keeps the same address across camera distances.
// Secondary hits reuse indirect lighting only. Direct visibility stays per ray.
const float kSurfaceCellSize = 0.1;

uint PtSurfaceKey(vec3 pos, vec3 normal)
{
    ivec3 cell = ivec3(floor(pos * (1.0 / kSurfaceCellSize) + normal * 0.04));
    return PtRadCacheHash(cell, packSnorm4x8(vec4(round(normal * 16.0) / 16.0, 0.0)), 0);
}

bool PtSurfaceReceiver(GE_HitSurface hit)
{
    return hit.Surf.Roughness >= 0.8 && hit.Surf.Metalness <= 0.05 && hit.Surf.ClearCoat <= 0.0 &&
           hit.TransWeight <= 0.0 && hit.EmissivePeak <= 0.0 && !hit.HasSss && !PtSubmerged() &&
           hit.Surf.SheenWeight <= 0.0 && hit.Surf.FuzzWeight <= 0.0;
}

bool PtReadSurfaceAt(GE_HitSurface hit, vec3 point, out vec3 indirect)
{
    uint key = PtSurfaceKey(point, hit.Surf.N);
    for (uint probe = 0u; probe < kSurfaceProbes; ++probe)
    {
        uint slot = kRadCacheEntries + (((key >> 1u) + probe) & kRadCacheMask);
        if (ge_ptRadCache[slot].KeyAndFrameRgb.x == key && ge_ptRadCache[slot].FrameCountMeta.z >= 16u)
        {
            vec3 diffuse = (1.0 - hit.Fv) * hit.Surf.Albedo * (1.0 - hit.Surf.Metalness);
            indirect = ge_ptRadCache[slot].MeanAndShortR.rgb * diffuse / max(hit.DiffProb, 1e-4);
            return true;
        }
    }
    return false;
}

// Decorrelate primary and reflected indirect estimates across a cache cell. Project the
// offset onto the surface so a flat receiver stays in its own depth layer.
// A missed lookup continues the original bounce with its original RNG state.
bool PtSampleSurfaceIndirect(GE_HitSurface hit, uint pixel, out vec3 indirect)
{
    vec3 n = hit.Surf.N;
    uint h = PcgHash(pixel ^ (uTraceCfg.z * 0x9e3779b9u));
    vec3 offset = vec3(uvec3(h, h >> 10u, h >> 20u) & 1023u) * (1.0 / 512.0) - 1.0;
    vec3 tangent = offset - n * dot(offset, n);
    return PtReadSurfaceAt(hit, hit.HitPos + kSurfaceCellSize * tangent, indirect);
}

// Keep the exact reflected intersection and its direct light.
// Only replace the remaining diffuse path when this receiver has been seen.
bool PtReuseSpecularReceiver(GE_HitSurface hit, uint pixel, vec3 throughput, inout vec3 specular)
{
    if (uFlags.w != 1u || uFlags.y == 0u || uTraceCfg.y != 1u || !PtSurfaceReceiver(hit))
        return false;

    vec3 indirect;
    if (!PtSampleSurfaceIndirect(hit, pixel, indirect))
        return false;

    specular += throughput * indirect;
    return true;
}

bool PtUseLightReservoirs()
{
#ifdef GE_PT_DIRECT_LIGHTS
    return false;
#else
    return (uFlags.z & 2048u) == 0u;
#endif
}

// The history stores lighting divided by the surface tint. Allow small texture
// differences on rough dielectrics and apply the current primary tint at resolve.
// Keep primary visibility current. Only defer secondary work on mature matte
// surfaces. Refresh rough surfaces in coherent 8x4 groups while the camera moves.
// The nearest tap must pass both lobes' stricter-than-resolve checks so the
// normal bilinear history gather always has a contributor on deferred pixels.
bool PtReuseMatteHistory(ivec2 p, vec3 previousHit, vec3 normal, vec3 diffuse, vec3 specular, float roughness)
{
    // Bound the cost of stationary frames already queued when the camera
    // starts moving. Keep tracing visibility and progressively refine both lobes.
    bool stationary = uFlags.w == 0u && roughness >= 0.58 && (uFlags.z & 4u) != 0u;
    if ((!stationary && uFlags.w != 1u) || uFlags.x != 0u || uFlags.y == 0u || (uFlags.z & 17u) != 1u ||
        uTraceCfg.y != 1u || any(notEqual(uPrevDims.xy, uDims.xy)))
        return false;
    uint tile = (uint(p.x) >> 3u) + (uint(p.y) >> 2u) * ((uDims.x + 7u) >> 3u);
    uint phase = PcgHash(tile) ^ (uTraceCfg.z * 5u);
    uint phaseMask = roughness >= 0.8 ? (stationary ? 31u : 127u) : 7u;
    if ((phase & phaseMask) == 0u)
        return false;
    vec2 uv = (vec2(p) + 0.5) / vec2(uDims.xy);
    uint q = uint(p.y) * uDims.x + uint(p.x);
    if (!stationary)
    {
        vec2 prevUv;
        if (!ComputePrevUv(uv, previousHit, prevUv))
            return false;
        vec2 prevPixel = prevUv * vec2(uDims.xy);
        if (any(greaterThanEqual(prevPixel, vec2(uDims.xy))) ||
            distance(prevPixel, vec2(p) + 0.5) > 48.0)
            return false;
        q = uint(prevPixel.y) * uDims.x + uint(prevPixel.x);
    }
    vec4 surface = ge_ptPrevGuide[q].Surface;
    float depth = length(previousHit - uPrevCameraPos.xyz);
    // Stay inside both resolve lobes' acceptance bounds. The nearest tap
    // must contribute to both histories when we defer direct shading.
    if (surface.w <= 0.0 || dot(surface.xyz, normal) < 0.93 ||
        abs(surface.w - depth) > 0.018 * depth ||
        distance(PtMaterialLobe(ge_ptPrevGuide[q].Material, 0u).rgb, diffuse) > 0.25 ||
        distance(PtMaterialLobe(ge_ptPrevGuide[q].Material, 1u), vec4(specular, roughness)) > 0.14)
        return false;
    vec4 d = PtPreviousMoments(q, 0u);
    vec4 s = PtPreviousMoments(q, 1u);
    if (stationary)
    {
        bool settled = min(d.z, s.z) >= 96.0 && d.w == 0.0 && s.w == 0.0;
        if (!settled || abs(surface.w - depth) >= 0.002 * depth)
            return false;
        float alignment = dot(surface.xyz, normal);
        float change = distance(PtMaterialLobe(ge_ptPrevGuide[q].Material, 0u).rgb, diffuse);
        if (roughness >= 0.8 && alignment > 0.999 && change < 0.01)
            return true;
        // For textured or less rough receivers require low standard error
        // in both lobes. Compare squared errors to avoid two square roots.
        // The rotating refresh above still samples these surfaces.
        vec2 means = vec2(d.x, s.x);
        vec2 variance = max(vec2(d.y, s.y) - means * means, vec2(0.0));
        vec2 error = 0.03 * means + 0.005;
        return alignment > 0.995 && change < 0.04 &&
               all(lessThanEqual(variance, error * error * vec2(d.z, s.z)));
    }
    // Only fully supported rough surfaces can carry a longer history.
    // Keep the existing refresh cadence at boundaries and on young histories.
    bool mature = roughness >= 0.85 && d.z >= 24.0 && s.z >= 12.0 && d.w == 0.0 && s.w == 0.0 &&
                  dot(surface.xyz, normal) > 0.995 && abs(surface.w - depth) < 0.01 * depth;
    float ageLimit = mature ? 95.0 : (roughness >= 0.8 ? 47.0 : 7.0);
    // Check relative standard error before retaining a young, noisy estimate.
    if (roughness >= 0.8 && d.z < 16.0)
    {
        float variance = max(0.0, d.y - d.x * d.x);
        float tolerance = 0.1 * d.x + 0.02;
        if (variance > tolerance * tolerance * d.z)
            return false;
    }
    return (mature || (phase & 63u) != 0u) &&
           min(d.z, s.z) >= 8.0 && min(d.w, s.w) >= 0.0 && max(d.w, s.w) < 0.5 &&
           float(ge_ptPrevReservoirs[q].SampleAndCounts.y >> 24u) < ageLimit;
}

bool PtReuseMatteLighting(ivec2 p, GE_HitSurface hit, vec3 normal, vec3 diffuse, vec3 specular, float roughness)
{
    if (roughness < 0.58 || hit.Surf.Metalness > 0.05 || hit.Surf.ClearCoat > 0.0 ||
        hit.TransWeight > 0.0 || hit.EmissivePeak > 0.0 || hit.HasSss || PtSubmerged() ||
        hit.Surf.SheenWeight > 0.0 || hit.Surf.FuzzWeight > 0.0)
        return false;

    return PtReuseMatteHistory(p, hit.PrevHitPos, normal, diffuse, specular, roughness);
}

#ifndef GE_PT_RT_PIPELINE
// The motion clamp reads only traced neighbors. Reuse the GI surface tile
// while other lanes may still be sampling it. Its negative depth for inactive
// lanes agrees with the validity flag on the lighting samples.
void PtPublishMotionTile(uint lid, bool useRestirGi, bool traceThisPixel, vec3 hit, float depth,
                         vec3 normal, float roughness, vec3 diffuse, vec3 specular)
{
    if (!useRestirGi)
    {
        s_WgPosD[lid] = vec4(hit, traceThisPixel ? depth : -1.0);
        s_WgNormR[lid] = vec4(normal, roughness);
    }
    float valid = (traceThisPixel && depth > 0.0) ? 1.0 : -1.0;
    s_WgDiffOut[lid] = vec4(diffuse, valid);
    s_WgSpecOut[lid] = vec4(specular, valid);
    memoryBarrierShared();
    barrier();
}

void PtBoxClampMotionHistory(
    vec3 gNormal,
    float gDepth,
    float totalDiffW,
    float totalSpecW,
    inout vec3 histDiffRgb,
    inout vec3 histSpecRgb,
    out bool outHasBox,
    out float outBoxDiffLum,
    out float outBoxSpecLum)
{
    outHasBox = false;
    outBoxDiffLum = 0.0;
    outBoxSpecLum = 0.0;
    ivec2 lp = ivec2(gl_LocalInvocationID.xy);
    vec3 sumD = vec3(0.0), sumD2 = vec3(0.0);
    vec3 sumS = vec3(0.0), sumS2 = vec3(0.0);
    float boxCnt = 0.0;
    for (int dy = -1; dy <= 1; ++dy)
    {
        for (int dx = -1; dx <= 1; ++dx)
        {
            ivec2 np = lp + ivec2(dx, dy);
            if (np.x < 0 || np.y < 0 || np.x >= 8 || np.y >= 4)
                continue;
            uint nLid = uint(np.y) * 8u + uint(np.x);
            vec4 nPosD = s_WgPosD[nLid];
            if (nPosD.w <= 0.0 || s_WgDiffOut[nLid].w <= 0.0)
                continue;
            if (dot(gNormal, s_WgNormR[nLid].xyz) < 0.85 || abs(gDepth - nPosD.w) > max(0.10 * gDepth, 0.10))
                continue;
            vec3 cD = s_WgDiffOut[nLid].rgb;
            vec3 cS = s_WgSpecOut[nLid].rgb;
            sumD += cD;
            sumD2 += cD * cD;
            sumS += cS;
            sumS2 += cS * cS;
            boxCnt += 1.0;
        }
    }
    if (boxCnt >= 3.0)
    {
        vec3 meanD = sumD / boxCnt;
        vec3 meanS = sumS / boxCnt;
        outHasBox = true;
        outBoxDiffLum = Luminance(meanD);
        outBoxSpecLum = Luminance(meanS);
        if (totalDiffW > 1e-4)
        {
            vec3 stdD = sqrt(max(vec3(0.0), (sumD2 / boxCnt) - meanD * meanD));
            histDiffRgb = clamp(histDiffRgb, max(vec3(0.0), meanD - 3.5 * stdD), meanD + 3.5 * stdD + vec3(0.05));
        }
        if (totalSpecW > 1e-4)
        {
            vec3 stdS = sqrt(max(vec3(0.0), (sumS2 / boxCnt) - meanS * meanS));
            histSpecRgb = clamp(histSpecRgb, max(vec3(0.0), meanS - 3.5 * stdS), meanS + 3.5 * stdS + vec3(0.05));
        }
    }
}
#endif // !GE_PT_RT_PIPELINE

void PtAccumulateMotionLobe(
    vec3 frameVal,
    float curLum,
    vec3 histRgb,
    float histCount,
    vec2 histMom,
    bool stableHistory,
    float maxHist,
    bool isSpec,
    bool stableMirror,
    bool hasBox,
    float boxLum,
    out vec3 outMean,
    out float outCount,
    out float outM1,
    out float outM2,
    out float outGrad)
{
    if (stableHistory)
    {
        // Limit the influence of resampled history without treating a noisy
        // individual path as a change in illumination.
        vec4 prior = vec4(histRgb, min(histCount, 95.0));
        PtAccumulateStaticLobe(frameVal, curLum, prior, vec4(histMom, 0.0, 0.0), isSpec,
                               outMean, outCount, outM1, outM2);
        outGrad = 0.0;
        return;
    }
    float hStd = sqrt(max(0.0, histMom.y - histMom.x * histMom.x));
    if (histCount >= 3.0)
    {
        float hLum = max(histMom.x, 0.05);
        float cap = hLum + max(4.0 * hStd, 1.5 * hLum + 0.5);
        if (curLum > cap && curLum > 1e-4)
        {
            frameVal *= (cap / curLum);
            curLum = cap;
        }
    }
    float gradRefLum = hasBox ? boxLum : curLum;
    // A one-sample fluctuation should not flush valid reprojected history.
    // The local mean is less noisy than a single path. Bound the allowance
    // so even a high-variance history responds to a large lighting change.
    float scale = max(max(gradRefLum, histMom.x), 0.08);
    float noise = histCount >= 3.0 ? min(hStd * (hasBox ? 0.35 : 0.75), 0.30 * scale) : 0.0;
    outGrad = clamp((abs(gradRefLum - histMom.x) - noise) / (scale - noise), 0.0, 1.0);
    outCount = clamp(histCount + 1.0, 1.0, maxHist);
    float minAlpha = isSpec && maxHist <= 24.0 ? 0.0625 : 0.03125;
    // For camera-only motion a noisy indirect sample should not reset a
    // validated diffuse or well-supported mirror history. Keep normal running averages during warmup.
    float maxAlpha = isSpec ? 0.28 : 0.22;
    if ((!isSpec || stableMirror) && uFlags.w == 1u && histCount >= 4.0)
        maxAlpha = max(1.0 / outCount, 0.08);
    float alpha = mix(max(1.0 / outCount, minAlpha), maxAlpha, smoothstep(0.35, 0.90, outGrad));
    outMean = mix(histRgb, frameVal, alpha);
    float mAlpha = max(alpha, isSpec ? 0.12 : 0.10);
    outM1 = mix(histMom.x, curLum, mAlpha);
    outM2 = mix(histMom.y, curLum * curLum, mAlpha);
}

#endif // GE_PATH_TRACE_CORE_GLSL
