import {Vector3} from 'three'
import {clamp01 as clamp,ease,stream,tau} from './branching.js'

const mix=(x,y,t)=>x+(y-x)*t
const wrap=(i,n)=>(i%n+n)%n
const radial=(a,r,y)=>new Vector3(Math.cos(a)*r,y,Math.sin(a)*r)

// Use stem radii throughout the plan. Extra lateral roots occupy the
// wider hollows without changing the flutes above the collar.
export function planCollar(f,seed,shoulder){
  const {R,turn}=f.stem,n=shoulder.length
  const at=a=>shoulder[wrap(Math.round(a*n/tau),n)]
  const distance=a=>{
    const p=at(a)
    return Math.hypot(p.x,p.z)/R
  }
  const pocket=a=>radial(a,(distance(a)+1.08)*R,0).toArray()
  const random=stream(seed+9271)
  const birch=f.profile==='birch',beech=f.profile==='beech'
  const roots=f.buttresses.map(rib=>{
    let angle=rib.a
    for(let i=-8;i<=8;i++){
      const a=rib.a+i*tau/n
      if(distance(a)>distance(angle))angle=a
    }
    return {angle,rib}
  })
  // An explicit terrain profile can grade eight upper flutes. Let the
  // weakest end in the central wall, retaining all eight grade inputs.
  if(roots.length>7){
    const small=roots.reduce((a,b)=>a.rib.shoulder<b.rib.shoulder?a:b)
    small.rib.pocket=pocket(small.rib.a+small.rib.gap*.5)
    roots.splice(roots.indexOf(small),1)
  }
  const gap=i=>(roots[i+1]?.angle??roots[0].angle+tau)-roots[i].angle
  const count=Math.max(4,Math.min(7,roots.length+Math.floor(random()*2.65)))
  while(roots.length<count){
    let widest=0
    for(let i=1;i<roots.length;i++)if(gap(i)>gap(widest))widest=i
    if(roots.length>=4&&gap(widest)<1.41)break
    const a=roots[widest].angle+gap(widest)*random.range(.46,.54)
    roots.splice(widest+1,0,{angle:a})
  }
  // Keep the longer roots on separate load-bearing flutes.
  const supports=roots.filter(r=>r.rib)
  const first=Math.floor(random()*supports.length)
  const second=roots.length>=6&&random()<.32?supports[(first+2)%supports.length]:null
  f.stem.roots=roots.map((root,i)=>{
    const {angle,rib}=root
    const side=gap(wrap(i-1,roots.length)),space=gap(i),cut=angle+.5*space
    if(rib)rib.pocket=pocket(cut)
    const p=at(angle),a=Math.atan2(p.z,p.x)
    const bank=d=>distance(angle+d)*Math.cos(d)
    const start=rib?distance(angle):Math.max(1.69,Math.max(bank(-.5*side),bank(.5*space))+.15)
    const breadth=(beech?1.02:birch ? .755:.91)*(rib ? .85+.16*rib.shoulder:.69)
    const w=.69*start*Math.tan(.5*Math.min(side,space,1.53))
    const width=Math.min(breadth*random.range(.83,1.11),w)
    const depth=width*random.range(.49,.6)
    const run=(beech?1.13:birch ? .74:1.04)*(rib?random.range(.6,1.39):random.range(.63,.91))
    const bend=random.range(-.3,.3)*Math.min(1,1.09*Math.min(side,space))
    const crest=rib?random.range(.26,birch ? .313:.391):random.range(.248,.291)
    const reach=run+(root===supports[first]||root===second?random.range(.1,.24):0)
    const lip=start+reach*(birch&&rib ? .106:.23)
    const grade=rib?rib.offset/rib.length:(p.y-.475*R)/(distance(angle)*R*(1-ease(.475/2)))
    return {angle,a,start,cut,width,depth,lip,crest,bend,grade,upperRun:.18*reach}
  })
  f.stem.mound=Array.from({length:72},(_,i)=>{
    const a=-tau*i/72,p=at(a),r=distance(a)
    const lift=.183+.016*Math.sin(5*a+turn)+.013*Math.sin(11*a-2*turn)+.006*Math.sin(26*a-turn)
    return {at:radial(a,(.97*r+.1)*R,p.y-.475*R).toArray(),rise:R*lift,
      run:R*(3.52+.22*Math.cos(3*a+turn)+.15*r)}
  })
}

