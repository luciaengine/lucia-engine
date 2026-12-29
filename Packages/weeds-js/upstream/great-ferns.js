// Sail-like crowns, forked fronds and compound leaflets. All four distance
// ranges start from the same few arches. Sampling them never advances the
// plant's random stream, even when whole branches become a single fold.
const pi=Math.PI,tau=2*pi
const wave=(a,b)=>Math.sin(7.71*a+b*2.83)
const v=(p,d,x,n,y=0)=>p.clone().addScaledVector(d,x).addScaledVector(n,y)

function arch(h,origin,angle,run,rise,bow,sway,roll,count){
  const d=h.direction(angle),s=h.across(d),path=[],frames=[]
  for(let i=0;i<=count;i++){
    const t=i/count,k=.21+.79*t
    const point=h.step(origin,d,t*k*run,t*(rise+bow*(1-t*t)),sway*t*t*(2-t))
    const tangent=h.step(h.vec(),d,run*(.21+1.58*t),rise+bow*(1-3*t*t),sway*t*(4-3*t)).normalize()
    const side=s.clone().addScaledVector(tangent,-s.dot(tangent)).normalize()
    side.applyAxisAngle(tangent,roll*t*(1.71-.71*t)+.104*Math.sin(7*t+angle))
    const up=h.vec().crossVectors(side,tangent).normalize()
    path.push(point)
    frames.push({point,tangent,side,up,t})
  }
  return {path,frames}
}

// Attach the blade to the straight span between the two rendered
// stem rings, even when the original arch had a sample between them.
function onStem(path,i,offset=0){
  const first=i-i%2,last=Math.min(first+2,path.length-1)
  return path[first].clone().lerp(path[last],(i-first+offset)/(last-first))
}

// Each pair at distance is four triangles. A narrow, common base joins
// along the rachis. The gaps between pointed tips survive the reduction.
function plume(b,frames,start,radius,mat,curve,light=1){
  for(let i=start;i<frames.length-1;i++){
    const {point,side,up,tangent}=frames[i],next=frames[i+1].point
    const t=(i+.45-start)/(frames.length-1-start),w=radius*curve(t)
    const forward=.094+t*t*.649
    const k=b.point(point,up,mat,0,0,.92*light,point,0,-.2)
    b.point(next,up,mat,.05,0,1.08*light,next,0,-.2)
    for(const s of [-1,1]){
      const len=w*((i+(s>0))%2?.889:1.04)/Math.hypot(1,forward)
      const n=up.clone().addScaledVector(side,s*.31).normalize()
      const a=point.clone().lerp(next,s>0?.067:.18)
      const p=v(a,side,s*len,tangent,len*forward)
      const q=point.clone().lerp(next,s>0?.637:.764)
      const r=v(q,side,s*len*.66,tangent,len*forward*.74)
      r.addScaledVector(up,-.091*len)
      const id=b.point(p,n,mat,.91,s,light*(.99+.17*t),point,0,-.2)
      b.point(r,n,mat,.61,s*.54,light*(.71+.28*t),next,0,-.2)
      b.triangle(k,id,id+1,0);b.triangle(k,id+1,k+1,0)
    }
  }
}

// Narrow opposing lobes along the rachis of a single ostrich pinna.
// The outer points unfold in two steps. The central keel, its attachment
// and the whole length of the pinna are already present in the far mesh.
function featherlet(b,base,d,across,up,len,width,mat,tone,birth,seed){
  const fold=.216+.092*wave(seed,5),flute=.14*wave(seed,8)
  const tip=v(base,d,len,up,-len*(.117+.081*wave(seed,1)))
  tip.addScaledVector(across,width*(.45+.53*wave(1,seed)))
  const mid=v(base,d,len*.43,up,width*.38)
  const k=b.point(base,up,mat,0,0,tone*.72,base,0,birth)
  b.point(mid,up,mat,.43,0,tone*1.14,base,0,birth)
  b.point(tip,up.clone().addScaledVector(d,.27).normalize(),mat,1,0,tone*1.12,base,0,birth)
  for(const s of [-1,1]){
    const reach=width*(1+s*.133*wave(seed,4))
    const face=up.clone().addScaledVector(across,s*.59-flute).normalize()
    const edge=v(mid,across,reach*s*.837,up,reach*(flute*s-fold))
    const a=b.point(edge,face,mat,.43,s*.837,tone*.91,base,0,birth)
    b.triangle(k,k+1,a,0)
    b.triangle(k+1,k+2,a,0)
    for(let i=0;i<2;i++){
      const left=i?edge:base,right=i?tip:edge,lo=i?a:k,hi=i?k+2:a
      const u=i?.414:.566
      const origin=left.clone().lerp(right,u)
      const breadth=i?.372:.429
      const lobe=v(origin,across,s*reach*breadth,d,reach*.32)
      lobe.addScaledVector(up,reach*.153*wave(seed,s+i))
      const t=i?.666:.243
      const id=b.point(lobe,face,mat,t,s,tone*(1.021+.089*wave(seed,s+i)),base,1,birth,origin)
      b.triangle(lo,id,hi,1)
      if(len<.074)continue
      for(const front of [true,false]){
        const seat=(front?left:right).clone().lerp(lobe,.39)
        const extra=v(seat,across,reach*s*(i&&!front?.265:.42),d,reach*.27)
        const j=b.point(extra,face,mat,t+(front?-.137:.119),s,tone*1.09,base,2,birth,seat)
        b.triangle(front?lo:hi,id,j,2)
      }
    }
  }
}

