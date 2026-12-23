// Procedural non-destructive Surface Aging PBR shader (6 degradation layers + unified masks + 12 debug views).
// Preserves the host material's base PBR maps (albedo, normal, metallic-roughness, AO) and layers:
//   1. Edge wear (curvature/convexity chipping)
//   2. General wear & tear (scratches, scuffs, abrasion)
//   3. Cavities (concavity grime, pitting, AO darkening)
//   4. Dirt (orientation-aware: top settled dust, side vertical streaks, ground splash, crevices)
//   5. Old decaying paint (continuous multi-octave warped fBM + Voronoi border cracking/flaking,
//      per-pixel tangent-space normal relief with zero 2x2 quad blockiness, substrate reveal)
//   6. Procedural moss (Lucia moss texture + coherent coverage + top/cavity/shade/moisture/curvature masks)
//
// Vertex color channels packed non-destructively by BuildAnalyzedOverlayMesh:
//   R = signedCurvature * 0.5 + 0.5, G = cavity, B = localHeight01, A = localBrushMask (0.5 = neutral)
//
// @texture albedoMap srgb
// @texture normalMap linear
// @texture metallicRoughnessMap linear
// @texture aoMap linear
// @texture mossAlbedoMap srgb
//
// @property vec4 baseTint        "Base Tint"         default=1,1,1,1
// @property vec4 basePbr         "Base PBR"          default=0,0.5,1,1
// @property vec4 controlParams   "Control Params"    default=1,1337,0,0
// @property vec4 curvatureParams "Curvature Params"  default=0,0.15,0.25,-0.35
// @property vec4 curvatureBand   "Curvature Band"    default=0.35,0.18,0.12,0
// @property vec4 orientUp        "Orientation Up"    default=0,1,0,1
// @property vec4 orientAngles    "Orientation Angle" default=0.743,0.573,0.292,0.25
// @property vec4 orientStrengths "Orient Strengths"  default=1,1,0.35,0
// @property vec4 heightParams    "Height Params"     default=0,0,1,0.15
// @property vec4 heightExtra     "Height Extra"      default=0.2,0,0.2,1
// @property vec4 edgeWearColor   "Edge Wear Color"   default=0.62,0.60,0.56,0.65
// @property vec4 edgeWearPbr     "Edge Wear PBR"     default=0.28,0.78,6,0.45
// @property vec4 edgeWearExtra   "Edge Wear Extra"   default=0.55,0.25,0,0
// @property vec4 wearTearColor   "Wear Tear Color"   default=0.48,0.45,0.41,0.45
// @property vec4 wearTearPbr     "Wear Tear PBR"     default=0.55,0.35,0.45,8
// @property vec4 wearTearExtra   "Wear Tear Extra"   default=0.22,0.15,0.50,0.20
// @property vec4 cavityColor     "Cavity Color"      default=0.11,0.10,0.09,0.60
// @property vec4 cavityPbr       "Cavity PBR"        default=0.90,0.72,5,0.35
// @property vec4 dirtTopColor    "Dirt Top Color"    default=0.42,0.38,0.32,0.55
// @property vec4 dirtSideColor   "Dirt Side Color"   default=0.18,0.14,0.10,0.65
// @property vec4 dirtParams      "Dirt Params"       default=0.85,0.60,0.50,1.6
// @property vec4 dirtPbr         "Dirt PBR"          default=0.55,0.88,0.55,0.45
// @property vec4 paintColor      "Paint Color"       default=0.20,0.40,0.46,0.85
// @property vec4 substrateColor  "Substrate Color"   default=0.34,0.26,0.21,0.48
// @property vec4 primerColor     "Primer Color"      default=0.72,0.69,0.63,0.45
// @property vec4 paintPbr        "Paint PBR"         default=0.46,0.02,0.78,0.35
// @property vec4 paintDetail     "Paint Detail"      default=4.5,6.0,0.75,0.025
// @property vec4 mossColor       "Moss Color"        default=0.22,0.34,0.13,0
// @property vec4 mossParams      "Moss Params"       default=0.78,0.55,0.35,0.45

// Bit-exact deterministic integer grid hashing shared with CPU SurfaceMaskEvaluator.cpp.
uint GE_AgingHashU32(uint x)
{
    x ^= x >> 16u;
    x *= 0x7feb352du;
    x ^= x >> 15u;
    x *= 0x846ca68bu;
    x ^= x >> 16u;
    return x;
}

float GE_AgingHashGrid3(ivec3 c, uint seed)
{
    uint h = GE_AgingHashU32(uint(c.x) * 0x9E3779B1u ^
                             GE_AgingHashU32(uint(c.y) * 0x85EBCA77u ^
                                             GE_AgingHashU32(uint(c.z) * 0xC2B2AE3Du ^ seed)));
    return float(h & 0x00FFFFFFu) * (1.0 / 16777216.0);
}

