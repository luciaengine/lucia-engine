#version 450

#if defined(GE_INSTANCED) && !defined(GE_FOREST_MESH_INSTANCES)
// Instanced path reads the instance-indirection buffer + GPUInstances via
// GL_EXT_buffer_reference with device addresses in push constants,
// leaving set 0 free of per-frame-rotating handles. See instance_io.glsl.
// int64 is needed for the uint64_t buffer-address scalars in the push-const
// block; newer glslang requires it explicitly even when buffer_reference is on.
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
#endif

// Engine-provided vertex adapter for the flexible render pipeline.
//
// Supports:
//   - Optional vertex attributes via #ifdef (HAS_NORMAL, HAS_UV0, HAS_TANGENT, etc.)
//   - Instanced rendering via GE_INSTANCED (SSBO fetch) or push constants (legacy)
//   - Skinned meshes via SKINNED (bone transform in vertex shader)
//   - User vertex modifier hook via HAS_VERTEX_MODIFIER
//
// Binding conventions match VertexLayoutBuilder.h / VertexLocation / VertexBinding.
// Varyings are emitted for all attributes; the fragment adapter reads what it needs.

#ifdef GE_MOTION_VECTORS
#if !defined(GE_VERTEX_DEFORMATION) && !defined(GE_PARALLAX_SILHOUETTE)
#error "GE_MOTION_VECTORS needs a vertex modifier. A rigid surface's motion is an instance transform delta and the per-instance mover pass already writes it exactly; the composed variant exists for the deformation the mover pass cannot reproduce."
#endif
#ifdef HAS_VERTEX_OUTPUT_MODIFIER
#error "GE_MOTION_VECTORS does not support the extended vertex-output modifier form. That form produces world positions and never applies the instance transform, so its previous endpoint has no prevTransform to pair with. Compose the motion variant for the simple vec3 ModifyVertex(vec3, InstanceData) form."
#endif
#endif

// Cross-module raster-position contract: the depth prepass rasterizes eligible
// draws with shadow_depth_shared{,_skinned}.vert and the color pass re-shades
// through a read-only GreaterOrEqual test against that depth, so gl_Position
// must be bit-exact across modules for the same expression chain
// (camera_relative.glsl). Invariant forbids the driver from contracting or
// reassociating the position math differently per module. Declared in every
// shader that reproduces the chain: this adapter, shadow_depth_shared*.vert,
// taa_motion_vectors.vert.
invariant gl_Position;

// --- Vertex inputs (conditional on mesh attributes) ---
// When HAS_VERTEX_OUTPUT_MODIFIER is defined, the modifier declares its own
// vertex inputs (e.g. vec2 aGridPos for terrain). Standard inputs are skipped.

#ifndef HAS_VERTEX_OUTPUT_MODIFIER
layout(location = 0) in vec3 aPosition; // always present (standard path)

#ifdef HAS_NORMAL
layout(location = 1) in vec3 aNormal;
#endif

#ifdef HAS_UV0
layout(location = 2) in vec2 aUV0;
#endif

#ifdef HAS_TANGENT
layout(location = 3) in vec4 aTangent; // xyz = tangent, w = handedness
#endif

#ifdef HAS_COLOR
layout(location = 4) in vec4 aColor;
#endif

#ifdef HAS_UV1
layout(location = 5) in vec2 aUV1;
#endif

#if defined(HAS_UV2) && !defined(GE_USER_PARTICLE_BUFFER)
layout(location = 10) in vec2 aUV2;
#endif

#if defined(HAS_UV3) && !defined(GE_USER_PARTICLE_BUFFER)
layout(location = 11) in vec2 aUV3;
#endif

#if defined(HAS_UV4) && !defined(GE_USER_PARTICLE_BUFFER)
layout(location = 12) in vec2 aUV4;
#endif

#if defined(HAS_UV5) && !defined(GE_USER_PARTICLE_BUFFER)
layout(location = 13) in vec2 aUV5;
#endif

#if defined(HAS_UV6) && !defined(GE_USER_PARTICLE_BUFFER)
layout(location = 14) in vec2 aUV6;
#endif

#if defined(HAS_UV7) && !defined(GE_USER_PARTICLE_BUFFER)
layout(location = 15) in vec2 aUV7;
#endif

#if defined(HAS_SMOOTH_NORMAL) && !defined(HAS_UV7) && !defined(GE_USER_PARTICLE_BUFFER)
layout(location = 15) in vec4 aSmoothNormal;
#endif

#ifdef SKINNED
layout(location = 6) in uvec4 aJoints;
layout(location = 7) in vec4 aWeights;
#ifdef SKINNED_8
layout(location = 8) in uvec4 aJoints1;
layout(location = 9) in vec4 aWeights1;
#endif
#endif
#endif // !HAS_VERTEX_OUTPUT_MODIFIER

// --- Varyings to fragment shader ---
// Locations must match adapter_forward.glsl inputs.

