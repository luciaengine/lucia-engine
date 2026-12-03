// @sg-graph AlbedoRamp
// @sg-version 1
// @sg-node shadow type=FunctionInputVec3 pos=(0,0) name=Shadow
// @sg-node highlight type=FunctionInputVec3 pos=(0,120) name=Highlight
// @sg-node grain type=FunctionInputFloat pos=(0,240) name=Grain
// @sg-node pigment type=VectorLerp pos=(250,50)
// @sg-node result type=FunctionOutputVec3 pos=(480,50) name=Albedo
// @sg-edge shadow.value -> pigment.a
// @sg-edge highlight.value -> pigment.b
// @sg-edge grain.value -> pigment.weight
// @sg-edge pigment.result -> result.value
