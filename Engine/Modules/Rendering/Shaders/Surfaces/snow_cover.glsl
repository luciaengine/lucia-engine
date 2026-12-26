// @property float alphaCutoff default=0.5 range=0,1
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
        float grain = GE_SnowNoise(p.xz * 29.0 + p.y * vec2(5.3, 17.1));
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
    o.normalWS = normalize(sIn.normalWS);
    o.roughness = 0.86;
    o.baseColor = vec3(0.72, 0.82, 0.93);
    o.subsurfaceColor = vec3(0.42, 0.60, 0.77);
    o.thickness = 0.08;
#endif
    return o;
}
