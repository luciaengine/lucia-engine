// CBT terrain surface (plan §8 C4/C6). Implements EvaluateSurface() for the CBT
// material adapter pipeline. C6 brings full splatmap parity with the CDLOD surface:
// it samples the SAME RGBA8 splatmap + per-layer albedo/roughness the CDLOD path binds
// (from the shared TerrainParams SSBO the extraction system fills — renderer-blind),
// blended by the CDLOD splat blend formula (terrain_surface.glsl, deleted at the C6
// cutover — see git history), so a painted terrain reads identically. The pre-baked terrain
// normalmap is still sampled per-pixel (bindless index via custom0.w), matching C4.
//
// CBT is single-terrain (terrain 0 — plan §8 C4), so the surface reads terrains[0];
// the vertex modifier's custom0.x carries the bisector slot (debug), not a terrain
// index. The TerrainParams SSBO rides set 2 (binding 1) — the same DrawBindings route
// terrain uses — resolved by MaterialBinder by the reflected block name.
//
// Inputs from cbt_vertex_modifier.glsl:
//   sIn.positionWS = displaced world position
//   sIn.uv0        = terrain UV [0,1] (splatmap + normalmap lookup)
//   sIn.custom0.w  = terrain normalmap bindless index (0 = none)

#extension GL_EXT_nonuniform_qualifier : require
#ifndef GE_CBT_DONT_UNROLL
#if !defined(GE_COMPAT_PROFILE) && !defined(GE_WGSL_COOK)
#extension GL_EXT_control_flow_attributes : require
#define GE_CBT_DONT_UNROLL [[dont_unroll]]
#else
#define GE_CBT_DONT_UNROLL
#endif
#endif

// The terrain's inputs are continuous across its facets, so it reads them at the pixel center
// (MaterialKeyword::SurfaceInputsAtPixelCenter). A centroid input moves off the center on a partly
// covered MSAA pixel: the splat and the shadow then read another place, a line along each facet edge.
#if defined(GE_SURFACE_INPUTS_AT_CENTROID)
#error "cbt_surface.glsl: register the terrain material with MaterialKeyword::SurfaceInputsAtPixelCenter"
#endif

// Global bindless arrays + GE_BTEX — single declaration site (guarded include).
#include "Includes/bindless_textures.glsl"
// GE_ViewOrigin: the origin of positionRelWS in the view's own passes.
#include "Includes/view_origin.glsl"

// Domain math shared with the compute kernels (pure functions, no bindings): the multi-
// octave relief + its analytic gradient (per-pixel sphere normal) and the direction ->
// (face,uv) map. Staged beside this file (Assets/Shaders/CBT).
#include "cbt_domain.glsl"

// Resident-window atlas resolve (terrain UV -> tile -> slot UV). Pure math, no bindings — bit-for-bit
// the SAME resolve the compute height path runs (cbt_layout.glsl includes this file too). The surface
// taps splat/normal at the resolved slot UV; the indirection rows ride set 2 (gAtlasRows) below.
#include "cbt_atlas.glsl"
// Pure-ALU per-pixel analytic erosion micro-detail (MPL-2.0, see file header).
#include "cbt_erosion_detail.glsl"

// Per-draw surface specialization (constants 312-315, 324-325; 316-317 live in terrain_material_albedo.glsl).
#ifdef GE_WGSL_COOK
const bool GE_CBT_SPHERE = true;
const bool GE_CBT_SURFACE_PAGES = true;
const bool GE_CBT_ATLAS_BACKED = true;
const bool GE_CBT_DEBUG_MODE = true;
const bool GE_CBT_GRASS = true;
const bool GE_CBT_LAYER_NORMAL_MAPS = true;
#else
layout(constant_id = 312) const bool GE_CBT_SPHERE = true;
layout(constant_id = 313) const bool GE_CBT_SURFACE_PAGES = true;
layout(constant_id = 314) const bool GE_CBT_ATLAS_BACKED = true;
layout(constant_id = 315) const bool GE_CBT_DEBUG_MODE = true;
layout(constant_id = 324) const bool GE_CBT_GRASS = true;
layout(constant_id = 325) const bool GE_CBT_LAYER_NORMAL_MAPS = true;
#endif

// ---------------------------------------------------------------------------
// Compat-profile terrain textures (WebGPU class).
// ---------------------------------------------------------------------------
// The full profile reaches every terrain texture through a bindless index carried in the
// terrain params / material table. A WebGPU-class target has no descriptor indexing at all,
// and the compat MATERIAL slots (bindless_textures.glsl) are eight fixed textures reserved
// for a material's own properties — terrain needs more than that and does not author them as
// properties. So the compat arm gives terrain its OWN fixed bindings in the draw set, and the
// CPU resolves the same indices to handles when it fills them (CBTResources DrawBindings).
//
// The index fields stay authoritative for WHICH texture is bound; only the lookup moves.
// A zero index still means "unbound" and still short-circuits before any tap, so a terrain
// with no splatmap or no layer textures costs nothing here.
#if defined(GE_COMPAT_PROFILE)

// Layers x {albedo, normal, orm}. CBT_MAX_BLEND_MATERIALS layers would need 12 sampled
// textures on top of the 6 below, and WebGPU only GUARANTEES 16 per fragment stage — the
// device asks for the adapter's real limit, but the guarantee is what portability rests on.
// Two layers keep the total at 12 and leave headroom; a terrain painted with more blends the
// first two and reports the rest at bring-up rather than failing to compile.
const uint kCBTCompatLayers = 2u;
const uint kCBTLayerTexPerMaterial = 3u; // albedo, normal, orm — the slot stride

// Layer ordinal + texture kind -> compat binding slot. Layers past kCBTCompatLayers wrap
// onto the last bound layer rather than reading an unbound slot: the weights still blend,
// the extra layer just repeats a neighbour's textures instead of vanishing.
#define CBT_LAYER_SLOT(ord, kind) \
    (min(ord, kCBTCompatLayers - 1u) * kCBTLayerTexPerMaterial + (kind))

// SEPARATE texture + sampler, not twelve sampler2D. A combined sampler2D is split by the cook
// into a texture AND a sampler apiece, and WebGPU's per-stage sampler limit is 16 — twelve here
// plus the lit path's own (six shadow maps, IBL, GTAO, SSSR, scene grabs) came to 27 and the
// TERRAIN PIPELINE FAILED TO CREATE, which is a black terrain, not a degraded one. One shared
// sampler is what fits. (Textures are not the scarce resource here; samplers are.)
//
// That one sampler repeats, because the layer maps must tile. The six data maps want clamp, so
// they clamp their UV explicitly at the tap — identical to a clamp-to-edge sampler for a lookup
// that is already inside [0,1], and the atlas resolve is what keeps a slot from bleeding anyway.
layout(set = 2, binding = 20) uniform texture2D cbt_Normalmap;
layout(set = 2, binding = 21) uniform texture2D cbt_Splatmap;
layout(set = 2, binding = 22) uniform texture2D cbt_AtlasNormal;
layout(set = 2, binding = 23) uniform texture2D cbt_AtlasNormalCoarse;
layout(set = 2, binding = 24) uniform texture2D cbt_AtlasSplat;
layout(set = 2, binding = 25) uniform texture2D cbt_AtlasSplatCoarse;
layout(set = 2, binding = 26) uniform texture2D cbt_Layer0Albedo;
layout(set = 2, binding = 27) uniform texture2D cbt_Layer0Normal;
layout(set = 2, binding = 28) uniform texture2D cbt_Layer0Orm;
layout(set = 2, binding = 29) uniform texture2D cbt_Layer1Albedo;
layout(set = 2, binding = 30) uniform texture2D cbt_Layer1Normal;
layout(set = 2, binding = 31) uniform texture2D cbt_Layer1Orm;
layout(set = 2, binding = 32) uniform sampler cbt_MapSampler;
// The unified color map (TerrainColorMap.h). The atlas color map and its coarse map are not bound
// on this profile: an atlas-backed terrain reads no color map here.
layout(set = 2, binding = 33) uniform texture2D cbt_Colormap;

// A data-map lookup: explicit LOD, UV clamped in place of the clamp sampler this profile cannot
// afford.
#define CBT_COMPAT_DATA_TAP(tex, uv) \
    textureLod(sampler2D(tex, cbt_MapSampler), clamp(uv, 0.0, 1.0), 0.0)
// The same lookup into a terrain lattice texture, from a terrain UV (CBT_LatticeTextureUV).
#define CBT_COMPAT_LATTICE_TAP(tex, uv) \
    textureLod(sampler2D(tex, cbt_MapSampler), \
               CBT_LatticeTextureUV(uv, vec2(textureSize(sampler2D(tex, cbt_MapSampler), 0))), 0.0)

// GLSL cannot return an opaque sampler from a function, so the slot walk completes the tap —
// the same shape ge_CompatSampleSlot uses for material slots.
vec3 CBT_CompatLayerSample(uint slot, vec2 uv, vec2 ddx, vec2 ddy)
{
    switch (slot)
    {
    case 0u: return textureGrad(sampler2D(cbt_Layer0Albedo, cbt_MapSampler), uv, ddx, ddy).rgb;
    case 1u: return textureGrad(sampler2D(cbt_Layer0Normal, cbt_MapSampler), uv, ddx, ddy).rgb;
    case 2u: return textureGrad(sampler2D(cbt_Layer0Orm, cbt_MapSampler), uv, ddx, ddy).rgb;
    case 3u: return textureGrad(sampler2D(cbt_Layer1Albedo, cbt_MapSampler), uv, ddx, ddy).rgb;
    case 4u: return textureGrad(sampler2D(cbt_Layer1Normal, cbt_MapSampler), uv, ddx, ddy).rgb;
    default: return textureGrad(sampler2D(cbt_Layer1Orm, cbt_MapSampler), uv, ddx, ddy).rgb;
    }
}

// The six single-purpose terrain lookups. These are DATA maps (height-derived normals, splat
// weights, their atlas variants), not detail color, and every one is read inside an atlas or
// weight branch — so they sample at LOD 0 rather than with an implicit derivative that would be
// illegal there. That is also exactly how the compute side reads the same textures
// (cbt_layout.glsl samples the height ring with textureLod(..., 0.0)). The unified normal map and
// splat map take a terrain UV and read their lattice there; the atlas taps take a resolved UV.
#define CBT_SAMPLE_NORMALMAP(idx, uv) CBT_COMPAT_LATTICE_TAP(cbt_Normalmap, uv)
#define CBT_SAMPLE_SPLATMAP(idx, uv) CBT_COMPAT_LATTICE_TAP(cbt_Splatmap, uv)
#define CBT_SAMPLE_ATLAS_NORMAL(idx, uv) CBT_COMPAT_DATA_TAP(cbt_AtlasNormal, uv)
#define CBT_SAMPLE_ATLAS_NORMAL_COARSE(idx, uv) CBT_COMPAT_DATA_TAP(cbt_AtlasNormalCoarse, uv)
#define CBT_SAMPLE_ATLAS_SPLAT(idx, uv) CBT_COMPAT_DATA_TAP(cbt_AtlasSplat, uv)
#define CBT_SAMPLE_ATLAS_SPLAT_COARSE(idx, uv) CBT_COMPAT_DATA_TAP(cbt_AtlasSplatCoarse, uv)

// Whether a map is there to tap. This profile has no descriptor indexing, so every bindless index
// above reads 0 (TextureService publishes none) and cannot say it. The unified maps' existence
// rides the terrain's flag bits instead (Terrain/TerrainTypes.h mirror), as the grass placement's
// compat arm reads them. The four atlas surface maps need no bit: extraction creates all four
// before it marks a terrain atlas-backed, and a WebGPU texture reads zero until its first upload,
// which the callers take as "no splat" (channel 0) and "no normal" (flat up), the same answers the
// full profile gives before an index is published.
const uint kCBTTerrainFlagHasNormalmap = 8u;
const uint kCBTTerrainFlagHasSplatmap = 16u;
const uint kCBTTerrainFlagHasColorMap = 64u;
#define CBT_HAS_NORMALMAP(tp, idx) ((tp.Flags & kCBTTerrainFlagHasNormalmap) != 0u)
#define CBT_HAS_SPLATMAP(tp) ((tp.Flags & kCBTTerrainFlagHasSplatmap) != 0u)
#define CBT_HAS_ATLAS_MAP(idx) true

