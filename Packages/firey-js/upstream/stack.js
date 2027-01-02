import {
  BackSide, BufferGeometry, BufferAttribute, Color, DynamicDrawUsage, Group, Matrix3, Matrix4, Mesh, Vector3, Vector4
} from 'three'
import { choice, clamp, number, random, sortDescending, TAU, vector } from './math.js'
import { qualities } from './presets.js'
import { makeMaterial } from './shader.js'
import { relief } from './ash-field.js'
import { course, reach, stackBody, stackColour, stackNodes, stackVertex, trail } from './stack-field.js'

// depth: optical depth across the mouth at density 1. thinning: how closely
// the smoke follows plain dilution. clearing: seconds until most droplets are
// gone, 0 for soot. scatter: share of the light that gets passed on inside.
const kinds={
  coal:{tint:0x4b4743,depth:7,thinning:.8,clearing:0,scatter:.12,lift:1,exit:6},
  oil:{tint:0x6d6a68,depth:3,thinning:.9,clearing:0,scatter:.3,lift:1.1,exit:9},
  steam:{tint:0xf4f6f8,depth:4.5,thinning:.7,clearing:7,scatter:1,lift:1.15,exit:7}
}
export const stackKinds=Object.freeze(Object.keys(kinds))
const marches={preview:[40,.3],balanced:[72,.17],high:[128,.095]}
const rings=20,sides=10,corners=(rings+1)*sides
const mod=(a,b)=>a-b*Math.floor(a/b)

// Hull of points in the plane, counterclockwise from the leftmost one.
function outline(points){
  points.sort((a,b)=>a[0]-b[0]||a[1]-b[1])
  const half=list=>{
    const out=[]
    for(const p of list){
      while(out.length>1){
        const [a,b]=out.slice(-2)
        if((b[0]-a[0])*(p[1]-a[1])-(b[1]-a[1])*(p[0]-a[0])>0)break
        out.pop()
      }
      out.push(p)
    }
    out.pop()
    return out
  }
  return [...half(points),...half(points.reverse())]
}

/**
 * Long plumes from the mouths of funnels, factory chimneys or locomotives.
 * All stacks share one draw. The picture is a function of the time alone.
 */
