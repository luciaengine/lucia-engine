import {identifyPlant} from './taxonomy.js'
import * as T from 'three/webgpu'
import {surfaceReader} from './surface.js'
import {
  attribute,vec2,vec3,float,mix,sin,cos,smoothstep,dot,normalize,abs,length,max,texture,
  positionGeometry,normalGeometry,transformNormalToView,positionViewDirection
} from 'three/tsl'
import {random,cellSeed,finite,positive,unit,fieldState,gustNode,centroid,pigment,maps,LeafMaterial,uploadPrefix} from './foliage.js'
import {
  vineyardProfile,vineyardLayout,vineTemplate,supportTemplate,vinePixels,
  cordon,post,Y,run,fork,shoulder,tilt,fixingX,tau,headHeight,inset
} from './vine-form.js'
export {vineyardProfile,vineyardLayout} from './vine-form.js'

const {clamp}=T.MathUtils
function vineTexture(){
  const {data:texels,width:n}=vinePixels()
  const map=new T.DataTexture(texels,n,n,T.RGBAFormat)
  map.wrapS=map.wrapT=T.RepeatWrapping
  map.generateMipmaps=true
  map.magFilter=T.LinearFilter
  map.minFilter=T.LinearMipmapLinearFilter
  map.needsUpdate=true
  return map
}
function trellisMaterial(u,map,lyre){
  const m=new LeafMaterial({side:T.DoubleSide})
  const root=attribute('root','vec4'),rail=attribute('rail','vec4'),organ=attribute('organ','vec4')
  const height=u.height.div(vineyardProfile.height)
  const p=positionGeometry,y=p.y.mul(height).add(p.z.mul(rail.x))
  const x=lyre?p.x.add(max(0,p.y.sub(cordon)).mul(height.sub(1)).mul(tilt).mul(p.x.sign())):p.x
  m.positionNode=root.xyz.add(vec3(x,y,p.z.mul(root.w)))
  m.normalNode=normalize(centroid(transformNormalToView(normalGeometry)))
  const wire=attribute('spur','vec4').w.equal(8)
  const grain=centroid(organ.xy.mul(vec2(.73,1.55)).add(rail.y))
  const fiber=texture(map,grain).b.sub(.5).mul(.63).add(1)
  const color=wire.select(pigment(0x606261),pigment(0x876b52).mul(organ.w).mul(rail.y))
  m.colorNode=centroid(color.mul(float(1).sub(u.wet.mul(.31)))).mul(fiber)
  m.surface(0,.84,.38,u.wet.mul(.38))
  m.fieldNode=maps(u,float(0),rail.y,float(0),u.wet,u.stress,u.ripe)
  return m
}

