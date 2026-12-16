// The far form of a mesh, drawn as one card that faces the eye (designs/rendering/far-representation.md, 4c).
// Stochastic single-frame TAA view selection, tight projected card cropping, atlas-level rectangular frame
// cropping, and thin-shell parallax march adapted from SamG-Coder/SmartImposter (MIT License; see
// THIRD_PARTY_NOTICES.md).
// Only the engine registers a material on this surface (FarFormMaterial). The file is both the material's
// surface and its vertex modifier; the stage defines choose the half that each stage compiles.
//
// The maps are an atlas of farFrameCount x farFrameCount frames of farFrameSize texels, frame (column, row)
// seen from GE_FarFrameDirection (octahedral_frames.glsl), each frame an orthographic view fitted to the
// sphere farSphere (center xyz and radius w, in the model's frame). Rows run top to bottom: a frame's first
// row shows the top of its view.
//   farMap0: base color (RGB, sRGB) and coverage (A).
//   farMap1: x and y of the mean normal (RG); the depth from the frame's front plane, 0 at the sphere's front
//            and 1 at its back (B); roughness (A).
//   farMap2: the material's ambient occlusion (R) and z of the mean normal (G).
//   The mean normal is the unnormalized mean of the unit normals under the texel, in the frame's own axes
//   (right, up, toward the frame's eye), each component signed with 0.5 as zero. Its length is Lm.
//   farMap3: the material's transmission share (R); bound and read only when farTransmission is 1.
// @texture farMap0 srgb
// @texture farMap1 linear
// @texture farMap2 linear
// @texture farMap3 linear
// @property int farFrameCount default=16 hidden
// @property int farFrameSize default=128 hidden
// @property int farMipCount default=6 hidden
// @property vec4 farSphere default=0,0,0,1 hidden
// @property vec4 farHalfExtents default=0,0,0,0 hidden
// @property vec4 farFrameRect default=0,0,0,0 hidden
// @property int farTransmission default=0 hidden

#include "Includes/octahedral_frames.glsl"
#if !defined(GE_SURFACE_CAPTURE)
#include "Includes/integer_hash.glsl"
#endif
#if defined(GE_STAGE_FRAGMENT) && !defined(GE_SURFACE_CAPTURE)
#include "Includes/interleaved_gradient_noise.glsl"
#endif
#if defined(GE_STAGE_FRAGMENT) && defined(GE_DIRECTIONAL_CASCADE)
#include "Includes/reverse_z.glsl"
#endif
// The match check's capture writes the blended coverage as the sample's alpha (adapter_forward.glsl), so the mean
// alpha of a texel's samples is the share of its pixels that a drawn quad keeps: its expected coverage.
#if defined(GE_STAGE_FRAGMENT) && defined(GE_SURFACE_CAPTURE)
#define GE_SURFACE_CAPTURES_COVERAGE
#endif

// The card's own varyings take locations 8 to 13, which the adapter gives to UV sets 2 to 7 and to the
// particle buffer. The card mesh has neither.
#if defined(HAS_UV2) || defined(GE_USER_PARTICLE_BUFFER)
#error "impostor.glsl: the far card's varyings take locations 8 to 13. Draw it with a mesh of at most two UV sets and no particle buffer."
#endif

// The quad is shaded, and writes its depth, where its view ray meets the stored depth (SurfaceOutput.depthOffset).
#ifndef GE_SURFACE_SHADES_ALONG_RAY
#error "impostor.glsl: register the far material with MaterialKeyword::SurfaceShadesAlongRay"
#endif

// The scale about the eye that takes the card's plane to the plane through the sphere's center, parallel to it:
// eyeDistance is the eye's distance from the sphere's center, in the model's frame.
float FarCenterPlaneScale(float eyeDistance, float radius)
{
    return eyeDistance / max(eyeDistance - radius, 1e-4 * radius);
}

#ifdef GE_STAGE_VERTEX

#include "Includes/eye_facing_basis.glsl"

layout(location = 8) GE_SURFACE_CENTROID out vec3 vFarRayStart; // model frame
layout(location = 9) flat out vec3 vFarEye;                      // model frame
layout(location = 10) flat out vec4 vFarBlend;                   // xyz: frame weights; w: GE_FarPackFrames
// The instance's normal matrix, by column; vFarNormal0.w holds the tree's key (FarTreeKey).
layout(location = 11) flat out vec4 vFarNormal0;
layout(location = 12) flat out vec3 vFarNormal1;
layout(location = 13) flat out vec3 vFarNormal2;

#ifndef GE_SURFACE_CAPTURE
// The count of the hash's low bits that the 24-bit key drops: the flat float that carries the key holds it exactly.
const uint kFarTreeKeyDroppedBits = 8u;

// The far tree's key: a hash of its instance's place (the sector and the translation in it), the same in every pass and
// every frame that draws the tree.
float FarTreeKey(InstanceData inst)
{
    vec3 place = inst.modelMatrix[3].xyz;
    uint key = GE_HashU32(uint(inst.sector.x));
    key = GE_HashU32(key ^ uint(inst.sector.y));
    key = GE_HashU32(key ^ uint(inst.sector.z));
    key = GE_HashU32(key ^ floatBitsToUint(place.x));
    key = GE_HashU32(key ^ floatBitsToUint(place.y));
    key = GE_HashU32(key ^ floatBitsToUint(place.z));
    return float(key >> kFarTreeKeyDroppedBits);
}
#endif

