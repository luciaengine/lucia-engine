import {closedRings} from './fruit-hull.js'

// Expressive edible climbers and a sprawling winter squash. The scaffold is
// planned before LOD is chosen so fruit joints, harvest clocks and silhouettes
// are identical in the compact and full meshes.
const pi=Math.PI,tau=2*pi
const mix=(a,b,t)=>a+(b-a)*t
const smooth=t=>t*t*(3-2*t)

function helixPoint(h,t,turns,height,phase,radius,radialJitter=0){
  const a=phase+tau*turns*t
  const r=radius+radialJitter*Math.sin(t*tau*2+phase*.7)
  return h.vec(r*Math.cos(a),height*t,r*Math.sin(a))
}
function helixPlan(h,turns,height,phase,radius,stepCount,jitter,nodes){
  const path=Array.from({length:stepCount+1},(_,i)=>helixPoint(h,i/stepCount,turns,height,phase,radius,jitter))
  const joints=nodes.map(t=>({t,index:Math.round(t*stepCount),point:path[Math.round(t*stepCount)]}))
  return {path,joints}
}
function pathForIndices(path,indices){return indices.map(i=>path[i])}
function markAttach(b,stamp,tier,joint){if(tier)b.attach(stamp,tier,joint)}
function stem(b,path,radii,mat,level=0,sides=3,birth=-.2,joint=path[0]){
  b.stalk(path,radii,mat,level,sides,birth,joint,joint)
}
function curvedTube(b,h,path,radii,mat,joint,birth,tier,sides=7,phase=0,ridge=.025,{rind,bean=false}={}){
  if(path.length<3)throw new RangeError('A fruit tube needs at least three stations')
  // A half step on the wider fruit rounds each bend. Keep all original
  // stations and their end caps in both representations.
  const refine=bean||!!rind&&sides>6
  if(sides>=7&&(bean||Math.max(...radii)>.024)){
    const points=[],sizes=[]
    for(let i=0;i<path.length-1;i++){
      const left=Math.max(i-1,0),right=Math.min(i+2,path.length-1)
      const mid=path[i].clone().add(path[i+1]).multiplyScalar(.5625)
        .addScaledVector(path[left],-.0625).addScaledVector(path[right],-.0625)
      const radius=.5625*(radii[i]+radii[i+1])-.0625*(radii[left]+radii[right])
      const swell=bean&&i>=2&&i<=5
      points.push(path[i],mid);sizes.push(radii[i],swell?radius*1.178:radius)
    }
    points.push(path.at(-1));sizes.push(radii.at(-1))
    path=points;radii=sizes
  }
  const rings=[],tangents=[],samples=[]
  const peel=rind&&refine?[]:null
  for(let i=0;i<path.length;i++){
    const tangent=path[Math.min(path.length-1,i+1)].clone().sub(path[Math.max(0,i-1)]).normalize()
    tangents.push(tangent)
  }
  // Transport the transverse axis through each bend. Switching the
  // reference axis mid-pod would twist the skin and its highlights.
  const ref=Math.abs(tangents[0].y)>.91?h.vec(0,0,1):h.vec(0,1,0)
  const u=ref.clone().cross(tangents[0]).normalize()
  for(let j=0;j<path.length;j++){
    const t=j/(path.length-1),tangent=tangents[j]
    u.addScaledVector(tangent,-u.dot(tangent)).normalize()
    const lo=Math.max(0,j-1),hi=Math.min(j+1,path.length-1)
    const slope=(radii[hi]-radii[lo])/Math.max(.0001,path[lo].distanceTo(path[hi]))
    const w=tangent.clone().cross(u).normalize()
    const row=[],radius=radii[j]
    const band=rind?smooth(Math.max(0,(t-.36)/.64)):0
    for(let i=0;i<sides;i++){
      const a=tau*i/sides+phase
      const radial=u.clone().multiplyScalar(Math.cos(a)).addScaledVector(w,Math.sin(a))
      const rib=Math.cos((sides<6?4:6)*a+phase*.47+(rind?.483*t:0))
      const p=path[j].clone().addScaledVector(radial,radius*(1+ridge*rib))
      const normal=radial.clone().addScaledVector(tangent,.053*Math.sin(a*2+phase)-slope).normalize()
      const seam=bean?Math.max(0,Math.cos(2*a+.13*t))**6*.272:0
      const shade=.793+.16*Math.sin(pi*t)+.101*Math.cos(a*2+phase*.3)+.094*rib+seam
      // Pale longitudinal streaks start at the blossom end. Keep them
      // broad on the compact silhouette so they survive minification.
      const flush=rind?band+.315*rib+.214*Math.cos(a*3+phase):0
      const color=!rind?mat:flush>1.16?rind.tip:flush>.584?rind.stripe:mat
      const across=rind?1-4*Math.abs(i/sides-.5):Math.sin(a)
      row.push(p)
      samples.push({normal,color,t,across,shade:rind?shade*1.126:shade})
    }
    rings.push(row)
  }
  const first=b.point(path[0],tangents[0].clone().negate(),mat,0,0,.72,joint,tier,birth,joint)
  b.point(path.at(-1),tangents.at(-1),rind?.tip??mat,1,0,1.04,joint,tier,birth,joint)
  closedRings(b,path[0],path.at(-1),rings,first,tier,refine,(j,i,anchor)=>{
    const p=rings[j][i],{normal,color,t,across,shade}=samples[j*sides+i]
    b.point(p,normal,color,t,across,shade,joint,anchor?2:tier,birth,anchor??joint)
    if(peel)peel.push(anchor??p)
  })
  // Only the close mesh carries raised bumps. Seat each pyramid
  // on the triangle below it and fold it into that face for mid LOD.
  if(peel)for(let j=2;j<rings.length-1;j++){
    for(let i=0;i<sides;i++){
      const n=(j-1)*sides+i,k=n+sides
      const noise=Math.sin(n*17.163+phase*2.7+j*.39)
      if(noise<.654)continue
      const next=(i+1)%sides,base=rings[j-1][i]
      const cross=rings[j-1][next].clone().sub(base),along=rings[j][i].clone().sub(base)
      const u=.307+.072*Math.sin(phase+n),v=.269+.195*Math.sin(n+j*.37)**2
      const center=base.clone().addScaledVector(cross,u).addScaledVector(along,v)
      const anchor=peel[n].clone().multiplyScalar(1-u-v)
        .addScaledVector(peel[(j-1)*sides+next],u).addScaledVector(peel[k],v)
      const up=h.vec().crossVectors(cross,along).normalize()
      if(up.dot(center.clone().sub(path[j]))<0)up.negate()
      cross.normalize();along.crossVectors(up,cross)
      const scale=.0017+.00103*Math.cos(n*4.829+phase)**2,t=j/(rings.length-1)
      const peak=b.point(center.clone().addScaledVector(up,scale*.592),up,rind.tip,t,0,1.103,joint,2,birth,anchor)
      for(let m=0;m<4;m++){
        const a=tau*m/4+phase
        const radial=cross.clone().multiplyScalar(Math.cos(a)).addScaledVector(along,Math.sin(a))
        const v=center.clone().addScaledVector(radial,scale).addScaledVector(up,-scale*.147)
        b.point(v,up.clone().addScaledVector(radial,.71).normalize(),mat,t,0,.86,joint,2,birth,anchor)
      }
      b.fan(peak,4,2)
    }
  }
}
function lowPolyFruit(b,h,path,mat,joint,birth,tier=0,phase=0){
  // A triangular spindle keeps every primary fruit legible in the compact
  // mesh without collapsing it to a flat card.
  const tangent=path.at(-1).clone().sub(path[0]).normalize()
  const ref=Math.abs(tangent.y)>.9?h.vec(0,0,1):h.vec(0,1,0)
  const u=ref.clone().cross(tangent).normalize(),w=tangent.clone().cross(u).normalize()
  const a=b.point(path[0],tangent.clone().negate(),mat,0,0,.75,joint,tier,birth,joint)
  const z=b.point(path.at(-1),tangent,mat,1,0,1.04,joint,tier,birth,joint)
  const ring=path[0].clone().lerp(path.at(-1),.5),ids=[]
  for(let i=0;i<3;i++){
    const q=tau*i/3+phase,normal=u.clone().multiplyScalar(Math.cos(q)).addScaledVector(w,Math.sin(q))
    ids.push(b.point(ring.clone().addScaledVector(normal,.0158),normal,mat,.5,Math.sin(q),1.193,joint,tier,birth,joint))
  }
  for(let i=0;i<3;i++){
    const n=(i+1)%3
    b.triangle(a,ids[n],ids[i],tier);b.triangle(ids[i],ids[n],z,tier)
  }
}
function fruitCalyx(b,h,center,direction,mat,joint,birth,tier,radius,compact=false){
  const up=h.vec(0,1,0),d=direction.clone().normalize()
  const middle=center.clone().addScaledVector(d,radius*.34)
  const root=b.point(middle,d.clone().negate(),mat,0,0,.78,joint,tier,birth,joint),tips=[]
  const edges=[]
  for(let i=0;i<5;i++){
    const a=tau*i/5,r=radius*(.62+.08*Math.sin(i*3.1))
    const side=h.vec(Math.cos(a),.18*Math.sin(a),Math.sin(a)).normalize()
    const tip=middle.clone().addScaledVector(side,r*1.72).addScaledVector(d,r*.19)
    const normal=side.clone().addScaledVector(d,.24).normalize()
    if(compact){
      tips.push(b.point(tip,normal.clone().addScaledVector(up,.13).normalize(),mat,1,Math.sin(a),1.08,joint,tier,birth,joint))
    }else{
      const edge=middle.clone().addScaledVector(side,r)
      const id=b.point(edge,normal,mat,.44,Math.sin(a),.97,joint,tier,birth,joint)
      edges.push(id)
      tips.push(b.point(tip,normal.clone().addScaledVector(up,.13).normalize(),mat,1,Math.sin(a),1.08,joint,tier,birth,joint))
    }
  }
  if(compact){for(let i=0;i<tips.length;i++)b.triangle(root,tips[i],tips[(i+1)%tips.length],tier)}
  else for(let i=0;i<tips.length;i++){
    b.triangle(root,edges[i],tips[i],tier)
    b.triangle(root,tips[i],edges[(i+1)%edges.length],tier)
  }
}

