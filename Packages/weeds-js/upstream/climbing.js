import {Int8BufferAttribute} from 'three'
import {plantBuilder,helpers} from './plants.js'
import {climberProfiles} from './species.js'
import {trainRose} from './climbing-rose.js'
import {trainClimber,sampleClimberPath} from './climber-plan.js'
import {holdfasts,inflorescence} from './climber-detail.js'

export {sampleClimberPath}
const {paint,vec}=helpers
const tau=2*Math.PI
const normal=vec(0,0,1)
const along=(p,d,s)=>p.clone().addScaledVector(d,s)

function stem(b,branch,sides,material,main){
  let x=normal.clone()
  for(let j=0;j<branch.length;j++){
    const {p,r,t}=branch[j]
    const axis=branch[Math.min(j+1,branch.length-1)].p.clone().sub(branch[Math.max(0,j-1)].p).normalize()
    if(Math.abs(x.dot(axis))>.96)x=vec(1,0,0)
    x.addScaledVector(axis,-x.dot(axis)).normalize()
    const y=vec().crossVectors(axis,x)
    let k
    for(let i=0;i<sides;i++){
      const a=i*tau/sides
      const n=x.clone().multiplyScalar(Math.cos(a)).addScaledVector(y,Math.sin(a))
      const q=along(p,n,r*(1+.065*Math.cos(3*a+j*.2)))
      const id=b.point(q,n,material,t,Math.cos(a),.83+.14*Math.sin(a*3+1),p,0,main&&j===0?-.1:t,p)
      k??=id
    }
    if(j)for(let i=0;i<sides;i++){
      const a=k+i,c=k+(i+1)%sides
      b.triangle(a-sides,c-sides,a,0)
      b.triangle(a,c-sides,c,0)
    }
  }
}

// Each segment expands from its previous ring, with coincident triangles
// until the growing tip arrives. No needle running ahead of the live stem.
// Store the duration in hinge.w, which is otherwise unused on wall meshes.
function runner(b,branch,sides,material){
  let x=branch[0].n.clone(),previous
  for(let j=0;j<branch.length;j++){
    const {p,r,t}=branch[j]
    const axis=branch[Math.min(j+1,branch.length-1)].p.clone().sub(branch[Math.max(0,j-1)].p).normalize()
    if(axis.lengthSq()<.5)axis.copy(branch[j].v)
    if(Math.abs(x.dot(axis))>.987)x=Math.abs(axis.x)<.8?vec(1,0,0):vec(0,1,0)
    x.addScaledVector(axis,-x.dot(axis)).normalize()
    const y=vec().crossVectors(axis,x)
    const ring=[]
    for(let i=0;i<sides;i++){
      const a=i*tau/sides
      const n=sides===2?branch[j].n:x.clone().multiplyScalar(Math.cos(a)).addScaledVector(y,Math.sin(a))
      const q=along(p,sides===2?y:n,sides===2?r*(i?1.32:-1.32):r)
      ring.push({q,n,shade:.84+.16*Math.cos(a+.211*j)})
    }
    if(j){
      const base=branch[j-1],k=b.mark()
      for(let i=0;i<sides;i++){
        const a=previous[i],c=ring[i],span=Math.max(1e-6,t-base.t)
        b.point(a.q,a.n,material,base.t,0,a.shade,base.p,span,base.t,a.q)
        b.point(c.q,c.n,material,t,0,c.shade,p,span,base.t,a.q)
      }
      for(let i=0;i<(sides===2?1:sides);i++){
        const a=k+2*i,c=k+2*((i+1)%sides)
        b.triangle(a,c,a+1,0);b.triangle(a+1,c,c+1,0)
      }
    }
    previous=ring
  }
}

function leafFrame(leaf){
  const {tip,aim,twist,site}=leaf
  const x=vec().crossVectors(site.n,aim).normalize().applyAxisAngle(aim,twist)
  const face=vec().crossVectors(aim,x).normalize()
  return {tip,x,face}
}