// The card mesh is a quad of corners (+-0.5, 0, +-0.5). The card faces the eye, stands at the sphere's front
// and spans the sphere's diameter, so it covers the sphere's outline from any eye outside the sphere. In a directional
// cascade it faces the sun instead: its shape depends on the light only.
vec3 ModifyVertex(vec3 position, InstanceData inst)
{
    vec3 center = Props.farSphere.xyz;
    float radius = Props.farSphere.w;
    bool hasTightBounds = Props.farHalfExtents.w > 0.5;
    vec3 halfExt = hasTightBounds ? min(max(Props.farHalfExtents.xyz, vec3(0.0)), vec3(radius)) : vec3(radius);
    float pad = 2.0 * radius / float(Props.farFrameSize);
    vec2 cardExtent = vec2(radius);
    // The normal matrix is transpose(inverse(M)), so its transpose takes a world direction into the
    // model's frame for any scale.
    mat3 toModel = transpose(inst.normalMatrix);
    vec2 corner = vec2(position.x, position.z) * 2.0;

#ifdef GE_DIRECTIONAL_CASCADE
    // The cascade binds identity view and projection and the light's orthographic view-projection in Cam.uVPRel: the
    // rows of its 3x3 part are the light view's right, up and depth axes, and depth grows toward the sun (reverse-Z).
    mat4 lightVP = Cam.uVPRel;
    vec3 lightRight = GE_SafeUnit(toModel * vec3(lightVP[0][0], lightVP[1][0], lightVP[2][0]), vec3(1.0, 0.0, 0.0));
    vec3 lightUp = GE_SafeUnit(toModel * vec3(lightVP[0][1], lightVP[1][1], lightVP[2][1]), vec3(0.0, 1.0, 0.0));
    vec3 towardSun = GE_SafeUnit(toModel * vec3(lightVP[0][2], lightVP[1][2], lightVP[2][2]), vec3(0.0, 0.0, -1.0));
    mat3 card = GE_EyeFacingBasis(towardSun, mat3(lightRight, lightUp, towardSun));
    if (hasTightBounds)
        cardExtent = min(vec2(dot(abs(card[0]), halfExt), dot(abs(card[1]), halfExt)) + pad, vec2(radius));
    vec3 point = center + card[2] * radius + card[0] * (corner.x * cardExtent.x) + card[1] * (corner.y * cardExtent.y);
    // Every ray runs along the light from the plane through the sphere's center; vFarEye holds its step toward the sun,
    // one radius long, because the light's eye lies at infinity.
    vFarRayStart = point - card[2] * radius;
    vFarEye = card[2] * radius;
#else
    // The eye and the sphere's center relative to the render origin, so both stay small at any distance.
    ivec3 originSector = Cam.uRenderOriginSector.xyz;
    vec3 eyeRel = GE_CameraEyeRel();
    vec3 centerRel = vec3(inst.sector - originSector) * GE_SECTOR_SIZE + (inst.modelMatrix * vec4(center, 1.0)).xyz;
    vec3 eye = center + toModel * (eyeRel - centerRel);

    mat4 view = Cam.uVRel;
    vec3 cameraRight = GE_SafeUnit(toModel * vec3(view[0][0], view[1][0], view[2][0]), vec3(1.0, 0.0, 0.0));
    vec3 cameraUp = GE_SafeUnit(toModel * vec3(view[0][1], view[1][1], view[2][1]), vec3(0.0, 1.0, 0.0));
    vec3 towardViewer = GE_SafeUnit(toModel * -vec3(view[0][2], view[1][2], view[2][2]), vec3(0.0, 0.0, -1.0));
    mat3 card = GE_EyeFacingBasis(eye - center, mat3(cameraRight, cameraUp, towardViewer));

    float eyeDist = length(eye - center);
    if (hasTightBounds && eyeDist > radius)
    {
        float eX = dot(abs(card[0]), halfExt);
        float eY = dot(abs(card[1]), halfExt);
        float eZ = min(dot(abs(card[2]), halfExt), radius);
        float projScale = (eyeDist - radius) / max(eyeDist - eZ, 1e-4 * radius);
        cardExtent = min(vec2(eX, eY) * projScale + pad, vec2(radius));
    }

    // The quad's +Y normal maps to the card's toward-eye axis with the orientation kept, so the card's
    // front faces the eye.
    vec3 point = center + card[2] * radius + card[0] * (corner.x * cardExtent.x) + card[1] * (corner.y * cardExtent.y);

    // The depth move of each fragment starts where its view ray crosses the plane through the sphere's
    // center, parallel to the card. That plane is a scale of the card about the eye, so the point
    // interpolates exactly; a start at the card's own plane moves the UV farther and misses more.
    vFarRayStart = eye + (point - eye) * FarCenterPlaneScale(eyeDist, radius);
    vFarEye = eye;
#endif

    // Every corner takes its frames from the direction at the center, so the four agree.
    GE_FarFrameBlend blend = GE_FarFrameBlendFor(card[2], Props.farFrameCount);
    vFarBlend = vec4(blend.weights, GE_FarPackFrames(blend, Props.farFrameCount));
#ifdef GE_SURFACE_CAPTURE
    vFarNormal0 = vec4(inst.normalMatrix[0], 0.0);
#else
    vFarNormal0 = vec4(inst.normalMatrix[0], FarTreeKey(inst));
#endif
    vFarNormal1 = inst.normalMatrix[1];
    vFarNormal2 = inst.normalMatrix[2];
    return point;
}

#endif // GE_STAGE_VERTEX

#ifdef GE_STAGE_FRAGMENT

layout(location = 8) GE_SURFACE_CENTROID in vec3 vFarRayStart;
layout(location = 9) flat in vec3 vFarEye;
layout(location = 10) flat in vec4 vFarBlend;
layout(location = 11) flat in vec4 vFarNormal0;
layout(location = 12) flat in vec3 vFarNormal1;
layout(location = 13) flat in vec3 vFarNormal2;

// Where the view ray of this fragment reads one frame: the atlas UV, clamped inside the frame's tile, the
// footprint of a pixel in atlas UV, where the ray meets the frame's stored depth, as a multiple of the
// eye's distance to the ray's start, the frame's axes in the model's frame, and whether the parallaxed hit
// stayed within the cropped frame rectangle (1.0 inside or uncropped, 0.0 outside).
struct FarFrameRead
{
    vec2 atlasUv;
    vec2 uvPerPixelX;
    vec2 uvPerPixelY;
    float hitAlongRay;
    GE_FarFrameAxes axes;
    float inBounds;
};

vec2 FarFrameDims()
{
    return Props.farFrameRect.x > 0.0 && Props.farFrameRect.y > 0.0
               ? Props.farFrameRect.xy
               : vec2(float(Props.farFrameSize));
}