vec3 GE_AgingHashGrid3Vec(ivec3 c, uint seed)
{
    uint h0 = GE_AgingHashU32(uint(c.x) * 0x9E3779B1u ^
                              GE_AgingHashU32(uint(c.y) * 0x85EBCA77u ^
                                              GE_AgingHashU32(uint(c.z) * 0xC2B2AE3Du ^ seed)));
    uint h1 = GE_AgingHashU32(h0 ^ 0xA3C59AC3u);
    uint h2 = GE_AgingHashU32(h0 ^ 0x5B2E9D17u);
    return vec3(float(h0 & 0x00FFFFFFu), float(h1 & 0x00FFFFFFu), float(h2 & 0x00FFFFFFu)) * (1.0 / 16777216.0);
}

// C2 quintic-interpolated 3D value noise (zero grid-line normal discontinuities).
float GE_AgingValueNoise(vec3 p, uint seed)
{
    vec3 fi = floor(p);
    ivec3 i = ivec3(fi);
    vec3 f = p - fi;
    vec3 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);

    float n000 = GE_AgingHashGrid3(i + ivec3(0, 0, 0), seed);
    float n100 = GE_AgingHashGrid3(i + ivec3(1, 0, 0), seed);
    float n010 = GE_AgingHashGrid3(i + ivec3(0, 1, 0), seed);
    float n110 = GE_AgingHashGrid3(i + ivec3(1, 1, 0), seed);
    float n001 = GE_AgingHashGrid3(i + ivec3(0, 0, 1), seed);
    float n101 = GE_AgingHashGrid3(i + ivec3(1, 0, 1), seed);
    float n011 = GE_AgingHashGrid3(i + ivec3(0, 1, 1), seed);
    float n111 = GE_AgingHashGrid3(i + ivec3(1, 1, 1), seed);

    float nx00 = mix(n000, n100, u.x);
    float nx10 = mix(n010, n110, u.x);
    float nx01 = mix(n001, n101, u.x);
    float nx11 = mix(n011, n111, u.x);
    return mix(mix(nx00, nx10, u.y), mix(nx01, nx11, u.y), u.z);
}

float GE_AgingFbm3(vec3 p, uint seed)
{
    float v = 0.0;
    float a = 0.5;
    for (int i = 0; i < 3; ++i)
    {
        v += a * GE_AgingValueNoise(p, seed + uint(i) * 17u);
        p = p * 2.03 + vec3(7.1, 11.3, 5.7);
        a *= 0.5;
    }
    return clamp(v / 0.875, 0.0, 1.0);
}

float GE_AgingFbm5(vec3 p, uint seed)
{
    float v = 0.0;
    float a = 0.5;
    for (int i = 0; i < 5; ++i)
    {
        v += a * GE_AgingValueNoise(p, seed + uint(i) * 17u);
        p = p * 2.03 + vec3(7.1, 11.3, 5.7);
        a *= 0.5;
    }
    return clamp(v / 0.96875, 0.0, 1.0);
}

// Returns vec2(f1, f2 - f1): strictly continuous everywhere (no discontinuous cell-ID jumps).
vec2 GE_AgingVoronoi(vec3 p, uint seed)
{
    vec3 fb = floor(p);
    ivec3 b = ivec3(fb);
    vec3 f = p - fb;
    float f1 = 8.0;
    float f2 = 8.0;
    for (int z = -1; z <= 1; ++z)
    for (int y = -1; y <= 1; ++y)
    for (int x = -1; x <= 1; ++x)
    {
        ivec3 g = ivec3(x, y, z);
        vec3 o = GE_AgingHashGrid3Vec(b + g, seed);
        vec3 diff = vec3(g) + o - f;
        float d = length(diff);
        if (d < f1)
        {
            f2 = f1;
            f1 = d;
        }
        else if (d < f2)
        {
            f2 = d;
        }
    }
    return vec2(f1, f2 - f1);
}

// Exact paint-decay contour field shared bit-for-bit with CPU EvaluateSharedPaintDecayField().
// > 0 = intact paint, == 0 = torn peel boundary, < 0 = exposed substrate.
float GE_EvalPaintField(vec3 pWS, float convexity, float topW, float sideW, float paintHeightW,
                        float brushDelta, float paintDecayCfg, float peelStage, float crackFreq,
                        float flakeFreq, uint seedU)
{
    vec3 warp = vec3(
        GE_AgingFbm3(pWS * (flakeFreq * 1.15), seedU + 409u) - 0.5,
        GE_AgingFbm3(pWS * (flakeFreq * 1.15) + vec3(13.7, 5.1, 9.3), seedU + 419u) - 0.5,
        GE_AgingFbm3(pWS * (flakeFreq * 1.15) + vec3(4.2, 19.3, 11.1), seedU + 421u) - 0.5);

    vec3 stretched = vec3(pWS.x * flakeFreq + warp.x * 0.65,
                          pWS.y * flakeFreq * (1.0 - 0.30 * sideW) + warp.y * 0.65,
                          pWS.z * flakeFreq + warp.z * 0.65);
    vec2 flakeVor = GE_AgingVoronoi(stretched, seedU + 401u);
    float vorBorder = clamp(flakeVor.y * 1.45, 0.0, 1.0);

    float fbm5 = smoothstep(0.18, 0.82, GE_AgingFbm5(pWS * (crackFreq * 0.55) + warp * 0.42, seedU + 433u));
    float microChip = GE_AgingFbm3(pWS * (flakeFreq * 3.2) + warp * 0.20, seedU + 443u);

    float edgeStress = clamp(convexity * 0.55 + 0.08, 0.0, 1.0);
    float decayDrive = clamp(((paintDecayCfg + edgeStress * 0.14 + topW * 0.12) * peelStage + brushDelta * 0.5) * paintHeightW,
                             0.0, 1.0);
    return fbm5 * 0.58 + vorBorder * 0.26 + microChip * 0.16 - decayDrive;
}

