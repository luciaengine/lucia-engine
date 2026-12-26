// Vertex modifier: Vertex Animation Texture (VAT) for instanced crowds.
// Clean-room GLSL 450 implementation matching GameEngine::Animation::VertexAnimationTexture.
//
// Design reference:
//   https://blueprintbin.com/vertex-animation-textures (MIT, clean-room)
//
// Texture slot conventions:
//   - PairedTextures mode (vatAtlasParams.z == 0):
//       Mat.TextureIndices[2] -> position RGBA atlas (width x height)
//       Mat.TextureIndices[3] -> normal RGBA atlas   (width x height; RG holds octahedral normal when oct enabled)
//   - PackedSingleAtlas mode (vatAtlasParams.z > 0):
//       Mat.TextureIndices[2] -> single packed RGBA atlas; positions at row [0, totalFrames),
//                                normals at row [normalRowOffset, normalRowOffset + totalFrames)
//
// @property vec4 vatBoundsMin "VAT Bounds Min (xyz) & Position Mode (w: 0=abs, 1=delta)" default=0,0,0,0 group=VAT
// @property vec4 vatBoundsMax "VAT Bounds Max (xyz) & Oct Normal (w: 1=oct, 0=xyz)" default=1,1,1,1 group=VAT
// @property vec4 vatAtlasParams "VAT Atlas (texW, texH, normalRowOffset, isUNorm8)" default=1,1,0,0 group=VAT
// @property vec4 vatClipParams "VAT Clip (startFrame, frameCount, durationSec, loop)" default=0,1,1,1 group=VAT
// @property vec4 vatInstanceDefaults "VAT Defaults (speed, phaseOffset, blendWeight, useCustom0)" default=1,0,1,0 group=VAT

#ifndef GE_VAT_CROWD_GLSL
#define GE_VAT_CROWD_GLSL

#include "Includes/octahedral_normal.glsl"
#include "Includes/bindless_textures.glsl"

// Exact std140/std430 mirror of C++ GameEngine::Animation::VatInstanceParams (16 bytes).
struct GE_VatInstanceParams
{
    uint clipIndex;
    float phaseOffset;
    float playbackSpeed;
    float blendWeight;
};

struct GE_VatFrameCursor
{
    int frameA;
    int frameB;
    float blend;
};

// Mirrors GameEngine::Animation::ComputeVatFrameCursor.
GE_VatFrameCursor GE_VatComputeFrameCursor(
    vec4 clipParams,
    float timeSeconds,
    float phaseOffset,
    float playbackSpeed)
{
    GE_VatFrameCursor cursor;
    int startFrame = int(max(clipParams.x, 0.0));
    int frameCount = int(max(clipParams.y, 1.0));
    float duration = max(clipParams.z, 0.0);
    bool isLoop = clipParams.w >= 0.5;

    cursor.frameA = startFrame;
    cursor.frameB = startFrame;
    cursor.blend = 0.0;

    if (frameCount <= 1 || duration <= 0.0)
        return cursor;

    float u = (timeSeconds * playbackSpeed + phaseOffset) / duration;
    if (isLoop)
    {
        float wrapped = u - floor(u);
        float framePos = wrapped * float(frameCount);
        float baseFrame = floor(framePos);
        int idxA = int(baseFrame) % frameCount;
        int idxB = (idxA + 1) % frameCount;
        cursor.frameA = startFrame + idxA;
        cursor.frameB = startFrame + idxB;
        cursor.blend = framePos - baseFrame;
    }
    else
    {
        float clamped = clamp(u, 0.0, 1.0);
        float framePos = clamped * float(frameCount - 1);
        float baseFrame = floor(framePos);
        int idxA = clamp(int(baseFrame), 0, frameCount - 1);
        int idxB = min(idxA + 1, frameCount - 1);
        cursor.frameA = startFrame + idxA;
        cursor.frameB = startFrame + idxB;
        cursor.blend = framePos - baseFrame;
    }
    return cursor;
}