// Join successive sections in cross-sectional angle. The back of each
// root needs fewer samples than the arc passing through the soil.
function stitch(from,to,faces){
  const n=from.length,m=to.length
  let i=0,j=0
  while(i<n||j<m){
    const a=from[i%n],b=to[j%m]
    const x=i<n-1?from[i+1].q:Math.PI
    const y=j<m-1?to[j+1].q:Math.PI
    if(i<n&&(j===m||a.q+x<=b.q+y))faces.push(a.id,from[++i%n].id,b.id)
    else faces.push(a.id,to[++j%m].id,b.id)
  }
}

function blend(loop,q,period){
  let j=0
  while(j+1<loop.length&&loop[j+1].q<q)j++
  const a=loop[j],b=loop[(j+1)%loop.length]
  const t=(q-a.q)/((j+1<loop.length?b.q:Math.PI)-a.q)
  const du=b.u-a.u
  return {p:a.p.clone().lerp(b.p,t),u:a.u+(du-period*Math.round(du/period))*t,
    v:mix(a.v,b.v,t),shade:mix(a.shade,b.shade,t)}
}

function rootPath({lip,crest,upperRun,width,grade},R,mid){
  // Give the longest roots more reach above grade, then turn down
  // together so a shallow soil dip cannot expose another tip.
  const stations=mid?[]:[{t:.25},{t:.5},{t:.75}]
  const heights=mid?[crest,.1,-.28]:[crest,.235,.161,.1,-.016,-.152]
  for(const h of heights){
    const x=lip+1.82*(crest-h)+upperRun*(crest-Math.max(.1,h))
    stations.push({x,h})
  }
  const last=stations.at(-1)
  // The outside of the bend can still be visible on a steep hill.
  if(!mid)stations.push({x:last.x+.51,h:-.59,tilt:.32},{x:last.x+.94,h:-1.39,tilt:.71})
  const end=last.x+1.28
  // Allow for lateral drift beyond the downhill 20° burial envelope.
  const bottomY=-.39/R-.41*(end+width)-Math.abs(grade)*end
  stations.push({x:end,h:bottomY,down:true,tilt:1})
  return stations
}