function foldedBlade(b,h,base,axis,normal,length,width,mat,variant=0,compact=false,veins=true){
  const d=axis.clone().normalize(),face=normal.clone().addScaledVector(d,-normal.dot(d)).normalize()
  const across=face.clone().cross(d).normalize()
  const twist=(variant-.5)*.55
  across.applyAxisAngle(d,twist)
  const raised=d.clone().cross(across).normalize()
  const rows=compact?[0,.5,1]:[0,.14,.32,.52,.71,.86,.96,1]
  const bands=[]
  for(const t of rows){
    const shape=compact?.046+Math.pow(Math.sin(pi*t),.77)*(1-.12*t):Math.pow(Math.sin(pi*(.035+.93*t)),.61)*(1-.25*t)
    const center=base.clone().addScaledVector(d,length*t)
      .addScaledVector(raised,width*(.27*Math.sin(pi*t)-.18*t*t))
      .addScaledVector(across,width*.014*Math.sin(t*pi*1.7+variant*tau)*Math.sin(pi*t))
    const edgeRipple=compact?1:1+.018*Math.sin(t*pi*7+variant*2.1)*Math.sin(pi*t)
    const half=width*shape*.5*edgeRipple
    const k=b.point(center.clone().addScaledVector(raised,width*.075*shape),raised,mat,t,0,.98,base,0,-.2)
    const l=b.point(center.clone().addScaledVector(across,-half).addScaledVector(raised,-width*.04*shape),
      raised.clone().addScaledVector(across,-.34).normalize(),mat,t,-1,.87,base,0,-.2)
    const r=b.point(center.clone().addScaledVector(across,half).addScaledVector(raised,-width*.04*shape),
      raised.clone().addScaledVector(across,.34).normalize(),mat,t,1,.91,base,0,-.2)
    bands.push([l,k,r])
  }
  for(let j=1;j<bands.length;j++){
    const a=bands[j-1],c=bands[j]
    b.triangle(a[0],a[1],c[0],0);b.triangle(a[1],c[1],c[0],0)
    b.triangle(a[1],a[2],c[2],0);b.triangle(a[1],c[2],c[1],0)
  }
  if(!compact&&veins){
    const mid=base.clone().addScaledVector(d,length*.52).addScaledVector(raised,width*.14)
    const tip=base.clone().addScaledVector(d,length*.95).addScaledVector(raised,width*.07)
    stem(b,[base.clone().addScaledVector(raised,width*.02),mid,tip],[.00125,.00092,.0003],mat,1,3,-.2,base)
    for(const s of [-1,1]){
      const from=base.clone().addScaledVector(d,length*.4).addScaledVector(across,s*width*.012)
      const to=base.clone().addScaledVector(d,length*.8).addScaledVector(across,s*width*.34).addScaledVector(raised,width*.06)
      stem(b,[from,from.clone().lerp(to,.54).addScaledVector(raised,width*.013),to],[.00095,.00062,.0002],mat,2,3,-.2,base)
    }
  }
}
function bladeNormal(h,axis,toward){
  const d=axis.clone().normalize(),frontward=toward?.clone()??h.vec(0,0,1)
  const n=frontward.addScaledVector(d,-frontward.dot(d))
  if(n.lengthSq()<.04)n.set(-d.z,0,d.x)
  return n.normalize()
}
function fanLobedLeaf(b,h,base,axis,normal,length,width,mat,lobes,phase=0,compact=false){
  const d=axis.clone().normalize(),face=bladeNormal(h,d,normal)
  const side=face.clone().cross(d).normalize()
  const count=compact?10:35,steps=compact?1:3
  const core=b.point(base,face,mat,0,0,.68,base,0,-.2)
  const rows=[]
  for(let j=1;j<=steps;j++){
    const t=j/steps,row=[]
    for(let i=0;i<count;i++){
      const a=i*tau/count,co=Math.cos(a),si=Math.sin(a)
      const lobe=Math.cos(lobes*a+.275*Math.sin(phase))
      const notch=Math.max(0,-co)**5
      const shape=.85+.137*lobe+.036*Math.cos(2*lobes*a+phase)+
        (compact?0:.021*Math.sin(3*a+phase*.73))
      const cut=compact?0:.014*Math.sin((2*lobes+1)*a+phase)+.009*Math.cos(3*a-phase*.61)
      const x=.296+co*shape*(.985-.515*notch),z=si*(shape+cut)
      const rise=t*.172-.28*t*t+.146*t*lobe+.042*t*Math.cos(6*a+phase)
      const p=base.clone().addScaledVector(d,length*x*t).addScaledVector(side,width*z*t)
        .addScaledVector(face,width*rise)
      const n=face.clone().addScaledVector(d,t*.374*co).addScaledVector(side,t*(.338*si+.186*Math.sin(a*lobes))).normalize()
      const light=.779+.179*t+.115*lobe+.047*Math.sin(phase+2*a)
      const k=b.point(p,n,mat,(.2+.63*x)*t,z*t,light,base,0,-.2)
      row.push({p,n,k})
    }
    const last=rows.at(-1)
    for(let i=0;i<count;i++){
      const next=(i+1)%count,p=row[i].k,q=row[next].k
      if(!last)b.triangle(core,p,q,0)
      else{
        b.triangle(last[i].k,p,q,0)
        b.triangle(last[i].k,q,last[next].k,0)
      }
    }
    rows.push(row)
  }
  if(compact)return
  // Follow the same radial edges as the blade. Rib width folds to zero
  // on the surface as the lower detail level takes over.
  for(let i=0;i<lobes;i++){
    const k=Math.round(count*i/lobes),across=h.vec().subVectors(rows[0][k].p,base).cross(face).normalize()
    let last
    for(let j=0;j<=steps;j++){
      const {p,n}=j?rows[j-1][k]:{p:base,n:face},level=i%2?2:1
      const half=.0024-.000738*j
      const start=b.mark()
      for(const sign of [-1,1]){
        const v=p.clone().addScaledVector(n,.00073).addScaledVector(across,sign*half)
        b.point(v,n,mat,j/steps,sign*.096,sign>0?1.54:1.13,base,level,-.2,p)
      }
      if(last!=null)b.strip(start,2,level)
      last=start
    }
  }
}