vec2 FarFrameExtent(float radius)
{
    return Props.farFrameRect.z > 0.0 && Props.farFrameRect.w > 0.0
               ? Props.farFrameRect.zw
               : vec2(radius);
}

// The frame UV in [0, 1] of a point at `offset` from the sphere's center: the frame's orthographic view,
// rows top to bottom.
vec2 FarFrameUv(vec3 offset, GE_FarFrameAxes axes, vec2 frameExtent)
{
    return vec2(0.5 + dot(offset, axes.right) / (2.0 * frameExtent.x),
                0.5 - dot(offset, axes.up) / (2.0 * frameExtent.y));
}

vec2 FarAtlasUv(vec2 frameUv, ivec2 frame, int frameCount)
{
    return (vec2(frame) + frameUv) / float(frameCount);
}

// Keeps a frame UV inside its tile by half a texel of the coarser level of the trilinear pair, so no
// bilinear or trilinear read reaches the next frame (3c step 6). The level comes from the footprint, in
// frame texels per pixel, and the view's mip bias.
vec2 FarClampToTile(vec2 frameUv, vec2 frameUvPerPixelX, vec2 frameUvPerPixelY, vec2 frameDims)
{
    float footprint = max(length(frameUvPerPixelX * frameDims), length(frameUvPerPixelY * frameDims));
    float level = clamp(ceil(log2(max(footprint, 1e-8)) + ge_mipBiasParams.x), 0.0, float(Props.farMipCount - 1));
    vec2 halfTexel = (0.5 * exp2(level)) / frameDims;
    return clamp(frameUv, halfTexel, vec2(1.0) - halfTexel);
}

// How far along the view ray, in multiples of `ray` (the eye to the ray's start), the ray meets a frame's stored depth
// `storedDepth` (0 at the sphere's front, 1 at its back), from the ray's start at `offset` from the sphere's center.
float FarRayToHit(vec3 offset, vec3 ray, GE_FarFrameAxes axes, float storedDepth, float radius)
{
    float depthAlongForward = (2.0 * storedDepth - 1.0) * radius;
    float rayAlongForward = max(dot(ray, axes.forward), 1e-4 * length(ray));
    return (depthAlongForward - dot(offset, axes.forward)) / rayAlongForward;
}

// The read of one frame: the UV of the ray's start gives the frame's stored depth, and the UV moves to where
// the view ray meets that depth (the parallax between the true view and the frame's view).
FarFrameRead FarReadFrame(ivec2 frame, vec3 offset, vec3 offsetDx, vec3 offsetDy, vec3 ray, float radius)
{
    int frameCount = Props.farFrameCount;
    vec2 frameDims = FarFrameDims();
    vec2 frameExtent = FarFrameExtent(radius);
    bool isCropped = frameDims.x < float(Props.farFrameSize) || frameDims.y < float(Props.farFrameSize);
    GE_FarFrameAxes axes = GE_FarFrameAxesFor(GE_FarFrameDirection(frame, frameCount));
    vec2 startUv = FarFrameUv(offset, axes, frameExtent);
    // Analytic screen derivatives from uniform control flow: per-pixel frame picks never diverge quads.
    vec2 startUvPerPixelX = vec2(dot(offsetDx, axes.right), -dot(offsetDx, axes.up)) / (2.0 * frameExtent);
    vec2 startUvPerPixelY = vec2(dot(offsetDy, axes.right), -dot(offsetDy, axes.up)) / (2.0 * frameExtent);
    vec2 startAtlasUv =
        FarAtlasUv(FarClampToTile(startUv, startUvPerPixelX, startUvPerPixelY, frameDims), frame, frameCount);
    vec2 atlasPerPixelX = startUvPerPixelX / float(frameCount);
    vec2 atlasPerPixelY = startUvPerPixelY / float(frameCount);
    float storedDepth = textureGrad(GE_USER_TEXTURE(farMap1), startAtlasUv, atlasPerPixelX, atlasPerPixelY).b;

    float rayToHit = FarRayToHit(offset, ray, axes, storedDepth, radius);
    vec3 hit = offset + ray * rayToHit;
    vec2 rawMovedUv = FarFrameUv(hit, axes, frameExtent);
    vec2 movedUv = FarClampToTile(rawMovedUv, startUvPerPixelX, startUvPerPixelY, frameDims);

    FarFrameRead read;
    read.atlasUv = FarAtlasUv(movedUv, frame, frameCount);
    read.uvPerPixelX = atlasPerPixelX;
    read.uvPerPixelY = atlasPerPixelY;
    read.hitAlongRay = 1.0 + rayToHit;
    read.axes = axes;
    read.inBounds =
        (!isCropped || (all(greaterThanEqual(rawMovedUv, vec2(0.0))) && all(lessThanEqual(rawMovedUv, vec2(1.0)))))
            ? 1.0
            : 0.0;
    return read;
}

const float kFarShellDepth = 0.06;
const float kFarMarchCoverageMin = 0.02;

bool FarInFrame(vec2 uv)
{
    return all(greaterThanEqual(uv, vec2(0.0))) && all(lessThanEqual(uv, vec2(1.0)));
}

// Tests whether a ray point S (frame UV in xy, normalized forward depth [0, 1] in z) lies inside the
// thin foliage shell behind the frame's stored front surface, returning coverage there or 0 outside.
float FarMarchShellCoverage(ivec2 frame, int frameCount, vec2 marchPad, float marchLod, vec3 S, float shell,
                            bool isCropped)
{
    if (isCropped && !FarInFrame(S.xy))
        return 0.0;
    vec2 uv = FarAtlasUv(clamp(S.xy, marchPad, vec2(1.0) - marchPad), frame, frameCount);
    float storedDepth = textureLod(GE_USER_TEXTURE(farMap1), uv, marchLod).b;
    if (S.z < storedDepth || S.z > storedDepth + shell)
        return 0.0;
    return textureLod(GE_USER_TEXTURE(farMap0), uv, marchLod).a;
}