// Grow from shared openings in the lower stem. The crest and belly are
// opposite points of the same ellipse, including beyond the soil cut.
export function rootCollar(f,level,ring,row,reserve,add,faces,barkOrigin){
  const {roots,R}=f.stem,n=roots.length,m=ring.length
  const mid=level===1
  const sample=i=>ring[wrap(-i,m)],vertex=i=>row[wrap(-i,m)]
  const cuts=roots.map(r=>Math.round(r.cut*m/tau))
  const centre=add({p:new Vector3(0,-.39-1.6*R,0),u:0,v:-.42,shade:0})
  const base=(a,r)=>radial(a,r*R,-.4-.43*r*R)
  const verts=mid?null:[]
  if(verts)for(const [j,key] of row.entries())verts[key]=ring[j]
  const make=(q,v)=>{
    const id=add(v)
    if(verts)verts[id]=v
    return {...v,q,id}
  }
  // A shared wall keeps the hollow between neighbours closed on slopes.
  const heights=mid?[-.018]:[.29,.105,-.024,-.31]
  const sides=cuts.map((k,i)=>{
    const {p,u,v}=sample(k),a=Math.atan2(p.z,p.x),r=Math.hypot(p.x,p.z)/R
    const before=roots[i],after=roots[(i+1)%n]
    const shoulder=Math.min(before.start,after.start)
    const swell=Math.min(mid ? .71:.48,Math.max(.36,shoulder+.18-r))
    return heights.map((h,j)=>make(1.05+1.05*(j+1)/(heights.length+1),{
      p:radial(a,(r+swell*ease((.15-h)/.185))*R,R*h+(p.y-.475*R)),
      u,v:v+R*(h-.475),shade:.21,flow:new Vector3(0,1,0),soft:.54
    })).concat(make(2.1,{p:base(a,1.12),u:a*R,v:-.83,shade:0}))
  })
  const remaining=reserve-n*(sides[0].length+2)
  for(const [i,root] of roots.entries()){
    const prev=wrap(i-1,n)
    const {a,angle,width,depth,start,lip,crest,bend}=root
    const l=cuts[prev]-(i?0:m),r=cuts[i]
    const k=Math.max(l+1,Math.min(r-1,Math.round(angle*m/tau)))
    const bottom=make(-Math.PI,{p:base(a,1.18),u:a*R,v:-.82,shade:0})
    const left=sides[prev],right=sides[i]
    faces.push(left.at(-1).id,bottom.id,centre,bottom.id,right.at(-1).id,centre)
    let loop=[bottom,...left.slice().reverse().map(v=>({...v,q:-v.q}))]
    for(let j=l;j<=r;j++){
      const q=r-l===1?(j===l?-1.05:1.05):1.05*(j-k)/(j<k?k-l:r-k)
      loop.push({...sample(j),q,id:vertex(j)})
    }
    loop.push(...right)
    const origin=loop
    const stations=rootPath(root,R,mid),seat=sample(k)
    const allot=Math.floor(remaining*(i+1)/n)-Math.floor(remaining*i/n)
    // Two hidden sections share one slot in the finer mesh.
    const slots=stations.length-(mid?0:1)
    const close=mid?4:Math.max(8,Math.floor(allot/(2*slots)))
    const perRing=(allot-close)/(slots-1)
    let used=0,share=0
    let x=start,h=.475,v=seat.v,direction=-1
    const D=new Vector3(Math.cos(a),0,Math.sin(a)),T=new Vector3(-D.z,0,D.x)
    for(const station of stations){
      const t=station.t??1
      share+=station.tilt ? .5:1
      const count=station.down?close:Math.round(perRing*share)-used
      used+=count
      const next=[]
      const X=station.x??lip,H=station.h??crest
      const distance=X-start,falloff=.8*Math.exp(-1.6*distance)
      const curve=bend*distance*(1.12-falloff)
      const yaw=bend*(1.12-falloff*(1-1.6*distance))
      // Turn the sections gradually with the axis so the inside of a
      // bend stays round without folding the wider shoulder over itself.
      const turn=.21*ease((distance-.18)/.83)*yaw
      const cos=1/Math.hypot(1,turn)
      const A=width*(1+.021*Math.sin(3*distance+angle))
      const B=depth*(1+.04*Math.cos(4*distance-angle))
      const lift=station.down?0:root.grade*X*R
      const roll=.041*Math.sin(angle*5.7+distance*3)
      // The belly of a long root stays in the ground on the downhill
      // side too. Spread its lower arc below the worst local grade.
      const tilt=station.tilt??0
      const thick=B*Math.sqrt(1-tilt*tilt)
      const keel=Math.max(0,H-2*thick+.2/R+.385*Math.hypot(X,curve)+lift/R)
      // A wide, bowed section carries more grain than its centreline.
      const travel=Math.hypot(X-x,H-h,yaw*(X-x))*R*(tilt ? .9:mid?1.01:1.05+.19*width)
      // Fold the bark chart at a section. A turn inside a polygon
      // can make both sides interpolate to a single row of texels.
      if(tilt&&v-travel< -barkOrigin)direction=1
      const along=v+direction*travel
      const half=Math.floor(count/2)
      for(let d=-half;d<count-half;d++){
        const w=Math.abs(d),span=d<0?half:count-half
        const top=Math.min(span-1,Math.round(span*.68)),edge=span===2?1.05:mid?1.35:1.42
        const q=Math.sign(d)*(w<=top?w/top*edge:mix(edge,Math.PI,(w-top)/(span-top)))
        const s=Math.sin(q),c=Math.cos(q)
        const rib=s*s*(.024*Math.cos(4*q+2*a+distance)+.013*Math.sin(7*q-4*distance))
        const height=station.down?H:H-thick*(1-c-roll*s+rib)-keel*ease((Math.abs(q)-1.42)/1.72)
        const acrossAxis=A*s*(1+.022*s*Math.sin(6*a+2.7*distance))*cos
        const p=D.clone().multiplyScalar(X-tilt*B*(1-c)-turn*acrossAxis)
          .addScaledVector(T,curve+acrossAxis)
        p.y=height
        p.multiplyScalar(R);p.y+=lift
        // Integrate the elliptical arc to first order in the difference
        // of the radii. Only the buried side folds the chart back.
        const across=A*q+(B-A)*(.5*q-.25*Math.sin(2*q))
        let u=seat.u+R*across*(1-ease((Math.abs(q)-1.65)/1.49))
        let grainV=along,shade=.18*clamp(.65-c)
        const flow=!mid&&H>=.2?new Vector3(-D.x,.46,-D.z).addScaledVector(T,-bend):null
        if(t<1){
          const from=blend(origin,q,tau*R)
          flow.lerp(from.p.clone().sub(p).normalize(),.28).normalize()
          p.lerp(from.p,1-t)
          const wall=ease((Math.abs(q)-.34)/1.01)
          p.y+=R*(.035-.085*wall)*Math.sin(t*Math.PI)
          p.addScaledVector(D,-R*.075*wall*Math.sin(t*Math.PI))
          const delta=from.u-u
          u+=(1-t)*(delta-tau*R*Math.round(delta/(tau*R)))
          grainV=mix(from.v,grainV,t)
          shade=mix(from.shade,shade,t)
        }
        // Widen the shoulders radially. Pushing along the axis here
        // folds an inner cheek across the next root on tight bends.
        const swell=R*ease((.17-(p.y-lift)/R)/.235)*ease((height+.66)/.49)*t
        const flank=s*s*s*ease(H/.31)
        const extension=swell*(mid ? .05:.18*clamp(1.24-width)*s*s+1.1*(1-t))
        p.addScaledVector(T,(mid ? Math.min(.24,.32*width):.12)*flank*swell)
        const scale=1+extension/Math.hypot(p.x,p.z)
        p.x*=scale;p.z*=scale
        const soft=(t<1 ? .45:H===crest ? .2:0)*ease((p.y/R+.1)/.2)
        next.push(make(q,{p,u,v:grainV,shade,flow,soft}))
      }
      stitch(loop,next,faces)
      loop=next
      if(t===1){x=X;h=H;v=along}
    }
    const tip=loop[0].p.clone().lerp(loop[Math.floor(loop.length/2)].p,.5)
    tip.y-=.12*R
    const key=add({p:tip,u:seat.u,v,shade:0})
    for(let j=0;j<loop.length;j++)faces.push(loop[j].id,loop[(j+1)%loop.length].id,key)
  }
  if(verts)relaxShoulders(verts,faces,R)
}

// Leave the upper stem and the descending sections pinned.
function relaxShoulders(verts,faces,R){
  for(let pass=0;pass<3;pass++){
    for(let i=0;i<faces.length;i++){
      const v=verts[faces[i]]
      if(!v?.soft)continue
      const other=verts[faces[i%3===2?i-2:i+1]]
      if(!other)continue
      const w=1/(v.p.distanceTo(other.p)+.06*R)
      v.sum??=new Vector3()
      v.sum.addScaledVector(other.p,w)
      v.weight=(v.weight??0)+w
    }
    for(const v of verts)if(v?.weight){
      v.p.lerp(v.sum.multiplyScalar(1/v.weight),v.soft)
      v.weight=0;v.sum.setScalar(0)
    }
  }
}