// Alpha-tested surfaces evaluate coverage in separate depth and color passes.
// Centroid interpolation can select different locations after sample rejection,
// so those passes can disagree on opacity and leave sky-filled MSAA samples.
// Keep all surface inputs at pixel center for cutouts, including procedural
// opacity based on world position. Opaque shading uses centroid on desktop;
// GE_COMPAT_PROFILE has no centroid (naga drops the decoration).
//
// The motion variant joins them for the same reason at a different pairing: its
// current endpoint is gl_FragCoord, which is the pixel center, and its previous
// endpoint rides components of these same locations. Centroid there would build
// the delta from two different sample positions on a partially covered pixel.
//
// A surface whose inputs are continuous across its triangles (the terrain) asks for the pixel
// center too: extrapolation past a triangle edge stays on the same field, and a centroid value
// on a partly covered pixel reads a sharp field (a splat border, a shadow edge) off the center.
#ifdef ALPHA_TEST
#define GE_SURFACE_CENTROID
#elif defined(GE_COMPAT_PROFILE)
#define GE_SURFACE_CENTROID
#elif defined(GE_MOTION_VECTORS)
#define GE_SURFACE_CENTROID
#elif defined(GE_SURFACE_INPUTS_AT_PIXEL_CENTER)
#define GE_SURFACE_CENTROID
#else
#define GE_SURFACE_CENTROID centroid
#endif

#ifdef GE_PACK_DEPTH_UV1_X
layout(location = 0) GE_SURFACE_CENTROID out vec3 vDepthUv;
#define vUV0 vDepthUv.xy
#else
layout(location = 0) GE_SURFACE_CENTROID out vec2 vUV0;
#endif

#if defined(HAS_NORMAL) || defined(HAS_VERTEX_OUTPUT_MODIFIER)
  #if defined(GE_PARALLAX_SILHOUETTE) && defined(GE_COMPAT_PROFILE)
layout(location = 1) GE_SURFACE_CENTROID out vec4 vNormalAndMiter;
#define vNormalWS vNormalAndMiter.xyz
#define vParallaxMiterFactor vNormalAndMiter.w
  #else
layout(location = 1) GE_SURFACE_CENTROID out vec3 vNormalWS;
    #ifdef GE_PARALLAX_SILHOUETTE
layout(location = 1, component = 3) GE_SURFACE_CENTROID out float vParallaxMiterFactor;
    #endif
  #endif
#endif

layout(location = 2) GE_SURFACE_CENTROID out vec3 vPosWS;

#ifdef HAS_TANGENT
layout(location = 3) GE_SURFACE_CENTROID out vec4 vTangentWS;
#endif

#ifdef HAS_COLOR
layout(location = 4) GE_SURFACE_CENTROID out vec4 vColor;
#endif

#if defined(HAS_UV1) && !defined(GE_PACK_DEPTH_UV1_X)
layout(location = 5) GE_SURFACE_CENTROID out vec2 vUV1;
#endif

#ifdef GE_SURFACE_BLEND_ID
flat layout(location = 6) out uvec3 vMaterialAndWeathering;
#else
flat layout(location = 6) out uvec2 vMaterialAndWeathering;
#endif

#ifdef GE_USER_PARTICLE_BUFFER
layout(location = 7) out vec4 vCustom0; // ribbon endpoint colors interpolate
#else
flat layout(location = 7) out vec4 vCustom0;
#endif

// Instance flags (bit0=castShadows, bit1=receiveShadows) at 14, above vUV2..vUV7 at 8..13: the whole word.
// Under GE_LOD_CROSSFADE: flag bits 0..15 and the fade code in bits 24..31 (GE_LodFadePackVarying),
// without the world tag (flag bits 16..31): no fragment stage reads the tag.
#if defined(GE_MASK_COVERAGE_SEED) && defined(GE_COMPAT_PROFILE)
// WGSL has no component qualifier: the flags (.x) and the mask coverage seed (.y) share location 14.
flat layout(location = 14) out uvec2 vInstanceFlagsAndMaskSeed;
#define vInstanceFlags vInstanceFlagsAndMaskSeed.x
#define vMaskCoverageSeed vInstanceFlagsAndMaskSeed.y
#else
flat layout(location = 14) out uint vInstanceFlags;
#endif

#ifdef GE_INDEXED_DEPTH_OWNER
flat layout(location = 14, component = 2) out uint vDepthOwnerSlot;
#endif

#ifdef GE_MASK_COVERAGE_SEED
#include "../Includes/mask_coverage.glsl"
#ifndef GE_COMPAT_PROFILE
flat layout(location = 14, component = 3) out uint vMaskCoverageSeed;
#endif
#endif

// Render-origin-relative world position (Earth-scale precision): PRECISE small-
// magnitude position the fragment shadow receiver projects through the rebased
// ge_shadowVP. Equals vPosWS when the render origin is sector (0,0,0) (near-origin
// scenes), so the shadow path is byte-identical there. location 15 is the last
// guaranteed varying slot (16 total); above the conditional vUV2..vUV7 at 8..13.
layout(location = 15) GE_SURFACE_CENTROID out vec3 vPosRel;