// A folded, asymmetric pinna. The ribs stay substantial even when seen
// edge-on. Extra lobes rejoin the edge as their detail range runs out.
function quill(b,base,d,across,up,len,width,mat,tone,birth,seed,lobes){
  const fold=.215+.109*wave(seed,5),flute=.13*wave(seed,8)
  const tip=v(base,d,len,up,-len*(.13+.14*wave(seed,1)))
  tip.addScaledVector(across,width*(.26+.26*wave(1,seed)))
  const mid=v(base,d,len*.406,up,width*.38)
  const k=b.point(base,up,mat,0,0,tone*.73,base,0,birth)
  b.point(mid,up,mat,.406,0,tone*1.14,base,0,birth)
  b.point(tip,up.clone().addScaledVector(d,.27).normalize(),mat,1,0,tone*1.11,base,0,birth)
  for(const s of [-1,1]){
    const reach=width*(1+s*.12*wave(seed,4))
    const face=up.clone().addScaledVector(across,s*.44-flute).normalize()
    const edge=v(mid,across,reach*s,up,reach*(flute*s-fold))
    const end=edge.clone().lerp(tip,.64).addScaledVector(across,.23*s*reach)
    const a=b.point(edge,face,mat,.406,s,tone*.89,base,0,birth)
    // The keel and its folded faces survive at all distances. The
    // shoulder retreats onto the tip edge instead of losing every other leaf.
    b.point(end,face,mat,.79,s*.67,tone,base,1,birth,edge.clone().lerp(tip,.64))
    b.triangle(k,k+1,a,0)
    b.triangle(k+1,k+2,a,0)
    b.triangle(a,a+1,k+2,1)
    if(!lobes)continue
    for(let i=0;i<3;i++){
      const left=i===0?base:i===1?edge:end,right=i===0?edge:i===1?end:tip
      const t=[.23,.61,.89][i],scale=i===2?.32:.56
      const p=left.clone().lerp(right,.5)
      const lobe=v(p,across,s*scale*reach,d,reach*.25)
      lobe.addScaledVector(up,reach*.061*wave(seed,i))
      const id=b.point(lobe,face,mat,t,s,tone*(1.01+.12*wave(seed,s+i)),base,2,birth,p)
      b.triangle(i===0?k:a+i-1,id,i===2?k+2:a+i,2)
    }
  }
}

function crozier(b,h,angle,scale,stem,bud){
  const d=h.direction(angle),o=h.step(h.vec(),d,.026,0)
  const neck=h.step(o,d,.085*scale,.72*scale)
  const path=[o,h.step(o,d,.022,.19*scale),h.step(o,d,.077,.49*scale),neck]
  const widths=[.016,.013,.012,.014]
  // Use the pitch of a tightening spiral to keep the rolled tip clear.
  const radius=.093*scale
  for(let j=1;j<=20;j++){
    const t=j/20,a=t*tau*1.42,r=radius*(1-.82*t)
    path.push(h.step(neck,d,radius-r*Math.cos(a),r*Math.sin(a)))
    widths.push((.014+.008*Math.sin(pi*t))*scale)
  }
  b.stalk(path,widths,stem,1,5)
  for(let j=5;j<22;j++){
    const q=path[j],a=(j-3)*tau*1.42/20
    const tip=h.step(q,d,-Math.cos(a)*.033*scale,Math.sin(a)*.033*scale,(j%2?1:-1)*.018)
    b.stalk([q,tip],[.009,.0032],bud,2,4,-.2,o,o)
  }
}