function vineMaterial(u,map,training){
  const root=attribute('root','vec4'),rail=attribute('rail','vec4'),site=attribute('site','vec4')
  const spur=attribute('spur','vec4'),hinge=attribute('hinge','vec4'),organ=attribute('organ','vec4')
  const kind=spur.w,wood=kind.equal(0).or(kind.greaterThan(5.5)),leaf=kind.equal(2),fruit=kind.equal(3)
  const vigor=site.y,phase=site.z,tone=organ.z
  const bundle=fruit.or(kind.equal(5))
  const habit=hinge.w.mul(117.53).add(phase.mul(13.71)).fract()
  const tint=hinge.w.mul(73.66).add(phase.mul(5.18)).fract()
  const age=u.ripe.add(vigor.sub(.5).mul(-.21)).add(tone.sub(.5).mul(.31))
    .add(bundle.select(tint.sub(.5).mul(.35),0)).saturate()
  const stress=u.stress.mul(float(1.16).sub(vigor.mul(.32))).saturate()
  const ripen=smoothstep(.43,.75,age)
  const height=u.height.div(vineyardProfile.height)
  const stage=smoothstep(0,.91,u.growth)
  const opening=smoothstep(hinge.w,hinge.w.add(.20),u.growth)
  // Growing the attachment along with the shoot keeps leaves and fruit
  // attached at every stage. Scale individual berries isotropically.
  const node=mix(spur.xyz,hinge.xyz,stage)
  const size=height.clamp(.43,1.13).mul(opening)
  const weight=habit.greaterThan(.105).select(habit.mul(.53).add(.68),0)
  const offset=positionGeometry.sub(hinge.xyz).mul(size).mul(bundle.select(weight,1))
  const mirror=training==='y'?vec2(rail.z,1):rail.zw
  const base=node.y.div(headHeight(training)).saturate()
  const crook=sin(base.mul(Math.PI)).mul(wood.select(phase.sub(.5),0))
  const lengthAbove=max(0,node.y.sub(spur.y))
  const rise=lengthAbove.mul(root.w)
  const open=training==='lyre'?rise.mul(height).sub(lengthAbove).mul(tilt).mul(spur.x.sign()):float(0)
  // The lower fixing wire passes behind the head. Bend only the free
  // end of the cane to meet it, independently of the mirrored habit.
  const tuck=training==='arch'?smoothstep(.72,run,node.z).mul(fixingX):
    training==='y'?smoothstep(.389,.586,abs(node.z)).mul(fixingX):float(0)
  // Reuse the spare component of the per-stock rail vector for the
  // negative arm. Preserve the girth of the old head under tight spacing.
  const width=training==='y'?kind.equal(0).or(kind.greaterThan(8)).select(1,
    node.z.lessThan(0).select(rail.w,site.w)):site.w
  const branch=vec2(node.x.add(open).mul(mirror.x).add(tuck),node.z.mul(width))
  const xz=branch.add(offset.xz.add(vec2(.043,.081).mul(crook)).mul(mirror))
  const grade=rail.x.add(branch.y.mul(rail.y))
  const y=node.y.sub(lengthAbove).add(rise).mul(height).add(grade.mul(base)).add(offset.y)
  const dr=branch.add(root.xz).sub(u.contact)
  const d=length(dr)
  const push=float(1).sub(smoothstep(.04,u.radius,d)).mul(u.press)
  const gust=gustNode(root,u,.14,.72)
  const wind=u.wind.mul(site.x).clamp(-2,2)
  const load=u.direction.mul(wind.mul(gust)).add(dr.div(max(.04,d)).mul(push.mul(1.43)))
  const tip=rise.mul(rise).mul(.098)
  const flutter=sin(u.time.mul(5.5).add(phase.mul(13)).add(hinge.w.mul(21)).add(tone.mul(5)))
    .mul(u.gusts).mul(wind).mul(.069)
  const reach=leaf.select(length(organ.xy.sub(vec2(.5,.19))).mul(size).mul(.26),0)
  const droop=reach.mul(stress.mul(.23).add(u.wet.mul(.036)).add(flutter))
  const swing=load.mul(tip.add(reach.mul(.18)))
  const b=xz.add(swing)
  const m=new LeafMaterial({side:T.DoubleSide})
  m.positionNode=root.xyz.add(vec3(b.x,y.sub(droop),b.y))
  const normal=normalGeometry
  const far=smoothstep(2.5,13,length(root.xz.sub(u.eye.xz)))
  const sides=normal.xz.mul(mirror).add(load.mul(normal.y).mul(rise).mul(.15))
  const up=normal.y.add(leaf.select(far.mul(.91).add(.19).sub(flutter),0))
  m.normalNode=normalize(centroid(transformNormalToView(vec3(sides.x,up,sides.y))))

  // A canopy's sheltered interior is cooler. Sunlit shoot tips and new
  // leaves are warmer. Drought bronzes the low leaves first.
  const light=organ.w
  const crown=smoothstep(.77,1.75,node.y)
  const edge=smoothstep(.065,.25,abs(xz.x))
  const sky=crown.mul(.57).add(edge.mul(.32)).add(.19).saturate()
  const leafAge=tone.mul(.38).add(crown.mul(.42)).add(vigor.mul(.34)).sub(.085).saturate()
  const green=mix(pigment(0x154628),pigment(0x8eae37),leafAge.mul(leafAge))
  const senescence=smoothstep(.79,1.22,age).mul(float(1).sub(crown.mul(.69))).add(stress.mul(.86))
  const leafColor=mix(green,pigment(0xd58c29),senescence.saturate())
    .mul(sky.mul(.77).add(.33)).mul(light)
  const bloom=mix(pigment(0x38142e),pigment(0x514585),tint.mul(.58).add(tone.mul(.45)))
  const grape=mix(mix(pigment(0x9db744),pigment(0xae4840),smoothstep(.41,.64,age)),bloom,ripen)
    .mul(light).mul(normal.y.mul(.46).add(.97))
  const cane=mix(pigment(0x79502c),pigment(0x9aab40),smoothstep(.75,1.60,node.y))
  const stockColor=mix(pigment(0x413c34),pigment(0x70685b),vigor).mul(light)
  const freshWood=kind.equal(6).select(training==='y'?
    smoothstep(.015,.178,abs(node.z)):smoothstep(fork,.84,node.y),0)
  const bark=mix(stockColor,pigment(0x805133),freshWood)
  const cut=kind.equal(10).select(pigment(0xb49875).mul(light),bark)
  const color=wood.select(kind.equal(7).select(pigment(0x5d5444),cut),leaf.select(leafColor,fruit.select(grape,cane)))
  const detail=texture(map,centroid(organ.xy))
  const grain=kind.equal(10).select(.36,kind.equal(6).select(.54,wood.select(1,0)))
  const marks=centroid(vec3(leaf.select(1,0),grain,fruit.select(light,0)))
  const pattern=detail.r.mul(marks.x).mul(.65).add(detail.a.sub(.5).mul(marks.y).mul(1.57))
    .add(detail.g.sub(.5).mul(.31)).add(1)
  const rim=float(1).sub(abs(dot(m.normalNode,positionViewDirection)).saturate())
  const wax=rim.mul(rim).mul(marks.z).mul(centroid(ripen)).mul(vec3(.029,.034,.060))
  m.colorNode=centroid(color.mul(float(1).sub(u.wet.mul(.22)))).mul(pattern).add(wax)
  const wet=fruit.select(u.wet.mul(.28).add(.64),u.wet)
  m.surface(leaf.select(sky.mul(.72),0),leaf.select(sky.mul(.82).add(.27),.86),
    leaf.select(far.mul(.30),fruit.select(.03,.25)),wet,{u,species:'vineyard',vein:detail.r})
  m.fieldNode=maps(u,gust.mul(wind),vigor,push,u.wet,stress,age)
  return m
}

