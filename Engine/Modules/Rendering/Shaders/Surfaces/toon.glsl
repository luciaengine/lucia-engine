// Surface shader: Stylized Toon / Cel Shading with gradient bands and Fresnel rim highlight.

// @texture albedoMap srgb
// @property vec4 toonRimColor "Rim Light Color & Power" default=1.0,0.95,0.85,3.5 group=Toon
// @property vec2 toonBands "Step Count & Shadow Lift" default=3.0,0.28 group=Toon

SurfaceOutput EvaluateSurface(SurfaceInput sIn)
{
    SurfaceOutput o = DefaultSurfaceOutput();
    vec3 N = normalize(sIn.normalWS);
    vec3 V = normalize(sIn.viewDirWS);
    vec4 albedo = texture(albedoMap, GE_TransformUV(sIn.uv0, sIn.textureST[0], sIn.textureST2[0])) *
                  Mat.uBaseColor * sIn.vertexColor;

    vec3 keyDir = normalize(vec3(0.45, 0.78, 0.42));
    float ndotl = clamp(dot(N, keyDir) * 0.5 + 0.5, 0.0, 1.0);
    float bands = max(Props.toonBands.x, 1.0);
    float q = floor(ndotl * bands) / bands;
    float shade = mix(clamp(Props.toonBands.y, 0.0, 1.0), 1.0, q);

    float rim = pow(clamp(1.0 - max(dot(N, V), 0.0), 0.0, 1.0), max(Props.toonRimColor.a, 0.5));
    o.baseColor = albedo.rgb * shade + Props.toonRimColor.rgb * rim * 0.35;
    o.opacity = albedo.a;
    o.emissive = Props.toonRimColor.rgb * rim * 0.15;
    o.normalWS = N;
    o.roughness = 0.85;
    o.metallic = 0.0;
    return o;
}