const lobes={
  ivy:[[.079,-.067],[.148,-.093],[.235,-.096],[.316,-.072],[.405,-.083],[.384,-.018],[.326,.105],
    [.329,.158],[.426,.217],[.498,.276],[.562,.366],[.604,.437],[.509,.423],[.387,.411],[.313,.379],
    [.262,.393],[.226,.466],[.211,.572],[.163,.686],[.064,.861],[0,1]],
  bostonIvy:[[.103,-.057],[.285,-.011],[.426,.125],[.503,.314],[.604,.677],[.419,.551],[.257,.461],[.206,.701],[.113,.808],[0,1]],
  houseVine:[[.157,-.119],[.425,-.113],[.535,.07],[.509,.228],[.353,.272],[.528,.361],[.621,.532],[.455,.665],[.289,.582],[.186,.824],[0,1]]
}
function palmate(b,node,level,palette,name,s){
  const {aim,size,birth,site,twist}=node,{tip,x,face}=leafFrame(node)
  const slender=.83+node.tone*.31
  const emit=(v,t,mat,light,bias=0)=>{
    const asym=v*slender*(1+twist*.214*Math.sign(v)+.028*Math.sin(13*t+twist*12))
    const fold=.32*t*(1-t)-.26*Math.abs(v)-.113*t*t+.054*Math.sin(14*t+twist*3.1)*v
    const p=along(tip,aim,t*size).addScaledVector(x,asym*size).addScaledVector(face,size*fold+bias)
    s.constrain(p,site)
    const n=face.clone().addScaledVector(x,.86*v+.074*Math.sin(16*t+twist*4)).addScaledVector(aim,.92*t-.296).normalize()
    return b.point(p,n,mat,(t+.16)/1.16,v*1.6,light,tip,0,birth,node.base)
  }
  const boston=name==='bostonIvy',grape=name==='houseVine'
  const rim=level===2?lobes[name]:level===1?
    [[.168,-.081],[.379,-.075],[.324,.138],[.454,.238],[.577,boston?.64:.428],[.374,boston?.53:.411],
      [.258,boston?.51:.381],[.201,.612],[.08,.824],[0,1]]:
    [[.381,.017],[.541,boston?.641:.436],[.228,.467],[0,1]]
  const center=emit(0,.136,palette.blade,1.096)
  const loop=[[0,0],...rim,...rim.slice(0,-1).reverse().map(([x,y])=>[-x,y])]
  const edge=[]
  for(let i=0;i<loop.length;i++){
    const [v,t]=loop[i],next=loop[(i+1)%loop.length]
    edge.push(emit(v,t,palette.blade,.81+.185*t+.042*Math.sin(i*3.1+twist)))
    if(level===2&&(grape||boston)&&Math.hypot(next[0]-v,next[1]-t)>.166){
      edge.push(emit(.5*(v+next[0])+.021*Math.sign(v),.5*(t+next[1])+.018,palette.blade,.967))
    }
  }
  for(let i=0;i<edge.length;i++)b.triangle(center,edge[(i+1)%edge.length],edge[i],0)
  if(level===2){
    // A restrained midrib remains legible in vertex-colour exports.
    // Finer branching veins live in a single, mipmapped material lookup.
    const id=emit(-.008,.136,palette.vein,.946,size*.0047)
    emit(.008,.136,palette.vein,.946,size*.0047)
    emit(0,1,palette.vein,.907,size*.0022)
    b.triangle(id,id+1,id+2,0)
  }
}

