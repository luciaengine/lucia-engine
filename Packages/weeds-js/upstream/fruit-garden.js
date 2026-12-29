import {closedRings} from './fruit-hull.js'

const pi=Math.PI,tau=pi*2
const mix=(a,b,t)=>a+(b-a)*t
const clamp=(x,a,b)=>Math.max(a,Math.min(b,x))

function pathPoint(path,t){
  const u=clamp(t,0,1)*(path.length-1),i=Math.min(path.length-2,Math.floor(u))
  return path[i].clone().lerp(path[i+1],u-i)
}

function polygonArea(points){
  let area=0
  for(let i=0;i<points.length;i++){
    const a=points[i],b=points[(i+1)%points.length]
    area+=a[0]*b[1]-b[0]*a[1]
  }
  return area*.5
}

// Ear clipping keeps the deep fig sinuses and the strawberry leaflet teeth
// inside their own silhouette. The small authored outlines need no library.
function triangulate(points){
  const order=points.map((_,i)=>i)
  if(polygonArea(points)<0)order.reverse()
  const cross=(a,b,c)=>(b[0]-a[0])*(c[1]-a[1])-(b[1]-a[1])*(c[0]-a[0])
  const inside=(p,a,b,c)=>{
    const x=cross(a,b,p),y=cross(b,c,p),z=cross(c,a,p)
    return x>=-1e-8&&y>=-1e-8&&z>=-1e-8
  }
  const result=[]
  let guard=order.length*order.length
  while(order.length>3&&guard--){
    let clipped=false
    for(let i=0;i<order.length;i++){
      const ia=order[(i+order.length-1)%order.length],ib=order[i],ic=order[(i+1)%order.length]
      const a=points[ia],b=points[ib],c=points[ic]
      if(cross(a,b,c)<=1e-8)continue
      let blocked=false
      for(const id of order){
        if(id===ia||id===ib||id===ic)continue
        if(inside(points[id],a,b,c)){blocked=true;break}
      }
      if(blocked)continue
      result.push([ia,ib,ic]);order.splice(i,1);clipped=true;break
    }
    if(!clipped)break
  }
  if(order.length===3)result.push([order[0],order[1],order[2]])
  return result
}

// The blade outline owns the surface. Project veins onto its actual
// triangles so the lateral ribs also follow curled or drooping leaves.
const faces=new Map()
function meshBlade(b,h,base,frame,length,width,outline,mat,level,hinge,fold=.012,arch=.015,refine=true){
  const {normal,forward,side}=frame,patches=[]
  if(!faces.has(outline))faces.set(outline,triangulate(outline))
  const indices=faces.get(outline)
  function surfacePoint(x,y){
    const edge=x/.56,bow=Math.sin(pi*y)
    const pleat=.96-1.73*Math.abs(edge)**1.68+.17*Math.sin(y*6.53+x*12.7)
    return base.clone().addScaledVector(side,width*x).addScaledVector(forward,length*y)
      .addScaledVector(normal,fold*bow*pleat+arch*bow)
  }
  function surfaceNormal(x,y){
    const e=.0035,lo=surfacePoint(x,Math.max(0,y-e)),hi=surfacePoint(x,Math.min(1,y+e))
    const a=surfacePoint(x-e,y),c=surfacePoint(x+e,y)
    const n=h.vec().crossVectors(c.sub(a),hi.sub(lo)).normalize()
    if(n.lengthSq()<.5)return normal.clone()
    if(n.dot(normal)<0)n.negate()
    return n
  }
  function vertex(x,y,anchor){
    const edge=x/.56,p=surfacePoint(x,y),n=surfaceNormal(x,y)
    const id=b.point(p,n,mat,y,edge,.713+.264*y+.143*(1-Math.abs(edge))+.057*Math.sin(y*6.53+x*12),hinge,anchor?2:level,-.2,anchor??hinge)
    return {x,y,p,n,id,coarse:anchor??p}
  }
  // Adjacent triangles share the same curved samples, including the
  // midpoint of each internal edge. Keep one vertex per sample.
  const surface=outline.map(([x,y])=>vertex(x,y))
  const edges=new Map()
  function midpoint(a,c){
    const key=Math.min(a,c)*outline.length+Math.max(a,c)
    if(!edges.has(key)){
      const A=outline[a],C=outline[c]
      const half=surface[a].p.clone().lerp(surface[c].p,.5)
      edges.set(key,vertex((A[0]+C[0])*.5,(A[1]+C[1])*.5,half))
    }
    return edges.get(key)
  }
  function face(a,c,d){
    b.triangle(a.id,c.id,d.id,refine?2:level)
    patches.push([a,c,d])
  }
  for(const [a,c,d] of indices){
    const A=surface[a],C=surface[c],D=surface[d]
    if(!refine){face(A,C,D);continue}
    b.coarseTriangle(A.id,C.id,D.id)
    const ac=midpoint(a,c),cd=midpoint(c,d),da=midpoint(d,a)
    face(A,ac,da);face(ac,C,cd);face(da,cd,D);face(ac,cd,da)
  }
  function project(x,y){
    for(const tri of patches){
      const [a,c,d]=tri,x0=a.x,y0=a.y,x1=c.x,y1=c.y,x2=d.x,y2=d.y
      const area=(x1-x0)*(y2-y0)-(y1-y0)*(x2-x0)
      const u=((x-x0)*(y2-y0)-(y-y0)*(x2-x0))/area
      const v=((x1-x0)*(y-y0)-(y1-y0)*(x-x0))/area
      if(u>=-1e-6&&v>=-1e-6&&u+v<=1.000001){
        return {
          p:a.p.clone().multiplyScalar(1-u-v).addScaledVector(c.p,u).addScaledVector(d.p,v),
          anchor:a.coarse.clone().multiplyScalar(1-u-v).addScaledVector(c.coarse,u).addScaledVector(d.coarse,v),
          n:a.n.clone().multiplyScalar(1-u-v).addScaledVector(c.n,u).addScaledVector(d.n,v).normalize()
        }
      }
    }
  }
  return {frame,base,project}
}