#else // full profile — every lookup is a bindless index

const uint kCBTCompatLayers = 4u;
const uint kCBTLayerTexPerMaterial = 3u;

// Unused in this profile — the bindless index identifies the texture on its own.
#define CBT_LAYER_SLOT(ord, kind) 0u

// The unified normal map and splat map read their lattice at a terrain UV (CBT_LatticeTextureUV).
#define CBT_LATTICE_TAP(idx, uv) \
    texture(GE_BTEX(idx, GE_TS_CLAMP), \
            CBT_LatticeTextureUV(uv, vec2(textureSize(GE_BTEX(idx, GE_TS_CLAMP), 0))))
#define CBT_SAMPLE_NORMALMAP(idx, uv) CBT_LATTICE_TAP(idx, uv)
#define CBT_SAMPLE_SPLATMAP(idx, uv) CBT_LATTICE_TAP(idx, uv)
#define CBT_SAMPLE_ATLAS_NORMAL(idx, uv) texture(GE_BTEX(idx, GE_TS_CLAMP), uv)
#define CBT_SAMPLE_ATLAS_NORMAL_COARSE(idx, uv) texture(GE_BTEX(idx, GE_TS_CLAMP), uv)
#define CBT_SAMPLE_ATLAS_SPLAT(idx, uv) texture(GE_BTEX(idx, GE_TS_CLAMP), uv)
#define CBT_SAMPLE_ATLAS_SPLAT_COARSE(idx, uv) texture(GE_BTEX(idx, GE_TS_CLAMP), uv)

// A map is there when its bindless index is published (0 = nothing bound).
#define CBT_HAS_NORMALMAP(tp, idx) ((idx) != 0u)
#define CBT_HAS_SPLATMAP(tp) (tp.SplatmapBindless != 0u)
#define CBT_HAS_ATLAS_MAP(idx) ((idx) != 0u)

// The far-field normal chain: mip m holds the normal of height chain level m + 1, the surface the draw
// shows there (cbt_height_chain.glsl CBT_ChainNormal, built beside the height chain). A far fragment
// reads its normal at the level of its own distance with an explicit level, from level 2 on: one fetch,
// the hardware blending two mips, instead of the level-0 map, whose one mip aliases into a moire where the far ridges
// are drawn as their mean surface. The draw's level rule rides gCbtDrawLevel; scale 0 or a lattice the
// chain was not built for keeps the level-0 map everywhere.
#define CBT_DRAW_NORMAL_CHAIN 1
// The level-0 map at its one mip, explicitly: the same texels as the implicit tap (a one-mip texture
// filters mip 0 whatever the derivatives say), legal inside the branch that skips it far away.
#define CBT_SAMPLE_NORMALMAP_LOD0(idx, uv) \
    textureLod(GE_BTEX(idx, GE_TS_CLAMP), \
               CBT_LatticeTextureUV(uv, vec2(textureSize(GE_BTEX(idx, GE_TS_CLAMP), 0))), 0.0)
#define CBT_CHAIN_LEVEL_RULE_ONLY 1
#include "cbt_height_chain.glsl"
#include "cbt_draw_level.glsl"
// The normal chain's mip for a fragment at continuous level `lambda`: mip m holds level m + 1, read
// from level 2 on.
float CBT_SurfaceNormalChainLod(float lambda, uint normalMips)
{
    return clamp(lambda - 1.0, 1.0, float(max(normalMips, 2u) - 1u));
}
// The smallest view cosine the grazing spread reads: at most 64 times the head-on footprint.
const float kCBTMinGrazingCos = 1.0 / 64.0;
layout(set = 2, binding = 33) uniform sampler2D cbt_NormalChain;

#endif // GE_COMPAT_PROFILE

#ifdef GE_CBT_HOLE_MASK
// Opt-in terrain cutout mask (zero bindings and identical shading when undefined).
#include "cbt_hole_mask.glsl"
#endif


// Requires: Includes/surface_io.glsl (included by the adapter)

// The blend width (CBT_MAX_BLEND_MATERIALS) and the commentary for that knob. Included before the
// resolve below, which is parameterized by it.
#include "Includes/terrain_blend_width.glsl"

#include "cbt_terrain_params.glsl"

// Layer-albedo sampler access with a PLAIN (dynamically uniform) descriptor index. THIS surface
// draws one terrain, so a layer's bindless index is one per-draw palette/params value — identical
// across every invocation — and the NonUniform decoration GE_BTEX carries is unnecessary here;
// dropping it lets the driver hoist the descriptor load once per draw. The grass surface, whose
// draws span several terrains, defines this differently and must.
#if defined(GE_COMPAT_PROFILE)
// Never expanded on this profile: every layer tap goes through CBT_LAYER_TAP below, which selects
// a NAMED binding by slot because there is no array to index. Defined only because the include
// requires the symbol — expanding it is a compile error that names this line, which is the intent.
#define CBT_LAYER_TEX(texIdx) GE_COMPAT_PROFILE_HAS_NO_BINDLESS_TEXTURE_ARRAY
#else
#define CBT_LAYER_TEX(texIdx) sampler2D(ge_BindlessTextures[texIdx], ge_BindlessSamplers[GE_TS_REPEAT])
#define CBT_LAYER_TEX_EDGE(texIdx) sampler2D(ge_BindlessTextures[texIdx], ge_BindlessSamplers[GE_TS_CLAMP_ANISO])
#endif

// The material record and its ALBEDO resolve — the record layout, the triplanar context, the hex
// lattice, the untextured value-noise variation and CBT_MaterialAlbedo itself. Shared with the
// grass surface, which grounds a blade's base onto the color this file resolves for the ground
// under it: one definition, so the two cannot answer differently. A terrain's materials live in a
// flat table indexed by SLOT ID; the fragment reads the whole record of the few materials a texel
// blends, so per-fragment cost does not grow with the table.
// Texture PRESENCE per slot. Mirrors of kTerrainMaterialFlagHas{Albedo,Normal,Orm}
// (TerrainMaterialRecord.h); CBTLayoutTests pins these to the C++ values.
//
// An index field answers WHICH texture only on a profile that has descriptor indexing. The compat
// profile resolves every index to the unbound sentinel and reaches the texture through a named
// binding instead, so "is a texture bound for this slot" has to ride these flags there — an
// index test reads untextured for every layer and the surface returns its tint before any tap.
const uint CBT_MATFLAG_HAS_ALBEDO = 8u;
const uint CBT_MATFLAG_HAS_NORMAL = 16u;
const uint CBT_MATFLAG_HAS_ORM = 32u;

#if defined(GE_COMPAT_PROFILE)
#define CBT_MAT_HAS_ALBEDO(mat) (((mat).Flags & CBT_MATFLAG_HAS_ALBEDO) != 0u)
#define CBT_MAT_HAS_NORMAL(mat) (((mat).Flags & CBT_MATFLAG_HAS_NORMAL) != 0u)
#define CBT_MAT_HAS_ORM(mat) (((mat).Flags & CBT_MATFLAG_HAS_ORM) != 0u)
#else
// The full profile keeps the index as the test: a GUID that failed to resolve leaves the index at
// the sentinel, and falling back to the tint beats sampling the reserved slot.
#define CBT_MAT_HAS_ALBEDO(mat) ((mat).AlbedoTex != 0u)
#define CBT_MAT_HAS_NORMAL(mat) ((mat).NormalTex != 0u)
#define CBT_MAT_HAS_ORM(mat) ((mat).OrmTex != 0u)
#endif

// One layer-material tap. The two profiles disagree about what identifies a texture, so the tap
// takes BOTH: the bindless index the full profile indexes with, and the layer SLOT the compat
// profile binds by. `slot` is layerOrdinal * kCBTLayerTexPerMaterial + kind (albedo/normal/orm),
// which is dynamically uniform per draw.
vec3 CBT_LayerTap(uint slot, uint tex, vec2 uv, vec2 ddx, vec2 ddy, float bias)
{
#if defined(GE_COMPAT_PROFILE)
    // No descriptor indexing here, so the slot cannot index a binding — it selects one. The switch
    // is the same shape the compat material path uses (ge_CompatSampleSlot). Explicit gradients
    // keep the mip chain live where an implicit tap would be illegal: the caller's control flow is
    // data-dependent, and the bias an implicit tap would carry is folded into the gradients
    // instead (bias b scales the footprint by exp2(b)).
    return CBT_CompatLayerSample(slot, uv, ddx * exp2(bias), ddy * exp2(bias));
#else
    return texture(CBT_LAYER_TEX(tex), uv, bias).rgb;
#endif
}
// The shared include's tap seam resolves to it.
#define CBT_LAYER_TAP(slot, tex, uv, ddx, ddy, bias) CBT_LayerTap(slot, tex, uv, ddx, ddy, bias)
#if defined(GE_COMPAT_PROFILE)
// The compat profile's named layer bindings share one sampler (cbt_MapSampler), so a Planar image
// at Tiling 1 samples REPEAT there and its borders filter in the opposite edge. A documented
// limitation of that profile.
#define CBT_LAYER_TAP_EDGE(slot, tex, uv, ddx, ddy, bias) CBT_LayerTap(slot, tex, uv, ddx, ddy, bias)
#endif

#include "Includes/terrain_material_albedo.glsl"

// Whether this material's ORM map carries metallic in B or padding there. Mirror of
// kTerrainMaterialFlagOrmHasMetallic (TerrainMaterialRecord.h); CBTLayoutTests pins the two
// together. Ungated, a padded white B would shade the whole surface as a black mirror.
const uint CBT_MATFLAG_ORM_HAS_METALLIC = 4u;

// The terrain's material table, authored by TerrainExtractionSystem and owned by
// TerrainRenderFeature — the SAME table the grass surface reads, so a blade and the ground under
// it cannot resolve different materials. Indexed by absolute table index: a splat channel resolves
// through TerrainParamsEntry::LayerRole.
//
// Declared NAMELESS on purpose. MaterialBinder keys set-2 buffers on the REFLECTED INSTANCE name,
// so a block with an instance name would have to be bound under that name instead of this one —
// getting that wrong leaves the binding unresolved, which is a null descriptor and a device loss,
// not a missing texture.
layout(std430, set = 2, binding = 4) readonly buffer TerrainMaterialTableBuffer
{
    TerrainMaterialRecordData TerrainMaterials[];
};

// Planet-shading surface params (plan §planet-shading) — mirror of CBTSurfaceParams
// (CBTLayout.h). Offset-bound to this frame's ring slot, so element [0] is the live struct.
struct CBTSurfaceParamsData
{
    float Radius;
    float ReliefAmplitude;
    float ReliefFrequency;
    uint ReliefOctaves;
    uint DebugMode;          // TerrainDebugView mirror: 0 = off, 1 = facet tint (CBT triangulation)
    uint AtlasBacked;         // Phase E: 1 -> planar terrain resolves splat/normal per-pixel via the atlas
    // Quality-sweep slice 1 atlas geometry + bindless indices (mirror CBTSurfaceParams in CBTLayout.h).
    uint AtlasDim;
    uint AtlasSlotStride;
    uint AtlasSlotsPerRow;
    uint AtlasTileRes;
    uint AtlasTilesPerAxisX;
    uint AtlasTilesPerAxisZ;
    uint AtlasCoarseDim;
    uint AtlasSplatBindless;
    uint AtlasNormalBindless;
    uint AtlasSplatCoarseBindless;
    uint AtlasNormalCoarseBindless;
    // The atlas grass control field and its coarse field, then the atlas color map and its coarse
    // map (mirror CBTSurfaceParams in CBTLayout.h).
    uint AtlasGrassBindless;
    uint AtlasGrassCoarseBindless;
    uint AtlasColorBindless;
    uint AtlasColorCoarseBindless;
    // The planet's height pages (mirror CBTSurfaceParams, cbt_planet_page.glsl): PlanetPaged 1 when the
    // fragment shades from the pages; per cube face the anchor (x, y its texels, z, w the bits of its
    // fractions); the eye planet-local and relative to the render origin. A planar terrain whose surface
    // is paged: the first word of its surface table in gPageTable, and a bit per plane it has
    // (CBT_SURF_PLANE_*); 0 reads the surface textures.
    uint PlanetPaged;
    uint SurfacePageBase;
    uint SurfacePagedPlanes;
    ivec4 PageAnchors[6];
    vec4 PageEye;
    vec4 PageEyeRelative;
    // xyz = the planet's center in world meters, rounded to fp32: the frame of sIn.positionWS. Zero on a planar
    // terrain.
    vec4 PlanetCenter;
};