// Adaptive thin-shell parallax march in the frame's orthographic coordinates S(t) = A + B * t:
// requires a front (empty -> solid) crossing and evaluates coverage once per crossing (after binary
// refinement) so rays behind protruding clumps or through sparse foliage do not over-darken or streak.
FarFrameRead FarMarchFrame(ivec2 frame, vec3 offset, vec3 offsetDx, vec3 offsetDy, vec3 ray, float radius,
                           float threshold, bool stochastic, out vec4 sampledColor, out bool hitFound)
{
    int frameCount = Props.farFrameCount;
    vec2 frameDims = FarFrameDims();
    vec2 frameExtent = FarFrameExtent(radius);
    bool isCropped = frameDims.x < float(Props.farFrameSize) || frameDims.y < float(Props.farFrameSize);
    GE_FarFrameAxes axes = GE_FarFrameAxesFor(GE_FarFrameDirection(frame, frameCount));
    vec2 startUvPerPixelX = vec2(dot(offsetDx, axes.right), -dot(offsetDx, axes.up)) / (2.0 * frameExtent);
    vec2 startUvPerPixelY = vec2(dot(offsetDy, axes.right), -dot(offsetDy, axes.up)) / (2.0 * frameExtent);
    vec2 atlasPerPixelX = startUvPerPixelX / float(frameCount);
    vec2 atlasPerPixelY = startUvPerPixelY / float(frameCount);

    float footprint = max(length(startUvPerPixelX * frameDims), length(startUvPerPixelY * frameDims));
    float marchLod = clamp(floor(log2(max(footprint, 1e-8)) + ge_mipBiasParams.x), 0.0, float(Props.farMipCount - 1));
    vec2 marchPad = (0.5 * exp2(marchLod)) / frameDims;

    float rayLen = max(length(ray), 1e-6);
    vec3 A = vec3(FarFrameUv(offset, axes, frameExtent), 0.5 + dot(offset, axes.forward) / (2.0 * radius));
    vec3 B = vec3(dot(ray, axes.right) / (2.0 * frameExtent.x), -dot(ray, axes.up) / (2.0 * frameExtent.y),
                  dot(ray, axes.forward) / (2.0 * radius));
    float t0 = -1e6;
    float t1 = 1e6;
    int firstAxis = isCropped ? 0 : 2;
    for (int axis = firstAxis; axis < 3; ++axis)
    {
        float orig = A[axis];
        float dirComp = B[axis];
        if (abs(dirComp) < 1e-6)
        {
            if (orig < 0.0 || orig > 1.0)
            {
                t0 = 1.0;
                t1 = 0.0;
            }
        }
        else
        {
            float invDir = 1.0 / dirComp;
            float ta = (0.0 - orig) * invDir;
            float tb = (1.0 - orig) * invDir;
            t0 = max(t0, min(ta, tb));
            t1 = min(t1, max(ta, tb));
        }
    }
    if (t1 <= t0)
    {
        hitFound = false;
        if (!stochastic)
        {
            FarFrameRead fallback = FarReadFrame(frame, offset, offsetDx, offsetDy, ray, radius);
            sampledColor = vec4(
                textureGrad(GE_USER_TEXTURE(farMap0), fallback.atlasUv, fallback.uvPerPixelX, fallback.uvPerPixelY).rgb,
                0.0);
            fallback.inBounds = 0.0;
            return fallback;
        }
        FarFrameRead missed;
        missed.atlasUv = vec2(0.0);
        missed.uvPerPixelX = atlasPerPixelX;
        missed.uvPerPixelY = atlasPerPixelY;
        missed.hitAlongRay = 1.0;
        missed.axes = axes;
        missed.inBounds = 0.0;
        sampledColor = vec4(0.0);
        return missed;
    }

    vec2 uvSpan = abs(B.xy) * (t1 - t0) * (frameDims / exp2(marchLod));
    float texelSpan = max(uvSpan.x, uvSpan.y);
    if (texelSpan <= 2.0)
    {
        vec2 startAtlasUv =
            FarAtlasUv(FarClampToTile(A.xy, startUvPerPixelX, startUvPerPixelY, frameDims), frame, frameCount);
        float storedDepth = textureGrad(GE_USER_TEXTURE(farMap1), startAtlasUv, atlasPerPixelX, atlasPerPixelY).b;
        float rayToHit = FarRayToHit(offset, ray, axes, storedDepth, radius);
        vec2 rawMovedUv = A.xy + B.xy * rayToHit;
        vec2 movedUv = FarClampToTile(rawMovedUv, startUvPerPixelX, startUvPerPixelY, frameDims);
        FarFrameRead fastRead;
        fastRead.atlasUv = FarAtlasUv(movedUv, frame, frameCount);
        fastRead.uvPerPixelX = atlasPerPixelX;
        fastRead.uvPerPixelY = atlasPerPixelY;
        fastRead.hitAlongRay = 1.0 + rayToHit;
        fastRead.axes = axes;
        fastRead.inBounds = (!isCropped || FarInFrame(rawMovedUv)) ? 1.0 : 0.0;
        sampledColor = textureGrad(GE_USER_TEXTURE(farMap0), fastRead.atlasUv, atlasPerPixelX, atlasPerPixelY);
        sampledColor.a *= fastRead.inBounds;
        hitFound = !stochastic || (sampledColor.a > threshold);
        return fastRead;
    }

    float depthSpan = abs(B.z) * (t1 - t0);
    int steps = clamp(int(ceil(max(texelSpan, depthSpan / (0.65 * kFarShellDepth)))), 8, 24);
    float spanT = t1 - t0;
    float tStart = t0 - 0.01 * spanT;
    float shell = max(kFarShellDepth, 1.25 * depthSpan / float(steps));
    float dt = (t1 - tStart) / float(steps);
    float tPrev = tStart;
    bool inside = false;
    for (int i = 0; i <= steps; ++i)
    {
        float t = tStart + dt * float(i);
        vec3 S = A + B * t;
        float cov = FarMarchShellCoverage(frame, frameCount, marchPad, marchLod, S, shell, isCropped);
        bool solid = cov > kFarMarchCoverageMin;
        if (inside || i == 0)
        {
            inside = solid;
            tPrev = t;
            continue;
        }
        if (solid)
        {
            float lo = tPrev;
            float hi = t;
            for (int k = 0; k < 4; ++k)
            {
                float mid = 0.5 * (lo + hi);
                if (FarMarchShellCoverage(frame, frameCount, marchPad, marchLod, A + B * mid, shell, isCropped) >
                    kFarMarchCoverageMin)
                    hi = mid;
                else
                    lo = mid;
            }
            vec3 Sc = A + B * hi;
            vec2 movedUv = FarClampToTile(Sc.xy, startUvPerPixelX, startUvPerPixelY, frameDims);
            vec2 atlasUv = FarAtlasUv(movedUv, frame, frameCount);
            vec4 col = textureGrad(GE_USER_TEXTURE(farMap0), atlasUv, atlasPerPixelX, atlasPerPixelY);
            bool uvInBounds = !isCropped || FarInFrame(Sc.xy);
            if (!uvInBounds)
                col.a = 0.0;
            if (!stochastic || col.a > threshold)
            {
                float hitDepth = textureGrad(GE_USER_TEXTURE(farMap1), atlasUv, atlasPerPixelX, atlasPerPixelY).b;
                float refinedT = clamp(FarRayToHit(offset, ray, axes, hitDepth, radius), lo, hi);
                FarFrameRead hitRead;
                hitRead.atlasUv = atlasUv;
                hitRead.uvPerPixelX = atlasPerPixelX;
                hitRead.uvPerPixelY = atlasPerPixelY;
                hitRead.hitAlongRay = 1.0 + refinedT;
                hitRead.axes = axes;
                hitRead.inBounds = uvInBounds ? 1.0 : 0.0;
                sampledColor = col;
                hitFound = true;
                return hitRead;
            }
            inside = true;
        }
        tPrev = t;
    }

    hitFound = false;
    if (!stochastic)
    {
        FarFrameRead fallback = FarReadFrame(frame, offset, offsetDx, offsetDy, ray, radius);
        sampledColor = vec4(
            textureGrad(GE_USER_TEXTURE(farMap0), fallback.atlasUv, fallback.uvPerPixelX, fallback.uvPerPixelY).rgb,
            0.0);
        fallback.inBounds = 0.0;
        return fallback;
    }
    FarFrameRead missed;
    missed.atlasUv = vec2(0.0);
    missed.uvPerPixelX = atlasPerPixelX;
    missed.uvPerPixelY = atlasPerPixelY;
    missed.hitAlongRay = 1.0;
    missed.axes = axes;
    missed.inBounds = 0.0;
    sampledColor = vec4(0.0);
    return missed;
}