const feather=t=>.036+.98*Math.pow(Math.sin(pi*(t*.94+.06)),.76)*(.53+.81*t)
function ostrich(b,rng,h,variant,compact){
  const greens=[0x376f33,0x528934,0x6a9c3d,0x87b747].map((c,i)=>h.paint(c,[0x905028,0xa7762c,0xbd8736,0xc79946][i],.71,1))
  const stem=h.paint(0x97ad54,0xc08b43,.37),amber=h.paint(0x91582e,0x673d22,.31,2)
  const count=9+variant,offset=rng()*tau
  for(let i=0;i<count;i++){
    const angle=offset+2.39996*i+.39*(rng()-.5),inner=i/(count-1)
    const run=(1.174-.757*inner)*(.84+.27*rng())
    const rise=(.59+1.078*inner)*(.944+.131*rng())
    const bow=1.28-.8*inner+.261*rng(),sway=(rng()-.5)*.436,roll=(rng()-.5)*.97
    const radius=(.209+.042*rng())*(1-.22*inner),phase=rng()*tau
    const green=greens[Math.min(3,Math.floor(inner*2.37+rng()*.92))]
    const root=h.step(h.vec(),h.direction(angle),.066*(1-.64*inner),-.021)
    const n=compact?18:32
    const {frames,path}=arch(h,root,angle,run,rise,bow,sway,roll,n)
    if(compact){
      b.stalk([root,path[3]],[.018,.012],stem)
      plume(b,frames,3,radius,green,feather)
      continue
    }
    const nodes=path.filter((_,j)=>!(j%2))
    b.stalk(nodes,nodes.map((p,j)=>.0145-.012*(j*2/n)),stem)
    for(let j=6;j<n;j++){
      const {side,up,tangent,t}=frames[j],u=(j-5)/(n-5)
      const w=radius*feather(u),spacing=path[j].distanceTo(path[j+1])
      for(const s of [-1,1]){
        const q=phase+j+.24*s
        const base=onStem(path,j,s>0?.033:.264+.13*wave(q,2))
        const dir=side.clone().multiplyScalar(s).addScaledVector(tangent,.1+.73*u*u+.072*wave(q,1))
          .addScaledVector(up,.17+.13*wave(q,6)).normalize()
        const across=h.vec().crossVectors(dir,up).normalize().multiplyScalar(s)
        const face=h.vec().crossVectors(across,dir).normalize().multiplyScalar(s)
        const span=w*(.98+.057*wave(q,3))
        const breadth=Math.min(span*.265,spacing*(.514+.098*u))
        featherlet(b,base,dir,across,face,span,breadth,green,
          (.826+.29*t)*(1+.074*wave(q,8)),.109+.349*t+.039*wave(phase,1),q)
      }
    }
    const last=frames[n-1]
    quill(b,onStem(path,n-1),last.tangent,last.side,last.up,.102,.017,green,1.18,.5,phase,true)
  }

  // The shorter fertile fronds remain clustered inside the green vase.
  for(let i=0;i<3;i++){
    const angle=offset-.41+i*2.13,d=h.direction(angle),p=h.step(h.vec(),d,.025,0)
    const q=h.step(p,d,.081,.485+.119*i),end=h.step(q,d,.064,.387-.022*i,.046)
    if(compact)b.stalk([p,q,end],[.009,.034,.012],amber)
    else{
      b.stalk([p,q,end],[.009,.007,.002],amber)
      for(let j=0;j<21;j++){
        const t=j/21,a=q.clone().lerp(end,t)
        const tip=h.step(a,h.direction(angle+j*2.43),.059*(1-.48*t),.046)
        b.stalk([a,tip],[.012,.003],amber,j%2,3)
      }
    }
  }
  if(!compact)crozier(b,h,offset-1.42,1.17+.12*variant,stem,greens[3])
}

