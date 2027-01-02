import {
  BufferGeometry, DoubleSide, DynamicDrawUsage, Float32BufferAttribute, IcosahedronGeometry,
  Matrix4, Object3D, Vector3, Vector4
} from 'three'
import { clamp, choice, number, periodic, smooth, TAU } from './math.js'
import { createThermalBody } from './thermal.js'
import { makeMaterial } from './shader.js'
import { acquireFlow } from './field.js'
import { lavaShader } from './lava-field.js'
import { channelShader, createChannel, sampleBed } from './channel.js'
import { workshop } from './workshop.js'
import { createFire, qualities, fireDebug } from './fire.js'

const glVertex=pool=>`
  attribute vec4 lavaBand;
  ${pool?'':'attribute float lavaSkin;'}
  void main(){
    vLocal=vec4(position,${pool?'1.':'lavaSkin'});
    vDetail=lavaBand;
    gl_Position=projectionMatrix*modelViewMatrix*vec4(position,1.);
  }`
const nodeVertex=pool=>({vec4,positionGeometry,attribute})=>{
  return {point:vec4(positionGeometry,pool?1:attribute('lavaSkin','float')),detail:attribute('lavaBand','vec4')}
}

// The magma chamber circulates around three upwellings.
function createPool({seed,scale,quality}){
  const n=({preview:102,balanced:194,high:258})[quality],stride=n+1
  const count=stride**2
  const rest=new Float32Array(count*3),band=new Float32Array(count*4)
  const indices=[],active=[]
  const noise=periodic(256,seed+641)
  const path=()=>0
  // The ledge is an upper envelope of tilted basalt benches. The same
  // warped shore distance anchors the skin and the dark, chipped lip.
  function field(x,z,out) {
    const a=noise(.38*x,.313*z),b=noise(.945*x+5,z*1.21),c=noise(x*3.94,z*3.47+18)
    const radius=Math.hypot(x*.84,z)
    const rim=3.24-radius+.86*(a-.5)+.47*(b-.5)+.21*(c-.5)
    const stream=clamp(rim*.957+.18,-4,1.3)
    const notch=noise(x*1.54+z*.37+.22*c,z*1.13-.46*x)
    const split=Math.min(1,Math.abs(b+.116*c-.537)*4.2,Math.abs(notch-.56)*4.61)
    const slab=.029+.087*a+.246*Math.min(1.09,2.23*split,.68+.58*notch)+.062*c
    const lip=smooth(.137,-.215,rim)*slab
    const bench=smooth(.072,1.91,-rim)*(.117+.338*a+.231*notch+.112*c+.239*split)
    const wall=smooth(4.83,9.95,radius)*(.429+1.219*a+.558*b)
    out.y=.218+.033*(b-.42)+.026*(c-.44)+Math.max(lip,bench+.49*lip)+wall
    out.stream=stream
    out.cross=x
    return out
  }
  const sample={}
  for(let j=0;j<=n;j++)for(let i=0;i<=n;i++){
    const u=i/n*2-1,v=j/n*2-1
    // Keep detail near the vent lips and move the sparse outer grid
    // well behind the cavern wall for all orbit directions.
    const x=4.37*u+2.47*u**3+15.37*u**13
    const z=3.96*v+1.84*v**3+16.07*v**13
    field(x,z,sample)
    const k=j*stride+i
    rest[k*3]=x*scale;rest[k*3+1]=sample.y*scale;rest[k*3+2]=z*scale
    band[k*4]=sample.stream
    if(sample.stream>0)active.push(k)
    if(i<n&&j<n)indices.push(k,k+stride,k+1,k+1,k+stride,k+stride+1)
  }
  const geometry=new BufferGeometry()
  const position=new Float32BufferAttribute(rest,3)
  const data=new Float32BufferAttribute(band,4)
  geometry.setAttribute('position',position.setUsage(DynamicDrawUsage))
  geometry.setAttribute('lavaBand',data.setUsage(DynamicDrawUsage))
  geometry.setIndex(indices)
  geometry.computeVertexNormals()
  const normals=geometry.attributes.normal
  for(let i=0;i<count;i++){
    const up=Math.max(.083,normals.getY(i))
    const offset=i*4
    data.setZ(i,normals.getX(i)/up)
    data.setW(i,normals.getZ(i)/up)
    // Project the hot pool onto the shore. Nearby projections of the
    // same bench block a fraction of this broad, diffuse light source.
    let shade=0
    if(band[offset]<.21&&band[offset]>-3.68){
      const x=rest[i*3]/scale,z=rest[i*3+2]/scale,y=rest[i*3+1]/scale
      for(const s of [.962,.911,.847,.761,.651]){
        const plane=.43+(y-.43)*s
        shade=Math.max(shade,(field(x*s,z*s,sample).y-plane)/(.111+1.53*(1-s)))
      }
    }
    data.setY(i,1-smooth(.007,1.28,shade))
  }
  geometry.deleteAttribute('normal')
  geometry.computeBoundingSphere()
  // Three independently timed upwellings. The deforming bed, crust,
  // spray and pressure envelope all use the same flow clock. Its phase
  // stops with the liquid, including when seeking into a cold pool.
  const jets=new Vector4(0,0,0,0)
  const vents=[.827,.691,.941].map((rate,i)=>{
    const a=TAU*i/3+.48
    return {x:Math.cos(a)*1.42,z:Math.sin(a)*1.27,rate,offset:i*.343}
  })
  let last=-1
  function moveVents(t){
    let pressure=0
    for(let i=0;i<vents.length;i++){
      const vent=vents[i]
      const u=(t*vent.rate+vent.offset)%1
      vent.crest=smooth(.04,.437,u)*(1-smooth(.462,.589,u))
      vent.rupture=smooth(.394,.479,u)*(1-smooth(.505,.65,u))
      vent.wave=smooth(.421,.528,u)*(1-smooth(.581,.974,u))
      vent.rim=(u-.445)*2.46
      jets.setComponent(i,u)
      pressure+=.186*vent.crest+.814*smooth(.389,.489,u)*(1-smooth(.493,.637,u))
    }
    jets.w=pressure
  }
  moveVents(0)
  function lift(x,z,b,t) {
    const waves=.026*Math.sin(x*5.7+z*2.7-t*2.45)
      +.032*Math.sin(x*3.61-z*5.9+t*5.3)+.011*Math.cos(x*13+z*7.7-t*6.57)
    let bulge=0
    for(const vent of vents){
      const dx=x-vent.x,dz=z-vent.z
      const d=dx*dx+dz*dz
      if(d>2.91)continue
      const edge=Math.sqrt(d)-vent.rim
      bulge+=.302*vent.crest*Math.exp(-d*4.29)+.085*vent.wave*Math.exp(-edge*edge*19.7)
      if(vent.rupture&&d<.48){
        // The middle sinks before the ring runs outwards. The torn rim
        // is still rising when the first hot fragments clear the surface.
        const skew=Math.sin(9.73*x+6.01*z+t*1.72)*Math.sin(10.4*z-6.1*x-2.36*t)
        const lip=Math.sqrt(d)-.241-.043*skew
        bulge+=vent.rupture*((.109+.067*skew)*Math.exp(-lip*lip*35)-.187*Math.exp(-d*28))
      }
    }
    return smooth(0,.61,b)*(waves+bulge)
  }
  function move(t) {
    if(last===t)return
    last=t
    moveVents(t)
    const p=position.array
    for(let i=0;i<active.length;i++){
      const k=active[i]
      const x=rest[k*3]/scale,z=rest[k*3+2]/scale
      p[k*3+1]=rest[k*3+1]+lift(x,z,band[k*4],t)*scale
    }
    // Continuous vertex slopes keep a rolling reflection across each
    // bulge. Screen derivatives alone reveal the triangle diagonals.
    for(let i=0;i<active.length;i++){
      const k=active[i],m=k*3,l=m-stride*3,r=m+stride*3
      data.setZ(k,(p[m-2]-p[m+4])/(p[m+3]-p[m-3]))
      data.setW(k,(p[l+1]-p[r+1])/(p[r+2]-p[l+2]))
    }
    position.needsUpdate=data.needsUpdate=true
  }
  function sampleAt(x,z,t,out) {
    move(t)
    field(x/scale,z/scale,out)
    out.y*=scale
    out.cross=x
    return sampleBed(x,z,out,n,n,position,data)
  }
  return {geometry,move,sampleAt,path,jets,vents}
}

