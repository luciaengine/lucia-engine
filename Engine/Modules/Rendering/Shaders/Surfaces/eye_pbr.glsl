// Surface shader: Physically-based Eye PBR with dual-lobe cornea/sclera specular,
// Snell parallax iris refraction, limbus darkening, sclera veining/subsurface tint,
// and tearline meniscus roughness.
//
// @texture albedoMap srgb
// @texture normalMap linear
// @property color irisColor "Iris Base Color" default=0.18,0.36,0.52 group=Iris
// @property color irisRingColor "Iris Inner Ring Color" default=0.38,0.28,0.12 group=Iris
// @property color scleraColor "Sclera Tint" default=0.92,0.90,0.88 group=Sclera
// @property color scleraVeinTint "Sclera Vein Tint" default=0.68,0.22,0.20 group=Sclera
// @property color scleraSubsurfaceTint "Sclera Subsurface Tint" default=0.88,0.42,0.36 group=Sclera
// @property float irisRadius "Iris Radius" default=0.22 range=0.05,0.45 group=Iris
// @property float pupilRadius "Pupil Radius" default=0.08 range=0.01,0.25 group=Iris
// @property float irisDepth "Iris Depth" default=0.08 range=0.0,0.25 group=Iris
// @property float corneaIor "Cornea IOR" default=1.376 range=1.0,1.8 group=Cornea
// @property float corneaRoughness "Cornea Roughness" default=0.035 range=0.005,0.25 group=Cornea
// @property float corneaCoatWeight "Cornea Clear Coat" default=1.0 range=0.0,1.0 group=Cornea
// @property float scleraRoughness "Sclera Roughness" default=0.26 range=0.05,0.8 group=Sclera
// @property float scleraVeinStrength "Sclera Vein Strength" default=0.22 range=0.0,1.0 group=Sclera
// @property float limbusWidth "Limbus Width" default=0.045 range=0.005,0.15 group=Limbus
// @property float limbusDarkening "Limbus Darkening" default=0.65 range=0.0,1.0 group=Limbus
// @property float tearlineRoughness "Tearline Roughness" default=0.015 range=0.005,0.15 group=Tearline
// @property float tearlineWidth "Tearline Meniscus Width" default=0.06 range=0.005,0.25 group=Tearline
// @property float tearlineStrength "Tearline Strength" default=0.75 range=0.0,1.0 group=Tearline
// @property float subsurfaceStrength "Subsurface Strength" default=0.55 range=0.0,1.0 group=Sclera

// Pure host-extractable eye optical math (component-wise ops and `f` literals for CPU parity tests).
// GE_SHARED_EYE_PBR_BEGIN
float GE_EyeClamp01(float x)
{
    return clamp(x, 0.0f, 1.0f);
}

float GE_EyeSmoothStep(float edge0, float edge1, float x)
{
    float denom = max(edge1 - edge0, 1.0e-5f);
    float t = GE_EyeClamp01((x - edge0) / denom);
    return t * t * (3.0f - 2.0f * t);
}

float GE_EyeDielectricF0(float ior)
{
    float safeIor = max(ior, 1.0f);
    float r = (safeIor - 1.0f) / (safeIor + 1.0f);
    return r * r;
}

float GE_EyeSchlickFresnel(float f0, float cosTheta)
{
    float c = GE_EyeClamp01(1.0f - GE_EyeClamp01(cosTheta));
    float c2 = c * c;
    return f0 + (1.0f - f0) * (c2 * c2 * c);
}

float GE_EyeGgxDistribution(float nDotH, float roughness)
{
    float r = max(roughness, 0.005f);
    float a = r * r;
    float a2 = a * a;
    float nh = GE_EyeClamp01(nDotH);
    float d = (nh * nh) * (a2 - 1.0f) + 1.0f;
    return a2 / max(3.14159265f * d * d, 1.0e-16f);
}

