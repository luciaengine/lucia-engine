#version 450
#include "Ocean/ocean_spray_gpu_common.glsl"
layout(set = 0, binding = 3) uniform sampler2D sceneDepth;
// The view's exposure state (ExposureHistory): the spray's absolute radiance is stored in scene
// colour at the frame's pre-exposure P.
#define GE_EXPOSURE_HISTORY_BINDING 4
#include "Includes/exposure_history.glsl"
layout(set = 0, binding = 5) uniform sampler2D uSprayTexture;
layout(location = 0) in vec2 uv;
layout(location = 1) in float opacity;
layout(location = 2) in float eyeDepth;
layout(location = 3) in float seed;
layout(location = 4) in vec4 radiance;
layout(location = 5) in float ageIn;
layout(location = 6) in vec3 viewDirIn;
layout(location = 7) in vec3 spriteRightIn;
layout(location = 8) in vec3 spriteUpIn;
layout(location = 0) out vec4 outColor;

float SprayHash21(vec2 p)
{
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float SprayValueNoise(vec2 p)
{
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = SprayHash21(i);
    float b = SprayHash21(i + vec2(1.0, 0.0));
    float c = SprayHash21(i + vec2(0.0, 1.0));
    float d = SprayHash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

float SprayFbm(vec2 p)
{
    float v = 0.55 * SprayValueNoise(p);
    p = p * 2.07 + vec2(13.1, 7.7);
    v += 0.30 * SprayValueNoise(p);
    p = p * 2.13 + vec2(5.4, 19.3);
    v += 0.15 * SprayValueNoise(p);
    return v;
}

float SprayHgPhase(float g, float cosTheta)
{
    float g2 = g * g;
    float denom = 1.0 + g2 - 2.0 * g * cosTheta;
    return (1.0 - g2) / (4.0 * 3.14159265 * pow(max(denom, 1e-4), 1.5));
}

void main()
{
    vec2 screenUV = gl_FragCoord.xy / viewport.xy;
    float depth = texture(sceneDepth, screenUV).r;
    if (depth > gl_FragCoord.z + 1e-6)
        discard;
    float sceneEye = depth > 1e-6 ? viewport.z / max(depth + viewport.w, 1e-6) : 1e6;
    float soft = clamp((sceneEye - eyeDepth) / 0.45, 0.0, 1.0);
    float nearFade = smoothstep(0.35, 1.6, eyeDepth);

    vec3 viewDir = normalize(viewDirIn);
    float sunLen = length(sunDirection.xyz);
    vec3 sunDir = sunLen > 1e-4 ? sunDirection.xyz / sunLen : vec3(0.0, 1.0, 0.0);
    float sunVis = radiance.a;
    vec3 baseCol = radiance.rgb;

    float r2 = dot(uv, uv);
    float a = 0.0;
    vec3 finalCol = baseCol;

    if (seed < 0.38)
    {
        // Ballistic droplet cluster: crisp sparkling sub-droplets adapted from
        // heldeneye/storm-passage (MIT; see Engine/Modules/Ocean/NOTICE).
        if (r2 > 1.0)
            discard;
        float clusterAlpha = 0.0;
        for (int i = 0; i < 8; ++i)
        {
            float fi = float(i);
            float h1 = fract(sin((seed + 0.13) * 127.1 + fi * 31.7) * 43758.5453);
            float h2 = fract(sin((seed + 0.29) * 269.5 + fi * 17.3) * 24634.6345);
            float h3 = fract(sin((seed + 0.47) * 183.3 + fi * 53.1) * 19341.1234);
            vec2 center = (i == 0)
                ? vec2(h1 - 0.5, h2 - 0.5) * 0.16
                : vec2(cos(h1 * 6.2831853), sin(h1 * 6.2831853)) * (0.20 + 0.56 * h2);
            float radius = mix(0.045, 0.115, h3);
            vec2 d = uv - center;
            d.y *= 0.68;
            float normD2 = dot(d, d) / (radius * radius * 4.0);
            float drop = 1.0 - smoothstep(0.04, 0.245, normD2);
            clusterAlpha = max(clusterAlpha, drop * mix(0.7, 1.0, h3));
        }
        a = opacity * clusterAlpha * soft * nearFade * 0.85;
        float glint = pow(max(dot(sunDir, -viewDir), 0.0), 10.0) * sunVis;
        finalCol = baseCol * 1.25 + lightColor.rgb * glint * 1.6;
    }
    else
    {
        // Wind-sheared spindrift plume: photographic spray sheet when SprayTexture
        // is bound, else procedural FBM wisp fallback, lit with HG forward scatter
        // (spindrift shading adapted from heldeneye/storm-passage, MIT).
        float shape = 0.0;
        if ((resourceFlags.w & GE_OCEAN_SPRAY_TEXTURE) != 0u)
        {
            vec2 texUV = clamp(uv * 0.5 + 0.5, vec2(0.0), vec2(1.0));
            // Billboard mask lies inside fragment-varying flow; textureLod satisfies WGSL uniformity.
            float mask = textureLod(uSprayTexture, texUV, 0.0).r;
            mask *= 0.29 + 4.21 * mask;
            float edge = 1.0 - smoothstep(0.76, 1.0, length(uv));
            shape = clamp(mask * 0.34 * edge * (1.0 - 0.35 * ageIn), 0.0, 0.85);
            a = opacity * shape * soft * nearFade;
        }
        else
        {
            vec2 seedOffset = vec2(seed * 23.7, fract(seed * 11.3) * 31.9);
            vec2 windWarp = vec2(uv.x * 2.1, uv.y * 1.45 - ageIn * 0.85) + seedOffset;
            float fbm = SprayFbm(windWarp);
            vec2 warped = uv + 0.14 * vec2(fbm - 0.5, SprayFbm(windWarp + vec2(4.2, 2.7)) - 0.5);
            float radial = 1.0 - smoothstep(0.08, 0.98, dot(warped, warped));

            // Keep a reliable translucent core while eroding outer edges into wisps with age.
            float coreWeight = exp(-5.5 * dot(uv, uv));
            float wispDetail = smoothstep(0.22 + ageIn * 0.24, 0.76, fbm * 0.85 + coreWeight * 0.45);
            shape = radial * mix(0.38, 1.0, wispDetail);
            a = opacity * shape * soft * nearFade * 0.62;
        }

        // Soft 3D hemisphere normal for directional sun scatter & rim forward scattering.
        float z = sqrt(max(1.0 - min(r2, 1.0), 0.0));
        vec3 n = normalize(spriteRightIn * uv.x + spriteUpIn * uv.y + viewDir * max(z, 0.15));
        float nDotL = max(dot(n, sunDir), 0.0);
        // At uv=(0,0), z=1 and this shading envelope reduces cleanly to 1.0 when lightColor==0.
        float hemi = mix(0.86, 1.0, z) + 0.22 * nDotL * (1.0 - z) * sunVis;
        float hg = SprayHgPhase(0.62, dot(-viewDir, sunDir));
        vec3 forwardScatter = lightColor.rgb * sunVis * hg * (0.35 + 0.65 * (1.0 - shape)) * 1.55;
        finalCol = baseCol * hemi + forwardScatter;
    }

    if (a < 0.001)
        discard;
    outColor = vec4(finalCol * GE_PreExposure() * a, a);
}