// The unnormalized mean normal of one frame's read, in the model's frame: x and y from map 1 RG and z from map 2 G, in
// the frame's axes (+z toward the frame's eye), turned into the model's frame. The stored vector is linear, so the
// filtered read is the mean of the texels' mean normals, and its length is their Lm.
vec3 FarMeanNormal(FarFrameRead read, vec4 surface, float meanZ)
{
    vec3 frameMean = vec3(surface.rg, meanZ) * 2.0 - 1.0;
    return read.axes.right * frameMean.x + read.axes.up * frameMean.y - read.axes.forward * frameMean.z;
}

#if defined(GE_LIT_ALONG_RAY) || defined(GE_DIRECTIONAL_CASCADE)
// One stored surface sample of the three frames' reads: the frame in which `pick` falls over the covered weights in frame
// order (pick in [0, their sum)), and map 1 at level 0 at the center of that frame's texel under its read. The remainder
// is where `pick` falls inside the picked frame's weight, as a share of that weight.
struct FarStoredSample
{
    FarFrameRead read;
    vec2 texelCenter;
    vec4 surface;
    float pickRemainder;
};

FarStoredSample FarPickStoredSample(FarFrameRead read0, FarFrameRead read1, FarFrameRead read2, vec3 covered, float pick)
{
    FarStoredSample stored;
    stored.read = read2;
    float below = covered.x + covered.y;
    float share = covered.z;
    if (pick < covered.x)
    {
        stored.read = read0;
        below = 0.0;
        share = covered.x;
    }
    else if (pick < covered.x + covered.y)
    {
        stored.read = read1;
        below = covered.x;
        share = covered.y;
    }
    vec2 atlasDims = float(Props.farFrameCount) * FarFrameDims();
    stored.texelCenter = (floor(stored.read.atlasUv * atlasDims) + 0.5) / atlasDims;
    stored.surface = textureLod(GE_USER_TEXTURE(farMap1), stored.texelCenter, 0.0);
    stored.pickRemainder = share > 0.0 ? (pick - below) / share : 1.0;
    return stored;
}
#endif

#ifdef GE_DIRECTIONAL_CASCADE
// The world distance along the light from the card to the cast depth: the stored sample's hit, moved away from the sun
// by the casters' slope factor times the slope of its stored normal, never past the sphere's far side. positionDx and
// positionDy step the card's world position by one cascade texel.
float FarCastDistance(FarStoredSample stored, float meanZ, vec3 offset, vec3 ray, float radius, vec3 positionDx,
                      vec3 positionDy)
{
    // The rows of the 3x3 part of the cascade's view-projection: the light view's right, up and depth axes; depth grows
    // toward the sun.
    vec3 lightRight = normalize(vec3(Cam.uVPRel[0][0], Cam.uVPRel[1][0], Cam.uVPRel[2][0]));
    vec3 lightUp = normalize(vec3(Cam.uVPRel[0][1], Cam.uVPRel[1][1], Cam.uVPRel[2][1]));
    vec3 towardSun = vec3(Cam.uVPRel[0][2], Cam.uVPRel[1][2], Cam.uVPRel[2][2]);
    // The card stands one radius toward the sun from the rays' start, and a hit is a multiple of the ray, one radius.
    float alongModel = radius * (1.0 + FarRayToHit(offset, ray, stored.read.axes, stored.surface.b, radius));
    // inverse(M) * L: a model length along the light is a world length along the light divided by its length.
    vec3 lightModel = vec3(dot(vFarNormal0.xyz, towardSun), dot(vFarNormal1, towardSun), dot(vFarNormal2, towardSun));
    float worldPerModel = length(towardSun) / max(length(lightModel), 1e-8 * length(towardSun));
    // The slope of a polygon with the stored normal, in depth per cascade texel, as the rasterizer takes it for a caster.
    vec3 modelMean = FarMeanNormal(stored.read, stored.surface, meanZ);
    vec3 normal = mat3(vFarNormal0.xyz, vFarNormal1, vFarNormal2) *
                  (length(modelMean) > 1e-4 ? modelMean : -stored.read.axes.forward);
    float acrossX = abs(dot(normal, lightRight)) * abs(dot(positionDx, lightRight));
    float acrossY = abs(dot(normal, lightUp)) * abs(dot(positionDy, lightUp));
    float alongSun = max(abs(dot(normal, towardSun)) / length(towardSun), 1e-8 * length(normal));
    float slopePush = -kReverseZShadowDepthBiasSlope * max(acrossX, acrossY) / alongSun;
    return min(alongModel * worldPerModel + slopePush, 2.0 * radius * worldPerModel);
}
#endif

