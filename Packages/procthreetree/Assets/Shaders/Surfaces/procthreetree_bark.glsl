// Surface shader: ProcThreeTree (TreeGen Studio) bark & rock material.
// Derived from SamG-Coder/ProcThreeTree src/bark-shader.js (MIT License).
// Copyright (c) 2026 SamG-Coder and contributors.

#if defined(ALPHA_TEST) && !defined(GE_IMPOSTOR_BAKE) && !defined(GE_SURFACE_CAPTURE)
#include "Includes/mask_coverage.glsl"
#include "Includes/tree_lod_silhouette.glsl"
#endif
#if !defined(GE_DEPTH_ONLY_FRAGMENT) && !defined(GE_MOTION_VECTORS) && !defined(GE_IMPOSTOR_BAKE) && !defined(GE_SURFACE_CAPTURE)
#include "Includes/water_weather.glsl"
#include "Includes/surface_rain_beads.glsl"
#endif

// @property color baseColor default=1,1,1,1
// @property float roughness default=1.0
// @property float metallic default=0.0
// @property float barkDepth default=0.011
// @property float mineralClarity default=0.0
// @property float mineralPages default=0.0
// @property float mineralFacets default=0.0
// @property float useVertexColor default=0.0
// @property float unlit default=0.0
// @property float paintedLight default=0.0

#if !defined(GE_DEPTH_ONLY_FRAGMENT) && !defined(GE_MOTION_VECTORS) && !defined(GE_IMPOSTOR_BAKE) && !defined(GE_SURFACE_CAPTURE)
vec3 GE_MineralSky(vec3 r, float blur, vec3 skyCol, vec3 groundCol)
{
    float turn = atan(r.z, r.x);
    float soft = 0.06 + 0.5 * blur;
    vec3 c = mix(groundCol * 0.3, skyCol * 0.46, smoothstep(-0.35 - soft, 0.45 + soft, r.y));
    c *= 1.0 - 0.62 * (1.0 - blur) * (1.0 - smoothstep(0.0, 0.1 + soft, abs(r.y - 0.04)));
    float window = smoothstep(0.1 - soft, 0.1 + soft, sin(turn * 3.0 + 0.7)) *
                   smoothstep(0.12 - soft, 0.2 + soft, r.y) *
                   smoothstep(0.98, 0.72, r.y);
    float top = smoothstep(0.8 - soft, 0.9 + soft, r.y);
    return c + skyCol * (0.95 * window + 0.8 * top) * mix(1.0, 0.5, blur);
}
#endif

// A second pass of fine paint follows the grain of each bark chart. The
// horizontal axis is periodic. Reflect the vertical axis at the tile ends
// so a stroke cannot wrap from the root to the tip or into adjacent paint.
vec2 GE_BarkStrokeUV(vec2 uv)
{
    vec2 p = (uv - vec2(0.005)) / 0.24;
    float bend = 0.038 * sin(18.849556 * p.x + 13.0 * p.y) + 0.067 * sin(7.0 * p.y);
    return 0.005 + 0.24 * vec2(fract(7.0 * p.x + bend), abs(fract(2.5 * p.y + 0.17) * 2.0 - 1.0));
}

vec3 GE_BarkGrain(float stroke, float wash, float footprint)
{
    float edge = (stroke - wash) * (1.0 - smoothstep(0.00028, 0.00095, footprint));
    return clamp(vec3(1.0) + vec3(1.20, 1.08, 0.84) * edge, vec3(0.44), vec3(1.59));
}

