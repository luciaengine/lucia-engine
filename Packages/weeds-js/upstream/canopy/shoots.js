import {stream,tau} from '../random.js'

// A crown carries a few thousand shoots drawn from a handful of variants.
// Each variant lists its elements in local metres: Y runs along the shoot and
// Z points to the side that faces the sky. An element is one leaf or one piece
// of twig, stored in three texels.
//   0  position, kind (0 leaf, 1 twig)
//   1  rotation as a quaternion, Y along the blade and Z on its upper face
//   2  length, width, curl, random number
// The order is a stratified shuffle. Any prefix is an even sample of the
// whole shoot, which is what the distance levels draw.
export const variantCount=8,leafSlots=96,twigSlots=32,slots=leafSlots+twigSlots

// The root radius used for the distant shoot picture.
export const pictureRadius=leaf=>leaf.spray?.0030:.0034

export const cross=(a,b)=>[a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]]
export const unit=a=>{const l=Math.hypot(...a)||1;return a.map(v=>v/l)}
const add=(a,b,s=1)=>a.map((v,i)=>v+b[i]*s)

// Rotation whose Y axis is y and whose Z axis lies closest to z.
export function frameOf(y,z){
  y=unit(y)
  let x=cross(y,z)
  if(Math.hypot(...x)<1e-4)x=cross(y,Math.abs(y[0])<.8?[1,0,0]:[0,0,1])
  x=unit(x);z=cross(x,y)
  const t=x[0]+y[1]+z[2]
  if(t>0){const s=Math.sqrt(t+1)*2;return [(y[2]-z[1])/s,(z[0]-x[2])/s,(x[1]-y[0])/s,s/4]}
  if(x[0]>y[1]&&x[0]>z[2]){const s=Math.sqrt(1+x[0]-y[1]-z[2])*2;return [s/4,(y[0]+x[1])/s,(z[0]+x[2])/s,(y[2]-z[1])/s]}
  if(y[1]>z[2]){const s=Math.sqrt(1+y[1]-x[0]-z[2])*2;return [(y[0]+x[1])/s,s/4,(z[1]+y[2])/s,(z[0]-x[2])/s]}
  const s=Math.sqrt(1+z[2]-x[0]-y[1])*2
  return [(z[0]+x[2])/s,(z[1]+y[2])/s,s/4,(x[1]-y[0])/s]
}

// Beech and lime carry their leaves in two rows on zigzag twigs that spread
// in one plane, with one leaf at every bend.
function growSpray(leaf,r,{length,leaves,twigs,twig,blade,paths}){
  const run=(p,d,reach,count,w,parts=2)=>{
    const across=unit([d[1],-d[0],r.range(-.12,.12)]),at=[p]
    paths?.push(at)
    for(let j=0;j<count;j++){
      const side=j%2?1:-1
      d=unit(add(d,[r.range(-.10,.10),.05,r.range(-.10,.08)]))
      const q=add(p,unit(add(d,across,.16*side)),reach/count)
      blade(q,[0,1,2].map(k=>across[k]*side*r.range(.8,1.1)+d[k]*r.range(.35,.75)),1.04-.2*Math.abs(j/count-.45),at)
      p=q;at.push(q)
    }
    blade(p,d,.9,at)
    // Bends smaller than a leaf need no twig of their own.
    const step=Math.ceil(count/parts)
    for(let j=0;j<count;j+=step){const e=Math.min(count,j+step);twig(at[j],at[e],w*(1-.5*j/count))}
    return at
  }
  const main=run([0,0,0],unit([r.range(-.15,.15),1,r.range(0,.15)]),length,13,pictureRadius(leaf),3)
  for(let k=0;k<leaf.arms;k++){
    const side=k%2?1:-1,a=r.range(.75,1.1)
    run(main[1+k],unit([side*Math.sin(a),Math.cos(a),r.range(-.18,.22)]),length*r.range(.42,.60)*(1-.058*k),k<4?8:k<7?7:6,.0019)
  }
  return {leaves:leaves.slice(0,leafSlots),twigs:twigs.slice(0,twigSlots)}
}

