// Optional entry. The core library and its WebGL shader never import TSL.
import { TSL, MeshStandardNodeMaterial, MeshPhysicalNodeMaterial, Vector2, Vector4 } from 'three/webgpu'
import { installWetness } from './wetness.js'
export { createRoomMaterial } from '../rooms/material.js'

const { uniform, texture, positionWorld, mix, smoothstep, materialColor, materialRoughness, vec4 }=TSL
function nodeMaterial(source,u,listeners,toLocal) {
  const model=source.isMeshPhysicalMaterial?new MeshPhysicalNodeMaterial():new MeshStandardNodeMaterial()
  model.copy(source)
  const bounds=uniform(new Vector4()),size=uniform(new Vector2()),range=uniform(new Vector2())
  const mode=uniform(0),level=uniform(0),field=texture(u.uKJSWetField.value)
  function sync(){
    bounds.value.fromArray(u.uKJSWetBounds.value)
    range.value.fromArray(u.uKJSWetHeightRange.value)
    size.value.fromArray(u.uKJSWetSize.value)
    mode.value=u.uKJSWetMode.value
    level.value=u.uKJSWetLevel.value
    field.value=u.uKJSWetField.value
  }
  listeners.push(sync)
  sync()

  const frame=toLocal && uniform(u.uKJSWetModelToLocal.value).onObjectUpdate(({object})=>toLocal(object))
  const position=frame ? TSL.varying(frame.mul(vec4(TSL.positionLocal,1)).xyz) : positionWorld
  const uv=position.xz.sub(bounds.xy).div(bounds.zw).clamp()
  const cell=field.sample(uv.mul(size.sub(1)).add(.5).div(size))
  const height=cell.r.mul(256).add(cell.g).div(cell.b.max(1e-6).mul(257))
  const water=mix(level,mix(range.x,range.y,height),mode)
  const dry=smoothstep(0,Math.max(1e-6,u.uKJSWetBand.value),position.y.sub(water))
  const wet=dry.oneMinus().mul(mix(1,cell.b,mode)).mul(u.uKJSWetStrength.value)
  const color=vec4(model.colorNode??materialColor)
  const rough=model.roughnessNode??materialRoughness
  model.colorNode=vec4(color.rgb.mul(wet.mul(.24).oneMinus()),color.a)
  model.roughnessNode=mix(rough,rough.mul(.68).max(.14),wet)
  return model
}

export function createWetness(root,waterAt,options={}) {
  return installWetness(root,waterAt,options,nodeMaterial)
}