function flowerMat(h,colors){return colors.map(c=>h.paint(c,c,.62,h.flower))}
function beanBlossom(b,h,center,azimuth,variant,tier=1,birth=.31){
  const petal=flowerMat(h,[0xfff0cc,0xf6d88c,0xfff8e6]),face=h.vec(.22,.733,-.81).normalize()
  const d=h.direction(azimuth),side=h.vec().crossVectors(face,d).normalize(),r=.029*(.94+.08*variant)
  const anchor=b.mark()
  b.petal(center,d.clone().multiplyScalar(-1).addScaledVector(face,.22).normalize(),face,r*1.05,petal[0],tier,birth,center,true)
  b.petal(center,d.clone().addScaledVector(side,.46).normalize(),face,r*.76,petal[1],tier,birth,center,true)
  b.petal(center,d.clone().multiplyScalar(-.5).addScaledVector(side,-.75).normalize(),face,r*.72,petal[2],tier,birth,center,true)
  const core=h.paint(0xe6b54d,0xc5813d,.6,h.flower),dot=center.clone().addScaledVector(face,.008)
  const k=b.point(dot,face,core,0,0,1.12,center,tier,birth,center)
  for(let i=0;i<5;i++){
    const a=tau*i/5,r=dot.clone().addScaledVector(side,.004*Math.cos(a)).addScaledVector(d,.004*Math.sin(a))
    b.point(r,face,core,.87,0,.83,center,tier,birth,center)
  }
  b.fan(k,5,tier)
  markAttach(b,anchor,tier,center)
}
function cucumberBlossom(b,h,center,azimuth,variant,tier=1,birth=.34){
  const petals=flowerMat(h,[0xffb314,0xffda28]),face=h.vec(-.633+.187*Math.cos(azimuth),.334,.735).normalize(),d=h.direction(azimuth)
  d.addScaledVector(face,-d.dot(face)).normalize()
  const side=h.vec().crossVectors(face,d).normalize(),r=(birth>.5?.0315:.037)*(.94+.1*variant),anchor=b.mark()
  for(let i=0;i<5;i++){
    const a=tau*i/5+.18*variant,ray=d.clone().multiplyScalar(Math.cos(a)).addScaledVector(side,Math.sin(a))
    b.petal(center,ray.clone().addScaledVector(face,.081+.13*Math.cos(a*3+variant)).normalize(),face,
      r*(i%2?.93:1.04),petals[i%2],tier,birth,center)
  }
  const pollen=h.paint(0xe88708,0xcf6011,.48,h.flower),tip=center.clone().addScaledVector(face,.008)
  const k=b.point(tip,face,pollen,0,0,1.18,center,tier,birth,center)
  for(let i=0;i<5;i++){
    const a=tau*i/5,q=center.clone().addScaledVector(d,Math.cos(a)*r*.15).addScaledVector(side,Math.sin(a)*r*.15)
    b.point(q,face,pollen,.5,0,.93,center,tier,birth,center)
  }
  for(let i=0;i<5;i++)b.triangle(k,k+1+i,k+1+(i+1)%5,tier)
  markAttach(b,anchor,tier,center)
}