#ifdef GE_MOTION_VECTORS
// The PREVIOUS deformation endpoint's UNJITTERED clip position. The perspective
// divide is per-fragment, so the clip position interpolates and the viewport-UV
// delta is formed in the fragment stage (motion_vector_payload.glsl). The
// current endpoint is not a varying at all: a clip position interpolated to a
// fragment is that fragment's own position, which gl_FragCoord already carries.
//
// The four components below are every smooth component the 0..15 block leaves
// free in EVERY keyword combination — vUV0 (vec2 at 0), vPosWS (vec3 at 2) and
// vPosRel (vec3 at 15) are the three unconditional surface varyings, and a vec4
// is exactly what they leave over. Taking them instead of locations 16 and 17
// keeps the motion variant inside the 16 locations every other variant stays
// inside, so it needs no more varying budget than the depth variant of the same
// material. Each carries its host's GE_SURFACE_CENTROID: components sharing a
// location must agree on interpolation qualification, which glslang enforces.
layout(location = 0, component = 2) GE_SURFACE_CENTROID out vec2 vMotionPrevClipXY;
layout(location = 2, component = 3) GE_SURFACE_CENTROID out float vMotionPrevClipZ;
layout(location = 15, component = 3) GE_SURFACE_CENTROID out float vMotionPrevClipW;
#endif
#if defined(GE_MESH_FIELD_INPUTS) && !defined(HAS_VERTEX_OUTPUT_MODIFIER) && !defined(GE_USER_PARTICLE_BUFFER) && !defined(HAS_UV6) && !defined(HAS_UV7)
#define GE_MESH_FIELD_VARYINGS
layout(location = 12) GE_SURFACE_CENTROID out vec3 vMeshFieldPosition;
layout(location = 13) GE_SURFACE_CENTROID out vec3 vMeshFieldNormal;
#endif


// Locations 8-13 carry one of three sets: the particle varyings, the varyings of a page vertex
// program (GE_THREE_VARYINGS, six vec4 it writes), or vUV2..vUV7.
#if defined(GE_THREE_VARYINGS) && (defined(GE_USER_PARTICLE_BUFFER) || defined(GE_MESH_FIELD_VARYINGS))
#error "GE_THREE_VARYINGS takes locations 8-13, which the particle and mesh field varyings use."
#endif
#if !defined(GE_USER_PARTICLE_BUFFER) && !defined(GE_THREE_VARYINGS)
#define GE_UV2_TO_UV7_VARYINGS
#endif
#ifdef GE_THREE_VARYINGS
layout(location = 8) out vec4 GE_ThreeVarying0;
layout(location = 9) out vec4 GE_ThreeVarying1;
layout(location = 10) out vec4 GE_ThreeVarying2;
layout(location = 11) out vec4 GE_ThreeVarying3;
layout(location = 12) out vec4 GE_ThreeVarying4;
layout(location = 13) out vec4 GE_ThreeVarying5;
#endif

#ifdef GE_USER_PARTICLE_BUFFER
flat layout(location = 8) out vec4 vParticleAnimation;
#if defined(GE_COMPAT_PROFILE)
// WGSL stage interfaces carry only scalars and vectors: the basis travels as its
// three columns, at the three locations the mat3 occupies on the desktop.
flat layout(location = 9) out vec3 vParticleBasis0;
flat layout(location = 10) out vec3 vParticleBasis1;
flat layout(location = 11) out vec3 vParticleBasis2;
#else
flat layout(location = 9) out mat3 vParticleBasis;
#endif
// Location 12 is free under the particle buffer: particles carry no UV6 (see below).
flat layout(location = 12) out float vParticleColorScale;
// Location 13 is free under the particle buffer as well: particles carry no UV7.
flat layout(location = 13) out float vParticleNearFade;
#endif

#if defined(HAS_UV2) && defined(GE_UV2_TO_UV7_VARYINGS)
layout(location = 8) GE_SURFACE_CENTROID out vec2 vUV2;
#endif

#if defined(HAS_UV3) && defined(GE_UV2_TO_UV7_VARYINGS)
layout(location = 9) GE_SURFACE_CENTROID out vec2 vUV3;
#endif

#if defined(HAS_UV4) && defined(GE_UV2_TO_UV7_VARYINGS)
layout(location = 10) GE_SURFACE_CENTROID out vec2 vUV4;
#endif

#if defined(HAS_UV5) && defined(GE_UV2_TO_UV7_VARYINGS)
layout(location = 11) GE_SURFACE_CENTROID out vec2 vUV5;
#endif

#if defined(HAS_UV6) && defined(GE_UV2_TO_UV7_VARYINGS)
layout(location = 12) GE_SURFACE_CENTROID out vec2 vUV6;
#endif

#if defined(HAS_UV7) && defined(GE_UV2_TO_UV7_VARYINGS)
layout(location = 13) GE_SURFACE_CENTROID out vec2 vUV7;
#endif

// --- Engine-provided resources ---

// Vertex modifiers of EITHER form deform against the per-view time block, which
// instance_io.glsl stamps into the InstanceData endpoint (GE_VERTEX_DEFORMATION) —
// so the block is declared before that include. Binding/layout matches
// adapter_forward.glsl, which declares this block unconditionally, so neither
// form adds a binding the descriptor set was not already carrying.
#if defined(HAS_VERTEX_MODIFIER) || defined(HAS_VERTEX_OUTPUT_MODIFIER)
layout(set = 0, binding = 6) uniform LightUBO {
    mat4 uLightVP;
    vec4 uLightDirWorld;
    vec4 uLightColorWorld;
    vec4 uAmbient;
    // xy = the process-wide animation and bounded scroll clocks; zw = this
    // view's endpoint lanes, which ge_StampDeformationClock reads.
    vec4 uTimeParams;
    vec4 uSecondaryCount;
    vec4 uSecondaryDirs[3];
    vec4 uSecondaryColors[3];
#include "../Includes/weather_wind_fields.glsl"
    uvec4 uCollectionEntries[256];
    vec4 uVegetationInteractionCount; // x = active count [0..24], yzw = reserved
    vec4 uVegetationInteractions[72]; // 24 capsules * 3 vec4s (SegmentStartRadius, SegmentEndStrength, DirectionWeight)
} Light;
#define GE_SCENE_WEATHER
#include "../Includes/material_collection.glsl"
#endif