function vein(b,h,leafPart,from,to,mat,level,radius){
  const {base,project,frame:{forward,side}}=leafPart
  const dx=to[0]-from[0],dy=to[1]-from[1]
  const tangent=side.clone().multiplyScalar(dx).addScaledVector(forward,dy).normalize()
  let previous=false
  for(let i=0;i<=5;i++){
    const t=i/5,x=from[0]+t*dx,y=from[1]+t*dy,sample=project(x,y)
    if(!sample)break
    const {p}=sample,n=sample.n
    const across=h.vec().crossVectors(n,tangent).normalize()
    const a=radius*(1.17-.936*t),k=b.mark()
    p.addScaledVector(n,radius*.32)
    for(const sign of [-1,1]){
      const q=p.clone().addScaledVector(across,a*sign)
      b.point(q,n,mat,y,x/.56,.953+sign*.136,base,level,-.2,sample.anchor)
    }
    if(previous)b.strip(k,2,level)
    previous=true
  }
}

const figOutlineSimple=[
  [0,0],[-.40,.19],[-.53,.39],[-.34,.36],[-.43,.67],[-.25,.65],
  [0,1],[.25,.65],[.43,.67],[.34,.36],[.53,.39],[.40,.19]
]
const figOutlineFull=[
  [0,0],[-.10,.055],[-.19,.15],[-.39,.19],[-.52,.31],[-.56,.42],[-.51,.48],
  [-.44,.45],[-.31,.35],[-.26,.31],[-.34,.51],[-.44,.64],[-.43,.73],[-.35,.76],
  [-.26,.72],[-.16,.60],[-.09,.53],[0,1],[.09,.53],[.16,.60],[.26,.72],
  [.35,.76],[.43,.73],[.44,.64],[.34,.51],[.26,.31],[.31,.35],[.44,.45],
  [.51,.48],[.56,.42],[.52,.31],[.39,.19],[.19,.15],[.10,.055]
]
const figThreeLobes=[
  [0,0],[-.12,.07],[-.43,.23],[-.54,.38],[-.48,.48],[-.35,.44],
  [-.26,.34],[-.34,.59],[-.31,.72],[-.20,.72],[-.08,.56],[0,1],
  [.08,.56],[.20,.72],[.31,.72],[.34,.59],[.26,.34],[.35,.44],
  [.48,.48],[.54,.38],[.43,.23],[.12,.07]
]
const strawberryLeafSimple=[
  [0,0],[-.52,.42],[-.39,.68],[0,1],[.39,.68],[.52,.42]
]

function figFrame(h,angle,lift,roll){
  const radial=h.direction(angle)
  const forward=radial.clone().multiplyScalar(Math.cos(lift))
  forward.y=Math.sin(lift)
  const side=h.across(radial).applyAxisAngle(forward,roll)
  const normal=h.vec().crossVectors(side,forward).normalize()
  return {forward,side,normal}
}

function emitFigLeaf(b,h,spec,compact,leafMat,veinMat){
  const outline=compact?figOutlineSimple:(spec.lobes===3?figThreeLobes:figOutlineFull)
  const tier=spec.tier??0
  const span=compact?1.106:1
  const mesh=meshBlade(b,h,spec.base,spec.frame,spec.length*span,spec.width*span,outline,leafMat,tier,spec.base,
    spec.fold,spec.arch,!compact&&tier===0)
  if(compact)return
  const mainTo=spec.lobes===3?[0,.92]:[0,.91]
  vein(b,h,mesh,[0,.09],mainTo,veinMat,2,.00145)
  const sideVeins=spec.lobes===3?[[-.35,.44],[.35,.44]]:
    [[-.42,.68],[-.49,.42],[.42,.68],[.49,.42]]
  for(const endpoint of sideVeins){
    vein(b,h,mesh,[0,.23],endpoint,veinMat,2,.00105)
    if(spec.lobes===5){
      const split=[endpoint[0]*.78,endpoint[1]*.83]
      vein(b,h,mesh,[endpoint[0]*.36,.34],split,veinMat,2,.00068)
    }
  }
}

function fruitBasis(h,axis){
  const ref=Math.abs(axis.y)>.94?h.vec(0,0,1):h.vec(0,1,0)
  const u=h.vec().crossVectors(axis,ref).normalize()
  const v=h.vec().crossVectors(axis,u).normalize()
  return {u,v}
}