export async function createStackPlume({
  renderer, stacks, kind='coal', wind=[3,0,0], exit, rise, life=45, density=1, tint, seed=1, quality='balanced', sceneDepth,
  sun=[.45,.72,.53], sunColor=0xfff2e0, sunIntensity=3, skyColor=0xb9cfe6, groundColor=0x5d5a52, skyIntensity=1.5
}={}) {
  if(!Array.isArray(stacks)||!stacks.length)throw new TypeError('stacks requires at least one outlet')
  const base=kinds[choice(kind,kinds,'kind')]
  const [count,stride]=marches[choice(quality,qualities,'quality')]
  if(sceneDepth&&!sceneDepth.isDepthTexture)throw new TypeError('Expected an opaque scene DepthTexture')
  number(seed,'seed')
  const rand=random(seed*6151+17)
  const outlets=stacks.map(s=>{
    vector(s.position,3,'stack position')
    const width=number(s.width??2,'stack width',.01,200)
    return {at:[...s.position],a:width/2,b:number(s.depth??width,'stack depth',.01,200)/2,heading:number(s.heading??0,'stack heading'),
      gain:number(s.strength??1,'stack strength',0,4),phase:rand()}
  })
  const n=outlets.length
  const state={exit:base.exit,lift:base.lift,life:45,density:1,sunIntensity:1,skyIntensity:1}
  const breeze=[0,0,0],toSun=new Vector3(),paint={tint:new Color(base.tint),sun:new Color(),sky:new Color(),ground:new Color()}
  const names=['fyAir','fyTime','fyBeat','fyForm','fySmoke','fySun','fyEye','fyClip','fyKey','fySky','fyGround','fyTint']
  const uniforms=Object.fromEntries(names.map(k=>[k,new Vector4()]))
  const {fyAir,fyTime,fyBeat,fyForm,fySmoke,fySun,fyEye,fyClip,fyKey,fySky,fyGround,fyTint}=uniforms
  let time=0,disposed=false

  const geometry=new BufferGeometry(),own=(size,name)=>{
    const attribute=new BufferAttribute(new Float32Array(n*corners*size),size).setUsage(DynamicDrawUsage)
    geometry.setAttribute(name,attribute)
    return attribute
  }
  const position=own(3,'position'),port=own(4,'fyPort'),lean=own(4,'fyLean'),gain=own(1,'fyGain')
  // One closed prism per stack. Unused outline slots repeat the last point.
  const sheet=sides*(rings+1)/2,faces=[]
  for(let i=0;i<sheet;i++){
    const j=(i+1)%sheet,a=2*i,b=2*j
    faces.push(a,b,b+1,a,b+1,a+1)
    if(i>1)faces.push(0,2*i,2*i-2,1,2*i-1,2*i+1)
  }
  const index=new BufferAttribute(new Uint32Array(n*faces.length),1).setUsage(DynamicDrawUsage)
  geometry.setIndex(index)
  outlets.forEach(({at,a,b,heading,gain:g,phase},i)=>{
    const c=Math.cos(heading),s=Math.sin(heading)
    for(let k=i*corners;k<(i+1)*corners;k++){
      port.setXYZW(k,...at,phase);lean.setXYZW(k,a,b,c,s);gain.setX(k,g)
    }
  })
  const order=outlets.map((_,i)=>({i,d:0}))
  const drawn=new Int32Array(n).fill(-1)
  function arrange(){
    let changed=false
    for(let k=0;k<n;k++){
      const i=order[k].i
      if(drawn[k]===i)continue
      drawn[k]=i
      changed=true
      for(let j=0;j<faces.length;j++)index.array[k*faces.length+j]=faces[j]+i*corners
    }
    if(changed)index.needsUpdate=true
  }
  arrange()

  // The upper edge of the plume and its axis are concave, so a prism over
  // the outline with two flat sides encloses it from every direction.
  function enclose(){
    const [wx,wz,wind,updraft]=fyAir.toArray(),air={wind,updraft,exit:state.exit,lift:state.lift}
    outlets.forEach(({at,a,b},i)=>{
      const size=Math.sqrt(a*b),larger=Math.max(a,b),shape=course(air,size),points=[],discs=[]
      for(let j=0;j<=rings;j++){
        const p=trail(state.life*(j/rings)**2,air,size,shape),r=1.1*reach(p,larger)
        discs.push([p.x,p.y,r])
        for(let k=0;k<8;k++){
          const angle=TAU*(k+.5)/8
          points.push([p.x+1.083*r*Math.cos(angle),p.y+1.083*r*Math.sin(angle)])
        }
      }
      const [x0,y0,r0]=discs[0],[x1,y1,r1]=discs.at(-1),length=Math.max(1e-6,Math.hypot(x1-x0,y1-y0))
      const ax=(x1-x0)/length,ay=(y1-y0)/length,flare=clamp((r1-r0)/length,0,.8),stretch=Math.hypot(1,flare)
      const wide=Math.max(...discs.map(([x,y,r])=>r*stretch-flare*((x-x0)*ax+(y-y0)*ay)))
      const edge=outline(points)
      for(let k=0;k<sheet;k++){
        const [x,y]=edge[Math.min(k,edge.length-1)]
        const half=Math.max(.01,wide+flare*((x-x0)*ax+(y-y0)*ay))
        for(const side of [0,1]){
          const z=side?half:-half
          position.setXYZ(i*corners+2*k+side,at[0]+x*wx-z*wz,at[1]+y,at[2]+x*wz+z*wx)
        }
      }
    })
    geometry.computeBoundingSphere()
    position.needsUpdate=true
  }

  function set(changes={}){
    const next={...state}
    if(changes.exit!=null)next.exit=number(changes.exit,'exit',.2,100)
    if(changes.rise!=null)next.lift=base.lift*number(changes.rise,'rise',0,10)
    if(changes.life!=null)next.life=number(changes.life,'life',1,600)
    if(changes.density!=null)next.density=number(changes.density,'density',0,4)
    if(changes.sunIntensity!=null)next.sunIntensity=number(changes.sunIntensity,'sunIntensity',0)
    if(changes.skyIntensity!=null)next.skyIntensity=number(changes.skyIntensity,'skyIntensity',0)
    if(changes.wind!=null){
      const [x,y,z]=vector(changes.wind,3,'wind')
      if(y<0&&-y>4*Math.hypot(x,z))throw new RangeError('Invalid wind')
    }
    if(changes.sun!=null&&Math.hypot(...vector(changes.sun,3,'sun'))<1e-6)throw new RangeError('Invalid sun')
    const moved=changes.wind!=null||next.exit!==state.exit||next.lift!==state.lift||next.life!==state.life
    Object.assign(state,next)
    if(changes.wind!=null)for(let i=0;i<3;i++)breeze[i]=changes.wind[i]
    if(changes.sun!=null)toSun.set(...changes.sun).normalize()
    for(const [key,name] of [['tint','tint'],['sunColor','sun'],['skyColor','sky'],['groundColor','ground']]){
      if(changes[key]!=null)paint[name].set(changes[key])
    }
    const {sun:s,sky,ground,tint:t}=paint,key=state.sunIntensity/Math.PI,fill=state.skyIntensity/Math.PI
    fyKey.set(s.r*key,s.g*key,s.b*key,0)
    fySky.set(sky.r*fill,sky.g*fill,sky.b*fill,0)
    fyGround.set(ground.r*fill,ground.g*fill,ground.b*fill,0)
    fyTint.set(t.r,t.g,t.b,0)
    fySmoke.set(state.density*base.depth/2,base.thinning,base.clearing?1/base.clearing:0,base.scatter)
    fyForm.set(state.exit,state.lift,state.life,fyForm.w)
    if(moved){
      const wind=Math.hypot(breeze[0],breeze[2])
      fyAir.set(wind>1e-6?breeze[0]/wind:1,wind>1e-6?breeze[2]/wind:0,wind,breeze[1])
      enclose()
      fyForm.w=2.2*geometry.boundingSphere.radius
      clock()
    }
    mesh.visible=state.density>0
  }
  function clock(){
    fyTime.x=mod(time,1024)
    const beat=TAU*Math.hypot(fyAir.z,.35*state.exit)/(26*scale)
    fyBeat.set(mod(time*beat,TAU),mod(time*beat*2.37,TAU),beat,beat*2.37)
  }
  // Meanders of a wide stack are longer than those of a stove pipe.
  const scale=outlets.reduce((sum,o)=>sum+Math.sqrt(o.a*o.b),0)/n+.6

  const field=relief()
  let material
  try{
    material=await makeMaterial({
      renderer,name:'fyStack',uniforms,field,sceneDepth,nozzle:true,march:{body:stackColour,keys:['fyKey','fySky','fyGround','fyTint']},
      body:stackBody(count,stride),glVertex:stackVertex,nodeVertex:stackNodes,options:{side:BackSide,depthTest:!sceneDepth}
    })
  }catch(e){field.dispose();geometry.dispose();throw e}
  const mesh=new Mesh(geometry,material),object=new Group()
  mesh.name='FireyJS • stack plume'
  mesh.renderOrder=4
  object.name='FireyJS • stack plumes'
  object.add(mesh)

  const inverse=new Matrix4(),basis=new Matrix3(),eye=new Vector3()
  mesh.onBeforeRender=(host,scene,camera)=>{
    inverse.copy(mesh.matrixWorld).invert()
    basis.setFromMatrix4(inverse)
    if(camera.isOrthographicCamera)camera.getWorldDirection(eye).negate().applyMatrix3(basis).normalize()
    else eye.setFromMatrixPosition(camera.matrixWorld).applyMatrix4(inverse)
    fyEye.set(eye.x,eye.y,eye.z,camera.isOrthographicCamera?1:0)
    const units=mesh.matrixWorld.getMaxScaleOnAxis()
    fyClip.set(camera.near,camera.far,sceneDepth?1:0,camera.near/units)
    eye.copy(toSun).applyMatrix3(basis).normalize()
    fySun.set(eye.x,eye.y,eye.z,units)
  }

  /** Seconds in any order. Give the camera to draw the farthest plume first. */
  function update(seconds,camera){
    if(disposed)return
    time=number(seconds,'time')
    clock()
    if(camera&&n>1){
      object.updateWorldMatrix(true,false)
      eye.setFromMatrixPosition(camera.matrixWorld).applyMatrix4(inverse.copy(object.matrixWorld).invert())
      for(const o of order){
        const p=outlets[o.i].at
        o.d=(p[0]-eye.x)**2+(p[1]-eye.y)**2+(p[2]-eye.z)**2
      }
      sortDescending(order,'d')
      arrange()
    }
  }
  function dispose(){
    if(disposed)return
    disposed=true
    object.removeFromParent();geometry.dispose();material.dispose();field.dispose()
  }
  try{set({wind,exit,rise,life,density,tint,sun,sunColor,sunIntensity,skyColor,groundColor,skyIntensity})}
  catch(e){dispose();throw e}
  update(0)
  return {object,kind,set,update,dispose,get time(){return time}}
}