function growShoot(leaf,r,v,paths){
  // One variant in four is a long shoot that reaches out of the leaf mass.
  const leaves=[],twigs=[],long=v%4===3?1.32:1,length=leaf.shoot*r.range(.82,1.12)*long
  const twig=(a,b,w)=>twigs.push({p:a,d:add(b,a,-1),w})
  // Blades turn their upper face to the light and droop from the petiole.
  function blade(p,out,size=1,path){
    const L=r.range(...leaf.length)*size
    const d=unit([out[0],out[1],out[2]+r.range(-.25,.35)])
    const wish=[r.range(-.55,.55)-.35*d[0],r.range(-.45,.45),1],along=wish[0]*d[0]+wish[1]*d[1]+wish[2]*d[2]
    const face=unit(add(wish,d,-along))
    // Mature blades pull towards level.
    const flat=unit([face[0]*(1-leaf.level),face[1]*(1-leaf.level),face[2]*(1-leaf.level)+leaf.level]),w=cross(face,flat),k=1/(1+face[2]*flat[2]+face[0]*flat[0]+face[1]*flat[1])
    const lay=v=>{const a=cross(w,v),b=cross(w,a);return v.map((x,i)=>x+a[i]+k*b[i])}
    leaves.push({node:p,path,p:add(p,d,L*.09),d:lay(d),face:lay(face),L,W:L*leaf.width*r.range(.88,1.12),curl:r.range(-.35,.75),h:r()})
  }
  function rosette(p,d,count,size,path){
    const x=unit(cross(d,[.13,.2,.97])),y=cross(x,d),turn=r()*tau
    for(let i=0;i<count;i++){
      const a=turn+i*2.399,open=.75+.25*(i%3)
      const o=[0,1,2].map(k=>open*(x[k]*Math.cos(a)+y[k]*Math.sin(a))+d[k]*r.range(.25,.75))
      blade(add(p,d,-.012*i),o,size*(1-.055*(i%4)),path)
    }
  }
  if(leaf.spray)return growSpray(leaf,r,{length,leaves,twigs,twig,blade,paths})
  // Main axis with a slight zigzag, crowned by the leading rosette.
  const axis=[[0,0,0]],steps=5
  paths?.push(axis)
  let d=[r.range(-.2,.2),1,r.range(0,.2)]
  for(let i=0;i<steps;i++){
    d=unit(add(d,[r.range(-.3,.3),.25,r.range(-.12,.22)]))
    const q=add(axis[i],d,length/steps*(1.25-.1*i))
    twig(axis[i],q,pictureRadius(leaf)-.0004*i);axis.push(q)
  }
  rosette(axis[steps],d,leaf.rosette+1,1.05,axis)
  for(let k=0;k<leaf.arms;k++){
    const side=k%2?1:-1,a=r.range(.55,1.05),reach=length/long*r.range(.24,.60)*(1-.045*k)
    let e=unit([side*Math.sin(a),Math.cos(a),r.range(-.25,.42)]),p=axis[1+k%(steps-1)]
    const path=[p]
    paths?.push(path)
    for(let j=0;j<3;j++){
      e=unit(add(e,[r.range(-.22,.22),.16,r.range(-.1,.2)]))
      const q=add(p,e,reach/3)
      twig(p,q,.0021-.0004*j);path.push(q)
      if(j<2)blade(q,[side*r.range(.3,.9)*(j?-1:1),r.range(.1,.7),0],.9,path)
      p=q
    }
    rosette(p,e,leaf.rosette-(k+v)%3,r.range(.86,1.02),path)
  }
  // Scattered single leaves fill the rest of the budget.
  while(leaves.length<leafSlots){
    const a=r()*tau
    blade(axis[1+Math.floor(r()*(steps-1))],[Math.cos(a),r.range(-.1,.6),.5*Math.sin(a)],r.range(.7,.95),axis)
  }
  return {leaves:leaves.slice(0,leafSlots),twigs:twigs.slice(0,twigSlots)}
}