// The film stretches into a short neck as a vent opens. Fragments
// inherit the same phase, travel in a fan and cool during the flight.
function sprayPool(kit,parent,quality,bed,scale){
  const count=quality==='preview'?21:54
  const mesh=new IcosahedronGeometry(1,2),p=mesh.attributes.position
  const colors=new Float32BufferAttribute(new Float32Array(p.count*3),3)
  for(let i=0;i<p.count;i++){
    const x=p.getX(i),z=p.getZ(i),y=p.getY(i)
    const crust=smooth(-.59,1,y+.31*x+.17*z+.12*Math.sin(5.3*z+2.2*x))
    p.setXYZ(i,x*(.963+.296*y)+.16*y*y,y,z*(.941+.28*y))
    colors.setXYZ(i,1-.873*crust,1-.985*crust,1-.925*crust)
  }
  mesh.setAttribute('color',colors)
  const drops=kit.instances(parent,mesh,kit.unlit(0xffffff,{vertexColors:true}),count,()=>{})
  drops.name='Magma spatter'
  drops.frustumCulled=false
  drops.instanceMatrix.setUsage(DynamicDrawUsage)
  drops.instanceColor.setUsage(DynamicDrawUsage)
  const grains=Array.from({length:count},(_,i)=>({
    vent:bed.vents[i%3],lag:.429+kit.rand()*.099,angle:i*2.39996+kit.rand()*.74,
    reach:.42+kit.rand()*1.33,life:.324+kit.rand()*.32,radius:.0054+.0179*kit.rand()**2
  }))
  const up=new Vector3(0,1,0),direction=new Vector3(),o=new Object3D(),hit={}
  return (time,energy,amount)=>{
    drops.visible=energy>.03&&amount>0
    if(!drops.visible)return
    let visible=0
    for(const {vent,lag,angle,reach,life,radius} of grains){
      const release=time*vent.rate+vent.offset-lag
      const beat=Math.floor(release)
      const age=(release-beat)/(.37*vent.rate)
      if(age>=life)continue
      const f=age/life,turn=angle+beat*2.414
      const dx=Math.cos(turn)*reach,dz=Math.sin(turn)*reach
      const x=(vent.x+dx*(.124+age*.751))*scale
      const z=(vent.z+dz*(.124+age*.751))*scale
      const y=bed.sampleAt(x,z,time,hit).y
      const size=scale*radius*energy*Math.min(1,amount*2)*smooth(.0,.104,f)*(1-smooth(.849,1,f))
      const neck=1-smooth(.056,.274,f)
      const speed=4.28*(life-2*age)
      o.position.set(x,y+4.28*age*(life-age)*scale*energy,z)
      o.quaternion.setFromUnitVectors(up,direction.set(dx*.751,speed,dz*.751).normalize())
      o.scale.set(size,size*(1.147+3.74*neck+.433*Math.abs(speed)),size*.937)
      o.updateMatrix()
      drops.setMatrixAt(visible,o.matrix)
      const heat=energy*(1-.854*f)
      drops.instanceColor.setXYZ(visible,5.16*heat,1.053*heat*heat,.055*heat**3)
      visible++
    }
    drops.count=visible
    drops.instanceMatrix.needsUpdate=drops.instanceColor.needsUpdate=true
  }
}

