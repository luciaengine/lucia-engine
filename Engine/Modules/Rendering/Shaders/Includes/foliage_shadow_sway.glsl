#ifndef GE_FOLIAGE_SHADOW_SWAY_GLSL
#define GE_FOLIAGE_SHADOW_SWAY_GLSL

bool GE_FoliageShadowIsStill(InstanceData inst)
{
#ifdef GE_HAS_FOLIAGE_SHADOW_VIEWER
    float cutoff = Cam.uFoliageShadowViewer.w;
    if (cutoff < 0.0)
        return true;
    if (cutoff > 0.0)
    {
        vec3 root = vec3(inst.sector - Cam.uRenderOriginSector.xyz) * GE_SECTOR_SIZE + inst.modelMatrix[3].xyz;
        vec3 toViewer = root - Cam.uFoliageShadowViewer.xyz;
        return dot(toViewer, toViewer) > cutoff * cutoff;
    }
#endif
    return false;
}

#endif
