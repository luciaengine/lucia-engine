import {
  InstancedBufferGeometry, InstancedBufferAttribute, Float32BufferAttribute,
  BackSide, BoxGeometry, Mesh, Vector3, Vector4, Matrix3, Matrix4, Sphere, SRGBColorSpace
} from 'three'
import { createFuelField } from './combustion.js'
import { acquireFlow } from './field.js'
import { makeMaterial } from './shader.js'
import { flameBody } from './flame-field.js'
import { exhaustKernels, exhaustBody, exhaustVertex, exhaustNodes } from './exhaust.js'

// Integrate emission in depth-tested slices. An opaque log can hide the
// rear of a tongue while the near half stays in front. No scene colour or
// depth copy, and each bank of ports needs only one draw.
function slices(count, ports, box) {
  const g = new InstancedBufferGeometry()
  const positions = [], indices = []
  for (let i=0; i<count; i++) {
    const z = (i+.5)/count - .5
    positions.push(-.5,-.5,z, .5,-.5,z, .5,.5,z, -.5,.5,z)
    const j = i*4
    indices.push(j,j+1,j+2,j,j+2,j+3)
  }
  if (box) {
    const bounds = new BoxGeometry()
    g.setIndex(bounds.index)
    g.setAttribute('position', bounds.attributes.position)
  } else {
    g.setIndex(indices)
    g.setAttribute('position', new Float32BufferAttribute(positions,3))
  }
  for (const key of ['fyPort','fyExtent','fyLean']) {
    g.setAttribute(key, new InstancedBufferAttribute(new Float32Array(ports*4),4))
  }
  g.instanceCount = 0
  g.boundingSphere = new Sphere()
  return g
}
// Transform the eye into each port's unit cube, undoing both the
// wind shear and the terrain slope. Different ports in one draw may
// be viewed from different sides, especially in a street or a gas ring.
const glVertex = (clipped,nozzle) => `
  attribute vec4 fyPort, fyExtent, fyLean;
  void main() {
    ${nozzle?'vNozzle=fyLean;':''}
    float perspective=1.-fyEye.w;
    vec3 shift=vec3(fyLean.x+fyWind.x,0.,fyLean.y+fyWind.y);
    vec3 middle=fyPort.xyz+(shift+vec3(0.,1.,0.))*fyExtent.y*.5;
    vec3 eye=fyEye.xyz-middle*perspective;
    vec2 slope=fyLean.zw/fyExtent.xz;
    float dy=(eye.y-dot(slope,eye.xz))/max(.12,1.-dot(shift.xz,slope));
    vec3 local=(vec3(eye.x,dy,eye.z)-shift*dy)/fyExtent.xyz;
    ${clipped?'vec3 q=position;':`
    vec3 a=abs(local);
    float major=max(a.x,max(a.y,a.z));
    vec3 q;
    if(a.x>=a.y && a.x>=a.z)q=vec3(position.z*sign(local.x),position.y,position.x);
    else if(a.y>=a.z)q=vec3(position.x,position.z*sign(local.y),position.y);
    else q=vec3(position.x,position.y,position.z*sign(local.z));
    `}
    vec3 p=q+vec3(0.,.5,0.);
    vec3 world=fyPort.xyz+p*fyExtent.xyz+shift*(p.y*fyExtent.y);
    world.y+=dot(p.xz,fyLean.zw);
    ${clipped?`
    vLocal=vec4(p,fyPort.w);
    vDetail=vec4(q*perspective-local,fyExtent.w);
    vEyeZ=-(modelViewMatrix*vec4(world,1.)).z;
    `:`
    vec3 ray=clamp((local-q*perspective)/max(.0001,abs(major-position.z*perspective)),-2.,2.);
    vLocal=vec4(p,ray.x);
    vDetail=vec4(fyPort.w,fyExtent.w,ray.yz);
    `}
    gl_Position=projectionMatrix*modelViewMatrix*vec4(world,1.);
  }`

