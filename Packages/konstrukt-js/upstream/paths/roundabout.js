import { Assembly, tau, vec, xyz } from '../crossings/geometry.js'
import { bands, course, readProfile, roadEnd } from './road.js'
import { face } from './strip.js'

const direction=a=>vec(Math.cos(a),0,Math.sin(a))
const mix=(a,b,t)=>a+(b-a)*t
const asphalt=0x514f4b

// A return circle is tangent to the circular lane and the straight arm.
// Its land-side radius stays positive even at the outside of the shoulder.
function layout(points,o) {
  function number(key,fallback,min,max) {
    const n=o[key]===undefined?fallback:o[key]
    if(!Number.isFinite(n)||n<min||n>max)throw new RangeError('Choose '+key+' between '+min+' and '+max+'.')
    return n
  }
  const {arms=4,island='gravel',markings='zebra'}=o
  if(![3,4].includes(arms))throw new RangeError('Choose three or four arms.')
  if(!['open','gravel','paved'].includes(island))throw new RangeError('Choose an open, gravel or paved island.')
  if(!['zebra','none'].includes(markings))throw new RangeError('Choose zebra or none for markings.')
  const [a,b]=points, length=Math.hypot(b.x-a.x,b.z-a.z)
  if(points.length!==2||length<8-1e-7||length>20+1e-7)
    throw new RangeError('Use two points, the centre and the first arm end 8 to 20 metres away.')
  const road=readProfile({...o,width:number('width',3.4,1.8,5.2),profile:'street'})
  if(road.sidewalk!=='none')throw new RangeError('Stop sidewalk paving at the roundabout sockets.')
  const w=road.width/2, skirt=road.overallWidth/2-w
  const islandRadius=number('islandRadius',1.65,.85,3)
  const laneWidth=number('laneWidth',3.35,2.4,5)
  const R=islandRadius+laneWidth, r=number('cornerRadius',1.65,.65,3.2)
  const sector=tau/arms, phi=Math.asin((w+r)/(R+r)), start=Math.sqrt((R+r)**2-(w+r)**2)
  if(skirt>r-.08||2*phi>sector-.04)
    throw new RangeError('The kerb returns overlap. Enlarge the circle or narrow the approach.')
  if(length-start<(markings==='zebra'?1.68:.65))
    throw new RangeError('Lengthen the arms to leave room for their approach and markings.')
  const origin=vec(a.x,0,a.z), bearing=Math.atan2(b.z-a.z,b.x-a.x)
  const polar=(angle,d)=>origin.clone().addScaledVector(direction(angle),d)
  const armsAt=Array.from({length:arms},(_,i)=>{
    const angle=bearing+i*sector, axis=direction(angle), across=direction(angle+Math.PI/2)
    const at=(s,t)=>origin.clone().addScaledVector(axis,s).addScaledVector(across,t)
    const n=Math.ceil((length-start)/road.blockLength)
    const straight=sign=>Array.from({length:n+1},(_,k)=>({
      center:at(mix(start,length,k/n),sign*w),across:across.clone().multiplyScalar(sign)
    }))
    const count=Math.ceil((Math.PI/2-phi)/.14)
    const turn=sign=>Array.from({length:count+1},(_,j)=>{
      const normal=direction(angle+sign*mix(Math.PI/2,phi,j/count))
      return {center:at(start,sign*(w+r)).addScaledVector(normal,-r),across:normal}
    })
    return {angle,axis,across,at,left:turn(-1),right:turn(1),straight}
  })
  // One ordered outline owns the cuts on both sides of the gutter. Each
  // arm mouth replaces a sector, so the central lane has no hidden disc.
  const sides=[], outline=[]
  for(const [i,arm] of armsAt.entries()){
    const next=armsAt[(i+1)%arms]
    const n=Math.ceil((sector-2*phi)/.12)
    const arc=Array.from({length:n-1},(_,j)=>{
      const a=arm.angle+phi+(sector-2*phi)*(j+1)/n
      return {center:polar(a,R),across:direction(a)}
    })
    const bend=[...arm.right,...arc,...next.left.slice().reverse()]
    sides.push([...arm.straight(1).reverse().slice(0,-1),...bend,...next.straight(-1).slice(1)])
    const half=Math.ceil(w/(start*.115))
    for(let k=-half;k<half;k++)outline.push(arm.at(start,w*k/half))
    outline.push(...bend.slice(0,-1).map(s=>s.center))
  }
  const ring=outline.map(p=>p.clone().sub(origin).normalize())
  return {arms,island,markings,origin,length,road,armsAt,outline,ring,sides,skirt,start,w,R,r,islandRadius,laneWidth}
}