SurfaceOutput EvaluateSurface(SurfaceInput sIn)
{
    SurfaceOutput o = DefaultSurfaceOutput();

    o.opacity = 1.0;
#if (!defined(GE_DEPTH_ONLY_FRAGMENT) && !defined(GE_MOTION_VECTORS)) || defined(ALPHA_TEST)
    vec2 uvBase = GE_TransformUV(sIn.uv0, sIn.textureST[0], sIn.textureST2[0]);

    // Packed vertex metadata (Color0):
    //   useVertexColor < 0.5: x = branch junction blend weight, y = youngSkin smoothing, z = rootPin.
    //   useVertexColor >= 0.5: rgb = vertex color, a = 1.0 - branch junction blend weight.
    float useVC = clamp(Props.useVertexColor, 0.0, 1.0);
    float jointWeight = 0.0;
    float youngSkin = 0.0;
#ifdef HAS_COLOR
    if (useVC < 0.5)
    {
        jointWeight = clamp(sIn.vertexColor.r, 0.0, 1.0);
        youngSkin = clamp(sIn.vertexColor.g, 0.0, 1.0);
    }
    else
    {
        jointWeight = clamp(1.0 - sIn.vertexColor.a, 0.0, 1.0);
    }
#endif
#endif

#if defined(ALPHA_TEST) && !defined(GE_IMPOSTOR_BAKE) && !defined(GE_SURFACE_CAPTURE) && defined(GE_TREE_LOD_SILHOUETTE_GLSL)
    float pixelFootprint = max(length(dFdx(sIn.positionRelWS)), length(dFdy(sIn.positionRelWS)));
    o.opacity = GE_TreeSilhouetteOpacity(
        1.0, youngSkin, pixelFootprint, 0.28, 0.015, 0.06, GE_MaskCoverageScreenThreshold(gl_FragCoord.xy));
#endif

#if !defined(GE_DEPTH_ONLY_FRAGMENT) && !defined(GE_MOTION_VECTORS)
    vec2 barkDx = dFdx(uvBase);
    vec2 barkDy = dFdy(uvBase);
#ifdef HAS_UV1
    // Compute junction derivatives in uniform control flow for WGSL / Tint conformance.
    vec2 jUv = GE_TransformUV(sIn.uv1, sIn.textureST[0], sIn.textureST2[0]);
    vec2 jDx = dFdx(jUv);
    vec2 jDy = dFdy(jUv);
#endif

    // 6-step parallax occlusion mapping using ORM.a height field, faded tighter for distant trunks.
    vec2 barkUV = uvBase;
    float barkShadow = 1.0;
    float footprint = max(length(barkDx), length(barkDy));
    float detail = (1.0 - youngSkin) * (1.0 - smoothstep(0.0014, 0.0040, footprint));
    float barkDepth = max(0.0, Props.barkDepth);
#ifdef HAS_TANGENT
    if (detail > 0.0 && barkDepth > 0.0001 && gl_FrontFacing)
    {
        vec3 viewTS = normalize(transpose(sIn.TBN) * sIn.viewDirWS);
        float depth = barkDepth * detail * smoothstep(0.08, 0.38, viewTS.z);
        vec2 slope = viewTS.xy * depth / max(viewTS.z, 0.32);
        vec2 startUV = barkUV + 0.45 * slope;
        float prev = 1.0 - textureGrad(metallicRoughnessMap, startUV, barkDx, barkDy).a;
        float hit = 1.0;
        for (int i = 1; i <= 6; ++i)
        {
            float layer = float(i) / 6.0;
            float h = textureGrad(metallicRoughnessMap, startUV - slope * layer, barkDx, barkDy).a;
            float gap = 1.0 - layer - h;
            if (gap <= 0.0)
            {
                hit = layer + (gap / max(prev - gap, 0.0001)) / 6.0;
                break;
            }
            prev = gap;
        }
        barkUV = startUV - slope * hit;

#if !defined(GE_DEPTH_ONLY_FRAGMENT) && !defined(GE_MOTION_VECTORS) && !defined(GE_IMPOSTOR_BAKE) && !defined(GE_SURFACE_CAPTURE)
        if (detail > 0.15 && Light.uLightDirWorld.w > 0.0)
        {
            vec3 lightTS = transpose(sIn.TBN) * normalize(-Light.uLightDirWorld.xyz);
            if (lightTS.z > 0.0)
            {
                float blocked = 0.0;
                for (int j = 1; j <= 3; ++j)
                {
                    float d = float(j * j) * 0.09;
                    vec2 sUv = barkUV + lightTS.xy * (depth * d);
                    float blocker = textureGrad(metallicRoughnessMap, sUv, barkDx, barkDy).a;
                    blocked = max(blocked, (blocker - (1.0 - hit) - lightTS.z * d - 0.045) / (d + 0.08));
                }
                barkShadow = 1.0 - 0.78 * detail * smoothstep(0.0, 0.48, blocked);
            }
        }
#endif
    }
#endif

    vec4 orm = textureGrad(metallicRoughnessMap, barkUV, barkDx, barkDy);
    vec4 albedo = textureGrad(albedoMap, barkUV, barkDx, barkDy);
    vec4 normSample = textureGrad(normalMap, barkUV, barkDx, barkDy);

    // Compare the fine pigment to its local average so the glaze neither
    // darkens the wood at a distance nor changes the selected palette.
    bool illustratedBark = Props.unlit > 0.5 && Props.paintedLight > 0.0 &&
                           useVC > 0.5 && all(lessThan(uvBase, vec2(0.25)));
    if (illustratedBark && footprint < 0.00095)
    {
        vec2 ink = GE_BarkStrokeUV(uvBase);
        vec2 scale = vec2(7.0, 5.0);
        float stroke = textureGrad(albedoMap, ink, barkDx * scale, barkDy * scale).r;
        float wash = textureGrad(albedoMap, ink, barkDx * scale * 4.0, barkDy * scale * 4.0).r;
        albedo.rgb *= GE_BarkGrain(stroke, wash, footprint);
    }

    // Branch junction UV blend (UV1 carries parent bark UV).
#ifdef HAS_UV1
    if (jointWeight > 0.05)
    {
        float blend = smoothstep(0.0, 1.0,
            jointWeight + (orm.a - 0.5) * jointWeight * (1.0 - jointWeight) * 2.5);
        vec4 parent = textureGrad(albedoMap, jUv, jDx, jDy);
        if (illustratedBark)
        {
            vec2 ink = GE_BarkStrokeUV(jUv);
            vec2 scale = vec2(7.0, 5.0);
            float stroke = textureGrad(albedoMap, ink, jDx * scale, jDy * scale).r;
            float wash = textureGrad(albedoMap, ink, jDx * scale * 4.0, jDy * scale * 4.0).r;
            parent.rgb *= GE_BarkGrain(stroke, wash, max(length(jDx), length(jDy)));
        }
        albedo = mix(albedo, parent, blend);
        orm = mix(orm, textureGrad(metallicRoughnessMap, jUv, jDx, jDy), blend);
        normSample = mix(normSample, textureGrad(normalMap, jUv, jDx, jDy), blend);
        barkShadow = mix(barkShadow, 1.0, blend);
    }
#endif

    // Younger bark suppresses mature fissures using coarser mips.
    if (youngSkin > 0.05)
    {
        vec4 soft = textureGrad(albedoMap, barkUV, barkDx * 12.0, barkDy * 12.0);
        albedo = mix(albedo, soft, youngSkin);
        normSample.xyz = mix(normSample.xyz, vec3(0.5, 0.5, 1.0), 0.93 * youngSkin);
        orm.rg = mix(orm.rg, vec2(0.97, 0.58), 0.8 * youngSkin);
    }

    vec3 baseCol = albedo.rgb * Props.baseColor.rgb;
#ifdef HAS_COLOR
    if (useVC > 0.5)
        baseCol *= sIn.vertexColor.rgb;
#endif
    if (illustratedBark)
    {
        // Keep sunlit amber ridges warm when vertex storage saturates red
        // ahead of green. Leave cool shadows and neutral wood untouched.
        float amber = smoothstep(0.08, 0.34, baseCol.g - baseCol.b) *
                      smoothstep(0.06, 0.32, baseCol.r - baseCol.b);
        baseCol.g = mix(baseCol.g, min(baseCol.g, baseCol.r * 0.54), amber);
    }
    o.baseColor = baseCol * barkShadow;
    o.ao = orm.r;
    o.roughness = clamp(orm.g * Props.roughness, 0.04, 1.0);
    o.metallic = orm.b * Props.metallic;

#ifdef HAS_TANGENT
    vec3 tn = GE_DecodeTangentNormal(normSample);
    o.normalWS = normalize(sIn.TBN * tn);
#else
    o.normalWS = normalize(sIn.normalWS);
#endif

#if !defined(GE_IMPOSTOR_BAKE) && !defined(GE_SURFACE_CAPTURE)
    if (Props.mineralClarity > 0.001)
    {
        float mPages = clamp(Props.mineralPages, 0.0, 1.0);
        float mFacets = clamp(Props.mineralFacets, 0.0, 1.0);
        float mGem = clamp(Props.mineralClarity, 0.0, 1.0) * mix(1.0, step(uvBase.y, 0.5), mPages) * (1.0 - o.metallic);
        if (mGem > 0.001)
        {
            vec3 mFlat = normalize(sIn.normalWS);
            vec3 mLook = normalize(sIn.viewDirWS);
            float mFacing = clamp(dot(o.normalWS, mLook), 0.0, 1.0);
            float mShade = mix(0.35, 1.0, o.ao);
            vec3 mIn = refract(-mLook, mFlat, 0.65);
            vec3 mCell = mIn * 2.6 + mFlat * 1.7 + uvBase.xyx * vec3(9.0, 7.0, 5.0);
            vec3 mBack = mFacets > 0.5 ? normalize(floor(mCell) + 0.5) : normalize(mIn + 0.4 * mFlat);
            vec3 mOut = reflect(mIn, mBack);
            vec3 skyCol = max(Light.uAmbient.rgb * Light.uAmbient.w, vec3(0.42, 0.46, 0.52));
            vec3 groundCol = skyCol * 0.45;
            vec3 mBody = baseCol * (0.75 + 0.25 * baseCol);
            float mThin = pow(1.0 - mFacing, 2.0);
            o.baseColor *= 1.0 - 0.55 * mGem;
            o.clearCoat = max(o.clearCoat, mGem * 0.85);
            o.clearCoatRoughness = 0.05;
            o.clearCoatIor = 1.55;
            o.emissive += mGem * mShade * 0.31830989 *
                          (mBody * GE_MineralSky(mOut, mix(0.7, 0.12, mFacets), skyCol, groundCol) * 2.4 +
                           baseCol * GE_MineralSky(-mLook, 0.8, skyCol, groundCol) * mThin * 0.9);
        }
    }
    if (GE_FORWARD_WEATHER_RAIN_SKIN && Light.uClimate.y > 0.001)
    {
        float wetness = clamp(Light.uClimate.y, 0.0, 1.0);
        if (Light.uRainFootprint.z > Light.uRainFootprint.x)
            wetness *= GE_SurfaceRainExposure(sIn.positionWS, 0.30);
        if (wetness > 0.001)
        {
            o.baseColor *= mix(1.0, 0.68, wetness);
            o.roughness = mix(o.roughness, min(o.roughness, 0.22), wetness);
            o.clearCoat = clamp(wetness * 0.45, 0.0, 1.0);
            o.clearCoatRoughness = 0.08;
            o.clearCoatIor = 1.333;
        }
    }
    if (Props.unlit > 0.5)
    {
        o.emissive = o.baseColor;
#if defined(GE_SHADES_SCENE_COLOUR)
        // The illustration already includes its own lighting. Keep its palette in display space.
        if (Props.paintedLight > 0.0)
            o.emissive *= 1.38 / GE_ViewExposureScale();
#endif
        o.baseColor = vec3(0.0);
        o.ao = 1.0;
        o.roughness = 1.0;
        o.metallic = 0.0;
        o.clearCoat = 0.0;
    }
#if defined(GE_SHADES_SCENE_COLOUR)
    else if (Props.paintedLight > 0.0)
    {
        // Retain the painted bounce light under a canopy. Direct light, weather and shadows
        // still shade the full volume, and the fill fades with the sun.
        float sun = smoothstep(0.0, 800.0, Light.uLightDirWorld.w);
        float key = dot(o.normalWS, vec3(-0.53, 0.72, -0.44));
        float wrap = 0.72 + 0.28 * key + 0.20 * smoothstep(0.20, 0.45, key);
        vec3 pigment = max(o.baseColor, vec3(0.0));
        vec3 bounce = 2.45 * pigment + 0.53 * sqrt(pigment);
        vec3 warmth = mix(vec3(0.85, 0.93, 1.05), vec3(1.13, 1.02, 0.87), wrap);
        o.emissive += bounce * warmth * (wrap * sun * Props.paintedLight / GE_ViewExposureScale());
    }
#endif
#endif
#endif

    return o;
}