// CBT debug visualization modes (mirror TerrainDebugView in Terrain.h — keep in lockstep).
const uint CBT_DEBUG_OFF = 0u;
const uint CBT_DEBUG_FACETS = 1u;
const uint CBT_DEBUG_ATLAS_SLOTS = 2u; // tint by the per-pixel resolved atlas slot / grey for coarse
// A uniform block, not a storage buffer: WebGPU allows 8 storage buffers a stage, and past that the terrain
// pipeline is not created. One element (240 B in a 256-aligned ring slot that CBTRenderFeature offset-binds);
// an unsized array would be a storage-buffer shape.
layout(std140, set = 2, binding = 5) uniform CBTSurfaceParamsBuffer
{
    CBTSurfaceParamsData Params;
} gCbtSurf;

// Phase E atlas indirection rows (quality-sweep slice 1) — the SAME per-tile TileAtlasSlot rows the
// compute binds at binding 17, here OFFSET-bound to this frame's ring slot (CBTRenderFeature), so
// Rows[tileIndex] is the live row (element-0 base). Resolves terrain UV -> slot for the per-pixel
// splat/normal tap. CBTTileAtlasSlot comes from cbt_atlas.glsl. std430, set 2.
layout(std430, set = 2, binding = 7) readonly buffer CBTAtlasRowsSurfBuffer
{
    CBTTileAtlasSlot Rows[];
} gAtlasRows;
// The rows are the window of cbt_atlas.glsl (CBT_AtlasRowIndex), shared with the compute path.

#if !defined(GE_COMPAT_PROFILE)
// The planet's height pages (cbt_page.glsl, cbt_planet_page.glsl), the compute's bindings 22 and 23 here
// on set 2: gPageTable is offset-bound to this frame's ring slot, gPageCache is this frame's cache texture
// (CBTRenderFeature). The slot holds the height table, then a paged planar terrain's surface table at
// gCbtSurf.Params.SurfacePageBase.
layout(std430, set = 2, binding = 22) readonly buffer CBTPageTableBuffer
{
    uint Words[];
} gPageTable;
layout(set = 2, binding = 23) uniform sampler2D gPageCache;
// The surface plane caches, read by cbt_surface_pages.glsl. A plane the terrain does not have binds a
// default texture and is not read.
layout(set = 2, binding = 34) uniform sampler2D cbt_SurfaceSplat;
layout(set = 2, binding = 35) uniform sampler2D cbt_SurfaceNormal;
layout(set = 2, binding = 36) uniform sampler2D cbt_SurfaceGrass;
layout(set = 2, binding = 37) uniform sampler2D cbt_SurfaceColor;
#endif
#include "cbt_surface_pages.glsl"
#if !defined(GE_COMPAT_PROFILE)
#include "cbt_planet_page.glsl"

// The level of one level-0 texel of arc a pixel on a planet's `field`, for a pixel `pixelArc` radians across.
float CBT_SurfPlanetLevel(float pixelArc, CBTPageField field)
{
    float texelArc = 1.5707963 / float(max(field.Level0SamplesX, 2u) - 1u);
    return log2(max(pixelArc / texelArc, 1.0));
}

// The planet's surface planes at a fragment at planet-local `position` whose pixel spans `pixelArc` radians:
// one locate on the surface table at the fragment's lattice point, which the height pages' anchors place.
CBTSurfacePages CBT_SurfPlanetSurfacePages(SurfaceInput sIn, vec3 position, float pixelArc, CBTSurfaceParamsData sp)
{
    CBTPageField field = CBT_SurfPageField(sp.SurfacePageBase);
    uint face = CBT_PlanetFaceOf(position);
    ivec4 anchor = sp.PageAnchors[face];
    CBTPlanetPagePoint at = CBT_PlanetPagePointAt(position, sIn.positionRelWS - sp.PageEyeRelative.xyz,
                                                  sp.PageEye.xyz, anchor.x, anchor.y, intBitsToFloat(anchor.z),
                                                  intBitsToFloat(anchor.w), field.Level0SamplesX);
    return CBT_SurfPagesAtPoint(at.Center, CBT_SurfPlanetLevel(pixelArc, field), field, sp.SurfacePageBase,
                                sp.SurfacePagedPlanes);
}

// The planet's paged height and gradient at a fragment at planet-local `position` whose pixel spans `pixelArc`
// radians: the level of one level-0 texel of arc per pixel, so the central difference steps one pixel's footprint.
CBTPlanetPageSurface CBT_SurfPlanetPages(SurfaceInput sIn, vec3 position, float pixelArc, CBTSurfaceParamsData sp)
{
    CBTPageField field = CBT_SurfPageField(0u);
    float lambda = CBT_SurfPlanetLevel(pixelArc, field);
    uint face = CBT_PlanetFaceOf(position);
    ivec4 anchor = sp.PageAnchors[face];
    return CBT_PlanetPageSurfaceAt(position, sIn.positionRelWS - sp.PageEyeRelative.xyz, sp.PageEye.xyz,
                                   anchor.x, anchor.y, intBitsToFloat(anchor.z), intBitsToFloat(anchor.w),
                                   lambda, field);
}
#endif

// Build the atlas params from the surface params (mirror CBTRenderFeature::BuildFrameParams).
CBTAtlasParams CBT_SurfAtlasParams(CBTSurfaceParamsData sp)
{
    CBTAtlasParams ap;
    ap.TileRes = sp.AtlasTileRes;
    ap.SlotStride = sp.AtlasSlotStride;
    ap.SlotsPerRow = sp.AtlasSlotsPerRow;
    ap.AtlasDim = sp.AtlasDim;
    ap.TilesPerAxisX = sp.AtlasTilesPerAxisX;
    ap.TilesPerAxisZ = sp.AtlasTilesPerAxisZ;
    return ap;
}

// Resolve terrain UV -> tile -> slot UV. The rows are offset-bound to this frame's ring slot, so the
// row index is the window row directly. A non-resident row, or a row another tile owns, yields
// Resident=false -> the coarse fallback.
AtlasResolve CBT_SurfResolve(vec2 uv, CBTSurfaceParamsData sp)
{
    CBTAtlasParams ap = CBT_SurfAtlasParams(sp);
    ivec2 tile;
    vec2 localUV;
    CBT_AtlasTile(uv, ap, tile, localUV);
    CBTTileAtlasSlot row = gAtlasRows.Rows[CBT_AtlasRowIndex(tile, ap)];
    return CBT_AtlasResolve(uv, ap, row);
}

// Endpoint-exact coarse-field UV (mirror CBT_AtlasCoarseSample in cbt_layout.glsl): the coarse
// field is a lattice like every terrain texture (CBT_LatticeTextureUV).
vec2 CBT_SurfCoarseUV(vec2 uv, uint coarseDim)
{
    if (coarseDim < 2u)
        return clamp(uv, 0.0, 1.0);
    return CBT_LatticeTextureUV(uv, vec2(float(coarseDim)));
}

// --- Material normal + ORM ----------------------------------------------------------------
// The ALBEDO half of the material resolve — the triplanar context, the hex lattice, the
// untextured value-noise variation, CBT_MaterialUVs and CBT_MaterialAlbedo — lives in
// Includes/terrain_material_albedo.glsl, included at the top, because the grass surface grounds
// blade bases onto it. The normal and ORM taps below stay here: only the ground shades with them.

// One projection's tangent-space normal, from an already-sampled normal-map texel. NormalStrength
// scales the tangent XY only; Z is left as decoded so the vector still leans the way the map says,
// just less far.
//
// THE SIGN OF TANGENT Y IS THE LOAD-BEARING PART. Negating it is self-consistent across all three
// projections, so it renders every authored bump as a dent and nothing about the geometry looks
// wrong — only the lighting is inverted. The convention is the standard_pbr mesh path's: terrain
// and mesh must light an authored bump the same way. CBTProjNormalSignTests.cpp pins it.
//
// This is split out of the tap below so the host tests can EXECUTE it: the texture sample stays
// outside the block, which is what makes the sign checkable off-GPU
// (CBTProjNormalSign.*, Engine/Modules/CBTTerrain/Tests). Written swizzle-free with `f`-suffixed
// literals for the same reason (GlslShim.h). Change the sign here and that suite reds; change it
// and the A/B record has to be re-run.
// GE_SHARED_PROJ_NORMAL_FROM_SAMPLE_BEGIN
vec3 CBT_ProjNormalFromSample(vec3 sampled, float normalStrength)
{
    vec3 tn = GE_DecodeTangentNormal(vec4(sampled, 1.0f));
    return vec3(tn.x * normalStrength, tn.y * normalStrength, tn.z);
}
// GE_SHARED_PROJ_NORMAL_FROM_SAMPLE_END

// One projection's tangent-space normal, ready for the blend below.
vec3 CBT_DecodeProjNormal(uint layerOrd, TerrainMaterialRecordData mat, vec2 uv,
                          vec2 ddx, vec2 ddy)
{
    return CBT_ProjNormalFromSample(
        CBT_ProjTap(CBT_LAYER_SLOT(layerOrd, 1u), mat.NormalTex, mat.HexRotStrength, uv, ddx, ddy),
        mat.NormalStrength);
}

vec3 CBT_DecodeProjNormal(uint layerOrd, TerrainMaterialRecordData mat, vec2 uv,
                          vec2 ddx, vec2 ddy, CBTHexProjection projection)
{
    return CBT_ProjNormalFromSample(
        CBT_GroundTap(CBT_LAYER_SLOT(layerOrd, 1u), mat.NormalTex, mat.HexRotStrength, uv, ddx, ddy, projection),
        mat.NormalStrength);
}

// A material's detail normal, in world space, composed onto the surface normal the terrain already
// has (baked normalmap / atlas tap for a heightfield, analytic for a sphere).
//
// WHITEOUT BLEND, the triplanar_pbr.glsl precedent: fold the base normal into each projection's
// tangent XY, force the tangent Z along that projection's own axis, then swizzle each result into
// world orientation and triblend. No vertex tangent is involved anywhere — the tangent frame IS the
// projection axis pair, which is what lets this run on CBT's tangent-less terrain mesh.
//
// THE SWIZZLES ARE NOT triplanar_pbr's. That shader projects the X-facing plane as pos.zy; this one
// projects it as pos.yz (CBT_MaterialUVs, matching the albedo taps). So for the X projection the
// tangent U axis is world Y and V is world Z, giving .zxy — copying triplanar_pbr's .zyx would swap
// this projection's world Y and Z contributions and tilt cliff detail the wrong way.
//
// NormalStrength scales the tangent XY before the fold: 0 collapses to exactly the base normal, 1
// is the map unmodified. Z is always reconstructed from XY (GE_DecodeTangentNormal), which is what
// makes a BC5 two-channel upload and an RGB8 one decode identically.
vec3 CBT_MaterialNormal(uint layerOrd, TerrainMaterialRecordData mat, CBTTriplanarCtx tc,
                        CBTMaterialUV uv, vec3 baseNormalWS)
{
    vec3 n = baseNormalWS;
    // Planar: one tap at the footprint UV, whose U runs along world +X and V along world -Z (row 0
    // is the north edge; see CBTMaterialUV::Planar). That is the Y-facing projection's frame with V
    // reversed, so tangent V is negated before the same fold and swizzle; keeping +t.y would light
    // every Planar bump from the south. The normal map stays registered with its albedo.
    if (CBT_MatIsPlanar(mat))
    {
        vec3 t = CBT_ProjNormalFromSample(
            CBT_PlanarTap(CBT_LAYER_SLOT(layerOrd, 1u), mat.NormalTex, mat.HexRotStrength, uv),
            mat.NormalStrength);
        return vec3(vec2(t.x, -t.y) + n.xz, abs(t.z) * n.y).xzy;
    }
    vec3 w = tc.weights;
    vec3 acc = vec3(0.0);
    if (w.z > 0.0) // Z-facing: U = world X, V = world Y, axis = world Z
    {
        vec3 t = CBT_DecodeProjNormal(layerOrd, mat, uv.XY, uv.dXYdx, uv.dXYdy);
        acc += w.z * vec3(t.xy + n.xy, abs(t.z) * n.z).xyz;
    }
    if (w.y > 0.0) // Y-facing: U = world X, V = world Z, axis = world Y
    {
        vec3 t = CBT_DecodeProjNormal(layerOrd, mat, uv.XZ, uv.dXZdx, uv.dXZdy, uv.hexXZ);
        acc += w.y * vec3(t.xy + n.xz, abs(t.z) * n.y).xzy;
    }
    if (w.x > 0.0) // X-facing: U = world Y, V = world Z, axis = world X
    {
        vec3 t = CBT_DecodeProjNormal(layerOrd, mat, uv.YZ, uv.dYZdx, uv.dYZdy);
        acc += w.x * vec3(t.xy + n.yz, abs(t.z) * n.x).zxy;
    }
    return acc;
}