// Refracts the tangent-space eye view ray through the spherical cornea using Snell's law
// and shifts centered iris UV coordinates inward by irisDepth.
vec2 GE_EyeRefractedIrisUv(
    vec2 uvCentered,
    vec2 viewTsXY,
    float viewTsZ,
    float irisDepth,
    float corneaIor,
    float irisRadius)
{
    float safeIor = max(corneaIor, 1.0f);
    float invIor = 1.0f / safeIor;
    float radial = length(uvCentered);
    float lensWeight = 1.0f - GE_EyeSmoothStep(irisRadius * 0.85f, max(irisRadius * 1.15f, irisRadius + 0.02f), radial);
    float cosThetaI = max(viewTsZ, 0.05f);
    float sin2ThetaI = max(0.0f, 1.0f - cosThetaI * cosThetaI);
    float sin2ThetaT = min(0.95f, sin2ThetaI * invIor * invIor);
    float cosThetaT = sqrt(max(1.0f - sin2ThetaT, 0.05f));
    float refrScale = (invIor / max(cosThetaT, 0.25f)) * max(irisDepth, 0.0f) * lensWeight;
    return uvCentered - viewTsXY * refrScale;
}

float GE_EyeIrisMask(float radialDist, float irisRadius, float limbusWidth)
{
    float halfWidth = max(limbusWidth * 0.35f, 0.005f);
    return 1.0f - GE_EyeSmoothStep(irisRadius - halfWidth, irisRadius + halfWidth, radialDist);
}

float GE_EyePupilMask(float radialDist, float pupilRadius)
{
    float safeRadius = max(pupilRadius, 0.005f);
    float edge = max(safeRadius * 0.14f, 0.004f);
    return 1.0f - GE_EyeSmoothStep(safeRadius - edge, safeRadius + edge, radialDist);
}

// Darkened collagen ring around the iris-sclera boundary (limbus).
float GE_EyeLimbusDarkening(float radialDist, float irisRadius, float limbusWidth, float darkening)
{
    float w = max(limbusWidth, 0.005f);
    float distFromEdge = (radialDist - irisRadius) / w;
    float ring = exp(-distFromEdge * distFromEdge * 2.5f);
    return GE_EyeClamp01(1.0f - ring * GE_EyeClamp01(darkening));
}

// Wet meniscus band hugging the upper and lower eyelid margins in eye UV space.
float GE_EyeTearlineFactor(float uvY, float tearlineWidth)
{
    float w = max(tearlineWidth, 0.005f);
    float lidMargin = min(uvY, 1.0f - uvY);
    return 1.0f - GE_EyeSmoothStep(0.0f, w, lidMargin);
}

float GE_EyeBaseRoughness(
    float irisMask,
    float tearlineFactor,
    float corneaRoughness,
    float scleraRoughness,
    float tearlineRoughness,
    float tearlineStrength)
{
    float dryBase = mix(scleraRoughness, max(corneaRoughness * 2.2f, 0.08f), irisMask);
    float wetMix = GE_EyeClamp01(tearlineFactor * tearlineStrength);
    return mix(dryBase, tearlineRoughness, wetMix);
}

// Evaluates the combined dual-lobe specular intensity (sharp clear cornea lobe + softer sclera lobe).
float GE_EyeDualLobeSpecular(
    float nDotH,
    float nDotV,
    float corneaRoughness,
    float scleraRoughness,
    float corneaIor,
    float scleraIor,
    float irisMask,
    float tearlineFactor,
    float tearlineRoughness,
    float tearlineStrength)
{
    float wetMix = GE_EyeClamp01(tearlineFactor * tearlineStrength);
    float sharpRough = mix(corneaRoughness, tearlineRoughness, wetMix);
    float corneaWeight = max(GE_EyeClamp01(irisMask), wetMix);
    float corneaF = GE_EyeSchlickFresnel(GE_EyeDielectricF0(corneaIor), nDotV);
    float scleraF = GE_EyeSchlickFresnel(GE_EyeDielectricF0(scleraIor), nDotV);
    float corneaLobe = GE_EyeGgxDistribution(nDotH, sharpRough) * corneaF;
    float scleraLobe = GE_EyeGgxDistribution(nDotH, scleraRoughness) * scleraF;
    return mix(scleraLobe, corneaLobe + scleraLobe * 0.2f, corneaWeight);
}
// GE_SHARED_EYE_PBR_END