function beanPlan(h,rng,variant){
  const phase=-.8+variant*.31+rng()*.24,nodes=[.11,.22,.33,.44,.55,.66,.77,.88,.96]
  const vine=helixPlan(h,4.35,1.82,phase,.021,60,.0018,nodes)
  const leaves=vine.joints.map((node,i)=>{
    const sign=i%2?1:-1,az=(sign<0?pi:0)+.16*Math.sin(i*2.7+variant)+.1*(rng()-.5)
    return {joint:node.point,az,variant:rng(),green:i%4}
  })
  const fruits=[]
  for(const i of [1,2,3,4,5,6,7,8]){
    const joint=vine.joints[i].point,az=leaves[i].az
    for(let side=0;side<2;side++){
      const a=az+(side?1:-1)*(.38+.07*rng()),dir=h.direction(a)
      const length=.174+.025*rng(),down=.106+.025*rng(),bow=.012+.009*rng(),frontZ=.095+.028*rng()
      const path=[joint,
        joint.clone().addScaledVector(dir,.024).add(h.vec(0,.006,frontZ*.19)),
        joint.clone().addScaledVector(dir,.049).add(h.vec(0,.002,frontZ*.46)),
        joint.clone().addScaledVector(dir,length*.34).add(h.vec(0,-down*.12+bownoise(variant,i,side),frontZ*.76+bow*.35)),
        joint.clone().addScaledVector(dir,length*.60).add(h.vec(0,-down*.43+bownoise(variant,i,side),frontZ)),
        joint.clone().addScaledVector(dir,length*.84).add(h.vec(0,-down*.78,frontZ*.98)),
        joint.clone().addScaledVector(dir,length).add(h.vec(0,-down,frontZ*.82)),
        joint.clone().addScaledVector(dir,length*1.035).add(h.vec(0,-down*1.12,frontZ*.58))]
      fruits.push({joint,path,az:a,phase:rng()*tau,calyxRadius:.0065+.001*rng()})
    }
  }
  assignBirths(fruits,rng,.195,.485)
  const blooms=vine.joints.filter((_,i)=>[1,3,5,7].includes(i)).map((node,i)=>({joint:node.point,az:leaves[i*2+1].az+.3,offset:rng()}))
  const shoots=[0,2,4,6].map(i=>{
    const joint=vine.joints[i].point,sign=i%4<2?1:-1,az=leaves[i].az+sign*(.57+.14*rng())
    const d=h.direction(az),length=.21+.08*rng(),lift=.14+.095*rng()
    const mid=joint.clone().addScaledVector(d,length*.48).add(h.vec(0,lift*.55,.018*(rng()-.5)))
    const tip=joint.clone().addScaledVector(d,length).add(h.vec(0,lift,.025*(rng()-.5)))
    const bend=mid.clone().lerp(tip,.54).add(h.vec(0,.028*(rng()-.5),0))
    return {joint,az,path:[joint,mid,bend,tip],leaves:[
      {joint:mid,az:az-.43+.16*rng(),variant:rng(),green:(i+1)%4},
      {joint:tip,az:az+.35+.16*rng(),variant:rng(),green:(i+2)%4}
    ]}
  })
  return {vine,leaves,fruits,blooms,shoots}
}
function bownoise(variant,i,side){return .004*Math.sin(variant*3.7+i*2.1+side)}
function assignBirths(fruits,rng,min,max){
  const count=fruits.length
  for(let i=0;i<count;i++){
    const jitter=.16+.68*rng()
    fruits[i].birth=min+(max-min)*(i+jitter)/count
  }
}
function drawBean(b,h,plan,variant,compact){
  const {vine,leaves,fruits,blooms,shoots}=plan,stemMat=h.paint(0x398044,0x927547,.35),petiole=h.paint(0x45884a,0x9a814a,.42)
  const greens=[0x287a37,0x398b39,0x489a40,0x358345].map(c=>h.paint(c,0xa18d45,.79,h.leaf))
  const podMat=h.paint(0x579135,0xa2cb42,.285,h.pod),calyx=h.paint(0x246e30,0x566d36,.48,h.pod)
  const indexSet=new Set([0,vine.path.length-1,...vine.joints.map(x=>x.index)])
  if(compact){for(let i=2;i<vine.path.length-1;i+=7)indexSet.add(i)}else for(let i=0;i<vine.path.length;i++)indexSet.add(i)
  const main=pathForIndices(vine.path,[...indexSet].sort((a,b)=>a-b))
  stem(b,main,main.map((_,i)=>.0047-.0034*i/(main.length-1)),stemMat,0,compact?3:5,-.2,main[0])
  const cluster=(item,branchDirection,kind=0)=>{
    const joint=item.joint,d=h.direction(item.az),out=branchDirection??d
    const elbow=joint.clone().addScaledVector(out,kind?.062:.073).add(h.vec(0,.032+.025*item.variant,kind?.012:0))
    if(compact)stem(b,[joint,elbow],[.0024,.0012],petiole,0,3,-.2,joint)
    else stem(b,[joint,joint.clone().lerp(elbow,.43).add(h.vec(0,.009,0)),elbow],[.0026,.0019,.0011],petiole,0,3,-.2,joint)
    const leafBase=elbow
    const axes=[item.az-1,item.az,item.az+1],leafletSide=h.direction(item.az+pi*.5)
    for(let j=0;j<3;j++){
      const a=axes[j],axis=h.direction(a)
      axis.y=.13*(j-1)+.08*Math.sin(item.variant*5+a)
      axis.normalize()
      const offset=j-1,start=leafBase.clone().addScaledVector(leafletSide,offset*.066)
        .addScaledVector(d,j===1?.018:0).add(h.vec(0,offset*.018+.013,0))
      if(compact)b.thread(leafBase,start,.00146,a+pi*.5,petiole,0,-.2,.25,leafBase,leafBase)
      else stem(b,[leafBase,start],[.0016,.00085],petiole,0,3,-.2,leafBase)
      const canopy=Math.max(.48,Math.min(1,(1.78-joint.y)/.3))
      const length=(j===1?.3:.235)*(.92+.17*item.variant)*Math.max(.7,canopy)
      const width=(j===1?.157:.132)*(.93+.15*item.variant)*canopy*(compact?1.443:1)
      foldedBlade(b,h,start,axis,bladeNormal(h,axis,h.vec(.26*Math.sin(a),.69+.38*offset,.76*Math.sin(1.37*a+item.variant))),length,width,
        greens[(item.green+j+variant)%greens.length],item.variant,compact,true)
    }
  }
  for(let i=0;i<leaves.length-1;i++)cluster(leaves[i])
  for(const shoot of shoots){
    const p=shoot.path
    stem(b,compact?[p[0],p[1],p.at(-1)]:p,compact?[.0039,.0028,.0014]:[.0039,.0031,.0022,.0014],stemMat,0,compact?3:4,-.2,shoot.joint)
    for(const leaf of compact?shoot.leaves.slice(0,1):shoot.leaves)cluster(leaf,h.direction(leaf.az),1)
  }
  for(const item of fruits){
    const {path,joint,birth,phase}=item,tier=0
    if(compact)lowPolyFruit(b,h,path,podMat,joint,birth,tier,phase)
    else curvedTube(b,h,path,[.0015,.0029,.0059,.0085,.0094,.0098,.0085,.0014],podMat,joint,birth,tier,8,phase,.052,{bean:true})
    if(!compact)fruitCalyx(b,h,path[0],h.direction(item.az),calyx,joint,birth,0,item.calyxRadius)
  }
  if(!compact)for(const [i,item] of blooms.entries()){
    const joint=item.joint,center=joint.clone().addScaledVector(h.direction(item.az),.091).add(h.vec(0,.027,-.058))
    stem(b,[joint,joint.clone().lerp(center,.54),center],[.0015,.0011,.0005],stemMat,1,3,-.2,joint)
    beanBlossom(b,h,center,item.az,item.offset,1,.25+i*.191)
  }
}