vec4 GE_VatFetchPositionTexel(ivec2 pixel)
{
#ifdef GE_COMPAT_PROFILE
    return texelFetch(sampler2D(ge_MaterialTextures2, ge_MaterialSamplers2), pixel, 0);
#else
    return texelFetch(ge_BindlessTextures[nonuniformEXT(Mat.TextureIndices[2])], pixel, 0);
#endif
}

vec4 GE_VatFetchNormalTexel(ivec2 pixel, bool isPackedAtlas)
{
#ifdef GE_COMPAT_PROFILE
    if (isPackedAtlas)
        return texelFetch(sampler2D(ge_MaterialTextures2, ge_MaterialSamplers2), pixel, 0);
    return texelFetch(sampler2D(ge_MaterialTextures3, ge_MaterialSamplers3), pixel, 0);
#else
    uint texIdx = isPackedAtlas ? Mat.TextureIndices[2] : Mat.TextureIndices[3];
    return texelFetch(ge_BindlessTextures[nonuniformEXT(texIdx)], pixel, 0);
#endif
}

vec3 GE_VatDecodePosition(vec3 raw, vec4 boundsMin, vec4 boundsMax, bool isUNorm8)
{
    if (isUNorm8)
        return boundsMin.xyz + raw * (boundsMax.xyz - boundsMin.xyz);
    return raw;
}

vec3 GE_VatDecodeNormal(vec4 raw, bool useOctahedral, bool isUNorm8)
{
    vec3 n;
    if (useOctahedral)
    {
        n = GE_OctDecode(clamp(raw.xy, vec2(0.0), vec2(1.0)));
    }
    else if (isUNorm8)
    {
        n = raw.xyz * 2.0 - 1.0;
    }
    else
    {
        n = raw.xyz;
    }
    float lenSq = dot(n, n);
    return lenSq > 1e-12 ? n * inversesqrt(lenSq) : vec3(0.0, 1.0, 0.0);
}

mat3 GE_VatAlignRotation(vec3 fromUnit, vec3 toUnit)
{
    float c = dot(fromUnit, toUnit);
    if (c > 0.9999)
        return mat3(1.0);
    if (c < -0.9999)
    {
        vec3 ortho = abs(fromUnit.x) < 0.9 ? vec3(1.0, 0.0, 0.0) : vec3(0.0, 1.0, 0.0);
        vec3 axis = normalize(cross(fromUnit, ortho));
        return mat3(
            2.0 * axis.x * axis.x - 1.0, 2.0 * axis.x * axis.y,       2.0 * axis.x * axis.z,
            2.0 * axis.x * axis.y,       2.0 * axis.y * axis.y - 1.0, 2.0 * axis.y * axis.z,
            2.0 * axis.x * axis.z,       2.0 * axis.y * axis.z,       2.0 * axis.z * axis.z - 1.0);
    }
    vec3 v = cross(fromUnit, toUnit);
    float k = 1.0 / (1.0 + c);
    return mat3(
        1.0 - k * (v.y * v.y + v.z * v.z), k * v.x * v.y + v.z,               k * v.x * v.z - v.y,
        k * v.x * v.y - v.z,               1.0 - k * (v.x * v.x + v.z * v.z), k * v.y * v.z + v.x,
        k * v.x * v.z + v.y,               k * v.y * v.z - v.x,               1.0 - k * (v.x * v.x + v.y * v.y));
}