function divided(b,node,level,palette,name,s){
  const {tip,x,face}=leafFrame(node),{size,aim,birth,site}=node
  const single=name==='honeysuckle',five=name==='virginiaCreeper'
  const count=single?0:five&&level>0?2:1
  for(let i=-count;i<=count;i++){
    const shift=i*(five&&level===0?.978:five?.591:1.034)
    const d=aim.clone().multiplyScalar(Math.cos(shift)).addScaledVector(x,Math.sin(shift))
    const across=vec().crossVectors(face,d)
    const length=size*(1-(five?.163:.231)*Math.abs(i))
    const width=single?.314:five?level===0?.272:.177:.244
    const steps=level===0?2:level===1?4:8
    for(let j=0;j<=steps;j++){
      const t=j/steps
      const w=.012+Math.sin(Math.PI*t**(single?.916:1.18))**(single?.681:.887)*width*(steps===8&&j%2&&five?.824:1)
      const cols=level?3:2
      let k
      for(let m=0;m<cols;m++){
        const side=m*2/(cols-1)-1
        const p=along(tip,d,length*t).addScaledVector(across,w*length*side)
          .addScaledVector(face,length*(.124*Math.sin(t*Math.PI)-w*Math.abs(side)*.27-.13*t*t))
        s.constrain(p,site)
        const n=face.clone().addScaledVector(across,.416*side).addScaledVector(d,.57*t-.18).normalize()
        const id=b.point(p,n,palette.blade,t,side,(.763+.31*t)*(side===0?1.198:.916),tip,0,birth,node.base)
        k??=id
      }
      if(j)b.strip(k,cols,0)
    }
  }
}

// A folded kite keeps the entire compound leaf at stand distance.
function silhouette(b,node,palette,s){
  const {tip,x,face}=leafFrame(node),{base,size,aim,birth,site}=node
  const k=b.mark()
  for(const [v,t] of [[0,0],[-.536,.366],[0,1],[.536,.366]]){
    const p=t?along(tip,aim,t*size).addScaledVector(x,v*size):base
    b.point(t?s.constrain(p,site):p,face,palette.blade,t,v,.689+.446*t,base,0,birth,base)
  }
  b.triangle(k,k+1,k+3,0);b.triangle(k+2,k+1,k+3,0)
}
function grapes(b,cluster,level){
  const {base,top,size,birth,spin}=cluster
  const neck=along(top,vec(0,-1,0),size*.145)
  const stem=paint(0x617b31,0x775024,.33,2)
  b.stalk([base,top,neck],[.0042,.0038,.0016],stem,0,3,birth,base)
  const violet=[paint(0x9abb45,0x37233e,.06,4),paint(0xb4be45,0x51436f,.076,4),
    paint(0x85a536,0x432440,.074,4)]
  if(level<=0){
    b.stalk([top,along(top,vec(0,-1,0),.052*size),neck],
      [.031,.047,.009].map(v=>v*size),violet[1],0,6,birth,base)
    return
  }
  const rings=level===2?[[7,.03],[7,.029],[6,.027],[5,.022],[4,.015],[2,.009],[1,0]]:
    [[6,.027],[5,.024],[4,.019],[2,.012],[1,0]]
  for(let j=0;j<rings.length;j++){
    const [count,r]=rings[j]
    const f=j/(rings.length-1)
    for(let i=0;i<count;i++){
      const a=i*tau/count+spin+j*2.39
      const center=top.clone().addScaledVector(vec(r*Math.cos(a),-.014-.133*f+.005*Math.cos(a*2.2),r*Math.sin(a)),size)
      const berry=violet[(i+2*j)%3],radius=(level===2?.016:.021)*size*(1+.11*Math.cos(a*6))
      const q=level===2?6:4,steps=level===2?4:2
      const emit=d=>b.point(along(center,d,radius),d,berry,f,d.x,.83+.17*d.y,base,0,birth)
      const north=emit(vec(0,1,0)),south=emit(vec(0,-1,0))
      for(let r=1;r<steps;r++){
        const lat=Math.PI*r/steps
        let first
        for(let l=0;l<q;l++){
          const lon=l*tau/q+a
          const id=emit(vec(Math.cos(lon)*Math.sin(lat),Math.cos(lat),Math.sin(lon)*Math.sin(lat)))
          first??=id
        }
        for(let l=0;l<q;l++){
          const v=first+l,w=first+(l+1)%q
          if(r===1)b.triangle(north,w,v,0)
          else {b.triangle(v-q,w-q,v,0);b.triangle(v,w-q,w,0)}
          if(r===steps-1)b.triangle(south,v,w,0)
        }
      }
    }
  }
}