// A branch inherits the arch's local frame. Both ranks of pinnules share
// that frame, including on the folded back of a descending frond.
function branch(b,h,base,dir,normal,span,radius,bend,n,mat,stem,seed,compact,round,tier){
  const count=compact?3:n,side=h.vec().crossVectors(dir,normal).normalize()
  const frames=[],path=[]
  for(let i=0;i<=count;i++){
    const t=i/count,p=v(base,dir,t*span,normal,bend*t*(.64-t))
    p.addScaledVector(side,span*.066*t*t*wave(seed,2))
    const tangent=v(dir,normal,bend*(.64-2*t)/span,side,.132*t*wave(seed,2)).normalize()
    const z=side.clone().addScaledVector(tangent,-side.dot(tangent)).normalize()
    const up=h.vec().crossVectors(z,tangent).normalize()
    frames.push({point:p,side:z,tangent,up,t})
    path.push(p)
  }
  const outline=t=>.045+Math.sin(pi*(.19+.81*t))**.61*(round?1:1.13-.51*t)
  if(compact){
    plume(b,frames,0,radius*(round?.965:.85),mat,outline,.96)
    return path
  }
  const nodes=path.filter((_,j)=>!(j%2)||j===count)
  b.stalk(nodes,nodes.map((p,j)=>.0047-.0034*j/(nodes.length-1)),stem,tier,3,-.2,base)
  for(let j=1;j<count;j++){
    const {side,up,tangent,t}=frames[j]
    const len=radius*outline(t),level=Math.max(tier,(j+1)%2)
    for(const s of [-1,1]){
      const q=seed+j+.28*s
      const start=onStem(path,j,s>0?.051:.24+.131*wave(q,7))
      const d=side.clone().multiplyScalar(s).addScaledVector(tangent,.31+t*.48+.087*wave(q,3))
        .addScaledVector(up,.17+.14*wave(q,1)).normalize()
      const a=h.vec().crossVectors(d,up).normalize().multiplyScalar(s)
      const face=h.vec().crossVectors(a,d).normalize().multiplyScalar(s)
      const width=Math.min(len*(round?.317:.27),span/count*(round?.503:level?.356:.513))
      if(tier||!level){
        // The entire subsidiary branch, including its buds, retracts
        // towards one fork. It cannot leave a detached ring of leaves.
        const hinge=tier?base:start,m=round?.38:.44
        const length=len*(1+.118*wave(q,4)),shade=1+.125*wave(q,7)
        const end=v(start,d,length,up,-length*(.11+.074*wave(q,1)))
        end.addScaledVector(a,width*.279*wave(q,2))
        const mid=v(start,d,length*m,up,width*.246)
        const k=b.point(start,face,mat,0,0,.74*shade,hinge,tier,-.2)
        b.point(end,v(face,d,.23,up).normalize(),mat,1,0,1.112*shade,hinge,tier,-.2)
        for(const z of [-1,1]){
          const edge=v(mid,a,width*z,up,width*(.106*z*wave(q,2)-.241))
          const n=v(face,a,z*.47,up).normalize()
          const id=b.point(edge,n,mat,m,z,.984*shade,hinge,tier,-.2)
          b.triangle(k,id,k+1,tier)
          // Round off the shoulders and fold the tip back towards the
          // rachis. All points on a secondary use that branch's hinge.
          for(const basal of [true,false]){
            const u=basal?.593:.549
            const t=basal?m*u:m+(1-m)*u
            const p=basal?start.clone().lerp(edge,u):edge.clone().lerp(end,u)
            const extension=round?(basal?.283:.407):(basal?.363:.269)
            const lip=v(p,a,z*extension*width,up,-width*.069)
            const lod=tier||(!round&&basal?1:2)
            const j=b.point(lip,n,mat,t,z*.863,shade*(basal?.946:1.027),hinge,lod,-.2,tier?base:p)
            b.triangle(id,j,basal?k:k+1,lod)
          }
        }
      }else{
        quill(b,start,d,a,face,len*(1+.068*wave(q,8)),width,mat,
          (.94+.14*t)*(1+.093*wave(q,4)),.112+t*.225,q,!round&&j<count-1)
      }
    }
  }
  const end=frames[count-1],len=span/count*1.72
  if(!tier)quill(b,onStem(path,count-1),end.tangent,end.side,end.up,len,len*(round?.31:.21),mat,1.14,.28,seed,false)
  return path
}

function crosierSpray(b,h,root,angle,height,seed,stem,spore,compact){
  const count=compact?5:12
  const {path,frames}=arch(h,root,angle,.24,height,.31,.16,.3,count)
  b.stalk(path,path.map((p,i)=>.01-.007*i/count),stem)
  for(let i=compact?4:9;i<=count;i++){
    const {point,side,tangent,up}=frames[i],t=i/count
    for(const s of [-1,1]){
      const len=(1.16-t)*.36
      const tip=v(point,side,s*len,tangent,.095+.02*wave(i,seed))
      if(compact)b.stalk([point,tip],[.024,.016],spore)
      else{
        b.stalk([point,tip],[.006,.002],stem)
        for(let j=0;j<9;j++){
          const base=point.clone().lerp(tip,j/9)
          const axis=up.clone().applyAxisAngle(tip.clone().sub(point).normalize(),j*2.39+seed)
          const q=v(base,axis,.022*(1.15-.04*j),tangent,.021)
          b.stalk([base,q],[.009,.004],spore,j%3===0?0:1,3)
          const end=v(q,axis,.007,tangent,.006)
          const apex=b.point(end,axis,spore,1,0,1.26,base,2,-.2)
          const lateral=h.vec().crossVectors(tangent,axis).normalize()
          b.point(v(q,lateral,-.007,axis),axis,spore,.68,-1,1.04,base,2,-.2)
          b.point(v(q,lateral,.007,axis),axis,spore,.68,1,1.04,base,2,-.2)
          b.point(v(q,tangent,-.006,axis,-.006),tangent.clone().negate(),spore,.38,0,.93,base,2,-.2)
          b.fan(apex,3,2)
        }
      }
    }
  }
}