// Smooth continuous paint height evaluated per-pixel for tangent-space central finite-difference normals.
float GE_EvalPaintHeight(vec3 pWS, float convexity, float topW, float sideW, float paintHeightW,
                         float brushDelta, float paintCovCfg, float paintDecayCfg,
                         float midStage, float peelStage,
                         float crackFreq, float flakeFreq, float edgeCurlRelief,
                         float blisterStrength, float globalIntensity, float aaWidth, uint seedU)
{
    float fC = GE_EvalPaintField(pWS, convexity, topW, sideW, paintHeightW, brushDelta,
                                 paintDecayCfg, peelStage, crackFreq, flakeFreq, seedU);
    float cov = smoothstep(-aaWidth, aaWidth, fC) * paintCovCfg;
    float peelRim = smoothstep(-aaWidth * 0.5, aaWidth * 1.5 + 0.02, fC) *
                    (1.0 - smoothstep(0.025, 0.12 + aaWidth, fC)) *
                    clamp(paintDecayCfg * peelStage * 2.0, 0.0, 1.0) * min(globalIntensity, 1.0);
    float blisterDrive = max(peelStage, midStage);
    float blisterN = GE_AgingFbm3(pWS * (crackFreq * 1.35), seedU + 479u);
    float blister = smoothstep(0.52, 0.85, blisterN) * blisterStrength * blisterDrive * (1.0 + topW * 0.35) *
                    cov * (0.35 + 0.65 * peelRim);
    vec2 crackVor = GE_AgingVoronoi(pWS * crackFreq, seedU + 457u);
    float crack = (1.0 - smoothstep(0.015, 0.085, crackVor.y)) * cov *
                  clamp(paintDecayCfg * max(peelStage, midStage * 0.90) * 1.4, 0.0, 1.0);
    return cov * 0.45 + blister * 0.30 + peelRim * 0.28 * edgeCurlRelief - crack * 0.22;
}

float GE_AgingApplyBrush(float val, float delta)
{
    if (delta > 0.0)
        return clamp(val + (1.0 - val) * delta, 0.0, 1.0);
    return clamp(val * (1.0 + delta), 0.0, 1.0);
}

float GE_AgingSelectOrient(vec3 weights, float targetMode, vec3 strengths, float customMask)
{
    int m = int(targetMode + 0.5);
    if (m == 1) return clamp(weights.x * strengths.x, 0.0, 1.0); // Top
    if (m == 2) return clamp(weights.y * strengths.y, 0.0, 1.0); // Side
    if (m == 3) return clamp(weights.z * strengths.z, 0.0, 1.0); // Underside
    if (m == 4) return clamp(customMask, 0.0, 1.0);              // CustomSlope
    return clamp(weights.x * strengths.x + weights.y * strengths.y + weights.z * strengths.z, 0.0, 1.0);
}