function cucumberPlan(h,rng,variant){
  const phase=.55+variant*.39+rng()*.28,nodes=[.10,.20,.31,.42,.53,.64,.75,.86,.96]
  const vine=helixPlan(h,3.55,1.44,phase,.024,52,.0021,nodes)
  const leaves=vine.joints.map((node,i)=>{
    const sign=i%2?1:-1,az=(sign<0?pi:0)+.21*Math.sin(i*2.2+variant)+.14*(rng()-.5)
    return {joint:node.point,az,scale:.82+.42*rng(),phase:rng()*tau,lobes:3+Math.floor(rng()*3),lean:.32*(rng()-.5)}
  })
  const fruits=[]
  for(const i of [2,4,6,8]){
    const origin=vine.joints[i].point,sign=i%4===0?-1:1,az=(sign>0?.34:pi-.34)+.18*Math.sin(i*2.4+variant)
    const d=h.vec(sign*(.91-.08*rng()),0,.31+.12*rng()).normalize()
    const joint=origin.clone().addScaledVector(d,.126).add(h.vec(0,.025,.048)),length=.232+.069*rng(),z=.067+.038*rng()
    const path=[joint,
      joint.clone().addScaledVector(d,.017).add(h.vec(0,-length*.135,z*.24)),
      joint.clone().addScaledVector(d,.036).add(h.vec(0,-length*.31,z*.62)),
      joint.clone().addScaledVector(d,.057).add(h.vec(0,-length*.54,z)),
      joint.clone().addScaledVector(d,.073).add(h.vec(0,-length*.793,z*1.14)),
      joint.clone().addScaledVector(d,.071).add(h.vec(0,-length*.986,z*1.129)),
      joint.clone().addScaledVector(d,.066).add(h.vec(0,-length*1.074,z*1.061))]
    fruits.push({joint,origin,path,az,phase:rng()*tau,radius:.034+.01*rng(),calyxRadius:.011+.002*rng()})
  }
  assignBirths(fruits,rng,.19,.48)
  const blooms=vine.joints.filter((_,i)=>[1,2,4,6,8].includes(i)).map((node,i)=>({joint:node.point,az:leaves[i+1].az+.38,offset:rng()}))
  const tendrils=vine.joints.map((node,i)=>{
    const a=leaves[i].az+pi*.5,dir=h.direction(a),r=.019+.009*rng(),turns=1.18+.28*rng()
    const path=[]
    for(let j=0;j<=9;j++){
      const t=j/9,theta=turns*t*tau+variant*.7+i*.29,rad=r*(.28*t+.72*smooth(t))
      path.push(node.point.clone().addScaledVector(dir,.025*t).add(h.vec(0,.016*Math.sin(t*pi)+.014*t,0))
        .add(h.vec(Math.cos(theta)*rad,0,Math.sin(theta)*rad)))
    }
    return {joint:node.point,path}
  })
  return {vine,leaves,fruits,blooms,tendrils}
}
function drawCucumber(b,h,plan,compact){
  const {vine,leaves,fruits,blooms,tendrils}=plan,stemMat=h.paint(0x31854a,0x846d3c,.33),petiole=h.paint(0x438e4a,0x8e7944,.4)
  const greens=[0x2d7b3b,0x3b9144,0x529e48,0x347745].map(c=>h.paint(c,0x968248,.76,h.leaf))
  const podMat=h.paint(0x42843e,0x28662c,.25,h.pod),calyx=h.paint(0x488b3e,0x668540,.48,h.pod)
  const rind={stripe:h.paint(0x6da847,0x518427,.24,h.pod),tip:h.paint(0x9ec44d,0x85ab39,.28,h.pod)}
  const blossomScar=h.paint(0x718744,0x876b3b,.39,h.pod)
  const needed=new Set([0,vine.path.length-1,...vine.joints.map(x=>x.index)])
  if(compact){for(let i=2;i<vine.path.length-1;i+=5)needed.add(i)}else for(let i=0;i<vine.path.length;i++)needed.add(i)
  const main=pathForIndices(vine.path,[...needed].sort((a,b)=>a-b))
  stem(b,main,main.map((_,i)=>.0043-.0030*i/(main.length-1)),stemMat,0,compact?3:5,-.2,main[0])
  for(let i=0;i<leaves.length;i++){
    const item=leaves[i],joint=item.joint,d=h.direction(item.az),elbow=joint.clone().addScaledVector(d,.132*item.scale).add(h.vec(0,.043+.033*item.lean,.018*Math.sin(item.phase)))
    stem(b,[joint,joint.clone().lerp(elbow,.48).add(h.vec(0,.014,0)),elbow],[.003,.0022,.0014],petiole,0,3,-.2,joint)
    const axis=h.direction(item.az+.83*Math.sin(item.phase))
    const droop=.376*Math.sin(item.phase*1.638)-.252
    // The first leaf opens above the soil instead of hanging below the bed.
    axis.y=i?droop:Math.max(-.082,droop)
    const facing=h.vec(.49*Math.sin(item.phase),.874+.263*item.lean,.763+.213*Math.cos(i))
    fanLobedLeaf(b,h,elbow,axis,bladeNormal(h,axis,facing),
      (i?.241:.189)*item.scale,(compact?.201:.184)*item.scale*(i?1:.764),greens[i%greens.length],item.lobes,item.phase,compact)
    if(i%2===1){
      const back=h.direction(item.az+(i%4===1?-1:1)*1.716)
      const bud=h.step(joint,back,.119,.081)
      stem(b,[joint,bud],[.0024,.0016],petiole)
      back.y=.21*Math.cos(i*1.74)+.186
      fanLobedLeaf(b,h,bud,back,bladeNormal(h,back,h.vec(.2,.8,.48)),
        .189*item.scale,.153*item.scale,greens[(i+2)%4],5,item.phase*.72,compact)
    }
  }
  for(const item of fruits){
    const delta=item.joint.clone().sub(item.origin),side=h.vec(-delta.z,0,delta.x).normalize()
    // The stalk bows out of the axil and thickens again at the skin.
    const steps=compact?2:5,branch=[],radii=[]
    for(let i=0;i<=steps;i++){
      const t=i/steps,lift=4*t*(1-t),reach=1-(1-t)**1.43
      branch.push(item.origin.clone().addScaledVector(delta,reach)
        .addScaledVector(side,lift*.009*Math.sin(item.phase))
        .add(h.vec(0,lift*(.014+.011*t),lift*.006)))
      radii.push(.00472-.00214*t+.0023*t**5)
    }
    stem(b,branch,radii,petiole,0,compact?3:4,-.2,item.origin)
    if(compact)curvedTube(b,h,[item.path[0],item.path[2],item.path[4],item.path[6]],
      [.0061,item.radius*1.19,item.radius*1.179,.012],podMat,item.joint,item.birth,0,4,item.phase,.026,{rind})
    else curvedTube(b,h,item.path,[.0064,item.radius*.842,item.radius*.973,item.radius*.982,item.radius*1.019,item.radius*.894,.0097],
      podMat,item.joint,item.birth,0,16,item.phase,.048,{rind})
    fruitCalyx(b,h,item.path[0],h.direction(item.az),calyx,item.joint,item.birth,0,item.calyxRadius,compact)
    if(!compact){
      const end=item.path.at(-1),tangent=end.clone().sub(item.path.at(-2)).normalize()
      fruitCalyx(b,h,end,tangent,blossomScar,item.joint,item.birth,1,.0042,false)
    }
  }
  if(!compact)for(const item of tendrils){
    const p=item.path
    stem(b,p,p.map((_,i)=>.00115-.00068*i/(p.length-1)),stemMat,1,3,-.2,item.joint)
  }
  if(!compact)for(const [i,item] of blooms.entries()){
    const c=item.joint.clone().addScaledVector(h.direction(item.az),.107).add(h.vec(0,.04,.113))
    const middle=item.joint.clone().lerp(c,.56).add(h.vec(0,.01,.004))
    stem(b,[item.joint,middle,c],[.00193,.00154,.00098],petiole,1,3,-.2,item.joint)
    cucumberBlossom(b,h,c,item.az,item.offset,1,[.257,.461,.622,.713,.817][i])
  }
}

