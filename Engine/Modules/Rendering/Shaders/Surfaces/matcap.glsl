// Surface shader: MatCap (Material Capture spherical normal-space lookup).
// Maps view-space normal into a spherical MatCap texture for stylized/sculpt lookdev shading.

// @texture matcapMap srgb

SurfaceOutput EvaluateSurface(SurfaceInput sIn)
{
    SurfaceOutput o = DefaultSurfaceOutput();
    vec3 N = normalize(sIn.normalWS);
    vec3 V = normalize(sIn.viewDirWS);
    vec3 upRef = abs(V.y) < 0.99 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    vec3 right = normalize(cross(upRef, V));
    vec3 up = normalize(cross(V, right));

    vec2 matcapUv = vec2(dot(N, right), dot(N, up)) * 0.495 + 0.5;
    vec4 mc = texture(GE_USER_TEXTURE(matcapMap), clamp(matcapUv, vec2(0.002), vec2(0.998)));
    o.baseColor = mc.rgb * Mat.uBaseColor.rgb * sIn.vertexColor.rgb;
    o.opacity = mc.a * Mat.uBaseColor.a * sIn.vertexColor.a;
    o.normalWS = N;
    o.roughness = 0.95;
    o.metallic = 0.0;
    return o;
}
