// Surface shader: Shadow Catcher.
// Receives real-time shadowing on a transparent backdrop (AR compositing, studio turntable planes).
// Outputs shadow tint as baseColor and shadow-modulated opacity.

// @property vec4 shadowTint "Shadow Tint & Strength" default=0.02,0.02,0.03,0.75 group=ShadowCatcher

SurfaceOutput EvaluateSurface(SurfaceInput sIn)
{
    SurfaceOutput o = DefaultSurfaceOutput();
    vec3 N = normalize(sIn.normalWS);
    vec3 L = normalize(vec3(0.35, 0.85, 0.4));
    float ndotl = max(dot(N, L), 0.0);
    float shadowMask = clamp(1.0 - ndotl * sIn.ao, 0.0, 1.0);
    o.baseColor = Props.shadowTint.rgb;
    o.opacity = clamp(shadowMask * Props.shadowTint.a * Mat.uBaseColor.a, 0.0, 1.0);
    o.normalWS = N;
    o.roughness = 1.0;
    o.metallic = 0.0;
    return o;
}
