#version 450
#extension GL_GOOGLE_include_directive : require
#include "Includes/outline_plant_push.glsl"
#include "Includes/mask_coverage.glsl"

layout(set = 0, binding = 0) uniform sampler2D uAlbedoMap;
layout(location = 0) in vec2 vUV;
layout(location = 1) in float vSeed;
layout(location = 0) out vec2 oMask;

layout(location = 2) flat in uint vFade;
layout(location = 3) flat in vec2 vCode;
#define GE_LOD_CROSSFADE
#include "Includes/lod_crossfade.glsl"
#include "Includes/impostor_frame.glsl"
#include "Includes/impostor_sampling.glsl"

struct CardProperties { vec4 impostorAtlas; float impostorSilhouetteFrameSize; float alphaCutoff; };
struct CardInput { vec2 uv0; vec2 custom0; };
struct CardOutput { float opacity; };

float GE_OutlineCardOpacity()
{
    CardProperties Props = CardProperties(GE_OutlineAtlas(), GE_OutlineFrameSize(), 0.5);
    CardInput sIn = CardInput(vUV, vCode);
    CardOutput o;
#define albedoMap uAlbedoMap
#include "Includes/impostor_coverage.glsl"
#undef albedoMap
    return o.opacity;
}

void main()
{
    if (GE_OutlineCard())
    {
        if (GE_OutlineCardOpacity() < 0.5)
            discard;
    }
    else if (pc.cutoff > 0.0)
    {
        float alpha = texture(uAlbedoMap, vUV).a;
        float coverage = alpha * pc.opacity;
        if ((pc.flags & 8u) == 0u)
        {
            float footprint = GE_MaskCoverageMajorFootprint(dFdx(vUV), dFdy(vUV), 0.0);
            coverage = GE_MaskCoverageLeafOpacity(alpha, pc.opacity, pc.cutoff,
                                                  GE_MaskCoverageTailWeight(footprint), vSeed);
        }
        if (coverage < pc.cutoff)
            discard;
    }
    // A card and its mesh can disagree across several pixels. Dilation of
    // individual dither holes would paint solid yellow patches there.
    if ((vFade & kRenderedCardPair) != 0u)
    {
        float weight = float((vFade >> kLodFadeWeightShift) & kLodFadeWeightMask) * kLodFadeWeightScale;
        oMask = vec2(GE_OutlineCard() ? weight : 1.0 - weight);
        return;
    }
    if (!GE_LodCrossfadeKeep(vFade, gl_FragCoord.xy))
        discard;
    oMask = vec2(1.0);
}