function fruitProfile(kind,t){
  if(kind==='fig'){
    // A slender neck, rounded belly and flattened blossom eye.
    if(t<.105)return mix(.118,.214,t/.105)
    if(t<.248)return mix(.214,.468,(t-.105)/.143)
    if(t<.463)return mix(.468,.861,(t-.248)/.215)
    if(t<.605)return mix(.861,1,(t-.463)/.142)
    if(t<.76)return mix(1,.971,(t-.605)/.155)
    if(t<.9)return mix(.971,.748,(t-.76)/.14)
    if(t<.973)return mix(.748,.418,(t-.9)/.073)
    return mix(.418,.116,(t-.973)/.027)
  }
  if(t<.12)return mix(.359,.839,t/.12)
  if(t<.312)return mix(.839,1,(t-.12)/.192)
  if(t<.56)return mix(1,.887,(t-.312)/.248)
  if(t<.82)return mix(.887,.565,(t-.56)/.26)
  return mix(.565,.101,(t-.82)/.18)
}

function emitFruitBody(b,h,spec,compact){
  const {top,axis,radius,length,kind,mat,joint,birth,phase}=spec
  const {u,v}=fruitBasis(h,axis)
  const fig=kind==='fig'
  const sides=compact?(fig?4:6):16
  const ringCount=compact?(fig?3:4):fig?13:9
  const skin=fig?[h.paint(0x819547,0x899143,.33,h.pod),h.paint(0x88a04b,0x925c59,.28,h.pod),
    mat,h.paint(0x809342,0x632946,.215,h.pod)]:null
  const points=[],samples=[]
  const bend=fig?top.clone().sub(joint).negate():v.clone()
  bend.addScaledVector(axis,-bend.dot(axis)).normalize().multiplyScalar(radius*(fig?.111:.057))
  const centre=t=>top.clone().addScaledVector(axis,length*t).addScaledVector(bend,4*t*(1-t))
  for(let j=0;j<ringCount;j++){
    const t=j/(ringCount-1),r=radius*fruitProfile(kind,t)*(fig&&compact?1.26:1)
    const ringCenter=centre(t)
    const pigment=fig?skin[t<.102?0:t<.231?1:t<.757?2:3]:mat
    const slope=(fruitProfile(kind,Math.min(1,t+.015))-fruitProfile(kind,Math.max(0,t-.015)))/.03
    const ring=[]
    for(let i=0;i<sides;i++){
      const a=tau*i/sides+phase,radial=u.clone().multiplyScalar(Math.cos(a)).addScaledVector(v,Math.sin(a))
      const rib=Math.cos(6*a+t*(fig?.546:.47)+phase)
      ring.push(ringCenter.clone().addScaledVector(radial,r*(1+(fig?.038:.029)*rib)))
      const lean=4*(1-2*t)*bend.dot(radial)
      const n=radial.clone().addScaledVector(axis,-(radius*slope+lean)/length).normalize()
      const shade=.878+.157*Math.sin(t*pi)-.227*t+.049*Math.cos(3*a+phase)+(fig?.148:.046)*rib
      samples.push({n,pigment,t,shade})
    }
    points.push(ring)
  }
  const bottom=top.clone().addScaledVector(axis,length)
  // The fig eye replaces the tip fan. A pair of coplanar caps here
  // would alternate pixels when the camera moves past the stem.
  const refine=!compact,eye=fig&&refine
  if(eye)bottom.addScaledVector(axis,-radius*.066)
  const first=b.point(top,axis.clone().negate(),fig?skin[0]:mat,0,0,.98,joint,0,birth)
  b.point(bottom,axis,eye?h.paint(0x665438,0x522736,.33,h.pod):mat,1,0,eye?.42:.87,joint,0,birth)
  const pivots=[]
  closedRings(b,top,bottom,points,first,0,refine,(j,i,anchor)=>{
    const {n,pigment,t,shade}=samples[j*sides+i]
    const p=points[j][i]
    b.point(p,n,pigment,t,1-4*Math.abs(i/sides-.5),shade,joint,anchor?2:0,birth,anchor??joint)
    if(refine)pivots.push(anchor??p)
  })
  return {u,v,bottom,at:(t,a)=>{
    const angle=tau*a+phase,radial=u.clone().multiplyScalar(Math.cos(angle)).addScaledVector(v,Math.sin(angle))
    // Sample the actual shell triangles, including the phase-rotated seam.
    const z=clamp(t,0,.999999)*(ringCount-1),x=(a-Math.floor(a))*sides
    const j=Math.min(ringCount-2,Math.floor(z)),i=Math.floor(x),k=(i+1)%sides
    const fx=x-i,fz=z-j
    let p,n
    if(fx+fz<=1){
      const a0=points[j][i],a1=points[j][k],a2=points[j+1][i]
      p=a0.clone().multiplyScalar(1-fx-fz).addScaledVector(a1,fx).addScaledVector(a2,fz)
      n=h.vec().crossVectors(a1.clone().sub(a0),a2.clone().sub(a0)).normalize()
    }else{
      const a0=points[j][k],a1=points[j+1][k],a2=points[j+1][i]
      p=a1.clone().multiplyScalar(fx+fz-1).addScaledVector(a0,1-fz).addScaledVector(a2,1-fx)
      n=h.vec().crossVectors(a1.clone().sub(a0),a2.clone().sub(a0)).normalize()
    }
    if(n.dot(radial)<0)n.negate()
    const along=axis.clone().addScaledVector(n,-axis.dot(n)).normalize()
    const across=h.vec().crossVectors(axis,n).normalize()
    let anchor=p
    if(refine){
      const offset=j*sides
      const bary=(idx,a,b)=>pivots[idx].clone().multiplyScalar(1-a-b)
      anchor=fx+fz<=1?bary(offset+i,fx,fz).addScaledVector(pivots[offset+k],fx).addScaledVector(pivots[offset+sides+i],fz):
        bary(offset+sides+k,1-fz,1-fx).addScaledVector(pivots[offset+k],1-fz).addScaledVector(pivots[offset+sides+i],1-fx)
    }
    return {p,radial:n,normal:n,along,across,anchor}
  }}
}

