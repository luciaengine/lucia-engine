// Built-in fallback surface shader (M0).
// Real usage should point GE_SURFACE_SHADER_PATH at a user-authored shader in Assets/.

#ifndef GE_STANDARD_SURFACE_GLSL
#define GE_STANDARD_SURFACE_GLSL

// Requires: Includes/surface_io.glsl (included by the adapter)

SurfaceOutput EvaluateSurface(SurfaceInput sIn)
{
    SurfaceOutput o = DefaultSurfaceOutput();
    o.baseColor = Mat.uBaseColor.rgb;
    o.opacity = Mat.uBaseColor.a;
    o.metallic = Mat.uParams0.x;
    o.roughness = Mat.uParams0.y;
    o.normalWS = normalize(sIn.normalWS);
#ifdef GE_VIRTUAL_MATERIAL_TEXTURES
    vec2 vmUv = sIn.uv0;
    vec2 vmUvDx = GE_DFDX(vmUv);
    vec2 vmUvDy = GE_DFDY(vmUv);
    if (Mat.VirtualMaterialBundleId != 0u)
    {
        bool vmResolved = false;
        GE_VirtualMaterialSample vmSample = GE_VirtualMaterialSampleByBundleId(
            Mat.VirtualMaterialBundleId,
            vmUv,
            vmUvDx,
            vmUvDy,
            GE_MATERIAL_MIP_BIAS + GE_VirtualMaterialGetDirectoryMipBias(),
            vmResolved);
        if (vmResolved)
        {
            o.baseColor *= vmSample.Color.rgb;
            o.opacity *= vmSample.Color.a;
            o.metallic *= vmSample.Orm.b;
            o.roughness *= vmSample.Orm.g;
            o.ao = vmSample.Orm.r;
#ifdef HAS_TANGENT
            o.normalWS = normalize(sIn.TBN * GE_DecodeTangentNormal(vmSample.Normal));
#endif
        }
#if !defined(GE_DEPTH_ONLY_FRAGMENT) && !defined(GE_MOTION_VECTORS)
        const uint vmDebugMode = GE_VirtualMaterialGetDirectoryDebugMode();
        if (vmDebugMode != 0u)
        {
            const uint vmBaseWord = GE_VirtualMaterialFindBundleBaseWord(Mat.VirtualMaterialBundleId);
            o.baseColor = GE_VirtualMaterialApplyDebugOverlay(vmSample, vmResolved, vmBaseWord, vmUv, o.baseColor);
        }
#endif
    }
#endif
    return o;
}

#endif // GE_STANDARD_SURFACE_GLSL
