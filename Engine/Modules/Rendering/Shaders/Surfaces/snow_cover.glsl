// @property float alphaCutoff default=0.5 range=0,1
// Snow cap surface shader with layered release edges, azure multi-bounce snow tint,
// and chromatic subsurface scatter adapted from dxu/wobble-fx (MIT License, Copyright (c) 2026 dxu).
// See THIRD_PARTY_NOTICES.md.
#include "Includes/water_weather.glsl"
#include "Includes/snow_noise.glsl"

SurfaceOutput EvaluateSurface(SurfaceInput sIn)
{
    SurfaceOutput o = DefaultSurfaceOutput();
    // A coarse shelter cell can overlap the uphill side of this receiver.
    // Filter the clearance test to keep the cell boundary off the snow lip.
    o.opacity = GE_SurfaceRainExposure(sIn.positionWS + vec3(0.0,0.32,0.0), 0.2);
    if (sIn.uv0.y > 0.5)
    {
        vec3 p = sIn.positionWS;
        float grain = 0.5 + 0.5 * GE_SnowLayered(p.xz * 18.0 + p.y * vec2(5.3, 17.1), 2);
        for (int i = 0; i < 4; ++i)
        {
            vec4 source = Light.uSnowReleases[i];
            if (source.w <= 0.0)
                continue;
            float age = source.w - 1.0;
            float loss = smoothstep(0.0, 0.18, age) * (1.0 - smoothstep(1.25, 2.4, age));
            float edge = 0.13 + 0.23 * grain;
            o.opacity *= smoothstep(edge * loss - 0.04, edge * loss + 0.04, distance(p, source.xyz));
        }
    }
#if !defined(GE_DEPTH_ONLY_FRAGMENT) && !defined(GE_MOTION_VECTORS)
    vec3 p = sIn.positionWS;
    vec3 baseN = normalize(sIn.normalWS);
    vec3 side = abs(baseN) * abs(baseN);
    side /= max(side.x + side.y + side.z, 1e-5);
    float crust = dot(side, vec3(GE_SnowWave(p.zy * 9.0), GE_SnowWave(p.xz * 9.0), GE_SnowWave(p.xy * 9.0)));
    float ao = clamp(mix(0.72, 1.0, smoothstep(-0.3, 0.85, baseN.y)), 0.08, 1.0);
    vec3 azureBounce = ao / (1.0 - vec3(0.68, 0.80, 0.91) * (1.0 - ao));
    o.normalWS = normalize(baseN + vec3(crust * 0.06, 0.0, GE_SnowWave(p.zx * 11.0 + 5.0) * 0.06));
    o.ao = ao;
    o.roughness = clamp(0.84 + 0.08 * crust, 0.68, 0.95);
    o.baseColor = vec3(0.91, 0.94, 0.97) * mix(vec3(1.0), azureBounce / max(ao, 0.08), 0.72) * (0.95 + 0.05 * crust);
    o.thickness = 0.08;
    o.subsurfaceColor = vec3(0.91, 0.94, 0.97) * exp(-o.thickness * vec3(9.0, 4.0, 0.0));
#endif
    return o;
}