function nodeVertex({ attribute, vec3, vec4, select, positionGeometry: v }, u) {
  const port=attribute('fyPort','vec4'), scale=attribute('fyExtent','vec4'), lean=attribute('fyLean','vec4')
  const perspective=u.fyEye.w.oneMinus()
  const shift=vec3(lean.x.add(u.fyWind.x),0,lean.y.add(u.fyWind.y))
  const middle=port.xyz.add(shift.add(vec3(0,1,0)).mul(scale.y.mul(.5)))
  const eye=u.fyEye.xyz.sub(middle.mul(perspective))
  const slope=lean.zw.div(scale.xz)
  const dy=eye.y.sub(slope.dot(eye.xz)).div(shift.xz.dot(slope).oneMinus().max(.12))
  const local=vec3(eye.x,dy,eye.z).sub(shift.mul(dy)).div(scale.xyz)
  const a=local.abs(), major=a.x.max(a.y).max(a.z)
  const q=u.fyClip?v:select(a.x.greaterThanEqual(major),vec3(v.z.mul(local.x.sign()),v.y,v.x),
    select(a.y.greaterThanEqual(a.z),vec3(v.x,v.z.mul(local.y.sign()),v.y),
      vec3(v.x,v.y,v.z.mul(local.z.sign()))))
  const p=q.add(vec3(0,.5,0))
  const position=port.xyz.add(p.mul(scale.xyz)).add(shift.mul(p.y.mul(scale.y))).add(vec3(0,p.xz.dot(lean.zw),0))
  if(u.fyClip)return {point:vec4(p,port.w),position,detail:vec4(q.mul(perspective).sub(local),scale.w)}
  const ray=local.sub(q.mul(perspective)).div(major.sub(v.z.mul(perspective)).abs().max(.0001)).clamp(-2,2)
  return {point:vec4(p,ray.x),position,detail:vec4(port.w,scale.w,ray.yz)}
}

