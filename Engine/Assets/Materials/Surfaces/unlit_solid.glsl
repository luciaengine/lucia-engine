// Surface shader: Unlit (unified).
// Samples albedoMap through the adapter's slot alias; the declaration below
// routes it through the composer's named-slot resolver (canonical ordinal 0).
// When no texture is assigned, the 1x1 default white texture yields (1,1,1,1)
// so the material baseColor passes through. The slot's UV transform applies.

// @texture albedoMap srgb

SurfaceOutput EvaluateSurface(SurfaceInput sIn)
{
    SurfaceOutput o = DefaultSurfaceOutput();
    vec4 albedo = texture(albedoMap, GE_TransformUV(sIn.uv0, sIn.textureST[0], sIn.textureST2[0]));
    // custom0.rgb is the InstanceColor of a MeshRenderer instance: white unless one is set.
    // vertexColor is white for a mesh without a colour stream.
    o.baseColor = albedo.rgb * Mat.uBaseColor.rgb * sIn.vertexColor.rgb * sIn.custom0.rgb;
    o.opacity = albedo.a * Mat.uBaseColor.a * sIn.vertexColor.a;
    o.normalWS = normalize(sIn.normalWS);
    return o;
}
