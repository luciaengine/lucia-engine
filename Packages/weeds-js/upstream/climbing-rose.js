import {finite,positive,random,cellSeed} from './seed.js'
import {plantBuilder,helpers} from './plants.js'

const {paint,vec,turn}=helpers
const front=vec(0,0,1)
const cross=d=>vec(-d.y,d.x,0)
const offset=(p,d,s)=>p.clone().addScaledVector(d,s)
const defaultPath=[[0,0],[-.07,.57],[.11,1.22],[-.03,1.79],[.13,2.13],[.61,2.43],[1.37,2.43]]
const colors={
  pink:[0xffd3cd,0xfa869b,0xb72a4c],
  cream:[0xfff9e3,0xffdfad,0xe29d5d],
  red:[0xed3a51,0xc20a2c,0x550b20]
}

// A signed distance bounds an entire disk, including all rotations of a leaf.
// Certify the swept stem with short capsules where it hugs the opening.
// Coordinates are in the same wall plane as the final, scaled positions.
function wall(options,scale){
  const {depthAt,allowAt,clearanceAt}=options
  for(const [name,fn] of Object.entries({depthAt,allowAt,clearanceAt})){
    if(fn!=null&&typeof fn!=='function')throw new TypeError(name+' must be a function')
  }
  const depth=depthAt?(x,y)=>finite(depthAt(x*scale,y*scale),'depthAt result')/scale:()=>0
  const room=clearanceAt?p=>finite(clearanceAt(p.x*scale,p.y*scale),'clearanceAt result')/scale-.001:()=>Infinity
  function disk(p,r){
    if(room(p)<r)return false
    if(!allowAt)return true
    if(!allowAt(p.x*scale,p.y*scale))return false
    for(let i=0;i<12;i++){
      const a=i*turn/12
      if(!allowAt((p.x+r*Math.cos(a))*scale,(p.y+r*Math.sin(a))*scale))return false
    }
    return true
  }
  function tube(a,b,r,n=0){
    if(!clearanceAt&&!allowAt)return true
    const half=.5*Math.hypot(a.x-b.x,a.y-b.y)
    const mid=a.clone().lerp(b,.5)
    if(disk(mid,half+r))return true
    if(n>=8||!disk(mid,r))return false
    return tube(a,mid,r,n+1)&&tube(mid,b,r,n+1)
  }
  return {room,depth,disk,tube}
}