function sprayChannel(kit,parent,quality,bed,scale){
  const count=quality==='preview'?12:26
  const hot=kit.surface(0x581d0c,.48,.094,{emissive:0xff8127})
  const drops=kit.instances(parent,new IcosahedronGeometry(1,1),hot,count,(o,i,c)=>c.setScalar(.43+kit.rand()*.56))
  const randoms=Float32Array.from({length:count*5},kit.rand),o=new Object3D(),scratch={}
  drops.frustumCulled=false
  return (flow,energy,amount,seconds)=>{
    hot.emissiveIntensity=energy*4.26
    drops.visible=energy>.03 && amount>0
    if(drops.visible) {
      for(let i=0;i<count;i++){
        const k=i*5,a=randoms[k],b=randoms[k+1],c=randoms[k+2],d=randoms[k+3],e=randoms[k+4]
        const phase=((seconds*(.474+.28*b)+a)%1)*3.46
        const z=(i%2===0?1.69:-2.06)+.97*(d-.5)
        const x=bed.path(z)+(c-.5)*1.84
        const height=.093+.245*e
        const y=bed.sampleAt(x*scale,z*scale,flow,scratch).y
        const radius=(.006+.013*e*e)*smooth(.01,.069,phase)*(1-smooth(.6,.81,phase))
        const u=Math.min(phase,.76),half=Math.max(.000001,scale*radius*energy*Math.min(1,amount*2))
        o.position.set((x+.53*u*(b-.5))*scale,y+height*(3.1*u-4.1*u*u)*scale*energy,(z+u*.63)*scale)
        o.scale.set(half,half*(1+.79*Math.abs(.5-u)),half)
        o.rotation.set(phase*6,i,0);o.updateMatrix()
        drops.setMatrixAt(i,o.matrix)
      }
      drops.instanceMatrix.needsUpdate=true
    }
  }
}