#include "../Includes/instance_io.glsl"

// Camera UBO (consistent with existing composed shaders).
layout(set = 0, binding = 5) uniform CameraUBO {
#include "../Includes/camera_ubo_fields.glsl"
} Cam;
#define GE_HAS_FOLIAGE_SHADOW_VIEWER

// CUSTOM_VERTEX_SHADER supplies its own identity ge_FetchInstanceData (see
// instance_io.glsl) and declares no push-constant block — fully-procedural
// geometry has no per-draw mesh data, and GLSL allows only one PC block per
// stage (which the CBT modifier owns on the graphics side).
#if !defined(GE_INSTANCED) && !defined(CUSTOM_VERTEX_SHADER)
// Push constants (non-instanced path).
layout(push_constant) uniform PC
{
    mat4 uM;  // model matrix
    vec4 uN0; // normal matrix col0 (xyz)
    vec4 uN1; // normal matrix col1 (xyz)
    vec4 uN2; // normal matrix col2 (xyz)
    vec4 uExtra; // material index, skin palette offset, instance flags, LOD crossfade code (uint bits)
} pc;

InstanceData ge_FetchInstanceData()
{
    InstanceData inst;
    inst.modelMatrix = pc.uM;
    inst.normalMatrix = mat3(pc.uN0.xyz, pc.uN1.xyz, pc.uN2.xyz);
    inst.instanceIndex = 0u;
    inst.materialIndex = floatBitsToUint(pc.uExtra.x);
    inst.skinPaletteOffset = floatBitsToUint(pc.uExtra.y);
    inst.flags = 2u | floatBitsToUint(pc.uExtra.z); // receiveShadows on (bit 1), plus the draw's own bits
    inst.packedWeathering = 0u;
    inst.custom0 = vec4(1.0);
#ifdef GE_USER_PARTICLE_BUFFER
    inst.particleVelocityAngle = vec4(0.0);
    inst.particleAnimation = vec4(0.0);
    inst.particleAlignment = 1u;
    inst.particleGeometry = 0u;
#endif
    inst.sector = (floatBitsToUint(pc.uExtra.w) & 1u) != 0u ? floatBitsToInt(vec3(pc.uN0.w, pc.uN1.w, pc.uN2.w)) : ivec3(0);
#ifdef GE_LOD_CROSSFADE
    inst.lodFadeCode = floatBitsToUint(pc.uExtra.w) & ~1u; // set by a draw that fades itself (the forest handoff)
#endif
#ifdef GE_VERTEX_DEFORMATION
    ge_StampDeformationClock(inst);
#endif
    return inst;
}

#ifdef GE_MOTION_VECTORS
// The non-instanced path is a single per-draw push-constant block with no
// history in it, so the previous endpoint keeps this endpoint's transform: its
// motion is the deformation alone, and the scene index is not consulted. Object
// motion on this path belongs to the per-instance mover lane, which carries its
// own previous transform.
mat4 ge_FetchPreviousModelMatrix(uint sceneIdx)
{
    return pc.uM;
}
#endif
#endif

#ifdef GE_MOTION_VECTORS
// The previous endpoint is this frame's InstanceData with exactly two fields
// moved back in time: the transform the instance carried when this view last
// rendered, and the clock that frame deformed at. Everything else — material
// row, instance index, custom payload, sector, fade code — holds the same value
// at both endpoints, which is what stops a per-instance wind phase seeded from
// inst.instanceIndex from sliding between them. It takes the current endpoint
// rather than fetching its own so the instance row and its indirection word are
// read ONCE per vertex: two fields move, and the fetch that produced the other
// twenty already happened.
//
// Defined here rather than in instance_io.glsl because this is the first point
// at which every fetch form's ge_FetchPreviousModelMatrix is in scope: the
// non-instanced form is declared above, not in that file.
InstanceData ge_PreviousEndpoint(InstanceData inst)
{
    inst.modelMatrix = ge_FetchPreviousModelMatrix(inst.instanceIndex);
#ifdef GE_VERTEX_DEFORMATION
    ge_StampPreviousDeformationClock(inst);
#endif
    return inst;
}
#endif

#ifdef GE_SURFACE_BLEND_ID
layout(std430, set = 0, binding = 84) readonly buffer SurfaceBlendIdBuffer
{
    uint uSurfaceBlendIds[];
};
layout(std140, set = 0, binding = 85) uniform SurfaceBlendPassUBO
{
    uvec4 uParams; // x = instanceCount, y = fallbackPacked, z = defaultPreset, w = defaultGroupMask
} SurfaceBlendPass;

uint ge_ResolveSurfaceBlendPacked(uint instanceIdx, uint fallbackSeed)
{
    uint packed = 0u;
#if defined(GE_INSTANCED) && !defined(GE_FOREST_MESH_INSTANCES)
    if (instanceIdx < SurfaceBlendPass.uParams.x)
        packed = uSurfaceBlendIds[instanceIdx];
#endif
    if (packed == 0u)
        packed = SurfaceBlendPass.uParams.y;
    if (packed == 0u && SurfaceBlendPass.uParams.z != 0u)
    {
        uint h = (fallbackSeed + 1u) * 2654435761u;
        uint id = ((h ^ (h >> 16u)) & 0xFFFFu);
        if (id == 0u)
            id = 1u;
        packed = id | ((SurfaceBlendPass.uParams.z & 0x7u) << 16u) |
                 ((SurfaceBlendPass.uParams.w & 0xFFu) << 19u);
    }
    return packed;
}
#endif

