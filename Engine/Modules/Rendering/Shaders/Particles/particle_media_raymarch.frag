#version 450

// Volumetric GPU-particle media raymarching shader (Beer-Lambert + Henyey-Greenstein phase).

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oColor;

layout(set = 0, binding = 0) uniform sampler3D uDensityAlbedoVolume;
layout(set = 0, binding = 1) uniform sampler2D uSceneDepth;

layout(std140, set = 0, binding = 2) uniform ParticleMediaParams {
    mat4 invViewProj;
    vec4 cameraPosMaxDist; // xyz, w = max distance
    vec4 boundsMinExt;     // xyz = bounds min, w = extinction
    vec4 boundsMaxScat;    // xyz = bounds max, w = scattering albedo
    vec4 dirToLightG;      // xyz, w = Henyey-Greenstein g
    vec4 lightColorSteps;  // rgb, a = step count
} pc;

float HGPhase(float cosTheta, float g)
{
    float cg = clamp(g, -0.95, 0.95);
    float g2 = cg * cg;
    return (1.0 - g2) / (12.5663706 * pow(max(1.0 + g2 - 2.0 * cg * cosTheta, 1e-4), 1.5));
}

void main()
{
    float depth = texture(uSceneDepth, vUV).r;
    vec4 ndc = vec4(vUV.x * 2.0 - 1.0, 1.0 - vUV.y * 2.0, depth, 1.0);
    vec4 worldH = pc.invViewProj * ndc;
    vec3 worldEnd = worldH.xyz / max(abs(worldH.w), 1e-6);

    vec3 rayOrigin = pc.cameraPosMaxDist.xyz;
    vec3 delta = worldEnd - rayOrigin;
    float rayMax = min(length(delta), pc.cameraPosMaxDist.w);
    vec3 rayDir = delta / max(length(delta), 1e-6);

    vec3 bMin = pc.boundsMinExt.xyz;
    vec3 bMax = pc.boundsMaxScat.xyz;
    vec3 invDir = 1.0 / mix(rayDir, vec3(1e-6), lessThan(abs(rayDir), vec3(1e-6)));
    vec3 t0s = (bMin - rayOrigin) * invDir;
    vec3 t1s = (bMax - rayOrigin) * invDir;
    float tMin = max(0.0, max(max(min(t0s.x, t1s.x), min(t0s.y, t1s.y)), min(t0s.z, t1s.z)));
    float tMax = min(rayMax, min(min(max(t0s.x, t1s.x), max(t0s.y, t1s.y)), max(t0s.z, t1s.z)));

    if (tMax <= tMin)
    {
        oColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    uint steps = clamp(uint(pc.lightColorSteps.a), 4u, 128u);
    float dt = (tMax - tMin) / float(steps);
    vec3 lDir = normalize(pc.dirToLightG.xyz);
    float phase = HGPhase(dot(rayDir, lDir), pc.dirToLightG.w);
    float sigmaT = max(pc.boundsMinExt.w, 0.0);
    float sigmaS = sigmaT * clamp(pc.boundsMaxScat.w, 0.0, 1.0);
    vec3 invExt = 1.0 / max(bMax - bMin, vec3(1e-4));

    float T = 1.0;
    vec3 L = vec3(0.0);
    for (uint s = 0u; s < steps; ++s)
    {
        vec3 p = rayOrigin + rayDir * (tMin + (float(s) + 0.5) * dt);
        vec4 vol = texture(uDensityAlbedoVolume, (p - bMin) * invExt);
        float density = vol.a;
        if (density > 1e-4)
        {
            float optical = 0.0;
            for (uint ls = 1u; ls <= 4u; ++ls)
            {
                vec3 lp = p + lDir * (float(ls) * dt * 1.5);
                optical += texture(uDensityAlbedoVolume, (lp - bMin) * invExt).a * sigmaT * dt * 1.5;
            }
            float stepT = exp(-density * sigmaT * dt);
            vec3 scatter = vol.rgb * pc.lightColorSteps.rgb * (phase * sigmaS * density * exp(-optical));
            L += T * scatter * ((1.0 - stepT) / max(sigmaT * density, 1e-5));
            T *= stepT;
            if (T < 1e-3) { T = 0.0; break; }
        }
    }

    oColor = vec4(L, T);
}
