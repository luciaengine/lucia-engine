import {MathUtils} from 'three'
import {random,cellSeed} from './seed.js'
import {plantBuilder,helpers} from './plants.js'
import {getHedgePlan,hedgeProfiles,hedgeSwell,fringeDepth} from './hedge-plan.js'

const {paint,vec,turn}=helpers
const {lerp,clamp}=MathUtils
const sat=x=>clamp(x,0,1)
const up=vec(0,1,0)

// The evergreen core, its contact line and its leaf fringe belong to
// one indexed mesh. Compact tiers keep the same section at every joint.
export function hedgeShape(species,options,lod){
  const plan=options.plan??getHedgePlan({...options,species})
  const {width,height,shape,seed,variant,spans,stem=0}=plan
  if(plan.species!==species)throw new RangeError('Hedge plan and species must match')
  const which=options.span
  if(which!=null&&(!Number.isInteger(which)||!spans[which]))throw new RangeError('Unknown hedge span')
  const level=['stand','far','mid','near'].indexOf(lod)
  const b=plantBuilder(species),profile=hedgeProfiles[species]
  const yew=species==='yewHedge',broad=species==='hornbeamHedge',half=width*.5
  const depth=fringeDepth(plan)
  const base=paint(profile.green,yew?0x5b6740:broad?0x8a5528:0x938339,.18)
  const foot=paint(profile.shade,yew?0x384325:broad?0x5a4026:0x5b5531,.08)
  const leaves=Array.from({length:6},(_,i)=>{
    const mat=paint(profile.green,yew?0x877444:broad?0xb0713a:0xaf964c,.55,1)
    mat.a.lerp(paint(profile.tips,0,0).a,(i/5)**1.91*.72)
    mat.b.multiplyScalar(.71+.36*i/5)
    return mat
  })
  const phase=cellSeed(seed,variant,93)*1e-6
  const mottling=(x,y,z)=>.39*Math.sin(6*x-3*z+5*y+phase)+
    .29*Math.sin(15*z+10*y+7*x)+.21*Math.cos(21*x-13*y+8*z+phase)+.11*Math.sin(41*z+34*y-24*x)
  let count=0
  function tri(a,c,d){b.triangle(a,c,d,0);count+=3}
  function quad(a,c,d,e){tri(a,c,d);tri(a,d,e)}
  function vertex(q,n,mat,u,v,shade,joint,ground){
    return b.point(q,n,mat,v,u,shade,joint,0,ground)
  }
  const cap=(points,normal,ground,light,bases)=>{
    const middle=vec()
    for(const p of points)middle.add(p)
    middle.divideScalar(points.length)
    const hub=vertex(middle,normal,base,.5,.5,light,middle,ground)
    const side=normal.y?vec(1,0,0):vec(normal.z,0,-normal.x)
    const rim=points.map((q,i)=>{
      const delta=q.clone().sub(middle)
      return vertex(q,normal,base,.5+delta.dot(side),.5+delta.y+delta.z*Math.abs(normal.y),
        light*(.97+.16*mottling(q.x,q.y,q.z)),q,bases?.[i]??ground)
    })
    for(let i=0;i<rim.length;i++)tri(hub,rim[i],rim[(i+1)%rim.length])
  }
  // Opposite broad leaves on box and narrow sprays on yew. Each sprig
  // has an independent stream, so omitting the smaller ones is stable.
  function trim(value,maximum){
    const edge=depth*.23
    const excess=value-maximum+edge
    return excess<=0?value:maximum-edge*edge/(edge+excess)
  }
  function sprig(root,face,right,across,ground,budget,number,hash,clearance=depth*.62,ceiling=ground+height,floor=ground){
    if(level<2||level===2&&number%(broad?2:3)!==0||budget<.23)return
    const rng=random(cellSeed(hash,number,variant+37))
    const spin=rng()*turn
    const cols=yew?5:3
    const len=depth*(.97+.43*rng())*Math.min(1,budget)
    const scale=level===2?1.19:1
    const stalk=right.clone().multiplyScalar(Math.cos(spin)).addScaledVector(across,Math.sin(spin))
    for(let j=0;j<(level===2?2:cols);j++){
      const a=spin+(yew?(j%2?1:-1)*(.5+.289*j):j*2.39)+.38*(rng()-.5)
      const dir=right.clone().multiplyScalar(Math.cos(a)).addScaledVector(across,Math.sin(a))
      const side=vec().crossVectors(face,dir).normalize()
      const size=len*(.79+.41*rng())*scale
      const w=size*(yew?.143:broad?.31:.342)*(level===2?1.34:1)
      const lift=.28+.64*rng(),mat=leaves[Math.floor(rng()*6)]
      const start=root.clone().addScaledVector(stalk,yew?size*.084*j:0)
      const end=start.clone().addScaledVector(dir,size).addScaledVector(face,size*lift)
      const normal=face.clone().addScaledVector(dir,-lift*.79).addScaledVector(up,.17).normalize()
      const center=start.clone().lerp(end,.55).addScaledVector(face,size*.21)
      const shade=(.73+.33*rng())*(.87+.2*face.y)
      const add=(q,n,u,t,k)=>{
        q.y=Math.max(floor,trim(q.y,ceiling))
        if(shape!=='hedge'){
          const {x,z}=spans[0].sections[0]
          const r=Math.hypot(q.x-x,q.z-z)
          if(r>half-depth*.23){
            const scale=trim(r,half)/r
            q.x=x+(q.x-x)*scale;q.z=z+(q.z-z)*scale
          }
        }else if(!face.y){
          const x=(q.x-root.x)*face.x+(q.z-root.z)*face.z
          q.addScaledVector(face,trim(x,clearance)-x)
        }
        return vertex(q,n,mat,u,t,k*shade,root,ground)
      }
      const base=add(start.clone(),normal,0,0,.68)
      const tip=add(end.clone(),normal,0,1,1.14)
      const edge=(q,x,t,k)=>add(q.clone().addScaledVector(side,x*w),
        normal.clone().addScaledVector(side,x*.36).addScaledVector(dir,(t-.5)*.49).normalize(),x,t,k)
      if(yew||level===2)quad(base,edge(center,-1,.55,.95),tip,edge(center,1,.55,1.04))
      else{
        const low=start.clone().lerp(center,.64)
        const high=center.clone().lerp(end,.58)
        const rib=add(center.addScaledVector(face,w*.36),normal,0,.55,1.13)
        for(const sign of [-1,1]){
          const a=edge(low,sign*.91,.35,.87+sign*.046)
          const b=edge(high,sign*.83,.81,1+sign*.039)
          tri(base,a,rib);tri(a,b,rib);tri(b,tip,rib)
        }
      }
    }
  }

  function run(span){
    const {sections,startCap,endCap,length}=span
    const last=sections.length-1,one=sections[0],end=sections[last]
    const axis=vec(end.x-one.x,0,end.z-one.z).normalize()
    const forward=axis.clone().negate()
    const hash=cellSeed(seed+variant*177,Math.round(one.x*119),Math.round(one.z*119))
    const inner=1-depth*.48/half
    const roof=height-depth*.51
    const inset=Math.min(depth*.74,length*.12)
    const perimeter=height*2+width
    // Cross-section ordered from the foot, across the crown and back.
    // The returned ends share their actual outer corners, even at a miter.
    const side=[[.902,0,-.08],[.992,.132,.02],[1,.617,.035],[.968,.909,.234],[.817,.984,.852]]
    const ring=[...side.map(([x,t,n])=>[-x,t,n]),[0,1,1],...side.slice().reverse()]
    const swell=(k,w)=>w?hedgeSwell(plan,k.x,k.z,w<0?-1:1):1,crest=k=>hedgeSwell(plan,k.x,k.z,0)
    const floorY=(k,w)=>lerp(k.base,w<0?k.right:k.left,Math.abs(w))
    const offset=(k,edge,t)=>{
      const w=edge*swell(k,edge)
      const x=k.x+k.nx*w*half,z=k.z+k.nz*w*half
      const low=floorY(k,w)
      const shift=inset*((startCap?1-k.s/length:0)-(endCap?k.s/length:0))
      return vec(x+axis.x*shift,lerp(low,k.base+roof*crest(k),t),z+axis.z*shift)
    }
    const selected=[0]
    const step=span.kind==='bend'?[4,3,2,1][level]:(plan.looseness?[7,4,2,1]:[1e9,8,3,1])[level]
    for(let i=1;i<last;i++){
      const a=sections[selected.at(-1)],k=sections[i],j=i+1
      const f=(k.s-a.s)/(sections[j].s-a.s)
      const terrain=['left','base','right'].some(t=>Math.abs(k[t]-lerp(a[t],sections[j][t],f))>.009)
      if(i-selected.at(-1)>=step||terrain)selected.push(i)
    }
    selected.push(last)
    let prev
    for(const i of selected){
      const k=sections[i],slot=[],points=[],bases=[]
      const tangent=span.kind==='bend'?vec(k.nz,0,-k.nx):axis
      const right=vec(-tangent.z,0,tangent.x)
      for(const [w,t,ny] of ring){
        const noise=mottling(k.x+w*.13,t*height,k.z-w*.19)
        const f=1-Math.abs(ny)
        const irregular=depth*noise*.29*Math.min(1,t*5)
        const lateral=w*(inner+irregular/half*f)
        const q=offset(k,lateral,t)
        q.y=Math.min(q.y+ny*irregular,k.base+height)
        const n=right.clone().multiplyScalar(Math.sign(w)*Math.sqrt(1-ny*ny)).addScaledVector(up,ny)
        const shade=(.64+.46*Math.min(1,t*2.7)+.16*ny)*(1+.16*noise)*[1.245,1.19,1.035,.95][level]
        const v=w<0?height*t+width*(1+w)*.5:perimeter-height*t-width*(1-w)*.5
        const ground=floorY(k,lateral*swell(k,lateral))
        bases.push(ground)
        slot.push(vertex(q,n,t===0?foot:base,k.s,v,shade,q,ground))
        points.push(q)
      }
      if(prev)for(let j=0;j<slot.length;j++){
        const next=(j+1)%slot.length
        quad(prev[j],prev[next],slot[next],slot[j])
      }
      if(!i&&startCap||i===last&&endCap){
        const face=i?axis:forward
        cap(points,face,k.base,level<2?1.14:1.02,bases)
        // The inset reserves space for the clipped flush of growth at a gate.
        const area=width*height,rng=random(cellSeed(hash,i,87))
        const size=Math.min(3000,Math.ceil(area*(yew?126:broad?74:144)))
        if(level>1)for(let j=0;j<size;j++){
          const t=(j+rng())/size,w=(rng()*2-1)*.92
          const root=offset(k,w*inner,.058+.842*t)
          sprig(root,face,right,up,floorY(k,w*inner*swell(k,w)),Math.min(1,inset/depth/.71),j,hash+i+1,inset*.93,k.base+height)
        }
      }
      prev=slot
    }
    if(level<2)return
    let serial=0
    for(let i=0;i<last;i++){
      const lo=sections[i],hi=sections[i+1]
      for(const sign of [-1,0,1]){
        const w=half*sign
        const reach=Math.hypot(hi.x-lo.x+(hi.nx-lo.nx)*w,hi.z-lo.z+(hi.nz-lo.nz)*w)
        const area=reach*(sign?height:width)
        const sites=Math.min(1536,Math.ceil(area*(yew?119:broad?64:127)))
        const rng=random(cellSeed(hash,i,sign+4))
        for(let j=0;j<sites;j++){
          serial++
          const u=rng(),t=(j+rng())/sites
          const k={s:lerp(lo.s,hi.s,u),x:lerp(lo.x,hi.x,u),z:lerp(lo.z,hi.z,u),nx:lerp(lo.nx,hi.nx,u),nz:lerp(lo.nz,hi.nz,u),
            base:lerp(lo.base,hi.base,u),left:lerp(lo.left,hi.left,u),right:lerp(lo.right,hi.right,u)}
          const tangent=span.kind==='bend'?vec(k.nz,0,-k.nx).normalize():axis
          const right=vec(-tangent.z,0,tangent.x)
          const side=sign===0?(t*2-1)*.86:sign*(.993-.081*Math.abs(2*t-1)**3)
          const root=offset(k,side*inner,sign?.033+.898*t:1-.072*side**6)
          const face=sign?right.clone().multiplyScalar(sign):up
          root.addScaledVector(face,-depth*.095)
          const ground=floorY(k,side*inner*swell(k,side))
          const room=Math.min((root.y-ground)/(2.55*depth),
            startCap?((root.x-one.x)*axis.x+(root.z-one.z)*axis.z)/(2.55*depth):1,
            endCap?((end.x-root.x)*axis.x+(end.z-root.z)*axis.z)/(2.55*depth):1)
          sprig(root,face,tangent,sign?up:right,ground,room,serial,hash,depth*.62,k.base+height)
        }
      }
    }
  }

  // A clear stem ends inside the crown. Its rings pivot on themselves,
  // so the bark skips the leaf tile and stays still in the wind.
  function trunk(k,crown){
    const rng=random(cellSeed(seed,variant,1409)),thick=lerp(.021,.034,sat((width-.3)/1.2))
    const sides=[4,5,7,10][level],rings=[2,3,6,10][level],top=stem+crown*.3
    const lean=turn*rng(),bow=Math.min(.028,stem*.03),wood=paint(0x65513b,0x5b4a38,0,1)
    let prev
    for(let i=0;i<=rings;i++){
      const t=i/rings,y=top*t,off=bow*Math.sin(Math.PI*t),slot=[]
      const r=Math.min(half*.5,thick*(1-.34*t+.55*Math.exp(-y/.055)))
      for(let j=0;j<=sides;j++){
        const a=turn*(j%sides)/sides,n=vec(Math.cos(a),0,Math.sin(a))
        const ridge=level<2?1:1+.07*Math.sin(a*3+t*9)
        const q=vec(k.x+off*Math.cos(lean)+n.x*r*ridge,k.base+y,k.z+off*Math.sin(lean)+n.z*r*ridge)
        slot.push(vertex(q,n,wood,j/sides,t,(.83+.25*sat(y/stem*4))*(1+.13*Math.sin(a*5+i*2.3)),q,k.base))
        if(i&&j)quad(prev[j-1],prev[j],slot[j],slot[j-1])
      }
      prev=slot
    }
  }

  function topiary(span){
    const k=span.sections[0],ball=shape==='ball',foot=k.base+stem,crown=height-stem
    if(stem)trunk(k,crown)
    const hash=cellSeed(seed,variant,ball?917:516)
    const rings=[5,8,11,16][level],sides=[9,13,18,26][level]
    const profile=t=>{
      const a=lerp(-1.207,1.43,t)
      return ball?[Math.cos(a),.486+.517*Math.sin(a),Math.sin(a)]:
        [.958-.889*t**1.22,.986*t,.34]
    }
    const frame=(angle,t)=>{
      const [radius,v,ny]=profile(t),x=Math.cos(angle),z=Math.sin(angle)
      const normal=vec(x*Math.sqrt(1-ny*ny),ny,z*Math.sqrt(1-ny*ny))
      const q=vec(k.x+half*radius*x,foot+v*crown,k.z+half*radius*z)
      const noise=mottling(q.x,q.y,q.z)
      q.addScaledVector(normal,depth*(noise*.21-(level<2?.13:.81))*Math.min(1,t*9))
      q.y=!t?foot:Math.min(k.base+height,q.y)
      return {q,normal,noise}
    }
    let prev
    for(let i=0;i<=rings;i++){
      const t=i/rings,slot=[],points=[]
      for(let j=0;j<=sides;j++){
        const angle=j===sides?0:turn*j/sides
        const {q,normal,noise}=frame(angle,t)
        const value=(.49+.62*Math.min(1,t*2.39)+.075*normal.y)*(1+.18*noise)
        slot.push(vertex(q,normal,base,turn*half*j/sides,t*crown,value*[1.23,1.19,1.036,.96][level],q,k.base))
        if(j<sides)points.push(q)
        if(i&&j)quad(prev[j-1],prev[j],slot[j],slot[j-1])
      }
      if(!i)cap(points,vec(0,-1,0),k.base,.51)
      if(i===rings)cap(points,up,k.base,1.16)
      prev=slot
    }
    if(level<2)return
    const rng=random(hash)
    const sites=Math.min(24000,Math.ceil((ball?2.03:1.15)*Math.PI*half*crown*(yew?124:145)))
    for(let i=0;i<sites;i++){
      const angle=turn*rng(),t=ball?.5+Math.asin((rng()-.5)*1.96)/Math.PI:1-Math.sqrt(rng())
      const {q,normal}=frame(angle,t)
      const right=vec(-Math.sin(angle),0,Math.cos(angle))
      const across=vec().crossVectors(right,normal).normalize()
      const room=Math.min(q.y-foot,k.base+height-q.y)
      sprig(q,normal,right,across,k.base,room/(depth*1.43),i,hash,depth*.62,k.base+height,foot)
    }
  }
  const parts=[]
  for(const span of which==null?spans:[spans[which]]){
    const start=count
    if(shape==='hedge')run(span)
    else topiary(span)
    parts.push({index:span.index,segment:span.segment,key:span.key,bounds:span.bounds,start,count:count-start})
  }
  return {...b.finish(),height,spans:parts}
}