// The strawberry sepals open over the shoulders, while a fig keeps
// three small bracts tight against the neck.
function fruitCalyx(b,h,spec,mat,compact,fig){
  const {top,axis,radius,birth,joint,phase}=spec
  const n=axis.clone().negate(),{u,v}=fruitBasis(h,n)
  const count=fig||compact?3:6
  const center=b.point(top,n,mat,0,0,.61,joint,0,birth)
  for(let i=0;i<count;i++){
    const a=phase+i*tau/count,dir=u.clone().multiplyScalar(Math.cos(a)).addScaledVector(v,Math.sin(a))
    const side=h.vec().crossVectors(n,dir)
    const length=radius*(fig?.248:1.104+.135*Math.sin(a*2.7+i))
    const curl=fig?-.502:.233+.213*Math.cos(3.71*i+phase)
    const tip=top.clone().addScaledVector(dir,length).addScaledVector(n,length*curl)
    const up=n.clone().addScaledVector(dir,-curl).normalize()
    if(compact){
      b.point(tip,up,mat,1,0,1.14,joint,0,birth)
      continue
    }
    const mid=top.clone().addScaledVector(dir,length*.539).addScaledVector(n,length*(fig?-.087:.158))
    const id=b.point(mid,up,mat,.47,0,1.11,joint,0,birth)
    b.point(tip,up,mat,1,0,1.17,joint,0,birth)
    for(const sign of [-1,1]){
      const q=mid.clone().addScaledVector(side,length*sign*(fig?.471:.279))
        .addScaledVector(n,-length*(fig?.161:.079))
      const face=up.clone().addScaledVector(side,sign*.582).normalize()
      const k=b.point(q,face,mat,.457,sign,.786,joint,0,birth)
      if(sign===1){
        b.triangle(center,id,k,0);b.triangle(k,id,id+1,0)
      }else{
        b.triangle(center,k,id,0);b.triangle(id,k,id+1,0)
      }
    }
  }
  if(compact)b.fan(center,count,0)
}

function fruitLink(b,h,joint,top,mat,birth,azimuth,width=.0025,arching=false){
  if(!arching){
    b.thread(joint,top,width,azimuth,mat,0,birth,.38,joint,joint)
    return
  }
  // An arch with a steep final tangent carries the fruit's weight.
  const path=[],radii=[]
  for(let i=0;i<=4;i++){
    const t=i/4,run=1-(1-t)**1.56
    const p=joint.clone().lerp(top,run)
    p.y=mix(joint.y,top.y,t)+width*12.7*t*(1-t)
    path.push(p)
    radii.push(width*(1.04-.397*t+.213*t**6))
  }
  b.stalk(path,radii,mat,0,3,birth,joint,joint)
}

function figFruit(b,h,spec,compact){
  const link=h.paint(0x6e8d42,0x553b31,.44,h.pod)
  fruitLink(b,h,spec.joint,spec.top,link,spec.birth,spec.azimuth,.0031,!compact)
  const shell=emitFruitBody(b,h,{...spec,kind:'fig'},compact)
  const calyx=h.paint(0x658a3a,0x476039,.5,h.pod)
  fruitCalyx(b,h,spec,calyx,compact,true)
  if(compact)return
  const speckle=h.paint(0x92a452,0x985e75,.22,h.pod)
  for(let i=0;i<11;i++){
    const t=.334+.497*((i*.42857+spec.phase)%1),theta=spec.phase+i*2.374
    const {p,radial,anchor}=shell.at(t,theta/tau),side=h.vec().crossVectors(spec.axis,radial).normalize()
    const a=p.clone().addScaledVector(side,-.00064),c=p.clone().addScaledVector(side,.00064)
    const apex=p.clone().addScaledVector(spec.axis,-.00122).addScaledVector(radial,.00027)
    const id=b.point(a,radial,speckle,t,-.2,.82,spec.joint,2,spec.birth,anchor)
    b.point(c,radial,speckle,t,.2,.9,spec.joint,2,spec.birth,anchor)
    b.point(apex,radial,speckle,t,0,1.04,spec.joint,2,spec.birth,anchor)
    b.triangle(id,id+1,id+2,2)
  }
}