// --- Contribution selection --------------------------------------------------------------------
// The resolve is SHARED with the grass surface (Includes/terrain_blend_resolve.glsl): a blade's
// base tint is the ground color under it, so both surfaces fold and rank one splat identically.
//
// Included HERE rather than beside the other includes at the top of the file because it reads
// CBT_MAX_BLEND_MATERIALS, defined above — the preprocessor has no other way to hand a width to an
// include, so the define must precede this line.
//
// It declares CBT_FoldDuplicateRoles, CBT_SelectTopWeights and CBT_ResolveBlendWeights. Those are
// the functions ExtractShaderBlock.cmake lifts out of that file for CBTMaterialBlendTests to compile
// as C++, so the tests execute them exactly as they ship here.
#include "Includes/terrain_blend_resolve.glsl"
// The grass canopy's coverage and occlusion, shared with the placement and the blade surface.
#include "Includes/terrain_grass_canopy.glsl"
// Shared sRGB decode, sheared-height mid-range lawn impostor marcher, and horizon distant grass.
#include "Includes/srgb_transfer.glsl"
#include "Includes/terrain_lawn_impostor.glsl"
#include "Includes/terrain_distant_grass.glsl"
// The color map's apply, shared with the blade root.
#include "Includes/terrain_color_map.glsl"
// The response to surface wetness, shared with the blade root.
#include "Includes/terrain_wet_ground.glsl"
#ifndef GE_WEATHER_LIGHT
#define GE_WEATHER_LIGHT Light
#endif
#include "Includes/water_weather.glsl"
#include "Includes/water_ripple_pool.glsl"

// The terrain's color map at a terrain UV (TerrainColorMap.h): the ground's final color times its
// weight (rgb, decoded from sRGB by the sampler) and the weight (a). The ground becomes
// ground x (1 - a) + rgb; vec4(0) is identity. Read where the splat is read: the unified map on a
// planar terrain, the resident atlas slot (crossfading in from the coarse map on an upgrade, as the
// splat does) or the coarse map out of the window on an atlas-backed one. The compat profile binds
// the unified map only (cbt_Colormap above).
vec4 CBT_ColorMapTap(TerrainParamsEntry tp, vec2 uv)
{
#if defined(GE_COMPAT_PROFILE)
    if ((GE_CBT_ATLAS_BACKED && gCbtSurf.Params.AtlasBacked != 0u) || (tp.Flags & kCBTTerrainFlagHasColorMap) == 0u)
        return vec4(0.0);
    return CBT_COMPAT_LATTICE_TAP(cbt_Colormap, uv);
#else
    if (GE_CBT_ATLAS_BACKED && gCbtSurf.Params.AtlasBacked != 0u)
    {
        CBTSurfaceParamsData sp = gCbtSurf.Params;
        if (sp.AtlasColorBindless == 0u && sp.AtlasColorCoarseBindless == 0u)
            return vec4(0.0);
        AtlasResolve r = CBT_SurfResolve(uv, sp);
        const bool haveSlot = r.Resident && sp.AtlasColorBindless != 0u;
        const bool haveCoarse = sp.AtlasColorCoarseBindless != 0u;
        vec4 coarse = haveCoarse ? textureLod(GE_BTEX(sp.AtlasColorCoarseBindless, GE_TS_CLAMP),
                                              CBT_SurfCoarseUV(uv, sp.AtlasCoarseDim), 0.0)
                                 : vec4(0.0);
        if (!haveSlot)
            return coarse;
        vec4 slot = textureLod(GE_BTEX(sp.AtlasColorBindless, GE_TS_CLAMP), r.SlotUV, 0.0);
        return (haveCoarse && r.Fade < 1.0) ? mix(coarse, slot, r.Fade) : slot;
    }
    if (tp.ColorMapBindless == 0u)
        return vec4(0.0);
    // One level: the map carries no mip chain, so the tap is the bilinear texel at any distance.
    return textureLod(GE_BTEX(tp.ColorMapBindless, GE_TS_CLAMP),
                      CBT_LatticeTextureUV(uv, vec2(textureSize(GE_BTEX(tp.ColorMapBindless, GE_TS_CLAMP), 0))),
                      0.0);
#endif
}

// The grass control field (RG8: height, density) at a terrain UV, read where the placement reads it:
// the unified map on a planar terrain, the resident atlas slot or its coarse field on an
// atlas-backed one, (1, 1) where no region is authored. The compat profile binds no control map on
// this surface and reads (1, 1): under a grass region its ground takes the field's splat coverage.
vec2 CBT_GrassRegionControls(TerrainParamsEntry tp, vec2 uv)
{
#if defined(GE_COMPAT_PROFILE)
    return vec2(1.0);
#else
    if (gCbtSurf.Params.AtlasBacked != 0u)
    {
        CBTSurfaceParamsData sp = gCbtSurf.Params;
        if (sp.AtlasGrassBindless == 0u && sp.AtlasGrassCoarseBindless == 0u)
            return vec2(1.0);
        AtlasResolve r = CBT_SurfResolve(uv, sp);
        if (r.Resident && sp.AtlasGrassBindless != 0u)
            return texture(GE_BTEX(sp.AtlasGrassBindless, GE_TS_CLAMP), r.SlotUV).rg;
        if (sp.AtlasGrassCoarseBindless != 0u)
            return texture(GE_BTEX(sp.AtlasGrassCoarseBindless, GE_TS_CLAMP),
                           CBT_SurfCoarseUV(uv, sp.AtlasCoarseDim)).rg;
        return vec2(1.0);
    }
    if (tp.GrassControlBindless == 0u)
        return vec2(1.0);
    return CBT_LATTICE_TAP(tp.GrassControlBindless, uv).rg;
#endif
}

