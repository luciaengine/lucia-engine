// Double-sided PBR shader for procedurally generated 3D curled paint-peel flakes.
// Front face renders the entity's weathered outer paint coat; backface renders the matte chalky
// primer/adhesive underside with flipped shading normal, smooth micro-grain, and distance LOD fade.
//
// Vertex color channels packed by PaintPeelGenerator:
//   R = curl progress (0 attached root -> 1 lifted tip), G = per-flake random, B = cup lift, A = 1
//
// @property vec4 paintColor   "Paint Color"   default=0.20,0.40,0.46,1
// @property vec4 primerColor  "Primer Color"  default=0.72,0.69,0.63,1
// @property vec4 flakePbr     "Flake PBR"     default=0.46,0.02,18,35
// @property float alphaCutoff "Alpha Cutoff"  default=0.5 range=0,1

float GE_FlakeHash(vec2 p)
{
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float GE_FlakeSmoothNoise(vec2 p)
{
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    float a = GE_FlakeHash(i);
    float b = GE_FlakeHash(i + vec2(1.0, 0.0));
    float c = GE_FlakeHash(i + vec2(0.0, 1.0));
    float d = GE_FlakeHash(i + vec2(1.0, 1.0));
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

SurfaceOutput EvaluateSurface(SurfaceInput sIn)
{
    SurfaceOutput o = DefaultSurfaceOutput();

    // Smooth per-flake distance fade (no screen-space hash dither so flakes never blink when dollying).
    float dist = length(sIn.viewVectorWS);
    float fadeStart = max(Props.flakePbr.z, 1.0);
    float fadeEnd = max(Props.flakePbr.w, fadeStart + 1.0);
    if (dist <= fadeStart)
    {
        o.opacity = 1.0;
    }
    else
    {
        float fade = 1.0 - smoothstep(fadeStart, fadeEnd, dist);
        float flakeThreshold = mix(0.05, 0.95, clamp(sIn.vertexColor.g * 0.8 + sIn.vertexColor.r * 0.2, 0.0, 1.0));
        o.opacity = (fade > flakeThreshold) ? 1.0 : 0.0;
    }

#if defined(GE_DEPTH_ONLY_FRAGMENT) || defined(GE_MOTION_VECTORS)
    return o;
#else
    float curlU = clamp(sIn.vertexColor.r, 0.0, 1.0);
    float flakeRand = sIn.vertexColor.g;
    float rootBlend = mix(0.88, 1.0, smoothstep(0.0, 0.28, curlU));
    float toneShift = 0.95 + 0.10 * flakeRand;

    // Smooth continuous surface micro-grain (no pixelated floor() blocks).
    vec2 gUV = sIn.uv0 * 10.0 + vec2(flakeRand * 17.0, curlU * 5.0);
    float grain = GE_FlakeSmoothNoise(gUV) - 0.5;
    float gX = GE_FlakeSmoothNoise(gUV + vec2(0.15, 0.0)) - GE_FlakeSmoothNoise(gUV - vec2(0.15, 0.0));
    float gY = GE_FlakeSmoothNoise(gUV + vec2(0.0, 0.15)) - GE_FlakeSmoothNoise(gUV - vec2(0.0, 0.15));

    vec3 n = normalize(sIn.normalWS);
    vec3 ref = abs(n.y) < 0.99 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    vec3 T = normalize(cross(ref, n));
    vec3 B = normalize(cross(n, T));

    if (gl_FrontFacing)
    {
        // Outer painted coat: matches the host entity's paintColor & roughness seamlessly at the root lip.
        vec3 frontCol = Props.paintColor.rgb * toneShift * rootBlend;
        frontCol = mix(frontCol, Props.primerColor.rgb, smoothstep(0.84, 1.0, curlU) * 0.14);
        o.baseColor = frontCol;
        o.roughness = clamp(Props.flakePbr.x + (1.0 - curlU) * 0.06 + grain * 0.05, 0.06, 1.0);
        o.metallic = clamp(Props.flakePbr.y, 0.0, 1.0);
        o.ao = mix(0.75, 1.0, smoothstep(0.0, 0.35, curlU));
        o.normalWS = normalize(n - (T * gX + B * gY) * 0.08);
    }
    else
    {
        // Curled underside: matte chalky primer/adhesive coat with flipped normal.
        vec3 backCol = Props.primerColor.rgb * (0.90 + 0.14 * flakeRand) * mix(0.76, 1.0, curlU);
        o.baseColor = backCol;
        o.roughness = clamp(max(Props.flakePbr.x + 0.38, 0.78) + grain * 0.05, 0.65, 1.0);
        o.metallic = 0.02;
        o.ao = mix(0.60, 0.94, smoothstep(0.0, 0.50, curlU));
        o.normalWS = normalize(-n - (T * gX + B * gY) * 0.12);
    }

    o.coatNormalWS = o.normalWS;
    return o;
#endif
}
