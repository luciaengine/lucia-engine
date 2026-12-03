// @sg-graph WaxThickness
// @sg-version 1
// @sg-stage surface
// @sg-lighting StandardPBR
// @sg-node frame type=MeshFieldCoordinates pos=(0,120) origin=vec3(-0.574074074) extent=1.148148148
// @sg-node shell type=MeshDistanceFieldThickness pos=(250,80) field=metallicRoughnessMap extent=1.148148148 radius=1.1
// @sg-node ambient type=MeshDistanceFieldOcclusion pos=(250,320) field=metallicRoughnessMap extent=1.148148148 radius=0.25
// @sg-node warm type=ColorConstant pos=(250,540) r=0.9 g=0.36 b=0.12
// @sg-node deep type=ColorConstant pos=(250,700) r=0.24 g=0.035 b=0.008
// @sg-node wax type=VectorLerp pos=(530,100)
// @sg-node out type=SurfaceOutput pos=(820,100)
// @sg-edge frame.coordinate -> shell.coordinate
// @sg-edge frame.fieldNormal -> shell.normal
// @sg-edge frame.coordinate -> ambient.coordinate
// @sg-edge frame.fieldNormal -> ambient.normal
// @sg-edge warm.value -> wax.a
// @sg-edge deep.value -> wax.b
// @sg-edge shell.thickness -> wax.weight
// @sg-edge wax.result -> out.BaseColor
// @sg-edge ambient.visibility -> out.AmbientOcclusion