function survey(f,o,ground) {
  const {origin,road,w,outline,sides,start,armsAt,length,skirt,islandRadius,island}=f
  let high=-Infinity,low=Infinity
  function section(a,b) {
    const n=Math.ceil(a.distanceTo(b)/.175)
    for(let i=0;i<=n;i++){
      const y=ground(mix(a.x,b.x,i/n),mix(a.z,b.z,i/n))
      high=Math.max(high,y)
      low=Math.min(low,y)
    }
  }
  // Survey the actual footprint, including the flared corners. A hill on
  // the unused corner of a bounding rectangle must not lift the junction.
  for(const [i,p] of outline.entries()){
    const q=outline[(i+1)%outline.length]
    const n=Math.ceil(p.distanceTo(q)/.17)
    for(let j=0;j<n;j++){
      const edge=p.clone().lerp(q,j/n)
      const a=island==='open'?edge.clone().sub(origin).setLength(islandRadius-.17).add(origin):origin
      section(a,edge)
    }
  }
  for(const {at} of armsAt){
    const n=Math.ceil((length-start)/.17)
    for(let j=0;j<=n;j++){
      const d=mix(start,length,j/n)
      section(at(d,-w),at(d,w))
    }
  }
  for(const side of sides)for(let k=1;k<side.length;k++){
    const a=side[k-1],b=side[k],n=Math.ceil(a.center.distanceTo(b.center)/.15)
    for(let j=0;j<=n;j++){
      const p=a.center.clone().lerp(b.center,j/n)
      section(p,p.clone().addScaledVector(a.across.clone().lerp(b.across,j/n),skirt))
    }
  }
  const minimum=high+Math.max(.09*road.gutterWidth,.04*road.shoulderWidth)+.028
  const level=o.levelY===undefined?minimum:o.levelY
  const base=Math.min(low-.045,level-.22)
  if(!Number.isFinite(level)||level<minimum-1e-7||level+Math.max(road.kerbHeight,w*road.crossfall)>1e5)
    throw new RangeError('The circle level conflicts with the terrain or local elevation limits.')
  if(base< -1e5||level-base>30)throw new RangeError('Move the circle onto a shallower site.')
  return {level,base}
}

const row=(s,center,across,base)=>({s,center,across,base,cut:true})
function border(model,side,f){
  const {w,level,base,road}=f
  const rows=[]
  let s=0
  for(const {center,across} of side.slice().reverse()){
    if(rows.length)s+=center.distanceTo(rows.at(-1).center)
    rows.push(row(s,center,across,base))
  }
  for(const band of bands(road).filter(b=>b.side===1)){
    const section=band.section.map(([x,h])=>[x-w,h+w*road.crossfall])
    const step=band.role==='shoulder'?rows.length-1:1
    for(let i=0;i<rows.length-1;i+=step)
      course(model,{...band,section},rows.slice(i,i+step+1),model.plan.parts.length,(r,x,h)=>level+h)
  }
}

function armLane(model,arm,f){
  const {w,level,base,road,start,length,markings}=f
  const {at,axis,across}=arm
  const crown=level+w*road.crossfall, blend=start+.48
  const frame=(s,y)=>row(s,at(s,0).setY(y),across,base)
  const lane=bands(road)[0]
  course(model,lane,[frame(start,level),frame(blend,crown)],0,(r,x,h)=>r.s===start?level:crown+h)
  const pave=(a,b)=>course(model,lane,[frame(a,crown),frame(b,crown)],0)
  if(markings==='zebra'){
    const from=blend+.12, to=from+Math.min(1.1,length-from-.14)
    pave(blend,from)
    const stripes=Math.max(2,Math.round(w/.58))
    for(const sign of [-1,1])for(let i=0;i<stripes;i++){
      // Replace the asphalt in each painted bar. The crown and both
      // ends stay on the same road section without a coplanar decal.
      const band=w/stripes
      for(const [a,b,paint] of [[0,.26,false],[.26,.74,true],[.74,1,false]]){
        const section=[a,b].map(t=>sign*(i+t)*band).sort((a,b)=>a-b).map(d=>[d,-Math.abs(d)*road.crossfall])
        course(model,{section,role:paint?'crosswalk':'carriageway',color:paint?0xe2dfcb:asphalt},
          [frame(from,crown),frame(to,crown)],0)
      }
    }
    pave(to,length)
  }else pave(blend,length)
  const index=model.plan.connectors.length
  model.plan.connectors.push(roadEnd(road,'arm-'+index,at(length,0).setY(crown),axis))
  model.plan.roundabout.approaches.push([at((f.islandRadius+f.R)/2,0).setY(level),at(start,0).setY(level),
    at(blend,0).setY(crown),at(length,0).setY(crown)].map(xyz))
}