export function roseTiers(options){
  const {seed=0,variant=0}=options
  if(!Number.isSafeInteger(seed)||!Number.isInteger(variant)||variant<0||variant>2)throw new RangeError('Invalid rose seed or variant')
  return trainRose(climberProfiles.climbingRose,options,sampleClimberPath,stem)
}


export function climberTiers(name,options){
  if(name==='climbingRose')return roseTiers(options)
  const {seed=0,variant=0}=options
  if(!Number.isSafeInteger(seed)||!Number.isInteger(variant)||variant<0||variant>2)throw new RangeError('Invalid climber seed or variant')
  const plan=trainClimber(name,options)
  return level=>buildClimber(name,plan,level)
}

export function climberShape(name,level,options){
  return climberTiers(name,options)(options.lod==='stand'?-1:level)
}

function buildClimber(name,plan,level){
  const profile=climberProfiles[name]
  const {branches,leaves,bunches,heads,length,support,fasteners}=plan
  const b=plantBuilder(name)
  const grape=name==='houseVine',creeper=profile.attachment==='pads'
  const trunk=paint(grape?0x5c4231:0x685236,0x725440,.06,6)
  const stemMat=paint(creeper?0x9b4332:0x62843e,grape?0x825025:0x883b22,.33,2)
  const petiole=paint(creeper?0xc55939:0x679237,creeper?0xac2f1e:0xb69236,.31,7)
  for(const [i,nodes] of branches.entries()){
    const sides=i?[2,2,3,4][level+1]:[3,4,6,8][level+1]
    runner(b,nodes,sides,i?stemMat:trunk)
  }
  const vein=paint(grape?0x88aa48:0x678e52,creeper?0xcf7130:0x75914c,.46,5)
  const palettes=Array.from({length:10},(_,i)=>{
    const t=i/9,blade=paint(profile.green,profile.ripe,.736,1)
    blade.a.lerp(paint(profile.tips,0,0).a,t*t*.677)
    if(creeper)blade.b.lerp(paint(0xff9a22,0,0).a,t*t*t*.891)
    blade.b.multiplyScalar(.71+.46*t)
    return {blade,vein}
  })
  const ranges=[]
  for(const node of leaves){
    const {base,tip,birth,size,tone,site}=node
    const palette=palettes[Math.min(9,Math.floor(tone*10))]
    const r=size*(grape?.018:.013)
    const start=b.mark()
    if(level<0)silhouette(b,node,palette,support)
    else{
      if(level>0)b.stalk([base,tip],[r,r*.71],petiole,0,3,birth,base,base)
      else{
        const {x}=leafFrame(node)
        for(const p of [base,tip])for(const side of [-1,1]){
          b.point(along(p,x,side*r),site.n,petiole,0,side,1,base,0,birth,base)
        }
        b.strip(start+2,2,0)
      }
      if(lobes[name])palmate(b,node,level,palette,name,support)
      else divided(b,node,level,palette,name,support)
    }
    ranges.push([start,b.mark(),site])
  }
  for(const cluster of bunches)grapes(b,cluster,level)
  for(const head of heads)inflorescence(b,name,head,level)
  if(level===2)holdfasts(b,profile.attachment,fasteners,support)
  const shape=b.finish()
  // Snorm8 keeps a per-blade tangent plane even on the back of a wall,
  // with four extra bytes per vertex and no per-frame pose uploads.
  const bytes=new Int8Array(shape.attributes.position.count*4)
  for(let i=0;i<bytes.length;i+=4){bytes[i+2]=127;bytes[i+3]=78}
  const frame=new Int8BufferAttribute(bytes,4,true)
  for(const [start,end,{n,air,lift}] of ranges){
    const light=Math.min(1,.486+lift*6+air*2.52)
    for(let i=start;i<end;i++)frame.setXYZW(i,n.x,n.y,n.z,light)
  }
  shape.attributes.attachment=frame
  return {...shape,pathLength:length,shootCount:branches.length,leafCount:leaves.length,
    bunchCount:bunches.length,bloomCount:profile.blooms?heads.length:undefined,attachmentCount:fasteners.length}
}