// Bit reversal spreads consecutive slots over the whole list.
export function spread(list){
  // Visit even slots first, then odd slots, recursively. This gives
  // the same order as sorting on reversed bits, even for an uneven count.
  const out=[]
  let k=0
  function fill(i,stride){
    if(i+stride>=list.length){out[i]=list[k++];return}
    fill(i,2*stride);fill(i+stride,2*stride)
  }
  if(list.length)fill(0,1)
  return out
}

// Positive Z faces the sky. A shortened shoot droops under its leaves,
// then turns up at the end. Warp bud and socket together. Keep the blade
// size and petiole extension. The vertex material uses this same curve.
export function shootPoint(p,cut){
  const {x,y,z}=p
  p.x=x*(1-.55*cut)
  p.y=y*(1-cut)
  p.z=z*(1-.32*cut)+cut*(.36*y*(y-.66)-.22*x*x)
  return p
}

// Mean of the two leaf-area samples used by the lighting volume.
export function shootCentre(p,j,out,i,along=.3,scale=p[j+3]){
  const a=p[j+4],b=p[j+5],c=p[j+6],d=p[j+7],k=scale*along
  out[i]=p[j]+2*k*(a*b-c*d)
  out[i+1]=p[j+1]+k*(1-2*(a*a+c*c))
  out[i+2]=p[j+2]+2*k*(b*c+a*d)
}

// A sphere per variant, centred along its own Y axis. Allow for the
// longest petiole (.32 lengths), blade growth, breadth, curl and tip buds.
// Using a metre around every base spends close geometry behind the eye.
export function shootBounds(data){
  return Array.from({length:variantCount},(_,v)=>{
    const start=v*slots*12,end=start+slots*12
    let along=0
    for(let i=start;i<end;i+=12)along=Math.max(along,(data[i+1]+data[i+8])*.5)
    let radius=along+.02
    for(let i=start;i<end;i+=12){
      // A shortened spray moves its centre down the axis by the
      // same fraction. The maximum offset occurs at one of the two
      // ends of the linear interpolation, even for an arched shoot.
      const x=data[i],y=data[i+1],z=data[i+2],end=shootPoint({x,y,z},1)
      const offset=Math.max(Math.hypot(x,y-along,z),Math.hypot(end.x,end.y,end.z))
      radius=Math.max(radius,offset+.02+(data[i+3]?1:1.75)*data[i+8])
    }
    return {along,radius}
  })
}

