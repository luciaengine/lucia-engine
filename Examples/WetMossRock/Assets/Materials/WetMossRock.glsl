// @sg-graph WetMossRock
// @sg-version 1
// @sg-stage surface
// @sg-lighting StandardPBR
// @sg-texture metallicRoughnessMap "83e5b772-97f9-4511-8c0f-c701eae80531" hint=linear
// @sg-texture normalMap "d36a57bb-2aa7-4af0-b49f-a62adfd28d23" hint=normal
// @sg-node detail type=SampleTexture2D pos=(0,0) texture=metallicRoughnessMap
// @sg-node normals type=SampleTexture2D pos=(0,320) texture=normalMap
// @sg-node decode type=NormalUnpack pos=(220,320)
// @sg-node graniteColor type=Function/Functions/AlbedoRamp pos=(230,0) Shadow=vec3(0.026,0.029,0.031) Highlight=vec3(0.34,0.30,0.25)
// @sg-node mossColor type=Function/Functions/AlbedoRamp pos=(230,160) Shadow=vec3(0.015,0.026,0.007) Highlight=vec3(0.22,0.28,0.046)
// @sg-node granite type=MakeSurface pos=(490,0) Roughness=0.63 DiffuseRoughness=0.28
// @sg-node moss type=MakeSurface pos=(490,370) Roughness=0.91 DiffuseRoughness=0.84 FuzzColor=vec3(0.12,0.16,0.036) FuzzRoughness=0.76
// @sg-node patches type=LayerSurfaces pos=(760,160) Contrast=5.0
// @sg-node rain type=Collection/Collections/Weather pos=(770,500)
// @sg-node output type=SurfaceOutput pos=(1030,160) ClearCoatRoughness=0.065 ClearCoatIor=1.333 CoatDarkening=0.85
// @sg-edge normals.rgba -> decode.sampleValue
// @sg-edge detail.r -> graniteColor.Grain
// @sg-edge detail.g -> mossColor.Grain
// @sg-edge graniteColor.Albedo -> granite.BaseColor
// @sg-edge mossColor.Albedo -> moss.BaseColor
// @sg-edge decode.result -> granite.Normal
// @sg-edge decode.result -> moss.Normal
// @sg-edge granite.Surface -> patches.Bottom
// @sg-edge moss.Surface -> patches.Top
// @sg-edge detail.b -> patches.Coverage
// @sg-edge detail.a -> patches.Height
// @sg-edge patches.Surface -> output.Surface
// @sg-edge rain.RainIntensity -> output.ClearCoat