export function createVineyard(options={}){
  const {
    seed=713,extent=18,distance=22,quality=1,
    heightAt,densityAt,heightScaleAt,windExposureAt,windDirection=[.93,.36],
    variation=1,heightVariation=.16*variation,jitter=.6,receiveShadow=true,castShadow=false,growth=1
  }=options
  const surface=surfaceReader(options.surfaceAt)
  const layout=vineyardLayout(options)
  const {training,rowSpacing:row,spacing:pitch,vinesPerBay:span,span:bay,postHeight}=layout
  const lyre=training==='lyre',double=training==='y'
  const height=positive(options.height??vineyardProfile.height,'height')
  finite(seed,'seed')
  positive(extent,'extent')
  positive(distance,'distance')
  unit(jitter,'jitter')
  unit(heightVariation,'heightVariation')
  unit(growth,'growth')
  for(const [key,fn] of Object.entries({heightAt,densityAt,heightScaleAt,windExposureAt})){
    if(fn!=null&&typeof fn!=='function')throw new TypeError(key+' must be a function')
  }
  const group=new T.Group()
  group.name='Vineyard'
  identifyPlant(group,'vineyard')
  const state=fieldState(group,windDirection,height,{...options,maturity:options.maturity??vineyardProfile.maturity})
  const {u}=state
  u.growth.value=growth
  const map=vineTexture(),material=vineMaterial(u,map,training),wood=trellisMaterial(u,map,lyre)
  const half=Math.floor(extent/pitch+(double?1e-8:.27)),nRows=Math.floor(extent/row+.5)
  const nBays=Math.ceil(half/span),reach=Math.ceil(distance/bay)+1
  const across=Math.ceil(distance/row)+1
  const near=quality===2?3.45:quality?1.52:1.10,mid=quality===2?7.3:quality?5.08:3.85
  const batches=[]
  const frustum=new T.Frustum(),clip=new T.Matrix4(),previous=new T.Matrix4(),box=new T.Box3()
  const active=new Map(),placed=new Set()
  let ax,az,disposed=false,valid=false

  // One interleaved instance stream per silhouette and detail level.
  // The maximum comes from the streaming window, independent of plot size.
  const windowSize=Math.min(2*nRows,across*2+1)*Math.min(2*nBays,reach*2+1)
  function batch(name,geometry,mat,capacity){
    const data=new T.InstancedInterleavedBuffer(new Float32Array(12*capacity),12)
    data.setUsage(T.DynamicDrawUsage)
    for(const [i,key] of ['root','rail','site'].entries()){
      geometry.setAttribute(key,new T.InterleavedBufferAttribute(data,4,i*4))
    }
    geometry.boundingBox=new T.Box3()
    geometry.boundingSphere=new T.Sphere()
    geometry.setDrawRange(0,geometry.index.count)
    const mesh=new T.Mesh(geometry,mat)
    mesh.name=name
    if(mat===material)identifyPlant(mesh,'vineyard')
    mesh.raycast=()=>{}
    mesh.receiveShadow=receiveShadow
    mesh.castShadow=castShadow
    mesh.visible=false
    group.add(mesh)
    const b={mesh,data,count:0,range:{start:0,count:0},include(values){
      data.array.set(values,12*this.count++)
      geometry.boundingBox.union(box)
    }}
    batches.push(b)
    return b
  }
  const posts=batch('Trellis posts',supportTemplate(false,training),wood,2*windowSize)
  const wires=batch('Training wires',supportTemplate(true,training),wood,windowSize)
  const vines=Array.from({length:3},(_,v)=>[0,1,2].map(level=>
    batch('Grapevine '+v+' · '+level,vineTemplate(v,level,training),material,windowSize*span)
  ))

  function terrain(x,z){return surface?surface(x,z).height:heightAt?finite(heightAt(x,z),'heightAt result'):0}
  // Evaluate the available run independently to either side. Each arm
  // stays inside its half-cell, with extra space beside a timber post.
  function armWidth(room,besidePost,rng){
    const limit=room-(besidePost?Y.postClearance:Y.clearance)
    return Math.min(1.19,limit/Y.reach)*(.961+.039*rng())
  }
  function plant(i,k){
    const x=(i+.5)*row,a=Math.max(k*span,-half),b=Math.min((k+1)*span,half)
    const z0=Math.max(-extent,a*pitch),z1=Math.min(extent,b*pitch)
    const postX=lyre?x:x+inset
    const y0=terrain(postX,z0),y1=terrain(postX,z1)
    const slope=(y1-y0)/(z1-z0)
    const plants=[]
    for(let j=a;j<b;j++){
      const rng=random(cellSeed(seed,i,j))
      const end=Math.min((j+1)*pitch,z1)
      // Leave room for the oldest spur, the trunk's shallow curve and
      // the full depth of the forked support on both sides of each bay.
      const heel=double?(end-j*pitch)*.5:Math.min(.34*pitch,Math.max(j===a?.244:.15,pitch*.145))
      const z=j*pitch+heel+(rng()-.5)*Math.min(.069,pitch*.10)*jitter
      const chance=(cellSeed(seed^0x1ce8b35a,i,j)>>>0)/4294967296
      if(densityAt&&chance>=finite(densityAt(x,z),'densityAt result'))continue
      const scale=heightScaleAt?finite(heightScaleAt(x,z),'heightScaleAt result'):1
      if(scale<0)throw new RangeError('heightScaleAt must be nonnegative')
      if(scale===0)continue
      const exposure=windExposureAt?clamp(finite(windExposureAt(x,z),'windExposureAt result'),0,1):1
      const y=terrain(x,z)
      const phase=rng(),vigor=.5+.24*Math.sin(z*1.52+x*.74)+.16*Math.sin(x*1.15-z*.78)+.2*(phase-.5)
      const size=scale*Math.max(.26,1+heightVariation*(vigor+phase-1))
      const width=double?armWidth(end-z,j===b-1,rng):
        Math.min(1.34,Math.max(.10,end-z-.067)/run)*(.954+.046*rng())
      const back=double?armWidth(z-j*pitch,j===a,rng):1
      const railY=y0+slope*(z-z0)
      plants.push({variant:Math.floor(3*rng()),values:new Float32Array([
        x,y,z,size,railY-y,slope,rng()<.5?1:-1,back,exposure,vigor,phase,width
      ])})
    }
    function postAt(j,y,z){
      const tone=.78+.38*random(cellSeed(seed^0x2a591c6,i,j))()
      return {id:i+':'+j,values:new Float32Array([postX,y,z,1,0,tone,0,0,0,0,0,0])}
    }
    return {i,k,x,z0,z1,y0,y1,plants,ends:[postAt(a,y0,z0),postAt(b,y1,z1)],
      wire:new Float32Array([x,y0,z0,z1-z0,y1-y0,1,0,0,0,0,0,0])}
  }
  function move(x,z){
    ax=x;az=z
    for(const [id,slot] of active){
      if(Math.abs(slot.i-x)>across||Math.abs(slot.k-z)>reach)active.delete(id)
    }
    for(let i=Math.max(-nRows,x-across);i<=Math.min(nRows-1,x+across);i++){
      for(let k=Math.max(-nBays,z-reach);k<=Math.min(nBays-1,z+reach);k++){
        const id=i+':'+k
        if(!active.has(id))active.set(id,plant(i,k))
      }
    }
  }
  function update(camera,time,wind=.65,contact=null,debug=false){
    if(disposed)return
    const eye=state.update(camera,time,wind,contact,debug)
    clip.multiplyMatrices(camera.projectionMatrix,camera.matrixWorldInverse).multiply(group.matrixWorld)
    if(valid&&clip.equals(previous))return
    const x=Math.floor(eye.x/row),z=Math.floor(eye.z/bay)
    if(ax!==x||az!==z)move(x,z)
    frustum.setFromProjectionMatrix(clip,camera.coordinateSystem,camera.reversedDepth)
    for(const b of batches){
      b.count=0
      b.mesh.geometry.boundingBox.makeEmpty()
    }
    placed.clear()
    const size=u.height.value/vineyardProfile.height
    for(const slot of active.values()){
      const {x,z0,z1,y0,y1,plants}=slot
      if(!plants.length)continue
      const dx=x-eye.x,dz=clamp(eye.z,z0,z1)-eye.z
      if(dx*dx+dz*dz>distance*distance)continue
      const spread=lyre?shoulder+.064+tilt*(post-cordon)*size:.10
      box.min.set(x-spread,Math.min(y0,y1)-(double?Y.buried:.10)*size,z0-.06)
      box.max.set(x+spread,Math.max(y0,y1)+(postHeight+.02)*size,z1+.06)
      if(frustum.intersectsBox(box)){
        wires.include(slot.wire)
        for(const support of slot.ends){
          if(placed.has(support.id))continue
          placed.add(support.id)
          posts.include(support.values)
        }
      }
      for(const {values,variant} of plants){
        const [,y,z,scale,grade,slope]=values
        const d2=dx*dx+(z-eye.z)**2
        if(d2>distance*distance)continue
        const base=y+grade+cordon*size,margin=Math.abs(slope)*1.48
        const radius=.59+.38*scale*scale
        const width=radius+(lyre?shoulder+tilt*1.17*scale*size:0)
        const left=double?-Y.reach*values[7]:0,right=(double?Y.reach:run)*values[11]
        box.min.set(x-width,Math.min(y-.07*size,base-.46-margin),z+left-radius)
        box.max.set(x+width,Math.max(y,base+(double?1.41:1.17)*size*scale+margin+.38),z+right+radius)
        if(!frustum.intersectsBox(box))continue
        const cross=lyre?Math.max(0,Math.abs(dx)-shoulder):dx
        const d=cross*cross+(z+(left+right)*.5-eye.z)**2+(eye.y-base-.22*scale*size)**2
        vines[variant][d<near*near?2:d<mid*mid?1:0].include(values)
      }
    }
    for(const {mesh,data,range,count} of batches){
      const g=mesh.geometry
      g.instanceCount=count
      mesh.visible=count>0
      if(!count)continue
      g.boundingBox.getBoundingSphere(g.boundingSphere)
      uploadPrefix(data,range,12*count)
    }
    previous.copy(clip)
    valid=true
  }
  function setHeight(meters){
    positive(meters,'height')
    if(u.height.value===meters)return
    u.height.value=meters
    valid=false
  }
  let lastRange=-1,standing=growth
  function setConditions(change){
    state.setConditions(change)
    setGrowth(standing)
  }
  function setGrowth(stage){
    standing=unit(stage,'growth')
    u.growth.value=u.winter.value?0:standing
    const range=u.growth.value===0?0:stage<=.43?1:2
    if(lastRange===range)return
    lastRange=range
    for(const family of vines)for(const {mesh:{geometry}} of family){
      geometry.setDrawRange(0,geometry.userData.ranges[range])
    }
  }
  setGrowth(growth)
  function groundColorNode(xz){
    const track=cos(xz.x.mul(tau/row)).mul(.5).add(.5)
    const cover=smoothstep(.03,.44,track)
    const soil=mix(pigment(0x51371e),pigment(0x897247),cover)
    const moisture=sin(xz.x.mul(.91).add(xz.y.mul(1.37))).mul(.088).add(.90).sub(u.wet.mul(.32))
    // A little contact darkening directly under a stock. This shares
    // the receiving ground's vertex shader and follows the planting pitch.
    const heel=double?.5:Math.min(.34,Math.max(.15/pitch,.145))
    const foot=cos(xz.y.mul(tau/pitch).sub(tau*heel)).mul(.5).add(.5)
    const shade=smoothstep(.35,.99,foot).mul(float(1).sub(cover)).mul(.31)
    return centroid(soil.mul(moisture).mul(float(1).sub(shade)))
  }
  function dispose(){
    if(disposed)return
    disposed=true
    group.removeFromParent()
    for(const {mesh} of batches){
      mesh.removeFromParent()
      mesh.geometry.dispose()
    }
    map.dispose()
    material.dispose()
    wood.dispose()
    active.clear()
    placed.clear()
  }
  return {group,layout,update,setHeight,setGrowth,setConditions,dispose,groundColorNode}
}