function figBush(b,rng,h,variant,compact){
  const {vec,direction,step,paint,leaf,pod}=h
  const bark=paint(0x89927e,0x80694c,.24),twig=paint(0x9ca48b,0x806c49,.27)
  const leaves=[0x568b3e,0x6a9c49,0x78a54e,0x5c8e3c].map(c=>paint(c,0xb18a4d,.77,leaf))
  const veinMat=paint(0x8eae54,0x977642,.72,leaf)
  const offset=rng()*tau,leafSpecs=[],fruitSpecs=[]
  const birthUsed=[]
  const fruitBirth=()=>{
    let value=.19+rng()*.30
    while(birthUsed.some(x=>Math.abs(x-value)<.00025))value=.19+((value-.19+.0047)%.30)
    birthUsed.push(value);return value
  }
  for(let i=0;i<5;i++){
    const azimuth=offset+i*tau/5+(rng()-.5)*.20,d=direction(azimuth)
    const root=step(vec(0,-.012,0),d,.022+(i%2)*.026,0)
    const run=.507+.264*rng(),height=1.032+.503*rng(),phase=rng()*tau
    const path=[]
    for(let j=0;j<=6;j++){
      const t=j/6
      path.push(step(root,d,run*(.15*t+.85*t*t)+.038*Math.sin(t*14)*t,height*t+.028*Math.sin(pi*t*2+phase)*t,
        .079*Math.sin(t*8+phase)*t))
    }
    const scale=.94+.12*rng()
    const trunkR=.025*(.94+.14*rng())
    const trunkPath=compact?path.filter((_,j)=>j%2===0):path
    b.stalk(trunkPath,trunkPath.map((p,j)=>{
      const sample=compact?j*2:j
      return trunkR*(1-.82*sample/6)*(1+.055*Math.sin(sample*2.7+phase))
    }),bark,0,
      compact?3:5,-.2,root,root)
    for(let j=0;j<4;j++){
      const t=[.317,.49,.673,.816][j],node=pathPoint(path,t)
      const side=(j%2?1:-1),leafAngle=azimuth+side*(.66+.20*rng())+(rng()-.5)*.28
      const face=figFrame(h,leafAngle,.075+.37*Math.sin(phase*2+j*4.49),1.186*(rng()-.5))
      const base=step(node,direction(leafAngle),.035+.016*rng(),.012+.022*rng(),(rng()-.5)*.018)
      const length=(.38+.08*rng())*scale,width=(.34+.055*rng())*scale
      const lobes=(i+j+variant)%4===0?3:5
      const droop=(i+j)%2===0
      const spec={base,frame:face,length,width,lobes,fold:.012+.009*rng(),
        arch:droop?.018+.018*rng():-.008-.012*rng()}
      leafSpecs.push({spec,mat:leaves[(i+j)%leaves.length]})
      const petioleEnd=base
      const petiole=h.paint(0x628447,0x95623b,.38)
      b.thread(node,petioleEnd,.0018,leafAngle+pi*.5,petiole,0,-.2,.2,node,node)
      if(j===1||j===3){
        const paired=(i===1&&j===3)||(i===4&&j===1)
        const fruitCount=paired?2:1
        for(let q=0;q<fruitCount;q++){
          const across=direction(leafAngle+pi*.5)
          const offsetSide=paired?(q===0?-.053:.053):0
          const joint=node
          const fruitDir=direction(leafAngle+pi*.5)
          const top=joint.clone().addScaledVector(across,offsetSide).addScaledVector(d,.052+.008*rng())
            .addScaledVector(h.vec(0,1,0),.006+(rng()-.5)*.006-(paired&&q?.022:0))
          const axis=vec(.095*d.x,-1,.127+.082*d.z).addScaledVector(across,offsetSide*2.03).normalize()
          const radius=.035+.007*rng(),length=.091+.017*rng(),birth=fruitBirth(),phase=rng()*tau
          fruitSpecs.push({joint,top,axis,radius,length,birth,phase,azimuth:Math.atan2(fruitDir.z,fruitDir.x)})
        }
      }
    }
    // Cap each shoot with a pair of younger, outward-facing leaves.
    for(const sign of [-1,1]){
      const base=path[6],a=azimuth+.814*sign
      const spec={base,frame:figFrame(h,a,sign>0?.418+.384*Math.cos(phase):-.265,.63*Math.sin(i+sign)),length:(sign>0?.278:.315)*scale,
        width:(sign>0?.239:.247)*scale,lobes:3,arch:.039,fold:.018}
      leafSpecs.push({spec,mat:leaves[(i+2)%leaves.length]})
    }
    // The inside of the fork also carries leaves. These spread into the
    // gap between branches while fruit hangs outside the oldest axils.
    for(const j of [3,5]){
      const a=azimuth+Math.PI+(j===3?.48:-.66)
      const spec={base:path[j],frame:figFrame(h,a,.39*Math.cos(i+j)+.304,.514*Math.sin(j+phase)),
        length:(.356+.061*Math.cos(phase))*scale,width:.312*scale,lobes:5,arch:.041,fold:.018}
      leafSpecs.push({spec,mat:leaves[(i+j)%leaves.length]})
    }
    if(!compact){
      for(const j of [2,4]){
        const node=pathPoint(path,j/6),branchAz=azimuth+(j===2?-.92:.86),bd=direction(branchAz)
        const mark=b.mark(),twist=.032*Math.sin(phase+j*1.73)
        const tip=step(node,bd,.27+.075*Math.sin(phase+j),.085+.065*Math.cos(phase+j*.81),twist)
        const mid=node.clone().lerp(tip,.53).addScaledVector(h.vec(0,1,0),.025)
        b.stalk([node,mid,tip],[.009,.005,.0013],twig,1,4,-.2,node,node)
        const leafAngle=branchAz+(j===2?-.58:.61),leafRoot=step(tip,direction(leafAngle),.034,.015)
        const leafSpec={base:leafRoot,frame:figFrame(h,leafAngle,.18-.255*Math.sin(phase*3+j),.65*Math.cos(phase)),length:.34,width:.31,
          lobes:5,fold:.018,arch:.029,tier:1}
        emitFigLeaf(b,h,leafSpec,false,leaves[(i+j+1)%leaves.length],veinMat)
        emitFigLeaf(b,h,{...leafSpec,base:mid,frame:figFrame(h,leafAngle+2.013,-.27,.53*Math.cos(i+j)),
          length:.273,width:.205},false,leaves[(i+j+3)%leaves.length],veinMat)
        const petioleMat=paint(0x75914c,0x95623b,.38)
        b.thread(tip,leafRoot,.0018,leafAngle+pi*.5,petioleMat,1,-.2,.2,node,node)
        b.attach(mark,1,node);b.attach(mark,2,node)
      }
    }
  }
  for(const {spec,mat} of leafSpecs)emitFigLeaf(b,h,spec,compact,mat,veinMat)
  const fruitMat=h.paint(0x899d4a,0x79385d,.19,pod)
  for(const spec of fruitSpecs){
    spec.mat=fruitMat
    figFruit(b,h,spec,compact)
  }
}