function compound(b,rng,h,variant,compact,royal){
  const colors=royal?[0x326746,0x458456,0x5d9950,0x83a748]:[0x47692d,0x577e34,0x75943b,0x96a849]
  const greens=colors.map((c,i)=>h.paint(c,[0x8c4127,0xa35c28,0xb67c32,0xc99646][i],royal?.61:.69,1))
  const stem=h.paint(royal?0xa16849:0x9d9250,0x8a4928,.38),spore=h.paint(0xba6d35,0x6a3625,.38,2)
  const offset=rng()*tau,count=royal?6+(variant%2):3+(variant%2)
  for(let i=0;i<count;i++){
    const u=i/(count-1),angle=offset+2.4*i+(rng()-.5)*.49
    const base=h.step(h.vec(),h.direction(angle),royal?.086:.118+.063*i,-.023)
    const phase=rng()*tau,run=(royal?1.26-.66*u:1.03-.3*u)*(.9+.21*rng())
    const rise=(royal?.822+.81*u:.873+.53*u)*(.96+.107*rng())
    const bow=royal?1.19-.5*u+.19*rng():1.361+.169*rng()
    const roll=(rng()-.5)*.69,sway=(rng()-.5)*.37
    const green=greens[Math.min(3,Math.floor(u*1.83+1.24*rng()))]
    const {path,frames}=arch(h,base,angle,run,rise,bow,sway,roll,14)
    const shaft=compact?path.filter((_,j)=>!(j%2)):path
    b.stalk(shaft,shaft.map((p,j)=>.015-.012*j/(shaft.length-1)),stem)
    const first=royal?4:6
    for(let i=first;i<14;i++){
      const {point,side,tangent,up}=frames[i],t=(i-first)/(14-first)
      const tier=(i-first)%2?(royal?1:2):0
      if(compact&&tier)continue
      const span=(royal?.376:.604)*(.985+.093*wave(phase,i))*(royal?1-.67*t*t:1-.819*t)
      const radius=(royal?.092:.153)*(1-.625*t)
      for(const s of [-1,1]){
        const q=phase+1.866*i+.431*s
        const offset=s>0?.026:.31+.142*wave(phase,i)
        const base=compact?onStem(path,i,offset):point.clone().lerp(path[i+1],offset)
        const dir=side.clone().multiplyScalar(s).addScaledVector(tangent,(royal?.32:.074)+.773*t+.082*wave(q,5))
          .addScaledVector(up,(royal?.21:.062)+.186*wave(q,1)).normalize()
        const normal=up.clone().addScaledVector(dir,-dir.dot(up)).normalize()
        normal.applyAxisAngle(dir,.33*wave(phase+2*s,i))
        const n=royal?6:Math.round(9-t*3)
        const rib=branch(b,h,base,dir,normal,span,radius,span*(.315+.24*wave(q,8)),n,green,stem,q,compact,royal,tier)
        if(!royal&&i===first){
          // Fork at the second node of the full rib. The reduced
          // frond has just three spans, so locate it on the first one.
          const elbow=compact?rib[0].clone().lerp(rib[1],2*(rib.length-1)/n):rib[2]
          const rear=dir.clone().addScaledVector(tangent,-1.47).addScaledVector(normal,-.18).normalize()
          branch(b,h,elbow,rear,normal,span*.73,radius*.79,.158,7,green,stem,q+.91,compact,false,0)
        }
      }
    }
    const crown=frames[13]
    branch(b,h,compact?onStem(path,13):crown.point,crown.tangent,crown.up,.196,.067,.05,5,green,stem,phase,compact,royal,0)
  }
  if(royal){
    for(let i=0;i<3;i++){
      const a=offset+i*2.391
      crosierSpray(b,h,h.step(h.vec(),h.direction(a),.059,0),a,1.827-i*.136,i,stem,spore,compact)
    }
  }
}

export function greatFernShape(name,b,rng,h,variant,compact){
  if(name==='ostrichFern')ostrich(b,rng,h,variant,compact)
  else compound(b,rng,h,variant,compact,name==='royalFern')
}