// Material data is shared by simple modifiers, compact particle modifiers, and silhouette shell extrusion.
// Particle meshes use the same authored property table for deformation and shading.
#if defined(HAS_VERTEX_MODIFIER) || defined(GE_USER_PARTICLE_BUFFER) || defined(GE_PARALLAX_SILHOUETTE)
struct MaterialData
{
    // Keep the vertex-stage row byte-identical to adapter_forward.glsl and
    // MaterialGpuParams. A shortened param block changes the std430 array
    // stride, so material indices greater than zero read another row's bytes
    // for vertex-modifier parameters such as EZ Tree wind.
#define GE_FIELD(type, name) type name;
#include "../Includes/material_params.glsl"
#undef GE_FIELD
    uint TextureIndices[12];
    vec4 TextureST[12];
    vec4 TextureST2[12];
    uint SamplerIndices[2];
    uint NormalVarianceIndex; // bindless index of the normal map's BC4 variance companion (black when none)
    uint AlbedoCoverageKept; // 1 when the albedo map keeps its alpha coverage in each mip (TextureCook)
    uint VirtualMaterialBundleId; // 0 = conventional textures; >= 1 resolves through VirtualMaterialPageTableBuffer
    uint HeightMaxSlabIndex; // bindless index of the height map's 64x64 max-height slab (white when none)
};

layout(std430, set = 0, binding = 13) readonly buffer MaterialParamsSSBO
{
    MaterialData ge_Materials[];
} MaterialParams;
#include "../Includes/material_row_index.glsl"

MaterialData ge_MatData;
#define Mat ge_MatData
#include "../Includes/material_param_lanes.glsl"
// The composer replaces the marker line with the same GE_Props block the
// fragment adapter gets, so a vertex modifier reads Props.<name> too.
// GE_DECLARED_PROPERTIES
#endif // HAS_VERTEX_MODIFIER || GE_USER_PARTICLE_BUFFER || GE_PARALLAX_SILHOUETTE

// --- Skinning (optional) ---
//
// Uses a shared bone palette atlas SSBO. Each entity's palette starts at
// inst.skinPaletteOffset (in bone-slot units; one slot = 3 vec4 rows in
// the mat3x4 storage layout, see Includes/bone_palette.glsl). Joint
// indices are local to the entity's palette.

#ifdef SKINNED
layout(set = 0, binding = 12) readonly buffer BonePaletteAtlasSSBO
{
    vec4 rows[];
} BonePaletteAtlas;

#if defined(GE_MOTION_VECTORS) && defined(GE_INSTANCED)
#include "../Includes/deformation_motion_skin.glsl"
#endif
#define GE_BONE_PALETTE_READABLE
#include "../Includes/bone_palette.glsl"

void ge_ApplySkinning4(inout vec3 position, inout vec3 normal,
                       uvec4 joints, vec4 weights, uint paletteOffset)
{
    ge_ApplyBonePalette(position, normal, joints, weights, paletteOffset);
}

#ifdef SKINNED_8
void ge_ApplySkinning8(inout vec3 position, inout vec3 normal,
                       uvec4 joints0, vec4 weights0,
                       uvec4 joints1, vec4 weights1,
                       uint paletteOffset)
{
    vec4 r0, r1, r2;
    ge_BlendBonePaletteRows8(paletteOffset, joints0, weights0, joints1, weights1, r0, r1, r2);

    vec4 ph = vec4(position, 1.0);
    position = vec3(dot(r0, ph), dot(r1, ph), dot(r2, ph));
    normal = vec3(dot(r0.xyz, normal), dot(r1.xyz, normal), dot(r2.xyz, normal));
}
#endif

#if defined(GE_MOTION_VECTORS) && defined(GE_INSTANCED)
// The skinned position of the previous endpoint: the vertex skinned with last frame's palette.
// With no pose last frame both endpoints take the current pose, as in the mover lane.
vec3 ge_PreviousSkinnedPosition(uint instanceIndex, vec3 currentSkinned)
{
    uint offset;
    if (!ge_FindPreviousSkinPaletteOffset(instanceIndex, offset) || offset == GE_NO_PREV_SKIN_PALETTE)
        return currentSkinned;
#ifdef SKINNED_8
    return ge_ApplyPrevBonePalettePosition8(aPosition, aJoints, aWeights, aJoints1, aWeights1, offset);
#else
    return ge_ApplyPrevBonePalettePosition(aPosition, aJoints, aWeights, offset);
#endif
}
#endif
#endif