// One tile per species supplies the fine leaf layer. Little branch tips
// overlap on a darker bed. Bytes are linear masks, with wrap at every edge.
export function hedgePixels(yew=false,broad=false){
  const n=256,data=new Uint8Array(n*n*4),rng=random(yew?317:broad?409:221)
  const relief=new Float32Array(n*n)
  const clusters=yew?1140:broad?430:824
  for(let i=0;i<clusters;i++){
    const x=rng()*n,y=rng()*n,a=rng()*turn
    const light=rng(),reach=(yew?13:broad?15:9)*(.7+.6*rng()),leaves=yew?10:6
    for(let j=0;j<leaves;j++){
      const d=reach*j/leaves,angle=a+(j%2?1:-1)*((yew?.69:1.04)+rng()*.59-j*.052)
      const dx=Math.cos(angle),dy=Math.sin(angle)
      const u=x+Math.cos(a)*d,v=y+Math.sin(a)*d
      const len=(yew?12:broad?16:9)*(.75+rng()*.49),width=(yew?1.13:broad?4.6:2.86)*(.71+.52*rng())
      const loX=Math.floor(Math.min(u,u+dx*len)-width-1),loY=Math.floor(Math.min(v,v+dy*len)-width-1)
      const hiX=Math.ceil(Math.max(u,u+dx*len)+width+1),hiY=Math.ceil(Math.max(v,v+dy*len)+width+1)
      const flip=rng()-.5
      for(let py=loY;py<hiY;py++)for(let px=loX;px<hiX;px++){
        const s=((px-u)*dx+(py-v)*dy)/len
        if(s<0||s>1)continue
        const b=((px-u)*dy-(py-v)*dx)/width
        const r=(2*s-1)**2+b*b
        if(r>1)continue
        const k=(py&255)*n+(px&255)
        const z=light+.19*(1-r)+.14*s
        if(relief[k]>z)continue
        relief[k]=z
        const rib=Math.max(0,1-Math.abs(b)*5)
        data[k*4+1]=Math.round(98+47*s+18*rib)
        data[k*4+2]=Math.round(128+53*flip-35*b)
        data[k*4+3]=Math.round(61+169*(1-r))
      }
    }
  }
  for(let i=0;i<n*n;i++){
    const z=relief[i],v=i*4
    if(!z){data[v+1]=84;data[v+2]=113}
    data[v]=Math.min(255,Math.round(55+68*z+.395*data[v+3]))
  }
  return {data,width:n,height:n}
}