function strawberryLeaf(b,h,spec,compact,mat){
  const {base,frame,length,width,fold,arch}=spec
  if(compact){
    meshBlade(b,h,base,frame,length*1.116,width*1.264,strawberryLeafSimple,mat,0,base,fold,arch,false)
    return
  }
  // Opposite teeth grow on successive arcs. Each lateral rib runs
  // from the midrib to the margin, with the same UVs as the vein map.
  const {normal,forward,side}=frame
  const steps=14,rows=[]
  for(let i=0;i<=steps;i++){
    const t=i/steps,lift=Math.sin(pi*t)
    const w=width*(.015+.536*lift**.517)*(.754+.387*t)
    const arc=arch*lift
    const spine=base.clone().addScaledVector(forward,length*t).addScaledVector(normal,arc)
    const face=normal.clone().addScaledVector(forward,-arch*pi*Math.cos(pi*t)/length).normalize()
    const row=[]
    for(const edge of [-1,-.5,0,.5,1]){
      const e=Math.abs(edge),tooth=i%2?.089:-.064
      const curl=.215+.071*Math.sin(i*1.41+edge)
      const reach=w*(1+tooth*e+.038*edge*Math.sin(i*.545))
      const q=spine.clone().addScaledVector(side,reach*edge)
        .addScaledVector(normal,-e*reach*curl+fold*lift*(1-e*e)*.292)
        .addScaledVector(forward,(.209+tooth)*w*e)
      const n=face.clone().addScaledVector(side,edge*(curl+.247)).normalize()
      row.push({q,n,t,edge,shade:(.73+.371*t+.062*tooth)*(1.203-.329*e)})
    }
    rows.push(row)
  }
  // Mid LOD keeps every other station and just the midrib and edges.
  // A vertex in the centre of a cell lands on its actual diagonal.
  for(let i=0;i<=steps;i++){
    const first=b.mark()
    for(let j=0;j<5;j++){
      const {q,n,t,edge,shade}=rows[i][j]
      let anchor
      if(i%2||j%2){
        const a=rows[i-i%2][j+j%2],c=rows[i+i%2][j-j%2]
        anchor=a.q.clone().lerp(c.q,.5)
      }else if(i>0&&j<4){
        const k=first+j
        b.coarseTriangle(k-10,k-8,k)
        b.coarseTriangle(k,k-8,k+2)
      }
      b.point(q,n,mat,t,edge,shade,base,anchor?2:0,-.2,anchor??base)
    }
    if(i)b.strip(first,5,2)
  }
}

function strawberryFruit(b,h,spec,compact){
  const link=h.paint(0x6d9c3d,0x477b32,.49,h.pod)
  fruitLink(b,h,spec.joint,spec.top,link,spec.birth,spec.azimuth,.00179,!compact)
  const shell=emitFruitBody(b,h,{...spec,radius:spec.radius*(compact?1.221:1),kind:'strawberry'},compact)
  const calyx=h.paint(0x92ad38,0x76a129,.52,h.pod)
  fruitCalyx(b,h,spec,calyx,compact,false)
  if(compact)return
  const seedMat=h.paint(0xeee7c2,0xffe6a3,.17,h.pod),rim=h.paint(0xb3b76d,0x8d2113,.18,h.pod)
  for(let i=0;i<58;i++){
    const jitter=(Math.sin((i+1)*12.9898+spec.seedPhase*78.233)*43758.5453)%1
    const noise=jitter<0?jitter+1:jitter
    // Narrow the spacing on the broad shoulders. Less angular jitter
    // keeps the pale seeds apart even on the smallest berries.
    const u=(i+.5+(noise-.5)*.45)/58
    const t=.108+.789*(1-Math.sqrt(1-.902*u))/.687
    const theta=spec.seedPhase+i*2.39996323+(noise-.5)*.277
    const {p,normal,along,across,anchor}=shell.at(t,theta/tau)
    // A golden centre and a shaded, tapered socket share one surface.
    const width=.00126*(.859+.285*noise),half=.00184*(.885+.256*noise)
    const id=b.mark()
    for(const [x,y,z,light] of [[-.27,-1,.00015,.61],[-1,-.29,.00019,.414],[-.67,.54,.00021,.883],
      [0,1,.00027,1.11],[.78,.347,.00019,.937],[.869,-.54,.00017,.407],[.076,.062,.00041,1.432]]){
      const q=p.clone().addScaledVector(across,width*x).addScaledVector(along,half*y)
        .addScaledVector(normal,z)
      const n=normal.clone().addScaledVector(across,-.457*x).addScaledVector(along,-.378*y).normalize()
      b.point(q,n,light>.81?seedMat:rim,t,x*.64,light,spec.joint,2,spec.birth,anchor)
    }
    for(let k=0;k<6;k++)b.triangle(id+6,id+k,id+(k+1)%6,2)
  }
}