export async function makeVolume({ renderer, kind, capacity, count, preset, seed, groundY, sceneDepth, medium }) {
  const plume=exhaustKernels[kind]
  if(plume)sceneDepth=null
  if(sceneDepth&&!sceneDepth.isDepthTexture)throw new TypeError('Expected an opaque scene DepthTexture')
  const clipped=!!sceneDepth,nozzle=kind==='gas'
  const flow = plume || ['wood','front','jet','magic','wick','gas'].includes(kind) ? acquireFlow() : null
  const fuel=kind==='wood'?createFuelField({seed,preset,count,capacity}):null
  const uniforms = {...medium?.uniforms}
  for (const key of ['fyTime','fyWind','fyX','fyY','fyZ','fyEdge','fyBody','fyCore']) uniforms[key] = new Vector4()
  if(!plume)uniforms.fyEye=new Vector4()
  if(clipped)uniforms.fyClip=new Vector4()
  const {fyX,fyZ,fyTime,fyWind} = uniforms
  if(fuel)uniforms.fyY.set(fuel.layers,fuel.margin,0,0)
  const samples=kind==='arc'||capacity>12&&kind==='wood'?1:kind==='front'&&count<=12?1:
    kind==='front'||kind==='ash'||count<20?2:3
  const geometry = slices(plume||clipped ? 0 : count, capacity, plume||clipped)
  const {fyPort,fyExtent,fyLean} = geometry.attributes
  let material
  try {
    material = await makeMaterial({
      renderer, name:'fy'+kind+(clipped?'Chord':''), uniforms, field:medium?.detail??flow?.map, fuel:medium?.texture??fuel?.texture, sceneDepth,nozzle,display:kind!=='ash',
      options:clipped?{side:BackSide,depthTest:false}:undefined,
      body:plume ? exhaustBody(kind, count) : flameBody(kind,samples,clipped?count:0),
      glVertex:plume ? exhaustVertex : glVertex(clipped,nozzle), nodeVertex:plume ? exhaustNodes : nodeVertex
    })
  } catch (e) { flow?.release(); fuel?.dispose(); geometry.dispose(); throw e }
  const mesh = new Mesh(geometry,material)
  mesh.name = 'FireyJS • ' + kind
  mesh.renderOrder = 5
  const eye = new Vector3(), inv = new Matrix4(), basis=new Matrix3()
  const center = geometry.boundingSphere.center
  const extinction = kind === 'wood' ? 6.37 : kind === 'gas' ? 4.78 : kind === 'arc' ? 13 : 7
  fyTime.z=clipped?extinction:extinction/(count*samples)
  fyZ.w=1/count
  const screen=material.isShaderMaterial&&material.uniforms.fyLayers
  const layers=plume||clipped?1:Math.max(1,count*.262)
  mesh.onBeforeRender = (renderer, scene, camera) => {
    if(screen)screen.value=renderer?.isWebGLRenderer&&renderer.outputColorSpace===SRGBColorSpace&&
      renderer.getRenderTarget()===null&&fyTime.w===0?layers:0
    if(plume&&groundY!=null){
      // Project the world-space support plane into the sheared, scaled
      // port. A sample's signed height is dot(vec4(sample,1),fyY).
      const e=mesh.matrixWorld.elements
      const x=e[1],y=e[5],z=e[9]
      uniforms.fyY.set(x*fyExtent.getX(0),
        (y+x*fyLean.getX(0)+z*fyLean.getY(0))*fyExtent.getY(0),z*fyExtent.getZ(0),
        e[13]-groundY+x*fyPort.getX(0)+y*fyPort.getY(0)+z*fyPort.getZ(0))
    }
    inv.copy(mesh.matrixWorld).invert()
    if(clipped)uniforms.fyClip.set(camera.near,camera.far,0,0)
    if(camera.isOrthographicCamera){
      camera.getWorldDirection(eye).negate()
      if(clipped)eye.applyMatrix3(basis.setFromMatrix4(inv))
      else eye.transformDirection(inv)
    }else eye.setFromMatrixPosition(camera.matrixWorld).applyMatrix4(inv)
    const target=plume?fyX:uniforms.fyEye
    target.set(eye.x,eye.y,eye.z,camera.isOrthographicCamera ? 1 : 0)
  }
  function write(i, x, y, z, width, height, depth, phase, gain, tiltX=0, tiltZ=0, riseX=0, riseZ=0) {
    // Carry the history index in the integer part of a bounded phase.
    // The fractional phase still controls the smaller eddies on each port.
    if(fuel?.layers>1)phase=(i%fuel.layers)*128+((phase%128+128)%128)
    fyPort.setXYZW(i,x,y,z,phase)
    fyExtent.setXYZW(i,width,height,depth,gain)
    fyLean.setXYZW(i,tiltX,tiltZ,riseX,riseZ)
  }
  function feed(a,b,c,d) { fyX.set(a,b,c,d) }
  function bend(dx,dz) {
    // At most a sixth of the width at mid-height. The endpoints stay
    // inside even for a complete reversal on a tall, narrow port.
    const h=fyExtent.getY(0)*1.84
    fyZ.x=Math.tanh(h*dx/Math.max(1e-5,fyExtent.getX(0)))*1.32
    fyZ.y=Math.tanh(h*dz/Math.max(1e-5,fyExtent.getZ(0)))*1.32
  }
  function chamber(swell,surge) { fyZ.x=swell; fyZ.y=surge }
  function wick(flare,intake) { fyX.set(flare,intake,0,0) }
  function gain(i,value) {
    fyExtent.setW(i,value)
    if(i===0)fyExtent.needsUpdate=true
  }
  function commit(n) {
    geometry.instanceCount = n
    mesh.visible = n > 0
    if (!n) return
    fyPort.needsUpdate = fyExtent.needsUpdate = fyLean.needsUpdate = true
    center.set(0,0,0)
    for (let i=0; i<n; i++) {
      center.x += fyPort.getX(i)
      center.y += fyPort.getY(i) + fyExtent.getY(i)*.5
      center.z += fyPort.getZ(i)
    }
    center.multiplyScalar(1/n)
    let r = 0
    for (let i=0; i<n; i++) {
      const d = Math.hypot(fyPort.getX(i)-center.x, fyPort.getY(i)-center.y, fyPort.getZ(i)-center.z)
      const lean = Math.hypot(fyLean.getX(i),fyLean.getY(i))
      r = Math.max(r, d + fyExtent.getY(i)*(2.1+lean) + fyExtent.getX(i) + fyExtent.getZ(i))
    }
    geometry.boundingSphere.radius = r
  }
  function tint(palette) {
    uniforms.fyEdge.fromArray(palette.edge); uniforms.fyEdge.w = 1
    uniforms.fyBody.fromArray(palette.body); uniforms.fyBody.w = 1
    uniforms.fyCore.fromArray(palette.core); uniforms.fyCore.w = 1
  }
  function update(t, power, windX, windZ, debug, pressure=1, natural=true, base=-1, tip=2) {
    fyTime.set(t,power,fyTime.z,debug)
    fyWind.set(windX,windZ,pressure,natural?1:0)
    if(!plume){uniforms.fyY.z=base;uniforms.fyY.w=tip}
    mesh.visible = geometry.instanceCount > 0 && power > 0 && debug !== 6
    return mesh.visible&&fuel?fuel.update(t):1
  }
  function dispose() {
    fuel?.dispose()
    flow?.release()
    geometry.dispose()
    material.dispose()
    mesh.removeFromParent()
  }
  return { mesh, write, wick, feed, bend, chamber, gain, commit, tint, update, dispose, center:fuel?.center }
}