function layout(profile,options,sample){
  const {leaf,girth,fan}=profile
  const {variant=0,seed=0,path=defaultPath}=options
  const {samples,length}=sample(path,positive(options.internode??profile.internode,'internode'))
  const {room,depth,disk,tube}=wall(options,(options.height??profile.height)/profile.height)
  const branches=[],leaves=[],heads=[],main=[]
  const n=samples.length-1,phase=random(cellSeed(seed,variant,571))()*turn
  for(let i=0;i<=n;i++){
    const t=i/n,axis=samples[Math.min(n,i+1)].clone().sub(samples[Math.max(0,i-1)]).normalize()
    const wave=i&&i<n?.028*Math.sin(i*.88+phase)+.009*Math.sin(i*1.41):0
    const r=girth*(.185+.815*(1-t)**1.39)
    const previous=main.at(-1),pad=(previous?.r??r)*1.08
    let p=offset(samples[i],cross(axis),wave)
    const clear=q=>disk(q,r*1.08)&&(!previous||tube(previous.p,q,pad))
    if(!clear(p)){
      p=samples[i].clone()
      if(!clear(p))break
    }
    p.z=depth(p.x,p.y)+r+.008+.015*(1-Math.cos(1.34*i))
    main.push({p,r,axis,t:.735*t})
  }
  if(main.length>1)branches.push(main)
  const foliage=(node,aim,size,rng)=>{
    const angle=(rng()-.5)*.81
    const d=aim.clone().applyAxisAngle(front,angle)
    d.y-=.13+rng()*.49
    d.z=.16+rng()*.51
    d.normalize()
    const p=node.p
    const len=Math.min(leaf*size*(.83+.41*rng()),room(p)/1.16)
    if(len<.042||!disk(p,len*1.16)||!options.path&&p.y<len*.87)return
    leaves.push({p,d,len,spin:(rng()-.5)*1.41,tone:rng(),birth:Math.min(.93,node.t+.021)})
  }
  const cluster=(node,axis,rng)=>{
    const base=turn*rng(),count=2+Math.floor(rng()*2.38)
    const weight=.78+.38*rng()
    for(let k=0;k<count;k++){
      const angle=base+k*2.39
      const x=Math.cos(angle),y=Math.sin(angle)
      const reach=k?.074+.061*rng():.013
      const size=(k?.036+.022*rng():.064)*weight
      const facing=vec(.52*x+axis.x*.24,.34+.53*y,.77+.28*rng()).normalize()
      const aim=vec(x*reach+.024*axis.x,y*reach+.032,.087+.06*rng())
      const p=node.p.clone().add(aim)
      p.z=Math.max(p.z,depth(p.x,p.y)+size*1.25)
      const r=Math.min(size,room(p)/1.28)
      if(r<.024||!disk(p,r*1.28)||!tube(node.p,p,.004))continue
      if(heads.some(h=>p.distanceToSquared(h.p)<(.76*(r+h.r))**2))continue
      const birth=Math.min(.932,node.t+.036+.045*rng())
      heads.push({p,r,facing,base:node.p,birth,spin:angle,fold:k===count-1&&rng()<.58?.57:1})
    }
  }
  for(let i=1;i<main.length;i++){
    const node=main[i],rng=random(cellSeed(seed+variant*509,i,37))
    const {p,axis}=node
    const across=cross(axis),sign=i%2?1:-1
    const off=across.clone().multiplyScalar(sign)
    foliage(node,off,.93,rng)
    if(i===main.length-1){
      cluster(node,axis,rng)
      continue
    }
    const steps=(i%3?3:2)+Math.floor(rng()*3)
    const size=(i%3?1:.73)*fan*(.58+.59*rng())*(.63+.37*Math.sin(Math.PI*i/n))
    const shoot=[{...node,r:Math.min(node.r,girth*.382)}]
    // Alternate long flowering laterals and short sprays along the cane.
    // Deflect a lateral into the free side of the guide if the jamb blocks it.
    const forward=.23+.62*rng()
    const dir=off.clone().multiplyScalar(.87).addScaledVector(axis,forward)
    dir.y+=.21
    dir.z=(i%3?.19:.73)+.36*rng()
    dir.normalize()
    if(room(offset(p,dir,size*.7))<.055){
      dir.addScaledVector(off,-1.23).addScaledVector(axis,.33).normalize()
    }
    for(let j=1;j<=steps;j++){
      const f=j/steps,last=shoot.at(-1)
      dir.applyAxisAngle(front,(rng()-.5)*.61)
      dir.y+=.098;dir.normalize()
      const q=offset(last.p,dir,size/steps)
      const r=girth*(.364-.266*f)
      q.z=Math.max(q.z,depth(q.x,q.y)+r+.009)
      if(!tube(last.p,q,last.r*1.08)||!disk(q,r*1.09))break
      const entry={p:q,r,t:node.t+.123*f}
      shoot.push(entry)
      const aim=cross(dir).multiplyScalar((i+j)%2?1:-1).addScaledVector(dir,.52)
      foliage(entry,aim,1.14-.26*f,rng)
      if(j===steps)foliage(entry,dir,.79,rng)
    }
    if(shoot.length>1){
      branches.push(shoot)
      if(i>1&&(i%4===0||i%4===1&&rng()>.72)&&shoot.length>2)cluster(shoot.at(-1),dir,rng)
    }
  }
  // Renewal canes overlap the woody runner, with a different rhythm on
  // each plant. Each fork starts on an actual stem node.
  for(let i=1;i<main.length-4;i+=12){
    const rng=random(cellSeed(seed,variant,673+i))
    const branch=[{...main[i],r:main[i].r*.68}]
    const total=Math.min(main.length-i-1,8+Math.floor(rng()*5))
    const sign=room(offset(main[i].p,cross(main[i].axis),.13))<.082?-1:1
    for(let j=1;j<=total;j++){
      const target=main[i+j],v=j/total
      const x=cross(target.axis)
      const wave=(.077+.039*Math.sin(9*v+phase))*Math.sin(v*2.83)
      const p=offset(target.p,x,wave*sign)
      p.z=Math.max(depth(p.x,p.y)+.018,p.z+.085*Math.sin(v*2.91))
      const previous=branch.at(-1),r=branch[0].r*(1-.83*v)
      if(!tube(previous.p,p,previous.r*1.08))break
      const node={p,r,t:target.t+.035}
      branch.push(node)
      foliage(node,x.multiplyScalar(j%2?-1:1).addScaledVector(target.axis,.26),1.04,rng)
      if(j===total&&i>1&&rng()>.4)cluster(node,target.axis,rng)
    }
    if(branch.length>1)branches.push(branch)
  }
  return {branches,leaves,heads,length,depth}
}