#ifdef GE_LIT_ALONG_RAY
void FarApplySunReceiverSample(float storedDepth, vec3 offset, vec3 ray, GE_FarFrameAxes axes, float radius,
                               float centerPlaneScale, vec3 viewVectorWS, vec3 lightWS, inout SurfaceOutput o)
{
    float hitAlongRay = 1.0 + FarRayToHit(offset, ray, axes, storedDepth, radius);
    float sampleOffset = max(length(viewVectorWS) * (centerPlaneScale * hitAlongRay - 1.0), 0.0);
    o.shadowReceiverAlongRay = sampleOffset - o.depthOffset;
    // inverse(M) * L: a world move of lift / |inverse(M) * L| along L is a model move of exactly `lift`, for any scale.
    vec3 lightModel = vec3(dot(vFarNormal0.xyz, lightWS), dot(vFarNormal1, lightWS), dot(vFarNormal2, lightWS));
    o.shadowReceiverLift = (2.0 * radius / float(Props.farFrameSize)) / length(lightModel);
}

void FarSunReceiverFromSample(vec2 atlasUv, vec3 offset, vec3 ray, GE_FarFrameAxes axes, float radius,
                              float centerPlaneScale, vec3 viewVectorWS, vec3 lightWS, inout SurfaceOutput o)
{
    vec2 atlasDims = float(Props.farFrameCount) * FarFrameDims();
    vec2 texelCenter = (floor(atlasUv * atlasDims) + 0.5) / atlasDims;
    float storedDepth = textureLod(GE_USER_TEXTURE(farMap1), texelCenter, 0.0).b;
    FarApplySunReceiverSample(storedDepth, offset, ray, axes, radius, centerPlaneScale, viewVectorWS, lightWS, o);
}

// One stored surface sample reads the sun's shadow: the frame that the coverage threshold picks, map 1 at level 0, the
// view ray's hit, lifted 2R/F toward the sun. The threshold is under the covered weights' sum: the pixel is kept.
void FarSunReceiver(FarFrameRead read0, FarFrameRead read1, FarFrameRead read2, vec3 covered, float threshold,
                    vec3 offset, vec3 ray, float radius, float centerPlaneScale, vec3 viewVectorWS, vec3 lightWS,
                    inout SurfaceOutput o)
{
    FarStoredSample stored = FarPickStoredSample(read0, read1, read2, covered, threshold);
    FarApplySunReceiverSample(stored.surface.b, offset, ray, stored.read.axes, radius, centerPlaneScale, viewVectorWS,
                              lightWS, o);
}
#endif

#ifndef GE_SURFACE_CAPTURE
// The key's layout in FarCoverageThreshold: three bits swap, mirror x and mirror y the grid; two 8-bit fields at
// kFarGridShiftXFirstBit and kFarGridShiftYFirstBit move it in x and in y. The CPU twin (FarRepresentationGpuTestFixture.h)
// holds the same values.
const uint kFarGridSwapBit = 1u;
const uint kFarGridMirrorXBit = 2u;
const uint kFarGridMirrorYBit = 4u;
const uint kFarGridShiftXFirstBit = 3u;
const uint kFarGridShiftYFirstBit = 11u;
const uint kFarGridShiftMask = 255u;

// The view's threshold on this tree's copy of the pixel grid, turned, mirrored and moved by `key`, plus a fraction of
// `key`. A turn or a mirror changes the noise's argument by an amount that differs per pixel.
float FarCoverageThreshold(vec2 pixel, float phase, uint key)
{
    vec2 grid = floor(pixel);
    if ((key & kFarGridSwapBit) != 0u)
        grid = grid.yx;
    if ((key & kFarGridMirrorXBit) != 0u)
        grid.x = -grid.x;
    if ((key & kFarGridMirrorYBit) != 0u)
        grid.y = -grid.y;
    grid += vec2(float((key >> kFarGridShiftXFirstBit) & kFarGridShiftMask),
                 float((key >> kFarGridShiftYFirstBit) & kFarGridShiftMask));
    return fract(GE_CoverageThreshold(grid + 0.5, phase) + GE_HashUnit(key));
}
#endif

