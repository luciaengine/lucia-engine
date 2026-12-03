// @sg-graph WetMossReference
// @sg-materialized true
// @sg-variant HAS_TANGENT

SurfaceOutput EvaluateSurface(SurfaceInput sIn)
{
    SurfaceOutput o = DefaultSurfaceOutput();
    vec4 detail = texture(metallicRoughnessMap, sIn.uv0);
    float cover = detail.b;
    float moss = clamp(cover + (detail.a - 0.5) * 5.0 * cover * (1.0 - cover), 0.0, 1.0);
    vec3 graniteColor = mix(vec3(0.026, 0.029, 0.031), vec3(0.34, 0.30, 0.25), detail.r);
    vec3 mossColor = mix(vec3(0.015, 0.026, 0.007), vec3(0.22, 0.28, 0.046), detail.g);
    o.baseColor = mix(graniteColor, mossColor, moss);
#ifdef HAS_TANGENT
    o.normalWS = normalize(sIn.TBN * GE_DecodeTangentNormal(texture(normalMap, sIn.uv0)));
#else
    o.normalWS = normalize(sIn.normalWS);
#endif
    o.coatNormalWS = o.normalWS;
    o.roughness = mix(0.63, 0.91, moss);
    o.diffuseRoughness = mix(0.28, 0.84, moss);
    o.fuzzColor = moss * vec3(0.12, 0.16, 0.036);
    o.fuzzRoughness = moss * 0.76;
    o.clearCoat = Mat.uParams9.x;
    o.clearCoatIor = 1.333;
    o.clearCoatRoughness = 0.065;
    o.coatDarkening = 0.85;
    return o;
}