function islandCore(model,f,radius,h){
  const {ring,origin,base}=f
  const center=origin.clone().setY(h),foot=center.clone().setY(base)
  const rim=ring.map(d=>center.clone().addScaledVector(d,radius))
  const part=model.add('island','stone',f.island==='gravel'?0xa78660:0xcfb897,
    {center:xyz(center),radius},batch=>{
    const cap=(p,up)=>batch.vertex(p,vec(0,up,0),p.x-center.x,p.z-center.z,up===1?1:.6)
    for(const [i,p] of rim.entries()){
      const q=rim[(i+1)%rim.length],a=p.clone().setY(base),b=q.clone().setY(base)
      batch.indices.push(cap(center,1),cap(q,1),cap(p,1),cap(foot,-1),cap(a,-1),cap(b,-1))
      face(batch,p,q,b,a,p.distanceTo(q),h-base,.72)
    }
  })
  for(const [i,p] of rim.entries())model.plan.surfaces.push({id:part.id,role:'island',
    points:[center,p,rim[(i+1)%rim.length]].map(xyz),below:h-base})
}

function circle(model,f){
  const {origin,ring,island,islandRadius:I,laneWidth,level,base,road,outline}=f
  const path=[],rim=[],roadway=[]
  const center=origin.clone().setY(level)
  const mid=I+laneWidth/2
  for(let j=0;j<=ring.length;j++){
    const i=(ring.length-j)%ring.length, dir=ring[i], s=tau*j*mid/ring.length
    const width=outline[i].distanceTo(origin)-I
    path.push(xyz(center.clone().addScaledVector(dir,mid)))
    roadway.push(row(s,center.clone().addScaledVector(dir,I),dir.clone().multiplyScalar(width/laneWidth),base))
    rim.push(row(s,center,dir,base))
  }
  model.plan.roundabout.ring=path
  const inner=I-.16, h=road.kerbHeight
  const lip={role:'island-kerb',color:0xcaba9f,section:[[inner,h-.014],[inner+.013,h],[I-.018,h],[I,h-.018]]}
  const lane={role:'carriageway',color:asphalt,section:[[0,0],[laneWidth,0]]}
  const n=ring.length/f.arms
  for(let k=0;k<ring.length;k+=n)course(model,lane,roadway.slice(k,k+n+1),k)
  for(let j=0;j<ring.length;j+=3)course(model,lip,rim.slice(j,j+4),j)
  if(island==='open')return
  const y=level+h-.024
  if(island==='gravel')return islandCore(model,f,inner,y)
  const courses=Math.max(2,Math.round(inner/.23)), step=inner/courses
  for(let i=1;i<courses;i++){
    const a=i*step, b=a+step
    const count=Math.max(6,Math.round(tau*(a+b)/.64))
    const strip={role:'island',color:0xba8f6e,section:[[a,h-.024],[b,h-.024]]}
    for(let j=0;j<count;j++){
      const lo=Math.round(j*ring.length/count),hi=Math.round((j+1)*ring.length/count)
      if(hi>lo)course(model,strip,rim.slice(lo,hi+1),model.plan.parts.length)
    }
  }
  islandCore(model,f,step,y)
}

export function buildRoundabout(kind,points,options={},heightAt=()=>0,site){
  const f=layout(points,options)
  Object.assign(f,survey(f,options,heightAt))
  const {origin,level,arms,island,islandRadius,markings,R,road,length,r}=f
  const plan={kind,anchors:points,length,closed:false,width:road.width,detail:options.detail??'full',
    seed:options.seed??7,parts:[],connectors:[],surfaces:[],
    roundabout:{arms,island,islandRadius,markings,outerRadius:R,overallWidth:road.overallWidth,
      cornerRadius:r,center:xyz(origin.clone().setY(level)),approaches:[],ring:[]}}
  const model=new Assembly(plan)
  circle(model,f)
  for(const arm of f.armsAt)armLane(model,arm,f)
  for(const side of f.sides)border(model,side,f)
  for(const mesh of site?.meshes??[])for(const {points} of plan.surfaces){
    if(mesh.lift(points,{above:road.headroom})>0)
      throw new RangeError('Rock intersects the roundabout or its headroom. Move the circle or raise the pad.')
  }
  return model.compile()
}