// --- User vertex modifier (optional) ---
//
// Two forms are supported:
//
// 1. Simple (HAS_VERTEX_MODIFIER): position-only modification.
//      vec3 ModifyVertex(vec3 position, InstanceData inst);
//    It may also define GE_VERTEX_MODIFIER_INSTANCE and
//      void ModifyInstance(inout InstanceData inst);
//    which runs once before ModifyVertex, to set inst.custom0 for the fragment stage.
//    GE_VERTEX_MODIFIER_FRAME adds a local-space rotation for normals and tangents.
//
//    A page vertex program (GE_THREE_VERTEX_PROGRAM) is a simple-form modifier that defines
//      vec4 ThreeVertexMain(InstanceData inst);
//    instead of ModifyVertex. It reads three_space.glsl and returns a three.js (GL) clip position,
//    which replaces the engine's. An area-light shadow (Cam.uShadowPass.w < 0) keeps the engine's.
//
// 2. Extended (HAS_VERTEX_OUTPUT_MODIFIER): full vertex output control.
//      void ModifyVertex(inout VertexOutput v, InstanceData inst);
//    The modifier may take `inout InstanceData inst` to set inst.flags.
//    The modifier declares its own vertex inputs and fills position, normal, UV.
//    Used by terrain, water, and other procedural geometry.

#include "../Includes/vertex_output.glsl"

// Camera-relative reconstruction + depth projection helpers (shared with the
// depth/shadow vertex path). Requires the `Cam` CameraUBO block above. Included
// before the modifier, which reads the relative eye (GE_CameraEyeRel).
#include "../Includes/camera_relative.glsl"

#ifdef HAS_VERTEX_OUTPUT_MODIFIER
#include GE_VERTEX_MODIFIER_PATH
#elif defined(HAS_VERTEX_MODIFIER)
#if !defined(GE_COMPAT_PROFILE)
#define GE_SNOW_FIELD_VERTEX 1
#endif
#include GE_VERTEX_MODIFIER_PATH
#endif

#ifdef GE_MOTION_VECTORS
#include "../Includes/deformation_motion_emit.glsl"
#endif

// --- Main ---

