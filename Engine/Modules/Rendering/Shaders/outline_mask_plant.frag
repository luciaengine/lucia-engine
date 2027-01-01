#version 450
#extension GL_GOOGLE_include_directive : require
#include "Includes/outline_plant_push.glsl"
#include "Includes/mask_coverage.glsl"

layout(set = 0, binding = 0) uniform sampler2D uAlbedoMap;
layout(location = 0) in vec2 vUV;
layout(location = 1) in float vSeed;
layout(location = 0) out vec2 oMask;

void main()
{
    if (pc.cutoff > 0.0)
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
    oMask = vec2(1.0);
}
