// @property float alphaCutoff default=0.5 range=0,1
#include "Includes/water_weather.glsl"

SurfaceOutput EvaluateSurface(SurfaceInput sIn)
{
    SurfaceOutput o = DefaultSurfaceOutput();
    // A coarse shelter cell can overlap the uphill side of this receiver.
    // Filter the clearance test to keep the cell boundary off the snow lip.
    o.opacity = GE_SurfaceRainExposure(sIn.positionWS + vec3(0.0,0.32,0.0), 0.2);
#if !defined(GE_DEPTH_ONLY_FRAGMENT) && !defined(GE_MOTION_VECTORS)
    o.normalWS = normalize(sIn.normalWS);
    o.roughness = 0.86;
    o.baseColor = vec3(0.72, 0.82, 0.93);
    o.subsurfaceColor = vec3(0.42, 0.60, 0.77);
    o.thickness = 0.08;
#endif
    return o;
}