// A compound leaf rotates at the stem. All five leaflets and the petiole
// use the same pivot, so a partially grown shoot cannot shed a leaflet.
function foliage(b,node,level,palette,depth){
  const {p,d,len,spin,tone,birth}=node
  const side=cross(d).normalize().applyAxisAngle(d,spin)
  const face=vec().crossVectors(d,side).normalize()
  const mat=palette[Math.min(5,Math.floor(tone*6))]
  const emit=(q,n,t,x,light)=>{
    q.z=Math.max(q.z,depth(q.x,q.y)+.004)
    return b.point(q,n,mat,t,x,light,p,0,birth,p)
  }
  if(level<0){
    const x=offset(p,d,len*.44)
    const hub=emit(p.clone(),face,0,0,.72)
    emit(offset(x,side,-.21*len),face.clone().addScaledVector(side,-.45).normalize(),.44,-1,.91)
    emit(offset(p,d,len),face.clone().addScaledVector(d,.33).normalize(),1,0,1.15)
    emit(offset(x,side,.21*len),face.clone().addScaledVector(side,.45).normalize(),.44,1,.97)
    b.triangle(hub,hub+1,hub+2,0);b.triangle(hub,hub+2,hub+3,0)
    return
  }
  const along=t=>offset(p,d,len*t).addScaledVector(face,len*.084*t)
  const rachis=emit(offset(p,side,-.012*len),face,0,-1,.89)
  emit(offset(p,side,.012*len),face,0,1,1.15)
  emit(offset(along(.564),side,-.008*len),face,.564,-1,.94)
  emit(offset(along(.564),side,.008*len),face,.564,1,1.19)
  b.strip(rachis+2,2,0)
  const rim=level===2?[[.18,.19],[.32,.244],[.38,.22],[.49,.304],[.54,.257],[.65,.276],[.72,.203],[.81,.191]]:
    level===1?[[.29,.226],[.56,.293],[.79,.179]]:[[.5,.308]]
  for(let i=level===0?-1:-2;i<=(level===0?1:2);i++){
    const a=(level===0?i*.91:i*.587)+spin*.18
    const l=len*(level===0?.585-.086*Math.abs(i):.436-.057*Math.abs(i))
    const start=along(level===0?.415-.19*Math.abs(i):.564-.187*Math.abs(i))
    const aim=d.clone().multiplyScalar(Math.cos(a)).addScaledVector(side,Math.sin(a))
    const edge=vec().crossVectors(face,aim).applyAxisAngle(aim,.23*Math.sin(i*8.74+spin))
    const point=(t,x,light)=>{
      const q=offset(start,aim,t*l).addScaledVector(edge,x*l)
        .addScaledVector(face,l*(.24*t*(1-t)-.16*t*t-.26*Math.abs(x)))
      const n=face.clone().addScaledVector(edge,x*1.52).addScaledVector(aim,t*.75-.22).normalize()
      return emit(q,n,t,x*3,light)
    }
    const base=point(0,0,.61),tip=point(1,0,1.08)
    const hub=level?point(.48,0,1.32):base
    for(const sign of [-1,1]){
      let last=base
      for(const [t,x] of rim){
        const q=point(t,sign*x,.64+t*.28+sign*.062)
        if(last!==hub)b.triangle(hub,last,q,0)
        last=q
      }
      b.triangle(hub,last,tip,0)
    }
  }
}