SurfaceOutput EvaluateSurface(SurfaceInput sIn)
{
    SurfaceOutput o = DefaultSurfaceOutput();
    float radius = Props.farSphere.w;
    vec3 offset = vFarRayStart - Props.farSphere.xyz;
    vec3 offsetDx = dFdx(offset);
    vec3 offsetDy = dFdy(offset);
#ifdef GE_DIRECTIONAL_CASCADE
    vec3 ray = -vFarEye;
#else
    vec3 ray = vFarRayStart - vFarEye;
#endif
    int frameCount = Props.farFrameCount;
    vec3 weights = vFarBlend.xyz;

#if !defined(GE_SURFACE_CAPTURE) && !defined(GE_DIRECTIONAL_CASCADE)
    if (any(notEqual(ge_taaJitter, vec4(0.0))) || ge_mipBiasParams.y != 0.0)
    {
        float framePick = FarCoverageThreshold(gl_FragCoord.xy + vec2(37.0, 17.0), ge_mipBiasParams.y,
                                               uint(vFarNormal0.w) ^ 0x9E3779B9u);
        int pickedSlot = framePick < weights.x ? 0 : (framePick < weights.x + weights.y ? 1 : 2);
        float threshold = FarCoverageThreshold(gl_FragCoord.xy, ge_mipBiasParams.y, uint(vFarNormal0.w));
        vec4 color = vec4(0.0);
        bool hitFound = false;
        FarFrameRead read = FarMarchFrame(GE_FarUnpackFrame(vFarBlend.w, pickedSlot, frameCount), offset, offsetDx,
                                          offsetDy, ray, radius, threshold, true, color, hitFound);
        if (!hitFound)
            discard;
#ifdef GE_PARALLAX_WRITES_DEPTH
        float centerPlaneScale = FarCenterPlaneScale(length(vFarEye - Props.farSphere.xyz), radius);
        float hitAlongRay = color.a > 0.0 ? read.hitAlongRay : 1.0 / centerPlaneScale;
        o.depthOffset = max(length(sIn.viewVectorWS) * (centerPlaneScale * hitAlongRay - 1.0), 0.0);
#ifdef GE_LIT_ALONG_RAY
        if (any(notEqual(sIn.primaryLightDirectionWS, vec3(0.0))))
            FarSunReceiverFromSample(read.atlasUv, offset, ray, read.axes, radius, centerPlaneScale,
                                     sIn.viewVectorWS, sIn.primaryLightDirectionWS, o);
#endif
#endif
        vec4 surface = textureGrad(GE_USER_TEXTURE(farMap1), read.atlasUv, read.uvPerPixelX, read.uvPerPixelY);
        vec2 occlusionMeanZ =
            textureGrad(GE_USER_TEXTURE(farMap2), read.atlasUv, read.uvPerPixelX, read.uvPerPixelY).rg;
        vec3 modelMean = FarMeanNormal(read, surface, occlusionMeanZ.g);
        float meanLength = length(modelMean);
        vec3 modelNormal = meanLength > 1e-4 ? modelMean / meanLength : -read.axes.forward;

        o.baseColor = color.rgb;
        o.opacity = 1.0;
        o.normalWS = normalize(mat3(vFarNormal0.xyz, vFarNormal1, vFarNormal2) * modelNormal);
        o.meanNormalLength = min(meanLength, 1.0);
        o.roughness = surface.a;
        o.metallic = 0.0;
        o.ao = occlusionMeanZ.r;
        if (Props.farTransmission != 0)
        {
            o.thickness =
                textureGrad(GE_USER_TEXTURE(farMap3), read.atlasUv, read.uvPerPixelX, read.uvPerPixelY).r;
            o.subsurfaceColor = o.baseColor;
        }
        return o;
    }
#endif

#ifdef GE_DIRECTIONAL_CASCADE
    FarFrameRead read0 = FarReadFrame(GE_FarUnpackFrame(vFarBlend.w, 0, frameCount), offset, offsetDx, offsetDy, ray,
                                      radius);
    FarFrameRead read1 = FarReadFrame(GE_FarUnpackFrame(vFarBlend.w, 1, frameCount), offset, offsetDx, offsetDy, ray,
                                      radius);
    FarFrameRead read2 = FarReadFrame(GE_FarUnpackFrame(vFarBlend.w, 2, frameCount), offset, offsetDx, offsetDy, ray,
                                      radius);

    vec4 color0 = textureGrad(GE_USER_TEXTURE(farMap0), read0.atlasUv, read0.uvPerPixelX, read0.uvPerPixelY);
    vec4 color1 = textureGrad(GE_USER_TEXTURE(farMap0), read1.atlasUv, read1.uvPerPixelX, read1.uvPerPixelY);
    vec4 color2 = textureGrad(GE_USER_TEXTURE(farMap0), read2.atlasUv, read2.uvPerPixelX, read2.uvPerPixelY);
    color0.a *= read0.inBounds;
    color1.a *= read1.inBounds;
    color2.a *= read2.inBounds;
#else
    vec4 color0 = vec4(0.0);
    vec4 color1 = vec4(0.0);
    vec4 color2 = vec4(0.0);
    bool hit0 = false;
    bool hit1 = false;
    bool hit2 = false;
    FarFrameRead read0 = FarMarchFrame(GE_FarUnpackFrame(vFarBlend.w, 0, frameCount), offset, offsetDx, offsetDy, ray,
                                       radius, 0.0, false, color0, hit0);
    FarFrameRead read1 = FarMarchFrame(GE_FarUnpackFrame(vFarBlend.w, 1, frameCount), offset, offsetDx, offsetDy, ray,
                                       radius, 0.0, false, color1, hit1);
    FarFrameRead read2 = FarMarchFrame(GE_FarUnpackFrame(vFarBlend.w, 2, frameCount), offset, offsetDx, offsetDy, ray,
                                       radius, 0.0, false, color2, hit2);
#endif
    vec4 color = color0 * weights.x + color1 * weights.y + color2 * weights.z;
    // Coverage first: a fragment that the blend does not cover reads no normal and is not shaded. The match check's
    // capture keeps every fragment that the blend covers at all and writes its coverage; a drawn far quad tests
    // against the pixel's threshold.
#ifdef GE_SURFACE_CAPTURE
    if (color.a <= 0.0)
        discard;
#else
    // A blend of coverage c keeps a share c of the pixels, so a part thinner than half a texel keeps its share. The
    // threshold takes the view's jitter phase, so a temporal resolver turns the kept pixels into the covered share; the
    // prepass and the color pass of a frame read one phase. A view without jittered TAA and a shadow view read phase 0.
    float threshold = FarCoverageThreshold(gl_FragCoord.xy, ge_mipBiasParams.y, uint(vFarNormal0.w));
#ifdef GE_DIRECTIONAL_CASCADE
    // The cast writes one stored sample per cascade texel: the frame that the threshold picks over the covered weights,
    // kept by that sample's own coverage against the threshold's remainder inside the frame's weight. The remainder does
    // not depend on the frame, so each frame keeps its own share. The texel's world steps come before the discard.
    vec3 positionDx = dFdx(sIn.positionRelWS);
    vec3 positionDy = dFdy(sIn.positionRelWS);
    vec3 castWeights = weights * vec3(color0.a, color1.a, color2.a);
    FarStoredSample stored = FarPickStoredSample(read0, read1, read2, castWeights,
                                                 threshold * (castWeights.x + castWeights.y + castWeights.z));
    if (textureLod(GE_USER_TEXTURE(farMap0), stored.texelCenter, 0.0).a <= stored.pickRemainder)
        discard;
    float storedMeanZ = textureLod(GE_USER_TEXTURE(farMap2), stored.texelCenter, 0.0).g;
    o.depthOffset = FarCastDistance(stored, storedMeanZ, offset, ray, radius, positionDx, positionDy);
    // The adapter's alpha test keeps the fragment; a cascade reads nothing else of the surface.
    o.opacity = 1.0;
    return o;
#else
    if (color.a <= threshold)
        discard;
#endif
#endif
#if defined(GE_PARALLAX_WRITES_DEPTH) && !defined(GE_DIRECTIONAL_CASCADE)
    // The shaded point: the mean of the frames' hits on the ray, weighted by blend weight times coverage. The card
    // point lies at 1 / scale of the ray's start, so the point lies (scale * hit - 1) eye-to-card distances behind
    // the card; a point in front of the card stays on it.
    vec3 coveredWeights = weights * vec3(color0.a, color1.a, color2.a);
    float coveredWeight = coveredWeights.x + coveredWeights.y + coveredWeights.z;
    float centerPlaneScale = FarCenterPlaneScale(length(vFarEye - Props.farSphere.xyz), radius);
    float hitAlongRay = coveredWeight > 0.0
        ? dot(coveredWeights, vec3(read0.hitAlongRay, read1.hitAlongRay, read2.hitAlongRay)) / coveredWeight
        : 1.0 / centerPlaneScale;
    o.depthOffset = max(length(sIn.viewVectorWS) * (centerPlaneScale * hitAlongRay - 1.0), 0.0);
#ifdef GE_LIT_ALONG_RAY
    // The sun's direction is zero when it delivers no light: then no shadow reads the receiver.
    if (any(notEqual(sIn.primaryLightDirectionWS, vec3(0.0))))
        FarSunReceiver(read0, read1, read2, coveredWeights, threshold, offset, ray, radius, centerPlaneScale,
                       sIn.viewVectorWS, sIn.primaryLightDirectionWS, o);
#endif
#endif

    vec4 surface0 = textureGrad(GE_USER_TEXTURE(farMap1), read0.atlasUv, read0.uvPerPixelX, read0.uvPerPixelY);
    vec4 surface1 = textureGrad(GE_USER_TEXTURE(farMap1), read1.atlasUv, read1.uvPerPixelX, read1.uvPerPixelY);
    vec4 surface2 = textureGrad(GE_USER_TEXTURE(farMap1), read2.atlasUv, read2.uvPerPixelX, read2.uvPerPixelY);
    vec2 occlusionMeanZ0 =
        textureGrad(GE_USER_TEXTURE(farMap2), read0.atlasUv, read0.uvPerPixelX, read0.uvPerPixelY).rg;
    vec2 occlusionMeanZ1 =
        textureGrad(GE_USER_TEXTURE(farMap2), read1.atlasUv, read1.uvPerPixelX, read1.uvPerPixelY).rg;
    vec2 occlusionMeanZ2 =
        textureGrad(GE_USER_TEXTURE(farMap2), read2.atlasUv, read2.uvPerPixelX, read2.uvPerPixelY).rg;
    // The blend's normals are the frames' normals together: the mean of their unnormalized means, in the model's frame.
    vec3 modelMean = FarMeanNormal(read0, surface0, occlusionMeanZ0.g) * weights.x +
                     FarMeanNormal(read1, surface1, occlusionMeanZ1.g) * weights.y +
                     FarMeanNormal(read2, surface2, occlusionMeanZ2.g) * weights.z;
    float meanLength = length(modelMean);
    vec3 modelNormal = meanLength > 1e-4 ? modelMean / meanLength : -read0.axes.forward;

    o.baseColor = color.rgb;
#ifdef GE_SURFACE_CAPTURE
    o.opacity = color.a;
#else
    // The test above decided the coverage, so the adapter's alpha test keeps the fragment.
    o.opacity = 1.0;
#endif
    o.normalWS = normalize(mat3(vFarNormal0.xyz, vFarNormal1, vFarNormal2) * modelNormal);
    o.meanNormalLength = min(meanLength, 1.0);
    o.roughness = surface0.a * weights.x + surface1.a * weights.y + surface2.a * weights.z;
    o.metallic = 0.0;
    o.ao = occlusionMeanZ0.r * weights.x + occlusionMeanZ1.r * weights.y + occlusionMeanZ2.r * weights.z;
    // A form whose materials let light through takes the share from map 3 (a branch that is the same for the whole
    // quad). The light through takes the base color as its tint, and the shared lighting adds it outside the shadow.
    if (Props.farTransmission != 0)
    {
        o.thickness =
            textureGrad(GE_USER_TEXTURE(farMap3), read0.atlasUv, read0.uvPerPixelX, read0.uvPerPixelY).r * weights.x +
            textureGrad(GE_USER_TEXTURE(farMap3), read1.atlasUv, read1.uvPerPixelX, read1.uvPerPixelY).r * weights.y +
            textureGrad(GE_USER_TEXTURE(farMap3), read2.atlasUv, read2.uvPerPixelX, read2.uvPerPixelY).r * weights.z;
        o.subsurfaceColor = o.baseColor;
    }
    return o;
}

#endif // GE_STAGE_FRAGMENT