function strawberryFlower(b,h,spec,compact){
  const {vec,paint,flower}=h
  const petalColors=[0xfaf8e9,0xfffcf4,0xf5edcf].map(c=>paint(c,0xd7b984,.72,flower))
  const pollen=paint(0xffb120,0xf4a523,.7,flower),simple=compact
  const flowerRadius=spec.birth>.5?.021:.025
  const normal=vec(Math.cos(spec.azimuth)*.44,1,Math.sin(spec.azimuth)*.41).normalize(),center=spec.center.clone()
  const {u,v}=fruitBasis(h,normal)
  for(let i=0;i<5;i++){
    const a=tau*i/5+spec.phase,d=u.clone().multiplyScalar(Math.cos(a)).addScaledVector(v,Math.sin(a))
    if(simple){
      const side=vec().crossVectors(normal,d).normalize(),mat=petalColors[i%petalColors.length]
      const p0=center.clone().addScaledVector(d,.002)
      const p1=center.clone().addScaledVector(d,flowerRadius*.79).addScaledVector(side,-flowerRadius*.23)
      const p2=center.clone().addScaledVector(d,flowerRadius*.79).addScaledVector(side,flowerRadius*.23)
      const id=b.point(p0,normal,mat,0,-.8,.78,center,0,spec.birth,center)
      b.point(p1,normal,mat,.9,-1,1.02,center,0,spec.birth,center)
      b.point(p2,normal,mat,.9,1,1.02,center,0,spec.birth,center)
      b.triangle(id,id+1,id+2,0)
    }else b.petal(center,d,normal,flowerRadius,petalColors[i%petalColors.length],0,spec.birth,center,false)
  }
  const id=b.point(center.clone().addScaledVector(normal,.0035),normal,pollen,.5,0,1.06,center,0,spec.birth,center)
  const pollenCount=compact?3:10
  for(let i=0;i<pollenCount;i++){
    const a=tau*i/pollenCount,r=i%2?.0052:.00648
    const p=center.clone().addScaledVector(u,r*Math.cos(a)).addScaledVector(v,r*Math.sin(a))
    b.point(p,normal,pollen,.44,0,.86,center,0,spec.birth,center)
  }
  b.fan(id,pollenCount,0)
}