function blossom(b,head,level,petals,hip,gold,calyx){
  const {p,r,facing:z,spin,birth,fold}=head
  const x=vec(z.z,0,-z.x).normalize(),y=vec().crossVectors(z,x)
  const radial=a=>x.clone().multiplyScalar(Math.cos(a)).addScaledVector(y,Math.sin(a))
  const emit=(dir,h,w,mat,t,shade,tilt,layer=0)=>{
    const q=offset(p,dir,r*w).addScaledVector(z,h*r)
    const normal=z.clone().multiplyScalar(1-Math.abs(tilt)*.64).addScaledVector(dir,tilt).normalize()
    // For petals the existing anchor channel stores a furled bud pose.
    // The hinge continues to mark the tip of the pedicel at every age.
    let anchor=p
    if(mat.kind===3){
      const f=level<=0?(w?.58:h>.5?1:0):t
      const belly=(.33-.174*layer)*Math.sin(f*Math.PI)**.83
      const radius=mat===gold?.024:mat===calyx?(.006+belly+.087*f)*fold:(.018+belly+.032*f)*fold
      anchor=offset(p,dir,r*radius).addScaledVector(z,r*f*(.884-.059*layer))
    }
    return b.point(q,normal,mat,t,0,shade,p,0,birth,anchor)
  }
  if(level<=0){
    // Retain every head and its darker throat, even on the compact silhouette.
    const n=level<0?6:9
    const hub=emit(x,level<0?.65:.014,0,petals[2],.1,.78,0)
    for(let i=0;i<n;i++){
      const dir=radial(spin+turn*i/n)
      emit(dir,.403+.14*(i%2),fold*(i%2?.84:.947),i%3?petals[0]:petals[1],1,.88,.59)
    }
    b.fan(hub,n,0)
    if(level===0){
      const throat=emit(x,.71,0,petals[2],.5,.87,0)
      for(let i=0;i<n;i++)b.triangle(throat,hub+1+i,hub+1+(i+1)%n,0)
    }
  }else{
    for(let i=0;i<5;i++){
      const a=spin+turn*i/5
      const k=emit(radial(a),0,0,calyx,0,.58,.41)
      emit(radial(a-.44),.051,.193,calyx,.19,.74,.92)
      emit(radial(a+.03),.232,.52*fold,calyx,.62,1.13,.91)
      emit(radial(a+.44),.051,.193,calyx,.19,.96,.92)
      b.triangle(k,k+1,k+3,0);b.triangle(k+1,k+2,k+3,0)
    }
    // Broad outer petals curl back. Taller, staggered petals overlap
    // around a tightly rolled centre. All fronts use the same calyx.
    const layers=level===2?[[7,.964,.41,.624],[6,.842,.61,.695],[6,.70,.761,.733],
      [5,.518,.842,.866],[4,.339,.899,1.076],[3,.187,.94,1.35]]:
      [[6,.956,.438,.718],[5,.751,.71,.856],[5,.49,.824,.936],[4,.216,.948,1.12]]
    for(const [j,[count,width,lift,spread]] of layers.entries()){
      const layer=j/(layers.length-1)
      for(let i=0;i<count;i++){
        const a=spin+2.39*j+turn*i/count
        const reach=width*(.956+.076*Math.sin(i*7.14+spin+j))*fold
        const height=lift*(1+.067*Math.sin(i*3.47+j+spin))+.079*(1-fold)
        const point=(t,u)=>{
          const cup=Math.sin(Math.PI*t)
          const dir=radial(a+spread*u+.31*t+.51*layer*t+.064*Math.sin(a*4))
          const w=reach*(.041+.93*t+.214*layer*cup)*(1-.105*u*u+.035*Math.sin(a*6.37+u*5.4))
          const wave=Math.cos(a*4+u*5.2)*.047
          const h=height*(t+.25*cup*(1-layer))+(wave+.054*u-.106*u*u)*t
          const shade=(.46+.566*t+.063*u+wave)*(1-.113*layer)
          const mat=petals[Math.min(2,Math.round(1.7*layer+.62*(1-t)))]
          return emit(dir,h,w,mat,t,shade,.891-1.29*t+.32*layer+wave*3.3,layer)
        }
        const start=point(0,0)
        const previous=point(.59,-.946)
        point(.58,0);point(.594,.95)
        b.triangle(start,previous,previous+1,0);b.triangle(start,previous+1,previous+2,0)
        const rim=point(.773,-1)
        if(level===2){
          point(.92,-.825);point(.987,-.571);point(1,-.287);point(.973,.014)
          point(1,.284);point(.981,.574);point(.926,.842);point(.791,.971)
          for(let k=0;k<2;k++){
            const l=previous+k,m=rim+k*4
            b.triangle(l,m,m+1,0);b.triangle(l,m+1,m+2,0)
            b.triangle(l,m+2,l+1,0)
            b.triangle(l+1,m+2,m+3,0);b.triangle(l+1,m+3,m+4,0)
          }
        }else{
          point(1,0);point(.84,1)
          b.strip(rim,3,0)
        }
      }
    }
    const center=emit(x,.792,0,petals[2],.54,.92,0)
    for(let i=0;i<7;i++)emit(radial(spin+turn*i/7),.833,fold*.113,petals[2],.62,.65,.67)
    b.fan(center,7,0)
    for(let i=0;i<5;i++){
      const a=spin+turn*i/5,h=.858+.022*Math.sin(spin+5.73*i)
      const k=emit(radial(a),.784,.028*fold,gold,.43,.5,0)
      emit(radial(a-.39),h,.063*fold,gold,.62,1.09,.39)
      emit(radial(a+.32),h,.071*fold,gold,.61,.92,.35)
      b.triangle(k,k+1,k+2,0)
    }
  }
  const n=level<0?3:level===2?8:6
  const top=emit(x,.52,0,hip,.9,1.12,0)
  const bottom=emit(x,0,0,hip,0,.62,0)
  for(let i=0;i<n;i++)emit(radial(spin+turn*i/n),.237,.204,hip,.5,.94,.98)
  for(let i=0;i<n;i++){
    const a=bottom+1+i,c=bottom+1+(i+1)%n
    b.triangle(bottom,a,c,0);b.triangle(top,c,a,0)
  }
}

