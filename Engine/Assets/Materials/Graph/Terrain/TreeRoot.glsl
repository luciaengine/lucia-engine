// @sg-graph TreeRoot
// @sg-version 1
// @sg-stage surface
// @sg-node base type=ColorConstant pos=(40,40) r=0.12 g=0.052 b=0.022
// @sg-node ground type=SampleTerrainCapture pos=(40,220)
// @sg-node input type=EngineInput pos=(40,450)
// @sg-node mask type=VectorDecompose pos=(260,450)
// @sg-node weight type=Multiply pos=(480,300)
// @sg-node color type=ColorMix pos=(700,60)
// @sg-node normal type=VectorLerp pos=(700,360)
// @sg-node output type=SurfaceOutput pos=(940,120)
// @sg-edge input.VertexColor -> mask.value
// @sg-edge mask.x -> weight.a
// @sg-edge ground.valid -> weight.b
// @sg-edge base.value -> color.a
// @sg-edge ground.color -> color.b
// @sg-edge weight.result -> color.weight
// @sg-edge input.WorldNormal -> normal.a
// @sg-edge ground.normalWS -> normal.b
// @sg-edge weight.result -> normal.weight
// @sg-edge color.result -> output.BaseColor
// @sg-edge normal.result -> output.Normal

SurfaceOutput EvaluateSurface(SurfaceInput sIn)
{
    SurfaceOutput o = DefaultSurfaceOutput();
    vec3 groundColor, groundNormal;
    float valid;
    SG_SampleTerrainCapture(sIn.positionWS, groundColor, groundNormal, valid);
    float weight = sIn.vertexColor.r * valid;
    o.baseColor = mix(vec3(0.12, 0.052, 0.022), groundColor, weight);
    o.normalWS = normalize(mix(sIn.normalWS, groundNormal, weight));
    return o;
}