void main()
{
#ifdef GE_MESH_FIELD_VARYINGS
    vMeshFieldPosition = aPosition;
#ifdef HAS_NORMAL
    vMeshFieldNormal = aNormal;
#else
    vMeshFieldNormal = vec3(0);
#endif
#endif
#ifdef GE_PROCEDURAL_VERTEX_OUTPUT
    // Procedural output modifiers own their geometry and may use gl_InstanceIndex
    // for non-mesh data such as terrain patch indices.
    InstanceData inst;
    inst.modelMatrix = mat4(1.0);
    inst.normalMatrix = mat3(1.0);
    inst.instanceIndex = 0u;
    inst.materialIndex = 0u;
    inst.skinPaletteOffset = 0u;
    inst.flags = 2u; // procedural path: default receiveShadows on (bit 1)
    inst.packedWeathering = 0u;
    inst.custom0 = vec4(1.0);
#ifdef GE_USER_PARTICLE_BUFFER
    inst.particleVelocityAngle = vec4(0.0);
    inst.particleAnimation = vec4(0.0);
    inst.particleAlignment = 1u;
    inst.particleGeometry = 0u;
#endif
    inst.sector = ivec3(0); // procedural geometry rebases in its own domain (CBT)
#ifdef GE_VERTEX_DEFORMATION
    ge_StampDeformationClock(inst);
#endif
#else
    InstanceData inst = ge_FetchInstanceData();
#endif

#if defined(HAS_VERTEX_MODIFIER) || defined(GE_USER_PARTICLE_BUFFER) || defined(GE_PARALLAX_SILHOUETTE)
    ge_MatData = MaterialParams.ge_Materials[GE_MATERIAL_ROW_INDEX(
        MaterialParams.ge_Materials, inst.materialIndex)];
  #if defined(HAS_VERTEX_MODIFIER) || defined(GE_USER_PARTICLE_BUFFER)
    GE_LoadDeclaredProperties();
  #endif
#endif

    // Clip position, set per path below: camera-relative reconstruction for the
    // standard mesh path; full-world for extended vertex-output modifiers, which
    // own their world positions and rebase in their own domain (e.g. CBT terrain).
    vec4 geClipPos;

#ifdef HAS_VERTEX_OUTPUT_MODIFIER
    // Extended modifier: modifier owns all vertex inputs and fills output.
    // Vertex output modifiers produce world-space positions directly, so
    // the instance model matrix is NOT applied (it would require valid
    // per-draw instance SSBO entries which procedural geometry doesn't have).
    VertexOutput vo = DefaultVertexOutput();
    ModifyVertex(vo, inst);

    if (vo.useSector)
    {
        // Earth-scale (sector, local) vertex (CBT deep decode, terrain S2a): the modifier
        // handed a sector-local position + this vertex's integer world sector. Project it
        // through the mesh path's GE_ClipFromSectorLocal — the clip position is built from
        // the EXACT integer sector delta + a small local offset, so no world-magnitude fp32
        // rounding ever enters the reconstruction. vPosWS takes the world position for the
        // world-space fragment inputs (lighting/fog): the modifier's own when it sets one, else
        // the recomposed full world. vPosRel is the precise render-origin-relative shadow
        // receiver position.
        vec3 fullWorldPos;
        geClipPos = GE_ClipFromSectorLocal(vo.position, vo.sector, fullWorldPos, vPosRel);
        vPosWS = GE_SectorVertexWorldPosition(vo, fullWorldPos);
    }
    else
    {
        vec4 worldPos = vec4(vo.position, 1.0);
        vPosWS = worldPos.xyz;
        // Vertex-output modifiers (terrain, water) own their world positions; they carry
        // no per-instance sector, so they subtract the render origin here and project the
        // small camera-relative position through the rebased view-proj. vPosRel is the
        // render-origin-relative receiver position the fragment shadow path projects
        // through the rebased ge_shadowVP.
        geClipPos = GE_ClipFromWorld(worldPos.xyz, vPosRel);
    }
    vNormalWS = normalize(vo.normal);
#ifdef GE_PARALLAX_SILHOUETTE
    vParallaxMiterFactor = 0.0;
#endif
    vUV0 = vo.uv0;
    vCustom0 = vo.custom0;
#ifdef GE_USER_PARTICLE_BUFFER
    vParticleAnimation = vo.particleAnimation;
#if defined(GE_COMPAT_PROFILE)
    vParticleBasis0 = vo.particleBasis[0];
    vParticleBasis1 = vo.particleBasis[1];
    vParticleBasis2 = vo.particleBasis[2];
#else
    vParticleBasis = vo.particleBasis;
#endif
    vParticleColorScale = vo.particleColorScale;
    vParticleNearFade = vo.particleNearFade;
    // Extended modifiers skip the shared mesh-attribute output assignments.
    // Particle color is per instance, and its material uses atlas UV0 only.
#ifdef HAS_COLOR
    vColor = vec4(1.0);
#endif
#ifdef HAS_TANGENT
    vTangentWS = vec4(vo.particleBasis[0], 1.0);
#endif
#ifdef HAS_UV1
    vUV1 = vo.uv0;
#endif
#endif

#else
    // Standard path: read from vertex attributes.
    vec3 localPos = aPosition;

#ifdef HAS_NORMAL
    vec3 localNormal = aNormal;
#else
    vec3 localNormal = vec3(0.0, 1.0, 0.0);
#endif

    // Apply skinning in local space before world transform.
#ifdef SKINNED
#ifdef SKINNED_8
    ge_ApplySkinning8(localPos, localNormal, aJoints, aWeights, aJoints1, aWeights1, inst.skinPaletteOffset);
#else
    ge_ApplySkinning4(localPos, localNormal, aJoints, aWeights, inst.skinPaletteOffset);
#endif
#endif

#ifdef GE_THREE_SPACE_GLSL
    ge_ThreeBeginVertex(localPos, localNormal, inst);
#endif

    // Outward silhouette shell extrusion in local space along welded angle-weighted miter normals.
#ifdef GE_PARALLAX_SILHOUETTE
    float geParallaxMiterFactor = 0.0;
    {
        float reliefDepthVS = Mat.uParams16.y;
        float shellBiasVS = clamp(Mat.uParams3.w, 0.0, 1.0);
        if (reliefDepthVS > 0.0 && shellBiasVS > 0.0)
        {
            float flatCapVS = clamp(Mat.uParams4.x, 0.0, 1.0);
#if defined(HAS_SMOOTH_NORMAL) && !defined(HAS_UV7) && !defined(GE_USER_PARTICLE_BUFFER)
            vec3 miterVecVS = aSmoothNormal.xyz;
            float metersPerUvVS = max(aSmoothNormal.w, 0.0);
#else
            float nLenSqVS = dot(localNormal, localNormal);
            vec3 miterVecVS = nLenSqVS > 1.0e-12 ? localNormal * inversesqrt(nLenSqVS) : vec3(0.0, 1.0, 0.0);
            float metersPerUvVS = 1.0;
#endif
            // heightMap occupies texture slot 6 on standard_pbr.
            float hDetVS = Mat.TextureST[6].x * Mat.TextureST2[6].y - Mat.TextureST[6].y * Mat.TextureST2[6].x;
            float shellMetresVS = reliefDepthVS * shellBiasVS * metersPerUvVS * inversesqrt(max(abs(hDetVS), 1.0e-6));
            vec3 appliedMiterVS = vec3(miterVecVS.x, miterVecVS.y * (1.0 - flatCapVS), miterVecVS.z);
            localPos += appliedMiterVS * shellMetresVS;
            geParallaxMiterFactor = clamp((length(miterVecVS) - 1.0) / 0.7320508, 0.0, 1.0);
        }
    }
#endif

    // Simple vertex modifier (operates in local space).
#if defined(HAS_VERTEX_MODIFIER) && !defined(GE_THREE_VERTEX_PROGRAM)
#ifdef GE_VERTEX_MODIFIER_INSTANCE
    // A modifier that defines GE_VERTEX_MODIFIER_INSTANCE sets per-instance data (custom0) for
    // every endpoint and for the fragment stage, before it moves the vertex.
    ModifyInstance(inst);
#endif
#ifdef GE_MOTION_VECTORS
    // The previous endpoint, evaluated before the current one overwrites the
    // shared pre-modifier vertex. A skinned vertex takes last frame's pose, so
    // the delta holds the pose, the modifier and the instance transform.
    InstanceData gePrevInst = ge_PreviousEndpoint(inst);
#if defined(SKINNED) && defined(GE_INSTANCED)
    vec3 gePrevLocalPos = ModifyVertex(ge_PreviousSkinnedPosition(inst.instanceIndex, localPos), gePrevInst);
#else
    vec3 gePrevLocalPos = ModifyVertex(localPos, gePrevInst);
#endif
#endif
#ifdef GE_VERTEX_MODIFIER_FRAME
    mat3 modifierRotation;
    localPos = ModifyVertexFrame(localPos, inst, modifierRotation);
    localNormal = modifierRotation * localNormal;
#else
    localPos = ModifyVertex(localPos, inst);
#endif
#elif defined(GE_MOTION_VECTORS) && defined(GE_PARALLAX_SILHOUETTE)
    InstanceData gePrevInst = ge_PreviousEndpoint(inst);
    vec3 gePrevLocalPos = localPos;
#endif

    // Transform to sector-local world space, then reconstruct the camera-relative
    // clip position. vPosWS stays FULL world for the fragment stage (lighting /
    // shadows / fog are world-space this slice).
    vec4 sectorLocalWorldPos = inst.modelMatrix * vec4(localPos, 1.0);
#if defined(GE_MOTION_VECTORS) && defined(GE_THREE_VERTEX_PROGRAM)
    // A page vertex program has no previous position: the pixel reprojects from its depth.
    ge_EmitNoPreviousDeformationEndpoint();
#elif defined(GE_MOTION_VECTORS)
    ge_EmitPreviousDeformationEndpoint(
        (gePrevInst.modelMatrix * vec4(gePrevLocalPos, 1.0)).xyz, inst.sector,
        inst.instanceIndex);
#endif
    vec3 fullWorldPos;
    vec3 relWorldPos;
    geClipPos = GE_ClipFromSectorLocal(sectorLocalWorldPos.xyz, inst.sector, fullWorldPos, relWorldPos);
    vPosWS = fullWorldPos;
    vPosRel = relWorldPos;
#ifdef GE_THREE_VERTEX_PROGRAM
    // The fragment's world position stays the mesh's: the program moves only the clip position. The program
    // runs in every pass, so it writes its varyings, but an area-light shadow's distance depth is no clip
    // matrix that a GL clip position converts to: that pass draws the mesh where the engine puts it.
    vec4 geThreeClipPos = ThreeVertexMain(inst);
    if (Cam.uShadowPass.w >= 0.0)
        geClipPos = GE_ThreeEngineClip(geThreeClipPos);
#endif

#ifdef HAS_NORMAL
    vNormalWS = normalize(inst.normalMatrix * localNormal);
  #ifdef GE_PARALLAX_SILHOUETTE
    vParallaxMiterFactor = geParallaxMiterFactor;
  #endif
#endif

#if defined(GE_VERTEX_MODIFIER_UV0)
    vUV0 = ModifiedVertexUv0();
#elif defined(HAS_UV0)
    vUV0 = aUV0;
#else
    vUV0 = vec2(0.0);
#endif
    vCustom0 = inst.custom0;
#endif // HAS_VERTEX_OUTPUT_MODIFIER

    // Per-instance flags to the fragment stage (receiveShadows gate). Both paths.
#ifdef GE_INDEXED_DEPTH_OWNER
    vDepthOwnerSlot = uint(gl_InstanceIndex);
#endif
#ifdef GE_MASK_COVERAGE_SEED
    vMaskCoverageSeed = GE_MaskCoverageSeed(uint(gl_VertexIndex), inst.instanceIndex);
#endif
#ifdef GE_LOD_CROSSFADE
    vInstanceFlags = GE_LodFadePackVarying(inst.flags, inst.lodFadeCode);
#else
    vInstanceFlags = inst.flags;
#endif

    // Shared outputs (both paths).
#ifndef HAS_VERTEX_OUTPUT_MODIFIER
#ifdef HAS_TANGENT
    vec3 localTangent = aTangent.xyz;
#ifdef GE_VERTEX_MODIFIER_FRAME
    localTangent = modifierRotation * localTangent;
#endif
    vTangentWS = vec4(normalize(mat3(inst.modelMatrix) * localTangent), aTangent.w);
#endif

#ifdef HAS_COLOR
    vColor = aColor;
#endif

#ifdef HAS_UV1
#ifdef GE_PACK_DEPTH_UV1_X
    vDepthUv.z = aUV1.x;
#else
    vUV1 = aUV1;
#endif
#endif

#if defined(HAS_UV2) && defined(GE_UV2_TO_UV7_VARYINGS)
    vUV2 = aUV2;
#endif

#if defined(HAS_UV3) && defined(GE_UV2_TO_UV7_VARYINGS)
    vUV3 = aUV3;
#endif

#if defined(HAS_UV4) && defined(GE_UV2_TO_UV7_VARYINGS)
    vUV4 = aUV4;
#endif

#if defined(HAS_UV5) && defined(GE_UV2_TO_UV7_VARYINGS)
    vUV5 = aUV5;
#endif

#if defined(HAS_UV6) && defined(GE_UV2_TO_UV7_VARYINGS)
    vUV6 = aUV6;
#endif

#if defined(HAS_UV7) && defined(GE_UV2_TO_UV7_VARYINGS)
    vUV7 = aUV7;
#endif
#endif // !HAS_VERTEX_OUTPUT_MODIFIER

#ifdef GE_SURFACE_BLEND_ID
    vMaterialAndWeathering = uvec3(
        inst.materialIndex, inst.packedWeathering,
        ge_ResolveSurfaceBlendPacked(inst.instanceIndex, inst.instanceIndex ^ (inst.materialIndex * 73856093u)));
#else
    vMaterialAndWeathering = uvec2(inst.materialIndex, inst.packedWeathering);
#endif

    gl_Position = geClipPos;
}