float GE_EyeHash21(vec2 p)
{
    vec3 p3 = fract(vec3(p.x, p.y, p.x) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float GE_EyeValueNoise(vec2 p)
{
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    float a = GE_EyeHash21(i);
    float b = GE_EyeHash21(i + vec2(1.0, 0.0));
    float c = GE_EyeHash21(i + vec2(0.0, 1.0));
    float d = GE_EyeHash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

// Procedural branching capillaries concentrated toward the outer sclera.
float GE_EyeScleraVeins(vec2 uvCentered, float irisRadius)
{
    float radial = length(uvCentered);
    if (radial < 1.0e-4)
        return 0.0;
    float angle = atan(uvCentered.y, uvCentered.x);
    float edgeMask = GE_EyeSmoothStep(irisRadius + 0.03, min(irisRadius + 0.28, 0.48), radial);
    float warp = GE_EyeValueNoise(uvCentered * 14.0) * 1.4;
    float branchA = abs(sin(angle * 7.0 + radial * 24.0 + warp * 2.2));
    float branchB = abs(sin(angle * 13.0 - radial * 36.0 + warp * 3.1));
    float fineA = 1.0 - GE_EyeSmoothStep(0.0, 0.14, branchA);
    float fineB = 1.0 - GE_EyeSmoothStep(0.0, 0.10, branchB);
    return GE_EyeClamp01((fineA * 0.65 + fineB * 0.45) * edgeMask);
}

// Radial stroma fiber modulation across the refracted iris ring.
float GE_EyeIrisFiber(vec2 refractedCentered, float pupilRadius, float irisRadius)
{
    float radial = length(refractedCentered);
    if (radial < 1.0e-4)
        return 1.0;
    float angle = atan(refractedCentered.y, refractedCentered.x);
    float span = max(irisRadius - pupilRadius, 0.02);
    float normR = GE_EyeClamp01((radial - pupilRadius) / span);
    float fiberCoarse = 0.5 + 0.5 * sin(angle * 32.0 + GE_EyeValueNoise(vec2(angle * 4.0, normR * 10.0)) * 3.5);
    float fiberFine = 0.5 + 0.5 * sin(angle * 72.0 - normR * 14.0);
    return mix(0.75, 1.20, fiberCoarse * 0.65 + fiberFine * 0.35);
}

mat3 GE_EyeBuildTangentFrame(SurfaceInput sIn, vec3 geoNormal)
{
#ifdef HAS_TANGENT
    return sIn.TBN;
#else
    vec3 upAxis = abs(geoNormal.y) < 0.99 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    vec3 tangent = normalize(cross(upAxis, geoNormal));
    vec3 bitangent = normalize(cross(geoNormal, tangent));
    return mat3(tangent, bitangent, geoNormal);
#endif
}

SurfaceOutput EvaluateSurface(SurfaceInput sIn)
{
    SurfaceOutput o = DefaultSurfaceOutput();

    vec3 geoNormal = normalize(sIn.normalWS);
    vec3 viewDir = normalize(sIn.viewDirWS);
    mat3 tbn = GE_EyeBuildTangentFrame(sIn, geoNormal);
    vec2 uvCentered = sIn.uv0 - vec2(0.5);

    float irisRadius = clamp(Props.irisRadius, 0.05, 0.45);
    float pupilRadius = clamp(Props.pupilRadius, 0.01, max(irisRadius * 0.85, 0.015));
    float limbusWidth = clamp(Props.limbusWidth, 0.005, 0.15);
    float corneaIor = clamp(Props.corneaIor, 1.0, 1.8);
    float corneaRoughness = clamp(Props.corneaRoughness, 0.005, 0.25);
    float scleraRoughness = clamp(Props.scleraRoughness, 0.05, 0.8);
    float tearlineRoughness = clamp(Props.tearlineRoughness, 0.005, 0.15);
    float tearlineStrength = GE_EyeClamp01(Props.tearlineStrength);

    float unrefractedDist = length(uvCentered);
    float irisMask = GE_EyeIrisMask(unrefractedDist, irisRadius, limbusWidth);
    float tearlineFactor = GE_EyeTearlineFactor(sIn.uv0.y, Props.tearlineWidth);

#if defined(GE_DEPTH_ONLY_FRAGMENT) || defined(GE_MOTION_VECTORS)
    o.normalWS = geoNormal;
    o.opacity = 1.0;
    return o;
#endif

    // Transform view vector into tangent space for Snell iris parallax offset.
    vec3 viewTS = vec3(dot(viewDir, tbn[0]), dot(viewDir, tbn[1]), dot(viewDir, geoNormal));
    vec2 refractedCentered = GE_EyeRefractedIrisUv(
        uvCentered, viewTS.xy, viewTS.z, Props.irisDepth, corneaIor, irisRadius);
    vec2 refractedUv = clamp(refractedCentered + vec2(0.5), vec2(0.0), vec2(1.0));
    float refractedDist = length(refractedCentered);

    // Sample optional authored albedo and normal maps (unbound defaults yield white / flat normal).
    vec2 albedoUv = GE_TransformUV(mix(sIn.uv0, refractedUv, irisMask), sIn.textureST[0], sIn.textureST2[0]);
    vec3 mapAlbedo = texture(albedoMap, albedoUv).rgb * Mat.uBaseColor.rgb * sIn.vertexColor.rgb;

    vec3 detailNormalWS = geoNormal;
#ifdef HAS_TANGENT
    vec2 normUv = GE_TransformUV(sIn.uv0, sIn.textureST[1], sIn.textureST2[1]);
    vec3 tn = GE_DecodeTangentNormal(texture(normalMap, normUv));
    detailNormalWS = normalize(tbn * tn);
#endif

    // Sclera pigmentation with procedural veining and subtle edge warmth.
    float veins = GE_EyeScleraVeins(uvCentered, irisRadius) * GE_EyeClamp01(Props.scleraVeinStrength);
    float scleraCornerWarm = GE_EyeSmoothStep(irisRadius + 0.12, 0.52, unrefractedDist);
    vec3 scleraCol = mix(Props.scleraColor, Props.scleraVeinTint, veins);
    scleraCol = mix(scleraCol, mix(Props.scleraColor, Props.scleraSubsurfaceTint, 0.35), scleraCornerWarm * 0.45);

    // Iris pigmentation with inner collarette ring, radial stroma fibers, and deep pupil.
    float normIrisR = GE_EyeClamp01((refractedDist - pupilRadius) / max(irisRadius - pupilRadius, 0.02));
    float ringWeight = 1.0 - GE_EyeSmoothStep(0.0, 0.48, normIrisR);
    float fibers = GE_EyeIrisFiber(refractedCentered, pupilRadius, irisRadius);
    vec3 irisCol = mix(Props.irisColor, Props.irisRingColor, ringWeight * 0.72) * fibers;

    float pupilMask = GE_EyePupilMask(refractedDist, pupilRadius);
    irisCol = mix(irisCol, vec3(0.012, 0.012, 0.016), pupilMask);

    // Blend sclera and refracted iris, then apply limbus ring darkening.
    float limbusMul = GE_EyeLimbusDarkening(unrefractedDist, irisRadius, limbusWidth, Props.limbusDarkening);
    vec3 eyeColor = mix(scleraCol, irisCol, irisMask) * limbusMul;

    o.baseColor = eyeColor * mapAlbedo;
    o.metallic = 0.0;
    o.opacity = 1.0;

    // Dual-lobe specular: sharp clear cornea coat over a slightly convex dome normal,
    // softer wet sclera lobe underneath, and glossy tearline meniscus along eyelid edges.
    vec2 domeSlope = clamp(uvCentered / max(irisRadius, 0.05), vec2(-1.0), vec2(1.0)) * 0.28 * irisMask;
    vec3 corneaNormalWS = normalize(geoNormal + tbn[0] * domeSlope.x + tbn[1] * domeSlope.y);
    float wetMix = GE_EyeClamp01(tearlineFactor * tearlineStrength);

    // Recessed iris flattens internal diffuse shading relative to the outer cornea bulge.
    o.normalWS = normalize(mix(detailNormalWS, geoNormal, irisMask * 0.65));
    o.coatNormalWS = normalize(mix(detailNormalWS, corneaNormalWS, max(irisMask, wetMix * 0.5)));

    o.clearCoat = max(GE_EyeClamp01(Props.corneaCoatWeight) * irisMask, wetMix);
    o.clearCoatRoughness = mix(corneaRoughness, tearlineRoughness, wetMix);
    o.clearCoatIor = corneaIor;

    o.roughness = GE_EyeBaseRoughness(
        irisMask, tearlineFactor, corneaRoughness, scleraRoughness, tearlineRoughness, tearlineStrength);
    o.specularIor = mix(1.38, corneaIor, irisMask);
    o.specularWeight = 1.0;

    // Sclera subsurface tint & thickness hook for warm backlit/grazing diffusion.
    o.subsurfaceColor = mix(Props.scleraSubsurfaceTint, Props.scleraVeinTint, veins * 0.45);
    o.thickness = (1.0 - irisMask * 0.85) * GE_EyeClamp01(Props.subsurfaceStrength);
    o.ao = mix(1.0, 0.88, tearlineFactor * 0.5);

    return o;
}