function pumpkinPlan(h,rng,variant){
  const z=(rng()-.5)*.032,phase=variant*.43+(rng()-.5)*.28
  const path=[]
  for(let i=0;i<=12;i++){
    const t=i/12
    path.push(h.vec(mix(-.83,.83,t),.005+.004*Math.sin(t*tau*2+phase),z+.04*Math.sin(t*tau*1.2+phase)))
  }
  const leaves=[0,1,2,3,4,5,6,7,8,9,10,11,12].map(i=>{
    const f=i%3,outer=i===0||i===12
    const a=outer?i===0?1.456:1.817:-pi*.5+Math.sin(3.43*i+phase)*1.13
    const d=h.direction(a)
    const height=outer?.146:.159+.151*rng()
    const elbow=h.step(path[i],d,.119+.077*rng(),height,.038*Math.sin(phase+2.42*i))
    // Give the fruiting runner a light gap in front of its leaves.
    if(!outer)elbow.z=Math.min(elbow.z,-.138-(i%2)*.091)
    const normal=h.vec(.482*Math.sin(a),1,.737+.43*Math.cos(i*2.7)).normalize()
    const az=a+.84*Math.cos(4.96*i+phase)
    const axis=h.direction(az)
    axis.y=outer?-.117:.325*Math.sin(phase+3.516*i)
    return {joint:path[i],elbow,axis:axis.normalize(),normal,scale:.837+.287*rng(),phase:rng()*tau,lobes:f===1?4:5}
  })
  // Both the runner and the foot of the fruit meet grade. Shrinking
  // the fruit toward this joint keeps it on the ground during growth.
  const fruits=[
    {joint:path[4],center:h.vec(-.277,.145,.228+z),rx:.261,ry:.16,rz:.243,phase:.2+phase},
    {joint:path[8],center:h.vec(.295,.121,.212+z),rx:.223,ry:.135,rz:.213,phase:1.7+phase}
  ]
  assignBirths(fruits,rng,.225,.465)
  return {path,leaves,fruits,phase}
}