function strawberry(b,rng,h,variant,compact){
  const {vec,direction,step,paint,leaf}=h
  const crown=vec(0,.014,0),offset=rng()*tau
  const leafMats=[0x4b913f,0x63a44a,0x75ad50,0x599241].map(c=>paint(c,0xb18a48,.78,leaf))
  const petiole=paint(0x628b3f,0x9a7138,.47)
  b.stalk([vec(0,-.003,0),crown],[.009,.0054],petiole,0,compact?3:6)
  const leafSpecs=[],runnerSpecs=[],fruitSpecs=[],flowerSpecs=[]
  for(let i=0;i<5;i++){
    const az=offset+i*tau/5+(rng()-.5)*.26,d=direction(az)
    const end=step(crown,d,.063+.028*rng(),.099+.032*rng(),(rng()-.5)*.014)
    if(compact)b.thread(crown,end,.0021,az+pi*.5,petiole,0,-.2,.24,crown,crown)
    else{
      const path=Array.from({length:6},(_,j)=>{
        const t=j/5
        return crown.clone().lerp(end,t).addScaledVector(vec(0,1,0),.09*t*(1-t))
      })
      b.stalk(path,path.map((_,j)=>.0031-.00034*j),petiole)
    }
    const petioleEnd=end.clone().addScaledVector(d,.014)
    const centers=[
      {p:petioleEnd.clone(),az,scale:1.04},
      {p:petioleEnd.clone().addScaledVector(d,-.014).addScaledVector(direction(az-pi*.5),.016),az:az-1.18,scale:.84},
      {p:petioleEnd.clone().addScaledVector(d,-.014).addScaledVector(direction(az+pi*.5),.016),az:az+1.18,scale:.84}
    ]
    for(let q=0;q<3;q++){
      const item=centers[q],tilt=q===0?.389+.413*Math.sin(az*1.7):.234+.216*Math.sin(item.az*2.3)
      const frame=figFrame(h,item.az,tilt,.441*Math.sin(az+q*2.56))
      const base=item.p
      b.thread(end,base,.0015,item.az+pi*.5,petiole,0,-.2,.24,end,end)
      leafSpecs.push({base,frame,length:(.09+.014*rng())*item.scale,
        width:(.073+.01*rng())*item.scale,fold:.009+.005*rng(),
        arch:q===0?.015+.013*rng():.011+.008*rng(),
        mat:leafMats[(i+q)%leafMats.length]})
    }
  }
  // Two stolons hug the soil and finish in small daughter rosettes.
  for(let i=0;i<2;i++){
    const az=offset+(i===0?-.84:2.33)+(rng()-.5)*.3,d=direction(az)
    const length=.17+.04*rng(),lift=.019+.009*rng(),phase=rng()*tau,path=[]
    for(let j=0;j<=4;j++){
      const t=j/4
      const rise=-crown.y*t+lift*4*t*(1-t)-.00085*t*t*t+.0016*Math.sin(t*7+phase)*t*(1-t)
      path.push(step(crown,d,length*(.18*t+.82*t*t),rise,
        .006*Math.sin(t*4+phase)*t))
    }
    runnerSpecs.push({path,az,d,length})
    const tip=path.at(-1)
    const daughterAngles=[az-.73,az,az+.73]
    for(let q=0;q<3;q++){
      const frame=figFrame(h,daughterAngles[q],q===1?.782:.418,(q-1)*.243),base=tip
      leafSpecs.push({base,frame,length:.043,width:.031,fold:.005,arch:q===1?.003:-.002,
        mat:leafMats[(q+i)%leafMats.length]})
    }
  }
  const birthUsed=[]
  const fruitBirth=()=>{
    let value=.19+rng()*.30
    while(birthUsed.some(x=>Math.abs(x-value)<.00025))value=.19+((value-.19+.0047)%.30)
    birthUsed.push(value);return value
  }
  for(let i=0;i<5;i++){
    const az=offset+i*2.39996323+(rng()-.5)*.32,d=direction(az)
    const joint=step(crown,d,.105+.022*rng(),.087+.021*rng(),(rng()-.5)*.018)
    const out=d.clone().multiplyScalar(.789).addScaledVector(vec(0,0,1),.211).normalize()
    const top=joint.clone().addScaledVector(out,.031+.008*rng()).addScaledVector(vec(0,1,0),-.004)
    const axis=vec(.186*d.x,-1,.127+.218*d.z).normalize()
    fruitSpecs.push({joint,top,axis,radius:.025+.0027*rng(),length:.0505+.0081*rng(),birth:fruitBirth(),
      phase:rng()*tau,seedPhase:rng()*tau,azimuth:az})
  }
  for(let i=0;i<2;i++){
    const az=offset+i*2.39996323+.73,d=direction(az)
    const joint=step(crown,d,.069+.03*rng(),.134+.024*rng(),(rng()-.5)*.014)
    const center=joint.clone().addScaledVector(d,.012).addScaledVector(vec(0,1,0),.027)
      .addScaledVector(vec(0,0,1),.018)
    flowerSpecs.push({joint,center,phase:rng()*tau,azimuth:az,birth:i===0?.31:.724})
  }
  // Render the authored scaffold after all random decisions have been made.
  for(const {path} of runnerSpecs){
    const runnerPath=compact?path.filter((_,j)=>j%2===0):path
    b.stalk(runnerPath,runnerPath.map((p,j)=>.0032-.00235*(compact?j*2:j)/4),petiole,0,
      compact?3:4,-.2,path[0],path[0])
  }
  for(const spec of leafSpecs)strawberryLeaf(b,h,spec,compact,spec.mat)
  const fruitMat=h.paint(0xcad069,0xe50719,.185,h.pod)
  const fruitBranchMat=paint(0x628d3c,0x81713f,.39)
  for(const spec of fruitSpecs){
    if(compact)b.thread(crown,spec.joint,.00125,spec.azimuth+pi*.5,fruitBranchMat,0,-.2,.26,crown,crown)
    else{
      const path=Array.from({length:7},(_,j)=>{
        const t=j/6
        return crown.clone().lerp(spec.joint,t).addScaledVector(vec(0,1,0),.051*t*(1-t))
      })
      b.stalk(path,path.map((_,j)=>.00275-.000173*j),fruitBranchMat,0,4,-.2,crown,crown)
    }
    spec.mat=fruitMat;strawberryFruit(b,h,spec,compact)
  }
  for(const spec of flowerSpecs){
    const stalkMat=paint(0x65903c,0x927342,.5)
    if(compact)b.thread(crown,spec.joint,.00155,spec.azimuth+pi*.5,stalkMat,0,-.2,.3,crown,crown)
    else b.stalk([crown,step(crown,direction(spec.azimuth),.038,.052),spec.joint],
      [.0028,.0021,.0012],stalkMat,0,3,-.2,crown,crown)
    b.thread(spec.joint,spec.center,.0014,spec.azimuth+pi*.5,stalkMat,0,-.2,.2,spec.joint,spec.joint)
    strawberryFlower(b,h,spec,compact)
  }
}

export function fruitGardenShape(name,b,rng,h,variant,compact=false){
  if(name==='fig')return figBush(b,rng,h,variant,compact)
  if(name==='strawberry')return strawberry(b,rng,h,variant,compact)
  throw new RangeError(`Unknown fruit garden plant: ${name}`)
}