SurfaceOutput EvaluateSurface(SurfaceInput sIn)
{
    SurfaceOutput o = DefaultSurfaceOutput();

    vec2 uv = GE_TransformUV(sIn.uv0, sIn.textureST[0], sIn.textureST2[0]);
    vec4 baseAlbedoTex = texture(albedoMap, uv);
    o.opacity = baseAlbedoTex.a * Props.baseTint.a;

#if defined(GE_DEPTH_ONLY_FRAGMENT) || defined(GE_MOTION_VECTORS)
    return o;
#else
    // Host material PBR baseline
    vec4 mrTex = texture(metallicRoughnessMap, GE_TransformUV(sIn.uv0, sIn.textureST[2], sIn.textureST2[2]));
    float baseAo = texture(aoMap, GE_TransformUV(sIn.uv0, sIn.textureST[4], sIn.textureST2[4])).r;
    vec3 baseCol = baseAlbedoTex.rgb * Props.baseTint.rgb * sIn.custom0.rgb;
    float baseMetal = clamp(mrTex.b * Props.basePbr.x, 0.0, 1.0);
    float baseRough = clamp(mrTex.g * Props.basePbr.y, 0.04, 1.0);
    float globalIntensity = clamp(Props.basePbr.z, 0.0, 2.0);
    float reliefStrength = max(Props.basePbr.w, 0.0);

    vec3 geomN = normalize(sIn.normalWS);
#ifdef HAS_TANGENT
    vec3 baseTn = GE_DecodeTangentNormal(texture(normalMap, GE_TransformUV(sIn.uv0, sIn.textureST[1], sIn.textureST2[1])));
    vec3 surfN = normalize(sIn.TBN * baseTn);
#else
    vec3 surfN = geomN;
#endif

    // Smooth per-pixel orthonormal tangent frame for analytic finite-difference normals (no 2x2 quad derivatives).
    vec3 tanRef = abs(geomN.y) < 0.99 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    vec3 tanT = normalize(cross(tanRef, geomN));
    vec3 tanB = normalize(cross(geomN, tanT));

    // Analyzed geometry attributes packed in vertexColor by BuildAnalyzedOverlayMesh
    float signedCurvature = clamp(sIn.vertexColor.r * 2.0 - 1.0, -1.0, 1.0);
    float convexity = max(0.0, signedCurvature);
    float cavityAttr = clamp(sIn.vertexColor.g, 0.0, 1.0);
    float localHeight01 = clamp(sIn.vertexColor.b, 0.0, 1.0);
    float brushDelta = clamp(sIn.vertexColor.a * 2.0 - 1.0, -1.0, 1.0);

    float detailScale = max(Props.controlParams.x, 0.05);
    uint seedU = uint(max(Props.controlParams.y, 0.0) + 0.5);
    int debugView = int(Props.controlParams.z + 0.5);
    float groundHeight = Props.controlParams.w;

    // World-space coordinates (matches CPU 3D paint-peel / micro-scatter / moss placement identically).
    vec3 p = sIn.positionWS;
    float camDist = max(length(sIn.viewVectorWS), 0.15);
    float fdEps = clamp(camDist * 0.0014, 0.0012, 0.012) / clamp(detailScale, 0.5, 3.0);

    // --- Unified Curvature Mask ---
    int curvMode = int(Props.curvatureParams.x + 0.5);
    float curvThresh = Props.curvatureParams.y;
    float curvFalloff = max(Props.curvatureParams.z, 0.005);
    float curvMask = 0.0;
    if (curvMode == 0)
        curvMask = smoothstep(curvThresh, curvThresh + curvFalloff, max(0.0, signedCurvature));
    else if (curvMode == 1)
        curvMask = smoothstep(curvThresh, curvThresh + curvFalloff, max(0.0, -signedCurvature));
    else if (curvMode == 2)
        curvMask = smoothstep(curvThresh, curvThresh + curvFalloff, abs(signedCurvature));
    else
    {
        float lo = min(Props.curvatureParams.w, Props.curvatureBand.x);
        float hi = max(Props.curvatureParams.w, Props.curvatureBand.x);
        curvMask = smoothstep(lo - curvFalloff, lo, signedCurvature) *
                   (1.0 - smoothstep(hi, hi + curvFalloff, signedCurvature));
    }

    // --- Unified Orientation Mask (Top vs Side vs Underside) ---
    vec3 upDir = normalize(length(Props.orientUp.xyz) > 0.001 ? Props.orientUp.xyz : vec3(0.0, 1.0, 0.0));
    float dotUp = clamp(dot(geomN, upDir), -1.0, 1.0);
    if (Props.orientAngles.w > 0.001)
    {
        float nBreak = (GE_AgingFbm3(p * 1.8, seedU + 71u) - 0.5) * 2.0;
        dotUp = clamp(dotUp + nBreak * Props.orientAngles.w * 0.35, -1.0, 1.0);
    }
    float topCos = Props.orientAngles.x;
    float sideSin = Props.orientAngles.y;
    float orientSoft = max(Props.orientAngles.z, 0.01);
    float topW = smoothstep(topCos - orientSoft, topCos + orientSoft, dotUp);
    float underW = smoothstep(topCos - orientSoft, topCos + orientSoft, -dotUp);
    float sideW = 1.0 - smoothstep(sideSin - orientSoft * 0.5, sideSin + orientSoft, abs(dotUp));
    vec3 orientWeights = vec3(topW, sideW, underW);
    float customMin = min(Props.heightExtra.z, Props.heightExtra.w);
    float customMax = max(Props.heightExtra.z, Props.heightExtra.w);
    float customOrientW = smoothstep(customMin - orientSoft, customMin, dotUp) *
                          (1.0 - smoothstep(customMax, customMax + orientSoft, dotUp));

    // --- Unified Height Mask (ObjectLocal / WorldSpace / GroundProximity) ---
    int heightMode = int(Props.heightParams.x + 0.5);
    float heightMask = 1.0;
    if (heightMode != 0)
    {
        float hVal = (heightMode == 1) ? localHeight01
                   : (heightMode == 2) ? sIn.positionWS.y
                   : (sIn.positionWS.y - groundHeight);
        float hLo = min(Props.heightParams.y, Props.heightParams.z);
        float hHi = max(Props.heightParams.y, Props.heightParams.z);
        float hFall = max(Props.heightParams.w, 0.001);
        if (Props.heightExtra.x > 0.001)
        {
            float hn = (GE_AgingFbm3(p * 1.5, seedU + 109u) - 0.5) * 2.0;
            hVal += hn * Props.heightExtra.x * max(abs(hHi - hLo), hFall) * 0.25;
        }
        if (heightMode == 3)
        {
            heightMask = 1.0 - smoothstep(hHi, hHi + hFall, hVal);
            if (hLo > 0.0)
                heightMask *= smoothstep(hLo - hFall, hLo, hVal);
        }
        else
        {
            heightMask = smoothstep(hLo - hFall, hLo, hVal) * (1.0 - smoothstep(hHi, hHi + hFall, hVal));
        }
        if (Props.heightExtra.y > 0.5)
            heightMask = 1.0 - heightMask;
        heightMask = clamp(heightMask, 0.0, 1.0);
    }

    // Smooth 5-stage aging progression along GlobalIntensity [0..1] (all stage factors == 1.0 at GlobalIntensity == 1.0).
    float prog01 = clamp(globalIntensity, 0.0, 1.0);
    float progOver = max(globalIntensity, 1.0);
    float earlyStage = smoothstep(0.03, 0.38, prog01) * progOver; // Edge wear, scuffs, early dust
    float midStage = smoothstep(0.20, 0.56, prog01) * progOver;   // Cavities, cracking, blistering
    float peelStage = smoothstep(0.36, 0.88, prog01) * progOver;  // Active peeling + exposed substrate
    float lateStage = smoothstep(0.58, 0.96, prog01) * progOver;  // Late moss colonization

    // --- Layer 5: Decaying Paint (continuous fBM + Voronoi border, fwidth AA, per-pixel tangent normal relief) ---
    float paintCovCfg = clamp(Props.paintColor.a, 0.0, 1.0);
    float paintDecayCfg = clamp(Props.substrateColor.a, 0.0, 1.0);
    float paintHeightW = Props.curvatureBand.w > 0.5 ? heightMask : 1.0;
    float paintCoverage = 0.0;
    float paintDecay = 0.0;
    float paintPeelEdge = 0.0;
    float paintCrack = 0.0;
    float paintBlister = 0.0;
    vec3 paintNormalDelta = vec3(0.0);

    if (paintCovCfg > 0.001)
    {
        float crackFreq = max(0.1, Props.paintDetail.x * detailScale);
        float flakeFreq = max(0.1, Props.paintDetail.y * detailScale);
        float edgeCurlRelief = Props.paintDetail.z;

        // Evaluate continuous contour field at exact worldPos so the torn rim locks to CPU 3D peel anchors.
        float fC = GE_EvalPaintField(p, convexity, topW, sideW, paintHeightW, brushDelta,
                                     paintDecayCfg, peelStage, crackFreq, flakeFreq, seedU);
        float aaFC = max(fwidth(fC) * 1.25, 0.008);

        paintCoverage = smoothstep(-aaFC, aaFC, fC) * paintCovCfg;
        paintDecay = clamp(paintCovCfg - paintCoverage, 0.0, 1.0);
        paintPeelEdge = smoothstep(-aaFC * 0.5, aaFC * 1.5 + 0.02, fC) *
                        (1.0 - smoothstep(0.025, 0.12 + aaFC, fC)) *
                        clamp(paintDecayCfg * peelStage * 2.0, 0.0, 1.0) * min(globalIntensity, 1.0);

        vec2 crackVor = GE_AgingVoronoi(p * crackFreq, seedU + 457u);
        float aaCrack = max(fwidth(crackVor.y) * 1.35, 0.012);
        paintCrack = (1.0 - smoothstep(0.015, 0.015 + aaCrack + 0.055, crackVor.y)) *
                     paintCoverage * clamp(paintDecayCfg * max(peelStage, midStage * 0.90) * 1.4, 0.0, 1.0);

        float blisterN = GE_AgingFbm3(p * (crackFreq * 1.35), seedU + 479u);
        paintBlister = smoothstep(0.52, 0.85, blisterN) * Props.primerColor.a * max(peelStage, midStage) *
                       (1.0 + topW * 0.35) * paintCoverage * (0.35 + 0.65 * paintPeelEdge);

        // Per-pixel tangent-space central finite differences (completely eliminates 2x2 quad blockiness).
        if (reliefStrength > 0.001 && max(midStage, peelStage) > 0.001)
        {
            float smoothAA = max(aaFC, 0.016);
            float hTp = GE_EvalPaintHeight(p + tanT * fdEps, convexity, topW, sideW, paintHeightW, brushDelta,
                                           paintCovCfg, paintDecayCfg, midStage, peelStage, crackFreq, flakeFreq,
                                           edgeCurlRelief, Props.primerColor.a, globalIntensity, smoothAA, seedU);
            float hTm = GE_EvalPaintHeight(p - tanT * fdEps, convexity, topW, sideW, paintHeightW, brushDelta,
                                           paintCovCfg, paintDecayCfg, midStage, peelStage, crackFreq, flakeFreq,
                                           edgeCurlRelief, Props.primerColor.a, globalIntensity, smoothAA, seedU);
            float hBp = GE_EvalPaintHeight(p + tanB * fdEps, convexity, topW, sideW, paintHeightW, brushDelta,
                                           paintCovCfg, paintDecayCfg, midStage, peelStage, crackFreq, flakeFreq,
                                           edgeCurlRelief, Props.primerColor.a, globalIntensity, smoothAA, seedU);
            float hBm = GE_EvalPaintHeight(p - tanB * fdEps, convexity, topW, sideW, paintHeightW, brushDelta,
                                           paintCovCfg, paintDecayCfg, midStage, peelStage, crackFreq, flakeFreq,
                                           edgeCurlRelief, Props.primerColor.a, globalIntensity, smoothAA, seedU);
            float dHdT = (hTp - hTm) / (2.0 * fdEps);
            float dHdB = (hBp - hBm) / (2.0 * fdEps);
            float nScale = 0.016 * reliefStrength * max(edgeCurlRelief, 0.25);
            vec2 gradTB = vec2(dHdT, dHdB) * nScale;
            float gLen = length(gradTB);
            if (gLen > 0.65)
                gradTB *= (0.65 / gLen);
            paintNormalDelta = -(tanT * gradTB.x + tanB * gradTB.y);
        }
    }

    // --- Layer 1: Edge Wear ---
    float edgeWear = 0.0;
    if (Props.edgeWearColor.a > 0.001)
    {
        float chipN = GE_AgingFbm3(p * (Props.edgeWearPbr.z * detailScale), seedU + 101u);
        float eThresh = Props.curvatureBand.y;
        float eBase = smoothstep(eThresh, eThresh + 0.25,
                                 convexity + (chipN - 0.5) * Props.edgeWearPbr.w * 0.55);
        float eOrient = GE_AgingSelectOrient(orientWeights, Props.edgeWearExtra.z, Props.orientStrengths.xyz, customOrientW);
        float eH = Props.edgeWearExtra.w > 0.5 ? heightMask : 1.0;
        edgeWear = GE_AgingApplyBrush(eBase * eOrient * eH * Props.edgeWearColor.a * earlyStage, brushDelta);
    }

    // --- Layer 2: General Wear & Tear (scratches, scuffs, abrasion) ---
    float wearTear = 0.0;
    if (Props.wearTearColor.a > 0.001)
    {
        float wScale = Props.wearTearPbr.w * detailScale;
        float invLen = 1.0 / max(Props.wearTearPbr.y, 0.05);
        vec3 pA = vec3(p.x * wScale * 2.4, p.y * wScale * 0.45 * invLen, p.z * wScale * 2.4);
        vec3 pB = vec3((p.x + p.z) * wScale * 1.9, p.y * wScale * 1.9, (p.z - p.x) * wScale * 0.4 * invLen);
        float sA = smoothstep(1.0 - Props.wearTearPbr.x * 0.42, 0.96, GE_AgingFbm3(pA, seedU + 211u));
        float sB = smoothstep(1.0 - Props.wearTearPbr.x * 0.38, 0.96, GE_AgingFbm3(pB, seedU + 227u));
        float scuffs = smoothstep(0.45, 0.85, GE_AgingFbm3(p * (wScale * 0.6), seedU + 239u)) * Props.wearTearPbr.z;
        wearTear = GE_AgingApplyBrush(clamp(max(sA, sB) + scuffs * 0.7, 0.0, 1.0) * Props.wearTearColor.a * earlyStage,
                                      brushDelta);
    }

    // --- Layer 3: Cavities (concavity grime, ambient darkening, pitting) ---
    float cavities = 0.0;
    if (Props.cavityColor.a > 0.001)
    {
        float concave = max(cavityAttr, max(0.0, -signedCurvature));
        float gN = GE_AgingFbm3(p * (Props.cavityPbr.z * detailScale), seedU + 307u);
        vec2 pitV = GE_AgingVoronoi(p * (Props.cavityPbr.z * 1.8 * detailScale), seedU + 313u);
        float pits = smoothstep(0.28, 0.05, pitV.x) * Props.cavityPbr.w;
        float cBase = smoothstep(Props.curvatureBand.z, Props.curvatureBand.z + 0.35, concave + gN * 0.25);
        cavities = GE_AgingApplyBrush(clamp(cBase + pits * 0.45, 0.0, 1.0) * Props.cavityColor.a * midStage,
                                      brushDelta);
    }

    // --- Layer 4: Dirt (Top settled dust vs Side vertical streaks + Ground splash + Crevice fill) ---
    float dirt = 0.0;
    float topDust = 0.0;
    float sideStreaks = 0.0;
    float groundSplash = 0.0;
    if (Props.dirtTopColor.a > 0.001)
    {
        float groundDist = sIn.positionWS.y - groundHeight;
        float gProx = 1.0 - smoothstep(0.0, max(Props.dirtParams.x, 0.05), groundDist);
        float splashN = GE_AgingFbm3(p * (3.5 * detailScale), seedU + 353u);
        groundSplash = clamp(gProx * (0.45 + 0.55 * splashN) * Props.dirtSideColor.a, 0.0, 1.0);

        float dustN = GE_AgingFbm3(p * (2.2 * detailScale), seedU + 367u);
        topDust = clamp(topW * Props.orientStrengths.x * (0.35 + 0.65 * dustN) * Props.dirtParams.y, 0.0, 1.0);

        vec3 streakCoord = vec3(p.x * 6.5 * detailScale,
                                p.y * (1.2 / max(Props.dirtParams.w, 0.2)) * detailScale,
                                p.z * 6.5 * detailScale);
        float streakF = smoothstep(0.42, 0.86, GE_AgingFbm3(streakCoord, seedU + 383u));
        sideStreaks = clamp(sideW * Props.orientStrengths.y * streakF * Props.dirtParams.z, 0.0, 1.0);

        float creviceDirt = max(cavityAttr, cavities) * Props.dirtPbr.x;
        float combinedDirt = clamp(max(max(groundSplash, topDust), max(sideStreaks, creviceDirt)), 0.0, 1.0);
        dirt = GE_AgingApplyBrush(combinedDirt * heightMask * Props.dirtTopColor.a * earlyStage, brushDelta);
    }

    // --- Layer 6: Procedural Moss ---
    float moss = 0.0;
    vec3 mossTexCol = vec3(1.0);
    if (Props.mossColor.a > 0.001)
    {
        float phase = float(seedU % 4096u) * 0.618;
        float mossField = 0.5 + 0.25 * sin(sIn.positionWS.x * 2.3 + sIn.positionWS.z * 1.7 + phase)
                              + 0.25 * sin(sIn.positionWS.z * 3.1 - sIn.positionWS.y * 1.9 - phase);
        float mFbm = GE_AgingFbm3(p * (2.0 * detailScale), seedU + 521u);
        float patchW = clamp(mossField * 0.5 + mFbm * 0.5, 0.0, 1.0);

        float mTop = clamp((dot(geomN, upDir) + 0.25) / 1.15, 0.0, 1.0) * Props.mossParams.x;
        float mCav = max(cavityAttr, cavities) * Props.mossParams.y;
        float mCurv = curvMask * Props.mossParams.z;
        float mMoist = (1.0 - Props.mossParams.w) +
                       Props.mossParams.w * max(1.0 - smoothstep(0.0, max(Props.dirtParams.x * 1.5, 0.5),
                                                                 sIn.positionWS.y - groundHeight), heightMask);
        float rawMoss = clamp((mTop + mCav * 0.85 + mCurv * 0.45) * mMoist * (0.3 + 0.9 * patchW), 0.0, 1.0);
        moss = GE_AgingApplyBrush(smoothstep(0.25, 0.78, rawMoss) * Props.mossColor.a * lateStage, brushDelta);

        vec3 tw = pow(abs(geomN), vec3(4.0));
        tw /= max(tw.x + tw.y + tw.z, 1.0e-4);
        vec3 mx = texture(GE_USER_TEXTURE(mossAlbedoMap), p.zy * 2.5 * detailScale).rgb;
        vec3 my = texture(GE_USER_TEXTURE(mossAlbedoMap), p.xz * 2.5 * detailScale).rgb;
        vec3 mz = texture(GE_USER_TEXTURE(mossAlbedoMap), p.xy * 2.5 * detailScale).rgb;
        mossTexCol = mx * tw.x + my * tw.y + mz * tw.z;
    }

    // --- Debug Visualization Modes ---
    if (debugView != 0)
    {
        vec3 dbg = vec3(1.0);
        if (debugView == 1) dbg = vec3(edgeWear, edgeWear * 0.78, edgeWear * 0.25);
        else if (debugView == 2) dbg = vec3(wearTear * 0.95, wearTear * 0.55, wearTear * 0.20);
        else if (debugView == 3) dbg = vec3(cavities * 0.75, cavities * 0.20, cavities * 0.90);
        else if (debugView == 4) dbg = vec3(dirt * 0.65, dirt * 0.42, dirt * 0.18);
        else if (debugView == 5) dbg = vec3(paintDecay, paintCoverage * 0.85, paintBlister);
        else if (debugView == 6) dbg = vec3(paintPeelEdge, paintCrack * 0.80, paintBlister * 0.50);
        else if (debugView == 7) dbg = vec3(moss * 0.20, moss * 0.90, moss * 0.25);
        else if (debugView == 8)
        {
            float cPos = clamp(max(0.0, signedCurvature), 0.0, 1.0);
            float cNeg = clamp(max(0.0, -signedCurvature), 0.0, 1.0);
            dbg = vec3(0.08 + cPos * 0.92, 0.08 + (cPos + cNeg) * 0.22, 0.08 + cNeg * 0.92);
        }
        else if (debugView == 9) dbg = vec3(underW, topW, sideW);
        else if (debugView == 10) dbg = vec3(heightMask, smoothstep(0.2, 0.9, heightMask), 1.0 - heightMask * 0.75);
        else if (debugView == 11)
        {
            float bPos = max(0.0, brushDelta);
            float bNeg = max(0.0, -brushDelta);
            dbg = vec3(0.35 + bNeg * 0.65 - bPos * 0.25,
                       0.35 + bPos * 0.65 - bNeg * 0.25,
                       0.35 + bPos * 0.35 - bNeg * 0.25);
        }
        o.baseColor = dbg;
        o.roughness = 0.85;
        o.metallic = 0.0;
        o.ao = 1.0;
        o.normalWS = geomN;
        o.coatNormalWS = geomN;
        return o;
    }

    // --- Full PBR Layer Compositing ---
    vec3 col = baseCol;
    float rough = baseRough;
    float metal = baseMetal;
    float ao = baseAo;
    vec3 finalN = surfN;

    // Layer 1: Edge Wear (under intact paint coat when DecayingPaint is active, exposing worn metal on peeled areas)
    if (edgeWear > 0.001)
    {
        col = mix(col, Props.edgeWearColor.rgb, edgeWear);
        rough = mix(rough, Props.edgeWearPbr.x, edgeWear);
        metal = mix(metal, Props.edgeWearPbr.y, edgeWear);
        ao *= (1.0 - edgeWear * Props.edgeWearExtra.y * 0.25);
    }

    // Layer 5: Decaying Paint over Exposed Substrate / Worn Edges
    if (paintCovCfg > 0.001)
    {
        vec3 subCol = mix(col, Props.substrateColor.rgb, paintDecay * 0.80);
        vec3 pntCol = mix(Props.paintColor.rgb, Props.primerColor.rgb, paintPeelEdge * 0.35);
        col = mix(subCol, pntCol, paintCoverage);
        rough = mix(mix(rough, Props.paintPbr.z, paintDecay * 0.80), Props.paintPbr.x, paintCoverage);
        metal = mix(mix(metal, Props.paintPbr.w, paintDecay * 0.80), Props.paintPbr.y, paintCoverage);
        ao *= (1.0 - paintPeelEdge * 0.35 - paintCrack * 0.30);
        finalN = normalize(finalN + paintNormalDelta);
    }

    // Layer 2: Wear & Tear
    if (wearTear > 0.001)
    {
        col = mix(col, Props.wearTearColor.rgb, wearTear * 0.75);
        rough = clamp(rough + Props.wearTearExtra.x * wearTear, 0.04, 1.0);
        metal = clamp(metal + Props.wearTearExtra.y * wearTear, 0.0, 1.0);
        ao *= (1.0 - wearTear * Props.wearTearExtra.w);
    }

    // Layer 3: Cavities
    if (cavities > 0.001)
    {
        col = mix(col, Props.cavityColor.rgb, cavities * 0.85);
        rough = mix(rough, Props.cavityPbr.x, cavities);
        metal *= (1.0 - cavities * 0.85);
        ao *= (1.0 - cavities * Props.cavityPbr.y);
    }

    // Layer 4: Dirt
    if (dirt > 0.001)
    {
        float topRatio = topDust / max(topDust + sideStreaks + groundSplash, 0.0001);
        vec3 dirtCol = mix(Props.dirtSideColor.rgb, Props.dirtTopColor.rgb, topRatio);
        col = mix(col, dirtCol, dirt);
        rough = mix(rough, Props.dirtPbr.y, dirt);
        metal *= (1.0 - dirt * 0.90);
        ao *= (1.0 - dirt * Props.dirtPbr.w);
    }

    // Layer 6: Procedural Moss
    if (moss > 0.001)
    {
        vec3 mCol = Props.mossColor.rgb * mix(vec3(0.75), mossTexCol * 1.45, 0.65);
        col = mix(col, mCol, moss);
        rough = mix(rough, 0.92, moss);
        metal *= (1.0 - moss);
        ao *= (1.0 - moss * 0.28);
        float ndv = clamp(dot(finalN, sIn.viewDirWS), 0.0, 1.0);
        float velvet = pow(1.0 - ndv, 3.0) * moss * 0.22;
        col += Props.mossColor.rgb * velvet;
    }

    // Per-pixel tangent-space micro-grain normal relief for dirt / wear / cavities / moss (zero 2x2 quad derivatives).
    float microWeight = clamp(wearTear * Props.wearTearExtra.z * 0.45 +
                              cavities * 0.35 +
                              dirt * Props.dirtPbr.z * 0.40 +
                              moss * 0.65, 0.0, 1.0) * reliefStrength;
    if (microWeight > 0.01)
    {
        float mFreq = 14.0 * detailScale;
        float mTp = GE_AgingFbm3((p + tanT * fdEps) * mFreq, seedU + 607u);
        float mTm = GE_AgingFbm3((p - tanT * fdEps) * mFreq, seedU + 607u);
        float mBp = GE_AgingFbm3((p + tanB * fdEps) * mFreq, seedU + 607u);
        float mBm = GE_AgingFbm3((p - tanB * fdEps) * mFreq, seedU + 607u);
        vec2 mGrad = vec2((mTp - mTm) / (2.0 * fdEps), (mBp - mBm) / (2.0 * fdEps)) * (0.0045 * microWeight);
        float mLen = length(mGrad);
        if (mLen > 0.35)
            mGrad *= (0.35 / mLen);
        finalN = normalize(finalN - (tanT * mGrad.x + tanB * mGrad.y));
    }

    o.baseColor = max(col, vec3(0.0));
    o.roughness = clamp(rough, 0.04, 1.0);
    o.metallic = clamp(metal, 0.0, 1.0);
    o.ao = clamp(ao, 0.0, 1.0);
    o.normalWS = finalN;
    o.coatNormalWS = finalN;
    return o;
#endif
}