// A broad foot, nine soft lobes and a recessed stem socket. Model the
// grooves in the skin itself. Stripes on separate shells can flicker.
function pumpkinBody(b,h,item,mat,compact){
  const {center,rx,ry,rz,joint,birth,phase}=item,segments=compact?18:54
  const levels=compact?[[-.99,.53],[-.39,.963],[.49,.918],[.935,.48]]:
    [[-.99,.512],[-.894,.689],[-.71,.841],[-.44,.949],[-.13,1.012],[.173,.998],
      [.497,.919],[.745,.742],[.927,.54],[.99,.303],[.881,.105]]
  const cap=h.vec(0,.841*ry,0).add(center),foot=h.vec(0,-.983*ry,0).add(center)
  const azimuth=(i,y)=>i*tau/segments-phase/9+.023*y+.008*Math.sin(y*2.7+phase)
  const relief=a=>Math.cos(a*9+.055*Math.sin(a*2+phase))
  const rings=levels.map(([y,w])=>Array.from({length:segments},(_,i)=>{
    const angle=azimuth(i,y),groove=relief(angle)
    const lobe=1+(.103*groove-.024*groove*groove)*(.76+.26*w)
    const shape=w*(lobe+.014*Math.sin(angle*3+phase)+.009*Math.cos(angle*5-y+phase*.4))
    const rise=y+Math.max(0,y)*.033*groove
    return h.vec(rx*shape*Math.cos(angle),ry*rise,rz*shape*Math.sin(angle)).add(center)
  }))
  const bottom=b.point(foot,h.vec(0,-1,0),mat,0,0,.32,joint,0,birth)
  const top=b.point(cap,h.vec(0,1,0),mat,1,0,.662,joint,0,birth)
  for(const [j,row] of rings.entries()){
    const k=b.mark()
    for(let i=0;i<segments;i++){
      const left=row[(i+segments-1)%segments],right=row[(i+1)%segments]
      const prev=rings[j-1]?.[i]??foot,next=rings[j+1]?.[i]??cap
      const n=h.vec().subVectors(next,prev).cross(h.vec().subVectors(right,left)).normalize()
      const a=azimuth(i,levels[j][0]),rib=relief(a),t=(j+1)/(rings.length+1)
      const pigment=(.807+.177*rib+.069*Math.sin(4*a+phase+t))*(.53+.865*Math.sqrt(t))
      b.point(row[i],n,mat,t,1-4*Math.abs(i/segments-.5),pigment,joint,0,birth)
    }
    for(let i=0;i<segments;i++){
      const v=k+i,w=k+(i+1)%segments
      if(j===0)b.triangle(bottom,v,w,0)
      else{
        b.triangle(v-segments,v,w-segments,0)
        b.triangle(w-segments,v,w,0)
      }
      if(j===rings.length-1)b.triangle(top,w,v,0)
    }
  }
  return cap
}