// Split the foliage along its widest axis, down to groups of eight. Each
// pair shares a larger card, then two pairs merge and so on.
// Keep the representative closest to the group's leaf centre. Every level
// is a prefix of the next one, with all original attachments at full detail.
export function mergeShoots(p,count,source){
  const pos=new Float32Array(count*3),ids=new Uint16Array(count)
  for(let i=0;i<count;i++){
    shootCentre(p,12*i,pos,3*i)
    ids[i]=i
  }
  const stages=[[],[],[],[]]
  function split(lo,hi){
    const n=hi-lo
    if(n===1)return ids[lo]
    if(n===2){
      // Both attachments are equally far from the midpoint until the
      // shoot grows. Prefer the one reaching back towards the other when
      // enlarged, favouring level sprays on a near tie.
      const error=(i,j)=>{
        let e=.01*Math.abs(1-2*(p[12*i+4]**2+p[12*i+6]**2))
        for(let k=0;k<3;k++){
          const a=pos[3*i+k],b=pos[3*j+k]
          e+=((a-b)*.5+(a-p[12*i+k])*.33)**2
        }
        return e
      }
      const a=ids[lo],b=ids[lo+1],keep=error(a,b)>error(b,a)?1:0
      stages[3].push(ids[lo+1-keep])
      return ids[lo+keep]
    }
    let axis=0,span=0
    for(let k=0;k<3;k++){
      let low=Infinity,high=-Infinity
      for(let j=lo;j<hi;j++){
        const v=pos[3*ids[j]+k]
        low=Math.min(low,v);high=Math.max(high,v)
      }
      if(high-low>span){axis=k;span=high-low}
    }
    const half=n>8?8*Math.floor((n+7)/16):n>4?4:2,mid=lo+half
    ids.subarray(lo,hi).sort((a,b)=>pos[3*a+axis]-pos[3*b+axis])
    let a=split(lo,mid),b=split(mid,hi)
    if(n>8){
      if(a!==undefined)stages[0].push(a)
      if(b!==undefined)stages[0].push(b)
      return
    }
    let x=0,y=0,z=0,m=0
    for(let j=lo;j<hi;j++){
      const i=ids[j],w=p[12*i+3]**2
      x+=w*pos[3*i];y+=w*pos[3*i+1];z+=w*pos[3*i+2];m+=w
    }
    const error=i=>(pos[3*i]-x/m)**2+(pos[3*i+1]-y/m)**2+(pos[3*i+2]-z/m)**2
    if(error(b)<error(a))[a,b]=[b,a]
    stages[n>4?1:2].push(b)
    return a
  }
  if(count){
    const only=split(0,count)
    if(only!==undefined)stages[0].push(only)
  }
  const out=new Float32Array(p.length)
  let at=0
  for(const stage of stages)for(const i of spread(stage)){
    if(source)source[at/12]=i
    out.set(p.subarray(12*i,12*i+12),at);at+=12
  }
  return out
}

// A four-leaf lateral on upright shoots. Take a real short run from the
// same growth, including the crowded end of an oak rosette.
export const spurLeaves=4
function shortRun(leaf,path,leaves){
  const next=leaf.spray?path[0]:add(path.at(-1),unit(add(path.at(-1),path.at(-2),-1)),-.085)
  const local=p=>add(p,next,-1)
  const points=leaf.spray?path.slice(0,spurLeaves+1).map(local):[[0,0,0],local(path.at(-1))]
  const blades=leaves.slice(0,spurLeaves).map(l=>({...l,node:local(l.node),p:local(l.p),path:points}))
  return {paths:[points],leaves:blades}
}

export function spurBlades(leaf){
  const out=new Float32Array(spurLeaves*12)
  shootPaths(leaf,variantCount).leaves.forEach((l,i)=>out.set([...l.p,0,...frameOf(l.d,l.face),l.L,l.W,l.curl,l.h],i*12))
  return out
}

// Repeat the same growth with the unabridged axes and leaf sockets.
// Only the close draw needs these. The packed pictures keep their layout.
export function shootPaths(leaf,v){
  const paths=[],{leaves,twigs}=growShoot(leaf,stream(131+v*977),v,paths)
  if(v===variantCount)return shortRun(leaf,paths[0],leaves)
  return {paths,leaves:spread(leaves),twigs}
}

export function shootVariants(leaf,seed=1){
  const data=new Float32Array(variantCount*slots*12)
  let area=0
  for(let v=0;v<variantCount;v++){
    const {leaves,twigs}=growShoot(leaf,stream(seed*131+v*977),v)
    spread(leaves).forEach((l,i)=>{
      area+=l.L*l.W*leaf.area
      data.set([...l.p,0,...frameOf(l.d,l.face),l.L,l.W,l.curl,l.h],(v*slots+i)*12)
    })
    spread(twigs).forEach((t,i)=>{
      data.set([...t.p,1,...frameOf(t.d,[0,0,1]),Math.hypot(...t.d)*1.03,t.w*2,0,0],(v*slots+leafSlots+i)*12)
    })
  }
  return {data,area:area/variantCount}
}