// The mobile feature test can opt into this single-layer planar material to isolate
// visibility and geometry from the full material on legacy Vulkan devices.
#if defined(GE_CBT_PLANAR_TEST_SURFACE)
SurfaceOutput EvaluateSurface(SurfaceInput sIn)
{
    SurfaceOutput o = DefaultSurfaceOutput();
    TerrainParamsEntry params = terrains[0];
    TerrainMaterialRecordData material = TerrainMaterials[params.LayerRole[0]];
    vec3 normal = vec3(0.0, 1.0, 0.0);
    uint normalmap = uint(sIn.custom0.w);
    if (CBT_HAS_NORMALMAP(params, normalmap))
    {
        vec2 n = CBT_SAMPLE_NORMALMAP(normalmap, sIn.uv0).rg;
        normal = normalize(vec3(n.x, sqrt(max(1.0 - dot(n, n), 0.0)), n.y));
    }
    o.normalWS = normal;
    o.baseColor = vec3(material.AlbedoR, material.AlbedoG, material.AlbedoB);
    o.roughness = material.Roughness;
    o.ao = material.Ao;
    return o;
}
#else
SurfaceOutput EvaluateSurface(SurfaceInput sIn)
{
    SurfaceOutput o = DefaultSurfaceOutput();

#ifdef GE_TERRAIN_SHADOW_RECEIVER_DECLARED
    // The terrain receives its own shadow on the field at its XZ, not on its facets.
    ge_ShadowReceiverOnTerrain = 1.0;
#endif

    // CBT single-terrain: the first (and only) params entry, the same terrain
    // BuildFrameParams selected for the height/normal source (plan §8 C4).
    TerrainParamsEntry tp = terrains[0];

    // Per-pixel world normal. custom0.w carries a DOMAIN-DISAMBIGUATED value from
    // VertexEval: a bindless normalmap index (>= 0) for planar terrain, or the C7 sphere
    // sentinel -1. Branch on the sentinel FIRST so a planar terrain that transiently lacks
    // a normalmap keeps the flat (0,1,0) fallback (correct at any world Y) rather than the
    // planet's outward-from-origin derivative normal (which would invert lighting below Y=0).
    vec3 normalWS;
    // World-space pixel footprint (m), evaluated in UNIFORM control flow (the domain branch below is
    // uniform per draw) so the per-layer variation can Nyquist-fade without an fwidth() in the divergent
    // layer loop. Sphere: pixel arc * radius (fwidth(dir) is precision-safe at planetary magnitude,
    // unlike derivatives of the huge world position). 0 => no fade (the pre-slice full-variation look).
    float pixelFootprintWS = 0.0;
    const bool isSphere = GE_CBT_SPHERE && (sIn.custom0.w < -0.5);
    // A paged surface at this fragment, planar or planet (one locate serves the normal, splat, grass and color).
    CBTSurfacePages surfPages = CBT_SurfPagesNone();
    // The fragment from the planet's center, in the fp32 world frame of positionWS. A planar terrain's center is 0.
    const vec3 planetLocal = sIn.positionWS - gCbtSurf.Params.PlanetCenter.xyz;
#if defined(GE_COMPAT_PROFILE)
    // BOTH footprints, before the branch. `isSphere` varies per fragment and a static uniformity
    // analysis cannot see through it, so a derivative taken inside either arm is non-uniform
    // control flow — which WGSL rejects outright rather than leaving undefined. Taking both costs
    // one extra fwidth on the arm that discards it. dir is unit, so its derivative is
    // precision-safe at any planet radius, unlike a derivative of the huge world position.
    const float pixelArcUnit = length(fwidth(normalize(planetLocal)));
    // Reuse the same gradients for the meadow grain. The grass branch below
    // also depends on the interpolated terrain domain.
    const vec3 planarDx = dFdx(sIn.positionRelWS);
    const vec3 planarDy = dFdy(sIn.positionRelWS);
    const float planarFootprintWS = length(abs(planarDx) + abs(planarDy));
#endif
    if (isSphere)
    {
        // Spherical planet: the surface is center + dir * (R + h(dir)) and its outward normal is
        // normalize(dir - gradTangential(h) / (R + h)). The height and its gradient come from the height
        // pages (the relief with the planet's layers) or the closed-form relief.
        CBTSurfaceParamsData sp = gCbtSurf.Params;
        vec3 dir = normalize(planetLocal);
#if defined(GE_COMPAT_PROFILE)
        // Angular footprint of this pixel on the unit sphere, taken above the branch.
        float pixelArc = pixelArcUnit;
#else
        // Angular footprint of this pixel on the unit sphere. dir is unit, so fwidth(dir) is
        // precision-safe at any planet radius (unlike derivatives of the huge world position).
        // Evaluated here in the sphere branch's uniform control flow (every CBT sphere fragment
        // takes this branch), so the derivative is well-defined.
        float pixelArc = length(fwidth(dir));
#endif
        pixelFootprintWS = pixelArc * sp.Radius; // arc (rad) * radius (m) = surface footprint (m)
#if !defined(GE_COMPAT_PROFILE)
        if (sp.PlanetPaged != 0u && sp.SurfacePagedPlanes != 0u)
            surfPages = CBT_SurfPlanetSurfacePages(sIn, planetLocal, pixelArc, sp);
        if (surfPages.Resolved)
        {
            // The surface pages carry the normal and the splat, so the fragment taps no height.
            normalWS = CBT_PlanetSurfaceNormal(surfPages.NormalXZ.x, surfPages.NormalXZ.y, dir,
                                               CBT_PlanetFaceOf(planetLocal));
        }
        else
#endif
        {
            float h;
            vec3 gradTangential;
#if !defined(GE_COMPAT_PROFILE)
            if (sp.PlanetPaged != 0u)
            {
                // The relief from the planet's height pages, as VertexEval draws it (planets 3.6).
                CBTPlanetPageSurface paged = CBT_SurfPlanetPages(sIn, planetLocal, pixelArc, sp);
                h = paged.Height;
                gradTangential = paged.Gradient;
            }
            else
#endif
            {
                // The closed-form relief (the narrow arm, and a planet before its pages are drawn).
                uint oct = max(sp.ReliefOctaves, 1u);
                h = CBT_PlanetRelief(dir, sp.ReliefAmplitude, sp.ReliefFrequency, oct);
                vec3 g3 = CBT_PlanetReliefGradient(dir, sp.ReliefAmplitude, sp.ReliefFrequency, oct);
                gradTangential = g3 - dot(g3, dir) * dir;
            }
            normalWS = normalize(dir - gradTangential / (sp.Radius + h));
        }
    }
    else
    {
        // Planar terrain: the SAME pre-baked normalmap the CDLOD surface sampled
        // (R16G16_FLOAT world nx/nz, ny reconstructed) — smooth + crack-free. Flat up
        // when no normalmap is bound yet (index 0).
#if defined(GE_COMPAT_PROFILE)
        pixelFootprintWS = planarFootprintWS;
#else
        // Derivatives of the relative position: the 32-bit world position steps far from the origin.
        pixelFootprintWS = CBT_SurfPixelFootprint(dFdx(sIn.positionRelWS), dFdy(sIn.positionRelWS));
#endif
        uint normalmapIdx = uint(sIn.custom0.w);
        CBTSurfaceParamsData spN = gCbtSurf.Params;
#if !defined(GE_COMPAT_PROFILE)
        if (GE_CBT_SURFACE_PAGES && spN.SurfacePagedPlanes != 0u)
            surfPages = CBT_SurfPagesAt(sIn.uv0, pixelFootprintWS, tp.WorldSizeX, tp.WorldSizeZ,
                                        spN.SurfacePageBase, spN.SurfacePagedPlanes);
#endif
        if (GE_CBT_SURFACE_PAGES && surfPages.Resolved)
        {
            // The normal pyramid filters the far field, so the paged arm reads no normal chain.
            vec2 nXZ = surfPages.NormalXZ;
            float ny = sqrt(max(1.0 - dot(nXZ, nXZ), 0.0));
            normalWS = normalize(vec3(nXZ.x, ny, nXZ.y));
        }
        else if (CBT_HAS_NORMALMAP(tp, normalmapIdx))
        {
            // Near the eye (weight 0) the level-0 map alone, read at its one mip: the same texels as the
            // implicit tap, and legal where the far branch skips it; far away the normal chain at the
            // fragment's level (see cbt_NormalChain above).
#if defined(CBT_DRAW_NORMAL_CHAIN)
            vec4 eye = gCbtDrawLevel.Params.eye;
            // The CBT eye (32-bit world) in the frame of positionRelWS in the view's own passes, by an exact
            // subtract: the eye lies within half a sector of its own sector origin.
            vec3 eyeRel = eye.xyz - GE_ViewOrigin();
            uint normalMips = gCbtDrawLevel.Params.lattice.y;
            float lambda = 0.0;
            float eyeDistance = 0.0;
            float pixelAngle = 0.0;
            if (eye.w > 0.0 && normalMips > 0u)
            {
                eyeDistance = distance(sIn.positionRelWS, eyeRel);
                lambda = CBT_ChainLevel(eyeDistance, eye.w);
                // The view ray's angle per pixel: smooth across facets, unlike a derivative of the
                // position, which changes with each facet's tilt.
                pixelAngle = length(fwidth(normalize(sIn.positionRelWS - eyeRel)));
            }
            float chainWeight = eye.w > 0.0 && normalMips > 0u ? CBT_ChainNormalWeight(lambda) : 0.0;
            float chainLod = CBT_SurfaceNormalChainLod(lambda, normalMips);
            vec2 level0XZ = vec2(0.0);
            if (chainWeight < 1.0)
                level0XZ = CBT_SAMPLE_NORMALMAP_LOD0(normalmapIdx, sIn.uv0).rg;
            // At most two chain reads per fragment: the smooth surface at the distance's level, then the
            // normal at the level of the ground the pixel covers, which is that same read when the two
            // levels agree. Both levels are clamped to the chain's top mip, so the farthest ground, where
            // both reach it, reads the chain once.
            float readWeight = chainWeight;
            float readLod = chainLod;
            float smoothLod = -1.0;
            vec2 smoothXZ = vec2(0.0);
            if (eye.w > 0.0 && normalMips > 0u && lambda > 0.0)
            {
                // A pixel seen at a grazing angle covers 1 / cos more ground along the view than a
                // head-on pixel at its distance. The cosine is taken against the chain's surface at the
                // distance's level, which neighboring facets share, and the pixel reads the chain at
                // the level of the ground it covers: its normal then averages the relief there instead
                // of taking one phase of it per screen row. The terrain shadow averages the same
                // footprint: it takes the head-on footprint, the cosine and lambda, and widens by the
                // same rule (terrain_shadow.glsl GE_TerrainShadowFootprint). The footprint takes over from
                // lambda 0 to lambda 1 (CBT_GrazingShare), so nearer than lambda 0 there is nothing to
                // read here. The grazing level is never finer than the distance's, so it replaces the
                // distance's read.
                // Clamped to the top mip as the sampler clamps the fetch: the same texel, and a level
                // that compares equal to the grazing level once both reach the top.
                smoothLod = clamp(lambda - 1.0, 0.0, float(max(normalMips, 2u) - 1u));
                smoothXZ = textureLod(cbt_NormalChain, sIn.uv0, smoothLod).rg;
                vec3 smoothNormal = vec3(smoothXZ.x, sqrt(max(1.0 - dot(smoothXZ, smoothXZ), 0.0)), smoothXZ.y);
                vec3 toEye = normalize(eyeRel - sIn.positionRelWS);
                float cosView = abs(dot(normalize(smoothNormal), toEye));
                float spread = 1.0 / max(cosView, kCBTMinGrazingCos);
                float grazingLambda = CBT_GrazingLevel(lambda, spread);
                readWeight = CBT_ChainNormalWeight(grazingLambda);
                readLod = CBT_SurfaceNormalChainLod(grazingLambda, normalMips);
#ifdef GE_TERRAIN_SHADOW_RECEIVER_DECLARED
                ge_ShadowReceiverFootprint = eyeDistance * pixelAngle;
                ge_ShadowReceiverViewCos = cosView;
                ge_ShadowReceiverToEye = toEye;
                ge_ShadowReceiverDrawLevel = lambda;
#endif
            }
            vec2 nXZ = level0XZ;
            if (readWeight > 0.0)
            {
                vec2 chainXZ = readLod == smoothLod ? smoothXZ : textureLod(cbt_NormalChain, sIn.uv0, readLod).rg;
                nXZ = mix(level0XZ, chainXZ, readWeight);
            }
#else
            vec2 nXZ = CBT_SAMPLE_NORMALMAP(normalmapIdx, sIn.uv0).rg;
#endif
            float ny = sqrt(max(1.0 - dot(nXZ, nXZ), 0.0));
            normalWS = normalize(vec3(nXZ.x, ny, nXZ.y));
        }
        else if (GE_CBT_ATLAS_BACKED && spN.AtlasBacked != 0u)
        {
            // Phase E resident-window atlas: resolve terrain UV -> tile -> slot UV per-pixel and tap the
            // R16G16F normal atlas (world nx/nz, ny reconstructed) — smooth + apron-seamless, matching
            // the unified normalmap. Out of the resident window the coarse normal field (derived from the
            // coarse heights, so it matches the coarse geometry) keeps distant shading continuous. This
            // DELETES the geometric screen-space-derivative stand-in — the #490 faceting class that had
            // returned for atlas terrains — with a real per-pixel normal.
            AtlasResolve r = CBT_SurfResolve(sIn.uv0, spN);
            // Coarse->slot upgrade crossfade (residency pop killer): a newly-resident tile fades its
            // slot normal in from the coarse-field normal it was rendering a frame earlier, instead of
            // snapping (the flat/dark shading patch that read as a hard tile-aligned pop). r.Fade is 1
            // for a settled resident tile (pure slot) and 1 for an out-of-window tile (pure coarse), so
            // both steady states pay a SINGLE tap; only a tile mid-fade takes the second tap + the mix.
            const bool haveSlot = r.Resident && CBT_HAS_ATLAS_MAP(spN.AtlasNormalBindless);
            const bool haveCoarse = CBT_HAS_ATLAS_MAP(spN.AtlasNormalCoarseBindless);
            vec2 nSlot = haveSlot ? CBT_SAMPLE_ATLAS_NORMAL(spN.AtlasNormalBindless, r.SlotUV).rg
                                  : vec2(0.0);
            vec2 nXZ;
            if (haveSlot && haveCoarse && r.Fade < 1.0)
            {
                vec2 nCoarse = CBT_SAMPLE_ATLAS_NORMAL_COARSE(spN.AtlasNormalCoarseBindless,
                                               CBT_SurfCoarseUV(sIn.uv0, spN.AtlasCoarseDim)).rg;
                nXZ = mix(nCoarse, nSlot, r.Fade);
            }
            else if (haveSlot)
                nXZ = nSlot;
            else if (haveCoarse)
                nXZ = CBT_SAMPLE_ATLAS_NORMAL_COARSE(spN.AtlasNormalCoarseBindless,
                                              CBT_SurfCoarseUV(sIn.uv0, spN.AtlasCoarseDim)).rg;
            else
                nXZ = vec2(0.0); // no atlas normal bound yet -> flat up (first frames only)
            float ny = sqrt(max(1.0 - dot(nXZ, nXZ), 0.0));
            normalWS = normalize(vec3(nXZ.x, ny, nXZ.y));
        }
        else
        {
            normalWS = vec3(0.0, 1.0, 0.0);
        }
    }

    // Per-pixel analytic erosion micro-detail on planar terrains: restores sub-meter
    // branching gullies, sharp ridge creases, and cavity shading below the heightfield
    // Nyquist limit without extra textures or samplers.
    vec4 erosionDetail = !isSphere
                             ? CBT_EvaluateErosionDetail(sIn.positionWS.xz, normalWS, pixelFootprintWS)
                             : vec4(0.0);
    if (!isSphere && (abs(erosionDetail.x) + abs(erosionDetail.y)) > 1e-5)
    {
        normalWS = normalize(vec3(normalWS.x - normalWS.y * erosionDetail.x,
                                  normalWS.y,
                                  normalWS.z - normalWS.y * erosionDetail.y));
    }

    // Splat weights:
    //   * PAGED, planar or planet: the surface pages' splat.
    //   * PLANAR painted: sample the shared RGBA8 splatmap at the terrain UV (CDLOD parity).
    //   * No splat bound (a planet before its pages resolve, an unpainted planar terrain): channel 0.
    vec4 weights = vec4(0.0);
    if (GE_CBT_SURFACE_PAGES && surfPages.Resolved)
    {
        weights = surfPages.Splat;
    }
    else if (CBT_HAS_SPLATMAP(tp))
    {
        weights = CBT_SAMPLE_SPLATMAP(tp.SplatmapBindless, sIn.uv0);
    }
    else if (GE_CBT_ATLAS_BACKED && gCbtSurf.Params.AtlasBacked != 0u)
    {
        // Resident-window atlas splat: resolve per-pixel and tap the RGBA8 splat at the slot UV, or the
        // coarse splat field out of window (continuous with resident splat at the frontier). This DELETES
        // the slope-splat stand-in for atlas terrains — painted/procedural splat now reads at full LOD.
        CBTSurfaceParamsData spS = gCbtSurf.Params;
        AtlasResolve r = CBT_SurfResolve(sIn.uv0, spS);
        // Crossfade the slot splat in from the coarse splat field on upgrade (same pop killer as the
        // normal above), so the texture-detail seam where full-res meets coarse arrives gradually. The
        // mix runs in weight space; the wSum normalization below keeps the blended weights valid.
        const bool haveSlotS = r.Resident && CBT_HAS_ATLAS_MAP(spS.AtlasSplatBindless);
        const bool haveCoarseS = CBT_HAS_ATLAS_MAP(spS.AtlasSplatCoarseBindless);
        vec4 wSlot = haveSlotS ? CBT_SAMPLE_ATLAS_SPLAT(spS.AtlasSplatBindless, r.SlotUV)
                               : vec4(1.0, 0.0, 0.0, 0.0);
        if (haveSlotS && haveCoarseS && r.Fade < 1.0)
        {
            vec4 wCoarse = CBT_SAMPLE_ATLAS_SPLAT_COARSE(spS.AtlasSplatCoarseBindless,
                                   CBT_SurfCoarseUV(sIn.uv0, spS.AtlasCoarseDim));
            weights = mix(wCoarse, wSlot, r.Fade);
        }
        else if (haveSlotS)
            weights = wSlot;
        else if (haveCoarseS)
            weights = CBT_SAMPLE_ATLAS_SPLAT_COARSE(spS.AtlasSplatCoarseBindless,
                              CBT_SurfCoarseUV(sIn.uv0, spS.AtlasCoarseDim));
        else
            weights = vec4(1.0, 0.0, 0.0, 0.0); // no atlas splat bound yet (first frames only)
    }
    else
    {
        // No splat bound, planar or planet: channel 0, the same answer the wSum guard
        // below gives an all-zero splat. A terrain whose surface rules have not baked
        // has no material assigned, and that is what it reads as.
        //
        // Do NOT derive weights from slope or altitude here. Authored surface rules own
        // material placement, and a stand-in derived at SHADE time cannot see the rows,
        // the volumes that scope them, or the committed height range they normalize
        // against — so it necessarily disagrees with the bake it stands in for.
        weights = vec4(1.0, 0.0, 0.0, 0.0);
    }

    float wSum = weights.x + weights.y + weights.z + weights.w;
    if (wSum > 0.0)
        weights /= wSum;
    else
        weights.x = 1.0;

    // Sharpen coarse splat transition bands along micro-eroded ridges and gullies:
    // sharp ridges push rock (y) while wide concave gullies pull grass (x) and valley soil (z).
    // Strictly gated to channels that already carry non-zero weight so authored
    // surface rules remain authoritative and zeroed layers never leak in.
    if (!isSphere)
    {
        float maxW = max(max(weights.x, weights.y), max(weights.z, weights.w));
        float detailMag = abs(erosionDetail.z) + erosionDetail.w;
        if (maxW < 0.995 && detailMag > 0.001)
        {
            vec4 present = step(vec4(0.001), weights);
            vec4 bias = vec4(1.0);
            float ridgePos = max(erosionDetail.z, 0.0);
            bias.x += erosionDetail.w * 1.35 - ridgePos * 0.55;
            bias.y += ridgePos * 1.75 - erosionDetail.w * 0.45;
            bias.z += erosionDetail.w * 0.85 - ridgePos * 0.30;
            bias.w += ridgePos * 0.85 + erosionDetail.w * 0.35;
            float p = clamp(detailMag, 0.0, 1.0);
            vec4 w2 = weights * weights;
            vec4 shaped = mix(weights, w2 * mix(vec4(1.0), weights, p), p);
            weights = shaped * max(bias, vec4(0.1)) * present;
            float sSum = weights.x + weights.y + weights.z + weights.w;
            if (sSum > 1e-5)
                weights /= sSum;
        }
    }

    // The grass canopy over this ground: the field coverage here, the probability the placement
    // spawns a blade with. The splat half reads the CHANNEL weights (the placement's mask reads the
    // grass layer as a channel, before any role resolve) with the same splat-or-not answer the
    // placement takes; the region half reads the same grass control field. A sphere places no grass
    // and carries a zero canopy depth. A terrain with no grass pays nothing for the reads.
    float grassCanopy = 1.0;
    if (GE_CBT_GRASS && tp.GrassCanopyOcclusion > 0.0)
    {
        grassCanopy = GrassGroundCanopyOcclusion(
            tp.GrassCanopyOcclusion,
            GrassFieldCoverage(
                GrassSplatCoverage(weights, min(tp.GrassLayerIndex, 3u), tp.GrassMaskThreshold,
                                   !isSphere && ((GE_CBT_SURFACE_PAGES && surfPages.Resolved) || CBT_HAS_SPLATMAP(tp)
                                                 || (GE_CBT_ATLAS_BACKED && gCbtSurf.Params.AtlasBacked != 0u
                                                     && CBT_HAS_ATLAS_MAP(gCbtSurf.Params.AtlasSplatBindless)))),
                (GE_CBT_SURFACE_PAGES && surfPages.Resolved) ? surfPages.Grass : CBT_GrassRegionControls(tp, sIn.uv0)));
    }

    // The channel -> material indirection (SF2 telemetry seam): the splat carries four channel
    // weights and this is where a weight stops meaning "layer i" and starts meaning "whatever
    // material role i points at". Both domains take it — the sphere's slope+altitude blend and the
    // planar splat write the same four channels — so a material authored once shades a planet and
    // a heightfield identically. When the splat carries slot IDs directly, only this expression
    // changes; everything below it already reads a record.
    //
    // Resolved BEFORE the blend so the resolve can compare records: from here on a weight belongs
    // to a material, not to a channel.
    vec4 rawChannelWeights = weights;
    uint roles[4] = uint[4](tp.LayerRole[0], tp.LayerRole[1], tp.LayerRole[2],
                            tp.LayerRole[3]);
    weights = CBT_ResolveBlendWeights(weights, roles);

    float uvTiling = CBT_MaterialUVTiling(tp.MaterialTiling);
    // Precision-safe UVs + projection weights shared by every textured material (CBTTriplanarCtx).
    CBTTriplanarCtx tpc = CBT_BuildTriplanarCtx(sIn.positionRelWS, normalWS, sIn.uv0);
    vec3 baseColor = vec3(0.0);
    vec3 blendedNormal = vec3(0.0);
    float roughness = 0.0;
    float metallic = 0.0;
    float ao = 0.0;
    // Porosity from each material's roughness value, not its ORM texel: the blade root reads the
    // same value from the material table (terrain_grass_surface.glsl).
    float porosity = 0.0;
    bool anyNormalMap = false;
    bool anyAlbedoTex = false;
    float maxLayerWeight = max(max(weights.x, weights.y), max(weights.z, weights.w));
    const bool useHeightBlend = (maxLayerWeight < 0.999) && (tp.HeightBlendContrast > 0.0);
    vec4 blendW = weights;
    vec4 layerHeights = vec4(0.5);
    const vec3 kHeightLum = vec3(0.299, 0.587, 0.114);
    if (!useHeightBlend)
    {
        // Fast path (single dominant layer or zero height contrast): accumulate directly with no
        // per-layer temporaries or dynamic array indexing (prevents RDNA/SPIR-V scratch spills).
        GE_CBT_DONT_UNROLL for (int i = 0; i < 4; ++i)
        {
            float w = weights[i];
            if (w <= 0.0)
                continue;
            TerrainMaterialRecordData mat = TerrainMaterials[roles[i]];
            if (isSphere)
                mat.Flags &= ~CBT_MATFLAG_PLANAR;
            CBTMaterialUV uv = CBT_MaterialUVs(mat, tpc, uvTiling);
            const uint layerOrd = uint(i);
            const bool hasAlbedo = CBT_MAT_HAS_ALBEDO(mat);
            const bool hasOrm = CBT_MAT_HAS_ORM(mat);
            anyAlbedoTex = anyAlbedoTex || hasAlbedo;
            vec3 col = CBT_MaterialAlbedo(layerOrd, mat, tpc, uv, planetLocal, pixelFootprintWS);
            vec3 orm = hasOrm ? CBT_MaterialOrm(layerOrd, mat, tpc, uv) : vec3(1.0, 1.0, 0.0);
            vec3 nrm = (GE_CBT_LAYER_NORMAL_MAPS && CBT_MAT_HAS_NORMAL(mat))
                           ? CBT_MaterialNormal(layerOrd, mat, tpc, uv, normalWS)
                           : normalWS;
            anyNormalMap = anyNormalMap || (GE_CBT_LAYER_NORMAL_MAPS && CBT_MAT_HAS_NORMAL(mat));

            baseColor += col * w;
            roughness += (mat.Roughness * orm.g) * w;
            porosity += TerrainWetPorosity(mat.Roughness, 0.0) * w;
            ao += (mat.Ao * orm.r) * w;
            metallic += (((mat.Flags & CBT_MATFLAG_ORM_HAS_METALLIC) != 0u) ? orm.b : 0.0) * w;
            blendedNormal += nrm * w;

            if (!isSphere && !anyAlbedoTex)
            {
                float tintLum = max(dot(vec3(mat.AlbedoR, mat.AlbedoG, mat.AlbedoB), kHeightLum), 1e-4);
                float h = clamp(0.5 + 0.5 * (dot(col, kHeightLum) / tintLum - 1.0) /
                                    max(mat.VariationStrength, 0.15),
                                0.0, 1.0);
                h = clamp(h + erosionDetail.z * 0.18, 0.0, 1.0);
                if (i == 0)
                    layerHeights.x = h;
                else if (i == 1)
                    layerHeights.y = h;
                else if (i == 2)
                    layerHeights.z = h;
                else
                    layerHeights.w = h;
            }
        }
    }
    else
    {
        // Multi-layer height-blend path: store into named registers instead of dynamically indexed
        // local arrays so SPIR-V/GPU backends keep values in VGPRs without spilling to scratch.
        vec3 col0 = vec3(0.0), col1 = vec3(0.0), col2 = vec3(0.0), col3 = vec3(0.0);
        vec3 nrm0 = normalWS, nrm1 = normalWS, nrm2 = normalWS, nrm3 = normalWS;
        vec4 layerRough = vec4(0.0);
        vec4 layerPorosity = vec4(0.0);
        vec4 layerAo = vec4(1.0);
        vec4 layerMetal = vec4(0.0);
        GE_CBT_DONT_UNROLL for (int i = 0; i < 4; ++i)
        {
            float w = weights[i];
            if (w <= 0.0)
                continue;
            TerrainMaterialRecordData mat = TerrainMaterials[roles[i]];
            if (isSphere)
                mat.Flags &= ~CBT_MATFLAG_PLANAR;
            CBTMaterialUV uv = CBT_MaterialUVs(mat, tpc, uvTiling);
            const uint layerOrd = uint(i);
            const bool hasAlbedo = CBT_MAT_HAS_ALBEDO(mat);
            const bool hasOrm = CBT_MAT_HAS_ORM(mat);
            anyAlbedoTex = anyAlbedoTex || hasAlbedo;
            vec3 col = CBT_MaterialAlbedo(layerOrd, mat, tpc, uv, planetLocal, pixelFootprintWS);
            vec3 orm = hasOrm ? CBT_MaterialOrm(layerOrd, mat, tpc, uv) : vec3(1.0, 1.0, 0.0);
            float lRough = mat.Roughness * orm.g;
            float lPorosity = TerrainWetPorosity(mat.Roughness, 0.0);
            float lAo = mat.Ao * orm.r;
            float lMetal = ((mat.Flags & CBT_MATFLAG_ORM_HAS_METALLIC) != 0u) ? orm.b : 0.0;
            vec3 nrm = (GE_CBT_LAYER_NORMAL_MAPS && CBT_MAT_HAS_NORMAL(mat))
                           ? CBT_MaterialNormal(layerOrd, mat, tpc, uv, normalWS)
                           : normalWS;
            anyNormalMap = anyNormalMap || (GE_CBT_LAYER_NORMAL_MAPS && CBT_MAT_HAS_NORMAL(mat));

            float h = 0.5;
            if (hasOrm)
                h = mix(orm.r, clamp(dot(col, kHeightLum) * 1.4, 0.0, 1.0), 0.30);
            else if (hasAlbedo)
                h = clamp(dot(col, kHeightLum) * 1.5, 0.0, 1.0);
            else
            {
                float tintLum = max(dot(vec3(mat.AlbedoR, mat.AlbedoG, mat.AlbedoB), kHeightLum), 1e-4);
                h = clamp(0.5 + 0.5 * (dot(col, kHeightLum) / tintLum - 1.0) /
                                    max(mat.VariationStrength, 0.15),
                          0.0, 1.0);
            }
            if (!isSphere)
                h = clamp(h + erosionDetail.z * 0.18, 0.0, 1.0);

            if (i == 0)
            {
                col0 = col; nrm0 = nrm; layerRough.x = lRough; layerPorosity.x = lPorosity;
                layerAo.x = lAo; layerMetal.x = lMetal; layerHeights.x = h;
            }
            else if (i == 1)
            {
                col1 = col; nrm1 = nrm; layerRough.y = lRough; layerPorosity.y = lPorosity;
                layerAo.y = lAo; layerMetal.y = lMetal; layerHeights.y = h;
            }
            else if (i == 2)
            {
                col2 = col; nrm2 = nrm; layerRough.z = lRough; layerPorosity.z = lPorosity;
                layerAo.z = lAo; layerMetal.z = lMetal; layerHeights.z = h;
            }
            else
            {
                col3 = col; nrm3 = nrm; layerRough.w = lRough; layerPorosity.w = lPorosity;
                layerAo.w = lAo; layerMetal.w = lMetal; layerHeights.w = h;
            }
        }

        blendW = CBT_HeightBlendWeights(weights, layerHeights, tp.HeightBlendContrast);
        baseColor = col0 * blendW.x + col1 * blendW.y + col2 * blendW.z + col3 * blendW.w;
        blendedNormal = GE_CBT_LAYER_NORMAL_MAPS
                            ? (nrm0 * blendW.x + nrm1 * blendW.y + nrm2 * blendW.z + nrm3 * blendW.w)
                            : normalWS;
        roughness = dot(layerRough, blendW);
        porosity = dot(layerPorosity, blendW);
        ao = dot(layerAo, blendW);
        metallic = dot(layerMetal, blendW);
    }

    // Micro-erosion cavity AO, alpine ridge/valley palette modulation for untextured
    // planar terrain, and roughness contrast applied purely to the terrain's resolved output.
    if (!isSphere)
    {
        if (!anyAlbedoTex)
        {
            vec4 alpineW = (!useHeightBlend || all(equal(rawChannelWeights, weights)))
                               ? blendW
                               : CBT_HeightBlendWeights(rawChannelWeights, layerHeights, tp.HeightBlendContrast);
            float ridgePos = max(erosionDetail.z, 0.0);
            float elevUpper = smoothstep(8.0, 34.0, sIn.positionWS.y);
            float shoreBand = 1.0 - smoothstep(0.0, 3.2, abs(sIn.positionWS.y - 0.6));
            float steepness = 1.0 - clamp(normalWS.y, 0.0, 1.0);

            // Grass (x): richer moss green in sheltered gullies, brighter olive on sunlit meadows.
            vec3 grassMul = mix(vec3(0.88, 1.05, 0.78), vec3(0.46, 0.58, 0.42), clamp(erosionDetail.w, 0.0, 1.0));
            // Rock (y): deep charcoal-slate on steep carved faces/gullies, warming to earthy ochre on upper sunlit crests.
            vec3 slateMul = vec3(0.17, 0.175, 0.20);
            vec3 ochreMul = vec3(0.50, 0.39, 0.26);
            float warmMask = clamp(ridgePos * 0.65 + elevUpper * 0.72 - steepness * 0.20, 0.0, 1.0);
            vec3 rockMul = mix(slateMul, ochreMul, warmMask);
            // Dirt (z): soft natural gravel/sand rim near water level (Y ~ 0), earthy dark brown scree higher up.
            vec3 dirtMul = mix(vec3(0.42, 0.38, 0.33), vec3(0.56, 0.54, 0.50), shoreBand);
            // Snow (w): crisp summit highlight without tinting.
            vec3 snowMul = vec3(1.0);

            vec3 alpineMul = alpineW.x * grassMul +
                             alpineW.y * rockMul +
                             alpineW.z * dirtMul +
                             alpineW.w * snowMul;
            baseColor *= alpineMul;
            // Matte natural rock on untextured slopes rather than shiny plastic.
            roughness = mix(roughness, 0.84, alpineW.y);
        }

        if ((abs(erosionDetail.z) + erosionDetail.w) > 0.001)
        {
            ao *= mix(1.0, 0.28, clamp(erosionDetail.w * 1.30, 0.0, 1.0));
            baseColor *= clamp(1.0 + erosionDetail.z * 0.34 - erosionDetail.w * 0.42, 0.48, 1.38);
            roughness = clamp(roughness + erosionDetail.w * 0.10 - max(erosionDetail.z, 0.0) * 0.06,
                              0.08, 1.0);
        }
    }

    // The color map over the blended ground: its premultiplied color mixes the ground toward the
    // painted color by its weight, the same expression the blade root applies
    // (grass_root_ground_color.glsl).
    vec4 colorMap = (GE_CBT_SURFACE_PAGES && surfPages.Resolved) ? surfPages.Color : CBT_ColorMapTap(tp, sIn.uv0);
    baseColor = TerrainApplyColorMap(baseColor, colorMap);

    // Surface wetness + rain-shelter attenuation + low-slope puddle accumulation & rain ripples.
    // Evaluate quad derivatives in uniform control flow (Light.uClimate uniforms) before varying branches.
    vec3 surfaceNormalWS = (GE_CBT_LAYER_NORMAL_MAPS && anyNormalMap) ? normalize(blendedNormal) : normalWS;
    float specularIor = o.specularIor;
    float wetness = GE_FORWARD_WEATHER_RAIN_SKIN ? Light.uClimate.y : 0.0;
    if (GE_FORWARD_WEATHER_RAIN_SKIN && wetness > 0.0)
    {
        float waterTime = Light.uTimeParams.x * Light.uWeatherWindCount.z;
        float rippleWavelength = 0.18 * GE_WaterDropScale(Light.uWeatherWindCount.y, 0.0);
        vec2 puddleRippleDelta = (Light.uClimate.x > 0.01)
                                     ? GE_WaterRippleNormal(sIn.positionRelWS.xz, vec2(0.0), waterTime, rippleWavelength)
                                     : vec2(0.0);
        float shelterExposure = (Light.uRainFootprint.z > Light.uRainFootprint.x)
                                    ? GE_SurfaceRainExposure(sIn.positionWS, 0.35)
                                    : 1.0;
        wetness *= shelterExposure;
        porosity *= 1.0 - clamp(metallic, 0.0, 1.0);
        baseColor = TerrainWetAlbedo(baseColor, wetness, porosity, tp.WetDarkening);
        roughness = TerrainWetRoughness(roughness, wetness, porosity, tp.WetGloss);
        if (!isSphere && wetness > 0.2)
        {
            float slopeFlat = smoothstep(0.86, 0.96, max(surfaceNormalWS.y, 0.0));
            float wetThreshold = 0.72 - clamp(wetness, 0.0, 1.0) * 0.45;
            float puddleNoise = GE_PuddleNoise(sIn.positionWS.xz * 0.18) * 0.7 +
                                GE_PuddleNoise(sIn.positionWS.xz * 0.65) * 0.3;
            float puddle = smoothstep(wetThreshold - 0.14, wetThreshold + 0.08, puddleNoise) *
                           slopeFlat * smoothstep(0.25, 0.85, wetness) * (1.0 - porosity * 0.5);
            if (puddle > 0.001)
            {
                baseColor = mix(baseColor, baseColor * 0.78, puddle * 0.5);
                roughness = mix(roughness, 0.04, puddle);
                specularIor = mix(specularIor, 1.333, puddle);
                vec2 poolSlope = GE_SampleWaterRipplePoolSlope(sIn.positionWS);
                vec3 rippleNormal = vec3(-puddleRippleDelta.x, 0.0, -puddleRippleDelta.y) *
                                    (0.04 * clamp(Light.uClimate.x, 0.0, 1.0)) +
                                    vec3(poolSlope.x, 0.0, poolSlope.y);
                vec3 puddleUp = normalize(vec3(0.0, 1.0, 0.0) + rippleNormal);
                surfaceNormalWS = normalize(mix(surfaceNormalWS, puddleUp, puddle));
            }
        }
    }

    if (GE_CBT_GRASS && !isSphere && (tp.GrassEnabled & 1u) != 0u && tp.GrassRange > 0.0)
    {
        // A grazing pixel spans many meters along the view but still resolves narrow
        // tufts across it. Use the area-equivalent width for the meadow grain.
#if defined(GE_COMPAT_PROFILE)
        float grassAreaWidth = sqrt(length(cross(planarDx, planarDy)));
#else
        vec2 lawnTileDdx = dFdx(sIn.positionRelWS.xz * (1.0 / kLawnTileWorldMeters));
        vec2 lawnTileDdy = dFdy(sIn.positionRelWS.xz * (1.0 / kLawnTileWorldMeters));
        float grassAreaWidth = sqrt(length(cross(dFdx(sIn.positionRelWS), dFdy(sIn.positionRelWS))));
#endif
        float grassFootprint = max(grassAreaWidth, pixelFootprintWS * 0.32);
        float preLawnGrassCanopy = grassCanopy;
        vec3 groundBaseColor = baseColor;
#if !defined(GE_COMPAT_PROFILE)
        // Mid-range sheared-height lawn impostor (adapted from SamG-Coder/SmartImposter): marches a
        // 16x12 cot(elevation) grass atlas directly in the terrain fragment shader with blade-by-blade
        // handoff beyond the near grass mesh range.
        if (tp.GrassLawnMap0Bindless != 0u && tp.GrassLawnMap1Bindless != 0u)
        {
            float distToCam = length(sIn.viewVectorWS);
            float minDist = LawnMinHandoffDistance(tp.GrassRange, tp.GrassBladeHeight);
            if (distToCam >= minDist && distToCam <= tp.GrassRange)
            {
                float lawnFieldCoverage = tp.GrassCanopyOcclusion > 0.0
                    ? clamp((1.0 - grassCanopy) / tp.GrassCanopyOcclusion, 0.0, 1.0)
                    : GrassFieldCoverage(
                          GrassSplatCoverage(weights, min(tp.GrassLayerIndex, 3u), tp.GrassMaskThreshold,
                                             (GE_CBT_SURFACE_PAGES && surfPages.Resolved) || CBT_HAS_SPLATMAP(tp)
                                                 || (GE_CBT_ATLAS_BACKED && gCbtSurf.Params.AtlasBacked != 0u
                                                     && CBT_HAS_ATLAS_MAP(gCbtSurf.Params.AtlasSplatBindless))),
                          (GE_CBT_SURFACE_PAGES && surfPages.Resolved) ? surfPages.Grass : CBT_GrassRegionControls(tp, sIn.uv0));
                if (lawnFieldCoverage > 0.001)
                {
                    vec3 upN = surfaceNormalWS;
                    vec3 refRight = abs(upN.x) < 0.9 ? vec3(1.0, 0.0, 0.0) : vec3(0.0, 0.0, 1.0);
                    vec3 tangentB = normalize(cross(upN, refRight));
                    vec3 tangentT = normalize(cross(tangentB, upN));
                    vec3 vWS = sIn.viewDirWS;
                    vec3 vLocal = vec3(dot(vWS, tangentT), max(dot(vWS, upN), 0.025), dot(vWS, tangentB));

                    LawnMarchSample lawn = LawnMarchAtlas(tp.GrassLawnMap0Bindless, tp.GrassLawnMap1Bindless,
                                                          sIn.positionWS.xz, vLocal, lawnTileDdx, lawnTileDdy);
                    if (lawn.Coverage > 0.001)
                    {
                        float handoff = LawnHandoffWeight(distToCam, tp.GrassRange, tp.GrassBladeHeight, lawn.Map0.b);
                        float lawnWeight = clamp(lawnFieldCoverage * lawn.Coverage * handoff, 0.0, 1.0);
                        if (lawnWeight > 0.001)
                        {
                            vec3 rootCol = ((tp.GrassEnabled & 2u) != 0u) ? groundBaseColor : GrassDecodeSrgbColor(tp.GrassRootColor);
                            vec3 tipCol = GrassDecodeSrgbColor(tp.GrassTipColor);
                            vec3 bladeCol = mix(rootCol, tipCol, smoothstep(0.05, 0.85, lawn.Map0.r)) *
                                            tp.GrassBrightness * lawn.Map0.g * mix(0.88, 1.12, lawn.Map0.b);
                            if (wetness > 0.0)
                                bladeCol *= mix(1.0, 0.72, clamp(wetness * tp.WetDarkening, 0.0, 1.0));
                            vec2 nXZ = lawn.Map1.rg * 2.0 - 1.0;
                            float nY = sqrt(max(1.0 - dot(nXZ, nXZ), 0.0));
                            vec3 bladeNormalWS = normalize(tangentT * nXZ.x + upN * nY + tangentB * nXZ.y);
                            baseColor = mix(baseColor, bladeCol, lawnWeight);
                            surfaceNormalWS = normalize(mix(surfaceNormalWS, bladeNormalWS, lawnWeight * 0.65));
                            roughness = mix(roughness, mix(0.88, 0.52, clamp(wetness, 0.0, 1.0)), lawnWeight);
                            specularIor = mix(specularIor, mix(1.16, 1.333, clamp(wetness, 0.0, 1.0)), lawnWeight);
                            grassCanopy = mix(grassCanopy, 1.0, lawnWeight * lawn.Map0.r);
                        }
                    }
                }
            }
        }
#endif

        // Spatially stable, screen-density-locked distant grass extending seamlessly from GrassRange
        // to the horizon (Includes/terrain_distant_grass.glsl). Pure ALU: runs in both profiles.
        // Bit 0 (1) = grass enabled, bit 6 (64) = distant grass enabled.
        if ((tp.GrassEnabled & 65u) == 65u)
        {
            float dgDistToCam = length(sIn.viewVectorWS);
            // Stay below the lowest jittered handoff edge (startBase - 0.11 * Range) so clump jitter
            // never gets clipped into a circular ring around the camera.
            float dgMinStart = max(tp.GrassRange * 0.12, 4.0);
            if (dgDistToCam >= dgMinStart)
            {
                float dgFieldCoverage = tp.GrassCanopyOcclusion > 0.0
                    ? clamp((1.0 - preLawnGrassCanopy) / tp.GrassCanopyOcclusion, 0.0, 1.0)
                    : GrassFieldCoverage(
                          GrassSplatCoverage(weights, min(tp.GrassLayerIndex, 3u), tp.GrassMaskThreshold,
                                             (GE_CBT_SURFACE_PAGES && surfPages.Resolved) || CBT_HAS_SPLATMAP(tp)
                                                 || (GE_CBT_ATLAS_BACKED && gCbtSurf.Params.AtlasBacked != 0u
                                                     && CBT_HAS_ATLAS_MAP(gCbtSurf.Params.AtlasSplatBindless))),
                          (GE_CBT_SURFACE_PAGES && surfPages.Resolved) ? surfPages.Grass : CBT_GrassRegionControls(tp, sIn.uv0));
                if (dgFieldCoverage > 0.001)
                {
                    DistantGrassField dg = DistantGrassSampleField(sIn.positionWS.xz, grassFootprint,
                                                                   tp.GrassBladeWidth);
                    float dgHandoff = DistantGrassHandoffWeight(dgDistToCam, tp.GrassRange,
                                                                 tp.GrassBladeHeight, dg.Clump);
                    float dgWeight = clamp(dgFieldCoverage * dgHandoff, 0.0, 1.0);
                    if (dgWeight > 0.001)
                    {
                        vec3 rootCol = ((tp.GrassEnabled & 2u) != 0u) ? groundBaseColor : GrassDecodeSrgbColor(tp.GrassRootColor);
                        vec3 tipCol = GrassDecodeSrgbColor(tp.GrassTipColor);
                        vec3 backlightCol = GrassDecodeSrgbColor(tp.GrassBacklightColor);

                        float ndotv = clamp(dot(surfaceNormalWS, sIn.viewDirWS), 0.0, 1.0);
                        float grazing = pow(1.0 - ndotv, 1.45);
                        float tipMix = clamp(mix(dg.BladeTip, 0.84, grazing * 0.38), 0.0, 1.0);

                        float gust = DistantGrassWindGust(sIn.positionWS.xz, tp.GrassWindDirection,
                                                          tp.GrassWindGustSpeed, tp.GrassWindGustScale,
                                                          tp.GrassWindStrength, tp.GrassWindSeed,
                                                          Light.uTimeParams.z);
                        float windGate = clamp(tp.GrassWindStrength, 0.0, 1.0);

                        // Match the 3D blade canopy gradient (terrain_grass_surface.glsl): under Auto +
                        // Splat Root Color, the blade transitions to tipCol across GroundTintHeight so
                        // most of the visible upper meadow matches tipCol rather than darkening toward soil.
                        bool dgRootFromGround = (tp.GrassEnabled & 34u) == 34u;
                        float dgTintFrac = clamp(tp.GrassGroundTintHeight / max(tp.GrassBladeHeight, 0.001), 0.01, 1.0);
                        float dgTintRise = dgRootFromGround
                            ? smoothstep(0.0, dgTintFrac, mix(0.18, 1.0, tipMix))
                            : smoothstep(0.06, 0.90, tipMix);
                        vec3 dgCanopyCol = mix(rootCol, tipCol, dgTintRise);
                        vec3 meadowCol = mix(rootCol, dgCanopyCol, mix(0.58, 1.0, tipMix)) * tp.GrassBrightness;
                        // Preserve tuft contrast even when the root tint reaches the tip early.
                        meadowCol *= 1.0 + (dg.BladeTip - 0.62) * 0.38;
                        meadowCol *= mix(1.0, mix(0.90, 1.10, dg.Clump), clamp(tp.GrassRandomBrightness, 0.0, 0.65));
                        meadowCol *= mix(1.0, mix(0.78, 1.10, gust), windGate);
                        if (wetness > 0.0)
                            meadowCol *= mix(1.0, 0.72, clamp(wetness * tp.WetDarkening, 0.0, 1.0));

                        // Match the two-face sky-gather tint lift that 3D blades carry through diffuse transmission.
                        const vec3 kDgLuma = vec3(0.2126, 0.7152, 0.0722);
                        float dgThrough = clamp(tp.GrassTranslucency, 0.0, 1.0) * smoothstep(0.16, 0.95, tipMix);
                        vec3 dgTransAlbedo = backlightCol * (dot(meadowCol, kDgLuma) / max(dot(backlightCol, kDgLuma), 1e-4));
                        meadowCol += dgTransAlbedo * (dgThrough * 0.14);

                        if (dot(Light.uLightDirWorld.xyz, Light.uLightDirWorld.xyz) > 0.0)
                        {
                            vec3 sunDirWS = normalize(-Light.uLightDirWorld.xyz);
                            float sunFacing = smoothstep(-0.08, 0.25, dot(surfaceNormalWS, sunDirWS));
                            float backlit = DistantGrassBacklightFactor(sIn.viewDirWS, sunDirWS, tp.GrassTranslucency);
                            meadowCol += backlightCol * (backlit * sunFacing * smoothstep(0.18, 0.92, tipMix) *
                                                         (0.45 + 0.55 * grazing) * 0.85);
                        }

                        vec2 windDir = vec2(cos(tp.GrassWindDirection), sin(tp.GrassWindDirection));
                        vec2 pertXZ = dg.GradXZ * (0.11 * dg.DetailFade) + windDir * ((gust - 0.5) * 0.10 * windGate);
                        vec3 dgNormalWS = normalize(vec3(surfaceNormalWS.x - pertXZ.x,
                                                         max(surfaceNormalWS.y, 0.05),
                                                         surfaceNormalWS.z - pertXZ.y));
                        // Blend smoothly from canopy soil matte toward upper-leaf velvet to match 3D blades.
                        float dgRoughness = mix(0.95, 0.80, tipMix);
                        if (wetness > 0.0)
                            dgRoughness = mix(dgRoughness, 0.38, clamp(wetness * tp.WetGloss, 0.0, 1.0));
                        float dgSpecIor = mix(1.16, 1.333, clamp(wetness, 0.0, 1.0));
                        // Subpixel blades still contain shaded stems between the lit tips.
                        float dgCanopy = mix(preLawnGrassCanopy, 1.0,
                                             clamp(smoothstep(0.12, 0.85, tipMix) * 0.63 + grazing * 0.12, 0.0, 1.0));

                        baseColor = mix(baseColor, meadowCol, dgWeight);
                        surfaceNormalWS = normalize(mix(surfaceNormalWS, dgNormalWS, dgWeight * 0.72));
                        roughness = mix(roughness, dgRoughness, dgWeight);
                        specularIor = mix(specularIor, dgSpecIor, dgWeight);
                        grassCanopy = mix(grassCanopy, dgCanopy, dgWeight);
                    }
                }
            }
        }
    }

    // The canopy shade of the grass standing here, the same depth its blade roots take
    // (terrain_grass_surface.glsl): the soil under a field gets less of the sun and the sky than open
    // ground, and the contact is shaded on both sides or on neither. It is the share of the light that
    // reaches the ground (lightVisibility), so it dims the ground's specular as it dims its diffuse.
    o.baseColor = baseColor;
    o.lightVisibility = grassCanopy;
    // Renormalize only when a map actually contributed or puddles smoothed the surface.
    o.normalWS = surfaceNormalWS;
    o.metallic = metallic;
    o.roughness = roughness;
    o.specularIor = specularIor;
    o.opacity = 1.0;
    o.ao = ao;
    o.emissive = vec3(0.0);

    // Debug visualization (ledger cleanup): tint each CBT bisector triangle by its slot so the
    // live LEB bisection structure (triangle density, splits) reads directly on the surface.
    // custom0.x carries the bisector slot (flat -> constant per triangle), so adjacent triangles
    // get distinct hues and every edge is visible. Albedo-based (keeps the lit normal) so it
    // reads at any exposure. Off (the default) leaves shading untouched — planar/planet render
    // exactly as normal. Both domains reach this: DebugMode is uploaded for planar and sphere.
    uint debugMode = gCbtSurf.Params.DebugMode;
    if (GE_CBT_DEBUG_MODE && debugMode == CBT_DEBUG_FACETS)
    {
        uint slot = uint(max(sIn.custom0.x, 0.0));
        vec3 facet = fract(vec3(float(slot) * 0.6180339887,
                                float(slot) * 0.4501836112,
                                float(slot) * 0.7548776662));
        o.baseColor = 0.15 + 0.85 * facet; // lift off near-black so every facet reads
        o.metallic = 0.0;
        o.roughness = 1.0;
        o.emissive = vec3(0.0);
    }
    else if (GE_CBT_DEBUG_MODE && debugMode == CBT_DEBUG_ATLAS_SLOTS && GE_CBT_ATLAS_BACKED && gCbtSurf.Params.AtlasBacked != 0u)
    {
        // Atlas-resolve visualization (quality-sweep slice 1): run the SAME per-pixel resolve the
        // splat/normal taps use and tint by the resolved slot index (distinct hue per resident slot),
        // grey where the tile is out-of-window (coarse fallback). This is the manual check for the
        // fragment resolve path (offset-bound gAtlasRows + CBT_SurfResolve): slot boundaries and the
        // residency frontier read directly, and a set-2 binding-7 offset regression turns the terrain
        // a flat single color. Albedo-based so it reads at any exposure.
        AtlasResolve r = CBT_SurfResolve(sIn.uv0, gCbtSurf.Params);
        if (r.Resident)
        {
            uint col = uint(r.SlotUV.x * float(gCbtSurf.Params.AtlasSlotsPerRow));
            uint rw = uint(r.SlotUV.y * float(gCbtSurf.Params.AtlasSlotsPerRow));
            uint sid = rw * gCbtSurf.Params.AtlasSlotsPerRow + col;
            o.baseColor = 0.15 + 0.85 * fract(vec3(float(sid) * 0.6180339887,
                                                   float(sid) * 0.4501836112,
                                                   float(sid) * 0.7548776662));
        }
        else
        {
            o.baseColor = vec3(0.4); // out-of-window: coarse fallback
        }
        o.metallic = 0.0;
        o.roughness = 1.0;
        o.emissive = vec3(0.0);
    }
#ifdef GE_CBT_HOLE_MASK
    // Discard after all derivatives in EvaluateSurface have executed in uniform quad control flow.
    if (!isSphere && CBT_SampleHoleMaskDiscard(sIn.uv0))
    {
        o.opacity = 0.0;
        discard;
    }
#endif
    return o;
}
#endif