function drawPumpkin(b,h,plan,variant,compact){
  const {path,leaves,fruits,phase}=plan
  const vine=h.paint(0x447831,0x897746,.36),petiole=h.paint(0x558634,0x918449,.43)
  const greens=[0x336d34,0x407936,0x53883b,0x35632f].map(c=>h.paint(c,0x9b8344,.71,h.leaf))
  const orange=[0x477637,0x538632,0x357141].map((c,i)=>h.paint(c,[0xec6513,0xfa8117,0xea5511][i],.17,h.pod))
  stem(b,path,path.map((_,i)=>.0072-.0033*i/12),vine,0,compact?3:5,-.2,path[0])
  stem(b,[h.vec(0,-.012,0),path[6]],[.018,.011],vine,0,compact?3:6)
  for(const [i,item] of leaves.entries()){
    const {joint,elbow,axis,normal,scale,lobes}=item
    const bend=joint.clone().lerp(elbow,.51).add(h.vec(.029*Math.cos(i),.031,-.052))
    if(compact)stem(b,[joint,elbow],[.006,.0037],petiole)
    else stem(b,[joint,bend,elbow],[.006,.005,.0032],petiole,0,4)
    fanLobedLeaf(b,h,elbow,axis,bladeNormal(h,axis,normal),.213*scale,.18*scale,greens[i%4],lobes,item.phase,compact)
  }
  const handle=h.paint(0x537031,0x95602c,.289,h.pod)
  for(const [i,item] of fruits.entries()){
    const mat=orange[(i+variant)%orange.length]
    const top=pumpkinBody(b,h,item,mat,compact)
    const d=item.joint.clone().sub(top);d.y=0;d.normalize()
    const cross=h.vec(-d.z,0,d.x).normalize()
    const rise=h.step(top,d,.015,.03,.007).add(h.vec(0,0,.012))
    const bent=h.step(top,d,.045,.055,.014).add(h.vec(0,0,.024))
    const shoulder=h.step(top,d,.1,.035,.021).add(h.vec(0,0,.022))
    const neck=h.step(top,d,.158,-.139,.012).add(h.vec(0,0,.011))
    const path=compact?[top,rise,bent,shoulder,item.joint]:[top,rise,bent,shoulder,neck,item.joint]
    if(!compact)neck.addScaledVector(cross,.008*Math.sin(item.phase))
    curvedTube(b,h,path,compact?[.025,.017,.011,.007,.004]:[.029,.022,.016,.011,.007,.0038],
      handle,item.joint,item.birth,0,compact?4:7,item.phase,.104)
    if(!compact){
      const offset=b.mark()
      // A curling tendril stays on the leaf stalk after harvest.
      const curl=Array.from({length:11},(_,j)=>{
        const t=j/10,a=t*tau*1.38+item.phase
        return h.step(item.joint,d,.137*t,.116*t+.023*Math.sin(a)*t,.024*t*Math.cos(a))
      })
      stem(b,curl,curl.map((_,i)=>.0023-.00017*i),petiole,2,3,-.2,item.joint)
      b.attach(offset,2,item.joint)
    }
  }
  if(!compact)for(const i of [1,6,10]){
    const p=path[i],c=p.clone().add(h.vec(.026,.126,.024))
    stem(b,[p,p.clone().lerp(c,.54),c],[.004,.003,.0016],vine,1,3,-.2,p)
    cucumberBlossom(b,h,c,phase+i,phase*.24,1)
  }
}

export function gardenVineShape(name,b,rng,h,variant=0,compact=false){
  if(name==='bean'){
    const plan=beanPlan(h,rng,variant);drawBean(b,h,plan,variant,compact)
  }else if(name==='cucumber'){
    const plan=cucumberPlan(h,rng,variant);drawCucumber(b,h,plan,compact)
  }else if(name==='pumpkin'){
    const plan=pumpkinPlan(h,rng,variant);drawPumpkin(b,h,plan,variant,compact)
  }else throw new RangeError(`Unknown garden vine: ${name}`)
}