// At distance, the fine laterals become tapered strips in the wall
// plane. Preserve their pivots, node positions and every flowering tip.
function twig(b,nodes,mat){
  for(const [i,{p,r,t}] of nodes.entries()){
    const d=nodes[Math.min(i+1,nodes.length-1)].p.clone().sub(nodes[Math.max(0,i-1)].p)
    const edge=cross(d).normalize()
    if(!edge.lengthSq())edge.x=1
    const k=b.point(offset(p,edge,-r),front,mat,.4,-1,.87,p,0,t)
    b.point(offset(p,edge,r),front,mat,.6,1,1,p,0,t)
    if(i)b.strip(k,2,0)
  }
}

export function trainRose(profile,options,sample,stem){
  const bloom=options.bloom??'pink'
  if(!Object.hasOwn(colors,bloom))throw new RangeError('Choose pink, cream or red for bloom')
  const plan=layout(profile,options,sample)
  return level=>roseShape(profile,plan,bloom,level,stem)
}

function roseShape(profile,plan,bloom,level,stem){
  const {branches,leaves,heads,length,depth}=plan
  const b=plantBuilder('climbingRose')
  const trunk=paint(0x64472b,0x69412a,.09)
  const shoot=paint(0x598134,0x85482a,.24,2)
  const petals=colors[bloom].map(c=>paint(c,0xb35a46,.47,3))
  const hip=paint(0x719233,0xdf3e1b,.13,4)
  const gold=paint(0xffbd3d,0xbb6525,.33,3),calyx=paint(0x56722a,0x765034,.29,3)
  const palette=Array.from({length:6},(_,i)=>{
    const leaf=paint(profile.green,profile.ripe,.56,1)
    leaf.a.lerp(paint(profile.tips,0,0).a,(i/5)**1.62*.83)
    leaf.b.multiplyScalar(.72+.42*i/5)
    return leaf
  })
  for(const [i,nodes] of branches.entries()){
    if(i&&level<0)twig(b,nodes,shoot)
    else stem(b,nodes,i?(level===2?4:3):[3,4,6,9][level+1],i?shoot:trunk,!i)
  }
  for(const leaf of leaves)foliage(b,leaf,level,palette,depth)
  for(const head of heads){
    const {base,p,birth}=head
    if(level<0)twig(b,[{p:base,r:.003,t:birth-.065},{p,r:.0024,t:birth-.065}],shoot)
    else b.stalk([base,p],[.003,.0024],shoot,0,3,birth-.065,base)
    blossom(b,head,level,petals,hip,gold,calyx)
  }
  return {...b.finish(),pathLength:length,shootCount:branches.length,leafCount:leaves.length,bloomCount:heads.length}
}