export async function createLava({
  renderer, preset='lava', seed=6138, quality='balanced', scale=1, heat=.95,
  intensity=1, cooling=0, wind=[1,0], debug='final', sparks=.57, smoke=.33
}={}) {
  choice(preset,{lava:1,magma:1},'lava preset')
  choice(quality,qualities,'quality')
  number(scale,'scale',.0001,1e4)
  number(intensity,'intensity',0,2);number(cooling,'cooling',0,1)
  choice(debug,fireDebug,'debug')
  const body=createThermalBody({material:'basalt',seed,heat})
  const kit=workshop(seed), object=kit.object, pool=preset==='magma'
  object.name='FireyJS • '+preset
  const bed=(pool?createPool:createChannel)({seed,scale,quality})
  const fyLava=new Vector4(),fySite=new Vector4(kit.rand()*17,scale,pool?1:0,fireDebug[debug]),fyEye=new Vector4()
  const field=acquireFlow()
  kit.own(bed.geometry)
  let fire,material
  try {
    material=kit.own(await makeMaterial({
      renderer,name:pool?'fyLavaField':'fyChannel',field:field.map,uniforms:{fyLava,fySite,fyEye,fyJets:bed.jets},
      glVertex:glVertex(pool),nodeVertex:nodeVertex(pool),body:pool?lavaShader:channelShader,
      options:{depthWrite:true,transparent:false,side:DoubleSide}
    }))
    const ports=Array.from({length:7},(_,i)=>{
      const z=pool?Math.sin(i*TAU/7)*1.76:i*1.9-6.1
      const x=bed.path(z)+(pool?Math.cos(i*TAU/7)*2:Math.sin(i*8)*.72)
      const point=bed.sampleAt(x*scale,z*scale,0,{})
      return {position:[x*scale,point.y,z*scale],height:scale*(.78+kit.rand()*1.34),width:scale*.82}
    })
    fire=await createFire({renderer,preset:'embers',quality,seed,ports,wind,smoke,sparks,light:false})
    object.add(fire.object)
  } catch(e) {field.release();kit.dispose();throw e}
  const bedMesh=kit.mesh(object,bed.geometry,material)
  bedMesh.name='Cooling basalt'
  const inv=new Matrix4(),eye=new Vector3()
  bedMesh.onBeforeRender=(renderer,scene,camera)=>{
    inv.copy(bedMesh.matrixWorld).invert()
    // w=0 hands the shader a view direction, w=1 an eye position.
    if(camera.isOrthographicCamera){
      camera.getWorldDirection(eye).negate().transformDirection(inv)
      fyEye.set(eye.x,eye.y,eye.z,0)
    }else{
      eye.setFromMatrixPosition(camera.matrixWorld).applyMatrix4(inv)
      fyEye.set(eye.x,eye.y,eye.z,1)
    }
  }
  const spray=(pool?sprayPool:sprayChannel)(kit,object,quality,bed,scale)
  const state={time:0,lit:true,power:1,heat,crust:body.state.crust,liquid:body.state.liquid,flow:0}
  const controls={power:1,cooling:0},firePatch={intensity:1,smoke,sparks}
  let sourceSmoke=smoke,sourceSparks=sparks,quench=1
  let disposed=false
  function set(changes) {
    const strength=number(changes.intensity??intensity,'intensity',0,2)
    const chill=number(changes.cooling??cooling,'cooling',0,1)
    fire.set(changes)
    intensity=strength;cooling=chill
    sourceSmoke=changes.smoke??sourceSmoke;sourceSparks=changes.sparks??sourceSparks
    if(changes.debug!==undefined)fySite.w=fireDebug[changes.debug]
  }
  function update(seconds){
    if(disposed)return state
    number(seconds,'time',0)
    if(seconds<state.time)reset()
    const dt=seconds-state.time
    controls.power=state.lit?clamp(intensity):0
    controls.cooling=state.lit?cooling:quench
    const intervals=Math.min(1200,Math.ceil(dt*15))
    for(let i=0;i<intervals;i++){
      const step=dt/intervals
      const thermal=body.step(step,controls)
      state.flow+=step*thermal.liquid**1.5*(pool?.37:.69)*smooth(.28,.79,thermal.heat)
    }
    const model=body.state
    state.time=seconds;state.heat=model.heat;state.crust=model.crust;state.liquid=model.liquid
    state.power=smooth(.26,.9,model.heat)
    fyLava.set(state.flow,state.heat,state.liquid,state.crust)
    bed.move(state.flow)
    const hotMetal=state.power*state.liquid
    state.upwelling=pool?bed.jets.w*hotMetal:0
    state.radiance=pool?.884+.352*state.upwelling:
      .982+.067*Math.sin(state.flow*3.1)+.036*Math.sin(state.flow*7.61)
    const vapor=controls.cooling*smooth(.15,.43,state.heat)*(1-smooth(.81,.97,state.heat))
    firePatch.intensity=Math.max(hotMetal,vapor)
    firePatch.sparks=sourceSparks*(1-vapor)
    firePatch.smoke=Math.min(2,sourceSmoke*(1+4.8*vapor))
    fire.set(firePatch)
    fire.update(seconds)
    spray(state.flow,hotMetal,fySite.w===0?sourceSparks:0,seconds)
    return state
  }
  function reset(){
    body.reset()
    state.lit=true;state.time=0;state.flow=0
    fire.reset()
    return update(0)
  }
  function sample(x,z,out={}) {
    number(x,'x');number(z,'z')
    bed.sampleAt(x,z,state.flow,out)
    out.heat=state.heat*smooth(-.21,.83,out.stream)
    out.liquid=state.liquid*smooth(.04,.82,out.stream)
    out.crust=1-out.liquid
    return out
  }
  function dispose() {
    if(disposed)return
    disposed=true;field.release();fire.dispose();kit.dispose()
  }
  update(0)
  return {
    object,fire,body,state,preset,set,update,reset,sample,
    get cooling(){return cooling},
    ignite(){state.lit=true},
    // Zero lets the surface cool passively. An unqualified cut retains
    // the original full quench. Neither changes the active source settings.
    extinguish(rate=1){
      quench=number(rate,'quench rate',0,1)
      state.lit=false
    },
    // Finish the last heat segment and liquid percentage before going idle.
    get needsFrame(){return !disposed&&((state.lit&&intensity>0)||state.heat>=1/32||state.liquid>=.005)},
    dispose
  }
}
