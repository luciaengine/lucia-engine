// Surface shader: Dashed Line / Edge Overlay (arc-length dash/gap pattern via UV.x).

// @property vec2 dashPattern "Dash Size & Gap Size" default=0.12,0.08 group=LineDashed
// @property float dashScale "Pattern Scale" default=1.0 group=LineDashed

SurfaceOutput EvaluateSurface(SurfaceInput sIn)
{
    SurfaceOutput o = DefaultSurfaceOutput();
    float dashSize = max(Props.dashPattern.x, 0.001);
    float gapSize = max(Props.dashPattern.y, 0.0);
    float totalSize = dashSize + gapSize;
    float phase = mod(sIn.uv0.x * Props.dashScale, totalSize);
    if (phase > dashSize)
        discard;

    o.baseColor = Mat.uBaseColor.rgb * sIn.vertexColor.rgb * sIn.custom0.rgb;
    o.opacity = Mat.uBaseColor.a * sIn.vertexColor.a;
    o.emissive = o.baseColor * 0.25;
    o.normalWS = normalize(sIn.normalWS);
    return o;
}