void GE_VatSampleVertex(
    int vertexIndex,
    float timeSeconds,
    float phaseOffset,
    float playbackSpeed,
    float blendWeight,
    vec3 bindPosition,
    out vec3 outPosition,
    out vec3 outNormal)
{
    int texW = max(int(Props.vatAtlasParams.x), 1);
    int texH = max(int(Props.vatAtlasParams.y), 1);
    int normalRowOffset = int(max(Props.vatAtlasParams.z, 0.0));
    bool isPackedAtlas = normalRowOffset > 0;
    bool isUNorm8 = Props.vatAtlasParams.w >= 0.5;
    bool isDelta = Props.vatBoundsMin.w >= 0.5;
    bool useOctahedral = Props.vatBoundsMax.w >= 0.5;

    int vx = clamp(vertexIndex, 0, texW - 1);
    GE_VatFrameCursor cursor = GE_VatComputeFrameCursor(
        Props.vatClipParams, timeSeconds, phaseOffset, playbackSpeed);
    int fyA = clamp(cursor.frameA, 0, texH - 1);
    int fyB = clamp(cursor.frameB, 0, texH - 1);

    vec3 posA = GE_VatDecodePosition(
        GE_VatFetchPositionTexel(ivec2(vx, fyA)).xyz,
        Props.vatBoundsMin, Props.vatBoundsMax, isUNorm8);
    vec3 posB = GE_VatDecodePosition(
        GE_VatFetchPositionTexel(ivec2(vx, fyB)).xyz,
        Props.vatBoundsMin, Props.vatBoundsMax, isUNorm8);
    vec3 animPos = mix(posA, posB, cursor.blend);
    if (isDelta)
        animPos = bindPosition + animPos;

    int nyA = clamp(cursor.frameA + normalRowOffset, 0, texH - 1);
    int nyB = clamp(cursor.frameB + normalRowOffset, 0, texH - 1);
    vec3 normA = GE_VatDecodeNormal(
        GE_VatFetchNormalTexel(ivec2(vx, nyA), isPackedAtlas),
        useOctahedral, isUNorm8);
    vec3 normB = GE_VatDecodeNormal(
        GE_VatFetchNormalTexel(ivec2(vx, nyB), isPackedAtlas),
        useOctahedral, isUNorm8);
    vec3 blendedNorm = mix(normA, normB, cursor.blend);
    float normLenSq = dot(blendedNorm, blendedNorm);
    outNormal = normLenSq > 1e-12 ? blendedNorm * inversesqrt(normLenSq) : vec3(0.0, 1.0, 0.0);

    outPosition = mix(bindPosition, animPos, clamp(blendWeight, 0.0, 1.0));
}

#define GE_VERTEX_MODIFIER_FRAME

vec3 ModifyVertexFrame(vec3 position, InstanceData inst, out mat3 rotation)
{
    rotation = mat3(1.0);
#ifdef GE_VERTEX_DEFORMATION
    float timeSeconds = inst.deformationTimeSeconds;
#else
    float timeSeconds = 0.0;
#endif
    bool useCustom0 = Props.vatInstanceDefaults.w >= 0.5;
    float playbackSpeed = useCustom0 ? inst.custom0.y : Props.vatInstanceDefaults.x;
    float phaseOffset = useCustom0 ? inst.custom0.x : Props.vatInstanceDefaults.y;
    float blendWeight = useCustom0 ? inst.custom0.z : Props.vatInstanceDefaults.z;

    vec3 outPos;
    vec3 outNormal;
    GE_VatSampleVertex(
        gl_VertexIndex,
        timeSeconds,
        phaseOffset,
        playbackSpeed,
        blendWeight,
        position,
        outPos,
        outNormal);

#ifdef HAS_NORMAL
    float baseLenSq = dot(aNormal, aNormal);
    vec3 baseNormal = baseLenSq > 1e-12 ? aNormal * inversesqrt(baseLenSq) : vec3(0.0, 1.0, 0.0);
    rotation = GE_VatAlignRotation(baseNormal, outNormal);
#endif
    return outPos;
}

vec3 ModifyVertex(vec3 position, InstanceData inst)
{
    mat3 rotation;
    return ModifyVertexFrame(position, inst, rotation);
}

#endif // GE_VAT_CROWD_GLSL
