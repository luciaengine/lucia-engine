// Sprung limbs: twigs give way to a passing body and swing back.
// No graphics here. A rig is a plain object of typed arrays, so a worker can
// build it, and the motion writes its poses straight into texture memory.

const {min,max,sqrt,exp,sin,cos,floor,ceil,abs,PI}=Math
const clamp=(x,a,b)=>x<a?a:x>b?b:x
const ease=(x,a,b)=>{const t=clamp((x-a)/(b-a),0,1);return t*t*(3-2*t)}
const sectors=8
// Lengths of the records below.
export const limbLayout=Object.freeze({path:8,bounds:16,ring:5,sample:6,shoot:6,segment:10,pose:8,row:128,tips:8})
const {path:P,bounds:B,ring:R,sample:S,shoot:H,segment:G,tips:tipCount}=limbLayout

// A joint is a quaternion and a shift, eight floats. Joint 0 never moves.
const work=new Float64Array(8),at=new Float64Array(3),turn=new Float64Array(4),old=new Float64Array(4),half=new Float64Array(4)
function rotate(q,i,x,y,z,out){
  const a=q[i],b=q[i+1],c=q[i+2],w=q[i+3]
  const u=2*(b*z-c*y),v=2*(c*x-a*z),t=2*(a*y-b*x)
  out[0]=x+w*u+b*t-c*v;out[1]=y+w*v+c*u-a*t;out[2]=z+w*t+a*v-b*u
}
function carry(q,i,x,y,z,out){
  rotate(q,i,x,y,z,out)
  out[0]+=q[i+4];out[1]+=q[i+5];out[2]+=q[i+6]
}
function multiply(a,ax,ay,az,aw,i,out,o){
  const x=a[i],y=a[i+1],z=a[i+2],w=a[i+3]
  out[o]=aw*x+ax*w+ay*z-az*y;out[o+1]=aw*y+ay*w+az*x-ax*z
  out[o+2]=aw*z+az*w+ax*y-ay*x;out[o+3]=aw*w-ax*x-ay*y-az*z
}
// The pose between two joints. Blend the two places of the anchor and not the
// shifts, or a fork would be pulled away from its parent.
function between(pose,first,c,x,y,z,out){
  const i=floor(c),f=c-i,a=8*(first+i)
  if(f<1e-5){for(let k=0;k<7;k++)out[k]=pose[a+k];return}
  const b=a+8
  carry(pose,a,x,y,z,at);const px=at[0],py=at[1],pz=at[2]
  carry(pose,b,x,y,z,at)
  const s=pose[a]*pose[b]+pose[a+1]*pose[b+1]+pose[a+2]*pose[b+2]+pose[a+3]*pose[b+3]<0?-f:f
  let n=0
  for(let k=0;k<4;k++){out[k]=pose[a+k]*(1-f)+pose[b+k]*s;n+=out[k]**2}
  n=1/sqrt(n);for(let k=0;k<4;k++)out[k]*=n
  const mx=px+(at[0]-px)*f,my=py+(at[1]-py)*f,mz=pz+(at[2]-pz)*f
  rotate(out,0,x,y,z,at)
  out[4]=mx-at[0];out[5]=my-at[1];out[6]=mz-at[2]
}
// Lay the centreline out again, one rigid edge after the other. That keeps the
// length of every branch under any pressure.
function posePath(rig,k,pose,first,base,x,y,z){
  const {paths,rings}=rig,p=P*k,start=paths[p],count=paths[p+1],pivot=paths[p+2]
  for(let i=0;i<=pivot;i++)for(let j=0,o=8*(first+start+i);j<7;j++)pose[o+j]=base[j]
  const size=sqrt(x*x+y*y+z*z)
  let r=R*(start+pivot)
  carry(base,0,rings[r],rings[r+1],rings[r+2],at)
  let px=at[0],py=at[1],pz=at[2]
  for(let j=0;j<4;j++)old[j]=base[j]
  for(let i=pivot+1;i<count;i++){
    const n=R*(start+i),o=8*(first+start+i)
    if(size>0){
      const a=size*rings[n+3]*.5,f=sin(a)/size
      multiply(base,x*f,y*f,z*f,cos(a),0,turn,0)
    }else for(let j=0;j<4;j++)turn[j]=base[j]
    let l=0
    for(let j=0;j<4;j++){half[j]=old[j]+turn[j];l+=half[j]**2;old[j]=turn[j]}
    l=1/sqrt(l);for(let j=0;j<4;j++){half[j]*=l;pose[o+j]=turn[j]}
    rotate(half,0,rings[n]-rings[r],rings[n+1]-rings[r+1],rings[n+2]-rings[r+2],at)
    px+=at[0];py+=at[1];pz+=at[2]
    rotate(turn,0,rings[n],rings[n+1],rings[n+2],at)
    pose[o+4]=px-at[0];pose[o+5]=py-at[1];pose[o+6]=pz-at[2];pose[o+7]=0
    r=n
  }
}

// One line of wood from fork to tip. The thickest child carries on.
function lines(nodes){
  const list=[],queue=[[-1,0,-1]]
  while(queue.length){
    const [from,first,parent]=queue.pop(),line=from<0?[]:[from],own=list.length
    for(let i=first;i>=0;){
      line.push(i)
      let next=-1
      for(const k of nodes[i].kids)if(next<0||nodes[k].radius>nodes[next].radius)next=k
      for(const k of nodes[i].kids)if(k!==next)queue.push([i,k,own])
      i=next
    }
    list.push({line,parent})
  }
  return list
}

/**
 * The sprung limbs of one plant. nodes: [{x,y,z,radius,parent}], parents before
 * their kids, in metres from the foot. kids lists are used where they exist. reach is how high a body can
 * touch, solid the radius in metres from which wood no longer gives way.
 * shoots are rigid sprays of leaves: {at:[x,y,z], points:[[x,y,z], ...]}.
 */
export function growLimbs(nodes,{reach=2.8,solid=.05,shortest=.16,shoots=[]}={}){
  if(!nodes?.length||!(reach>0)||!(solid>0))throw new RangeError('Expected nodes, reach and solid')
  if(!nodes[0].kids){
    nodes=nodes.map(n=>({...n,kids:[]}))
    nodes.forEach((n,i)=>{if(n.parent>=0)nodes[n.parent].kids.push(i)})
  }
  const all=lines(nodes),where=new Int32Array(nodes.length).fill(-1),place=new Int32Array(nodes.length)
  const list=[],segments=[],moving=[]
  let joints=1
  all.forEach(({line,parent},k)=>{
    const host=parent<0?null:list[parent],length=[0]
    // Coordinate of the fork on the run of the parent.
    const mount=host?host.first<0?host.still:host.first+place[line[0]]:0
    for(let i=1;i<line.length;i++){
      const a=nodes[line[i-1]],b=nodes[line[i]]
      length.push(length[i-1]+Math.hypot(b.x-a.x,b.y-a.y,b.z-a.z))
    }
    let pivot=0
    for(let i=host?1:0;i<line.length;i++)if(nodes[line[i]].radius>=solid)pivot=i
    const total=length.at(-1)-length[pivot]
    const inherits=!!host&&(host.first<0?host.still>0:place[line[0]]>host.pivot||host.inherits)
    const low=line.some((i,j)=>j>=pivot&&nodes[i].y<reach)
    const flex=total>shortest&&low
    const own={line,length,pivot,total,flex,inherits,mount,parent:-1,first:-1,still:inherits?mount:0,children:[],shoots:[],index:-1}
    if(flex){
      own.first=joints;joints+=line.length;own.index=moving.length;moving.push(own)
      let up=parent;while(up>=0&&list[up].first<0)up=all[up].parent
      if(up>=0&&inherits)own.parent=list[up].index
      const thick=ease(nodes[line[Math.min(pivot+1,line.length-1)]].radius,.002,solid)
      own.transition=max(.06,total*(.28+.12*thick))
      own.limit=min(1.05-.65*thick,1.1/max(.5,total));own.frequency=44-26*thick
    }
    if(host)host.children.push(own)
    for(let i=host?1:0;i<line.length;i++){where[line[i]]=k;place[line[i]]=i}
    for(let i=1;i<line.length;i++){
      const a=nodes[line[i-1]],b=nodes[line[i]]
      if(!flex&&!inherits&&min(a.y,b.y)>reach+.5)continue
      const c=flex?own.first+i:own.still
      segments.push(a.x,a.y,a.z,min(a.radius,b.radius*1.6),flex?c-1:c,b.x,b.y,b.z,b.radius,c)
    }
    list.push(own)
  })
  const rings=new Float32Array(joints*R),paths=new Int32Array(moving.length*P),bounds=new Float32Array(moving.length*B)
  for(const q of moving)q.line.forEach((i,j)=>{
    const n=nodes[i]
    rings.set([n.x,n.y,n.z,j>q.pivot?ease(q.length[j]-q.length[q.pivot],0,q.transition):0,n.radius],R*(q.first+j))
  })
  // Sprays hang on whatever wood is closest to their foot.
  const bind=binder({segments:new Float32Array(segments)})
  const tips=[],tipPoints=[],tipReach=[],ofShoot=new Float32Array(shoots.length)
  const owners=new Map(moving.map(q=>[q,[]]))
  const ownerOf=c=>{
    if(!(c>0))return null
    for(const q of moving)if(c>=q.first&&c<=q.first+q.line.length-1)return q
    return null
  }
  shoots.forEach((s,i)=>{
    const c=bind(...s.at),host=ownerOf(c)
    ofShoot[i]=c
    const near=s.points.some(p=>p[1]<reach)
    if(!host&&!near)return
    if(near){
      ofShoot[i]=joints++
      tips.push(...s.at,c,host?host.index:-1,i)
      for(let k=0;k<tipCount;k++)tipPoints.push(...(s.points[min(k,s.points.length-1)]))
      tipReach.push(max(...s.points.map(p=>Math.hypot(p[0]-s.at[0],p[1]-s.at[1],p[2]-s.at[2]))))
    }
    if(host)owners.get(host).push({at:s.at,points:s.points,c})
  })
  const samples=[],poses=[],turns=new Float32Array(moving.length*sectors*4)
  const pose=new Float32Array(joints*8);for(let i=0;i<joints;i++)pose[8*i+3]=1
  const rig={reach,solid,joints,paths,bounds,rings,segments:new Float32Array(segments),shoots:new Float32Array(tips),tipPoints:new Float32Array(tipPoints),tipReach:new Float32Array(tipReach),shootLimb:ofShoot,turns}
  const identity=new Float64Array([0,0,0,1,0,0,0,0]),base=new Float64Array(8)
  const low=reach+.35
  for(const q of moving){
    const first=samples.length/S,cloud=new Map(),span=(.072+.058*min(1,q.total))*max(1,solid/.05)
    const add=(x,y,z,r,weight,c)=>{
      if(y>low)return
      const key=Math.round(x/span)+','+Math.round(y/span)+','+Math.round(z/span),prev=cloud.get(key)
      if(!prev||prev[4]<weight)cloud.set(key,[x,y,z,r,weight,c])
    }
    const visit=(w,c0)=>{
      w.line.forEach((i,j)=>{
        if(c0<0&&j<=q.pivot)return
        const n=nodes[i];add(n.x,n.y,n.z,n.radius+.012,2.5,c0<0?q.first+j:c0)
      })
      for(const s of owners.get(w)??[])if(c0>=0||s.c>q.first+q.pivot)for(const p of s.points)add(...p,.035,1,c0<0?s.c:c0)
      for(const child of w.children){
        const c=c0<0?q.first+place[child.line[0]]:c0
        if(c0>=0||place[child.line[0]]>q.pivot)visit(child,c)
      }
    }
    visit(q,-1)
    const own=[...cloud.values()],lo=[1e9,1e9,1e9],hi=[-1e9,-1e9,-1e9],centre=[0,0,0]
    for(const s of own){
      samples.push(...s)
      for(let k=0;k<3;k++){lo[k]=min(lo[k],s[k]);hi[k]=max(hi[k],s[k]);centre[k]+=s[k]/own.length}
    }
    let range=0
    for(const s of own)range=max(range,Math.hypot(s[0]-centre[0],s[1]-centre[1],s[2]-centre[2])+s[3])
    paths.set([q.first,q.line.length,q.pivot,q.parent,own.length?1:0,first,own.length,poses.length],P*q.index)
    bounds.set([q.mount,q.limit,q.frequency,q.total,...centre,range,...lo,...hi],B*q.index)
    // The poses a limb may take: bent to eight sides. Hold them ready, so that
    // the contact only has to choose.
    const a=nodes[q.line[q.pivot]],b=nodes[q.line.at(-1)]
    let hx=b.x-a.x,hy=b.y-a.y,hz=b.z-a.z;const hl=Math.hypot(hx,hy,hz)||1;hx/=hl;hy/=hl;hz/=hl
    let lx=-hz,lz=hx;const ll=Math.hypot(lx,lz);if(ll<.003){lx=1;lz=0}else{lx/=ll;lz/=ll}
    const sx=-lz*hy,sy=lz*hx-lx*hz,sz=lx*hy,sl=Math.hypot(sx,sy,sz)||1
    for(let k=0;k<sectors;k++){
      const angle=k*PI/4,c=cos(angle),s=sin(angle)
      // A hanging bough can slide over a shoulder. Give that way more room.
      const most=k===2&&q.parent<0?max(q.limit,min(q.limit*1.45,.65,1.6/q.total)):q.limit
      const t=[(sx/sl*c+lx*s)*most,sy/sl*c*most,(sz/sl*c+lz*s)*most]
      turns.set([...t,1-.16*s],4*(q.index*sectors+k))
      posePath(rig,q.index,pose,0,identity,...t)
      for(const p of own){between(pose,0,p[5],p[0],p[1],p[2],base);carry(base,0,p[0],p[1],p[2],at);poses.push(at[0],at[1],at[2])}
    }
  }
  rig.samples=new Float32Array(samples);rig.poses=new Float32Array(poses)
  const box=[1e9,1e9,1e9,-1e9,-1e9,-1e9]
  const widen=(x,y,z)=>{if(y>low)return;box[0]=min(box[0],x);box[1]=min(box[1],y);box[2]=min(box[2],z);box[3]=max(box[3],x);box[4]=max(box[4],y);box[5]=max(box[5],z)}
  for(let i=0;i<rig.samples.length;i+=S)widen(...rig.samples.subarray(i,i+3))
  for(let i=0;i<tipPoints.length;i+=3)widen(tipPoints[i],tipPoints[i+1],tipPoints[i+2])
  rig.box=new Float32Array(box)
  return rig
}

// Find the wood a point belongs to, by the distance from the bark.
function binder({segments}){
  const cell=.25,cells=new Map(),key=(x,y,z)=>x*73856093^y*19349663^z*83492791
  for(let i=0;i<segments.length;i+=G){
    const lo=[0,1,2].map(k=>floor((min(segments[i+k],segments[i+5+k])-.12)/cell)),hi=[0,1,2].map(k=>floor((max(segments[i+k],segments[i+5+k])+.12)/cell))
    for(let x=lo[0];x<=hi[0];x++)for(let y=lo[1];y<=hi[1];y++)for(let z=lo[2];z<=hi[2];z++){
      const k=key(x,y,z),c=cells.get(k);if(c)c.push(i);else cells.set(k,[i])
    }
  }
  return (x,y,z)=>{
    const near=cells.get(key(floor(x/cell),floor(y/cell),floor(z/cell)))
    if(!near)return 0
    let best=.14,c=0
    for(const i of near){
      const ax=segments[i],ay=segments[i+1],az=segments[i+2],dx=segments[i+5]-ax,dy=segments[i+6]-ay,dz=segments[i+7]-az
      const px=x-ax,py=y-ay,pz=z-az,t=clamp((px*dx+py*dy+pz*dz)/max(1e-12,dx*dx+dy*dy+dz*dz),0,1)
      const d=sqrt((px-t*dx)**2+(py-t*dy)**2+(pz-t*dz)**2)-(segments[i+3]+(segments[i+8]-segments[i+3])*t)
      if(d<best-1e-6){best=d;c=segments[i+4]+(segments[i+9]-segments[i+4])*t}
    }
    return c
  }
}
const binders=new WeakMap()
/**
 * One number per point that names its place on the limbs, 0 for rigid wood.
 * group>1 binds that many points in a row as one piece, by the first of them.
 */
export function bindLimbs(rig,points,{stride=3,offset=0,group=1}={}){
  if(!binders.has(rig))binders.set(rig,binder(rig))
  const bind=binders.get(rig),n=Math.floor((points.length-offset-3)/stride)+1,out=new Float32Array(max(0,n))
  for(let i=0;i<n;i+=group){
    const k=offset+i*stride
    out.fill(bind(points[k],points[k+1],points[k+2]),i,min(n,i+group))
  }
  return out
}

// The distance of a point from a body that moves by `look` of its own trail.
function swept(b,x,y,z,look){
  const a=x-b.x,d=y-b.y,c=z-b.z
  const k=clamp((a*b.ox+d*b.oy+c*b.oz)*b.inv,-.65,look)
  const u=a-k*b.ox,v=d-k*b.oy,w=c-k*b.oz
  const s=clamp(u*b.ux+v*b.uy+w*b.uz,min(0,-.65*b.run,look*b.run),b.length+max(0,-.65*b.run,look*b.run))
  return (u-s*b.ux)**2+(v-s*b.uy)**2+(w-s*b.uz)**2
}
const body=()=>({id:null,x:0,y:0,z:0,ux:0,uy:1,uz:0,length:0,radius:0,dx:0,dy:0,dz:0,ox:0,oy:0,oz:0,inv:0,run:0,lead:1,route:1,speed:0,loX:0,loY:0,loZ:0,hiX:0,hiY:0,hiZ:0})
function prepareBody(b){
  // Across the body the trail sweeps an area, along it the body gets longer.
  b.run=b.dx*b.ux+b.dy*b.uy+b.dz*b.uz
  b.ox=b.dx-b.run*b.ux;b.oy=b.dy-b.run*b.uy;b.oz=b.dz-b.run*b.uz
  const o=b.ox**2+b.oy**2+b.oz**2;b.inv=o>1e-9?1/o:0
  const s=b.speed=sqrt(b.dx**2+b.dy**2+b.dz**2)
  b.lead=min(1.05,.7/max(s,.001));b.route=min(15,2.05/max(s,.001))
  const r=b.radius+.26
  for(const [lo,hi,p,u,d] of axes){
    const a=b[p],e=a+b[u]*b.length,l=b[d]*b.lead,t=-.65*b[d]
    b[lo]=min(a,e)+min(0,l,t)-r;b[hi]=max(a,e)+max(0,l,t)+r
  }
}
const axes=[['loX','hiX','x','ux','dx'],['loY','hiY','y','uy','dy'],['loZ','hiZ','z','uz','dz']]

// Sprays in loose cells, and which limbs carry others. Most of a tree is out of
// reach at any time, and a few boxes tell which part is not.
const layouts=new WeakMap()
function layoutOf(rig){
  let l=layouts.get(rig);if(l)return l
  const {shoots,tipReach,paths}=rig,n=shoots.length/H,cells=new Map(),carries=new Uint8Array(paths.length/P)
  for(let p=0;p<paths.length;p+=P)if(paths[p+3]>=0)carries[paths[p+3]]=1
  for(let k=0;k<n;k++){
    const x=shoots[H*k],y=shoots[H*k+1],z=shoots[H*k+2],r=tipReach[k]+.05,key=floor(x/.6)+','+floor(y/.6)+','+floor(z/.6)
    let c=cells.get(key);if(!c)cells.set(key,c={list:[],box:[1e9,1e9,1e9,-1e9,-1e9,-1e9]})
    c.list.push(k);const b=c.box
    b[0]=min(b[0],x-r);b[1]=min(b[1],y-r);b[2]=min(b[2],z-r);b[3]=max(b[3],x+r);b[4]=max(b[4],y+r);b[5]=max(b[5],z+r)
  }
  l={cells:[...cells.values()],carries};layouts.set(rig,l);return l
}

/**
 * Moves the limbs of the few plants that somebody touches.
 * rigs: the rigs of growLimbs. capacity: how many plants can move at once.
 * poses holds all joints for the graphics card, eight floats each.
 */
export function createLimbMotion(rigs,{capacity=4,bodies:most=4,recovery=.14,tick=1/60}={}){
  if(!Number.isInteger(capacity)||capacity<1)throw new RangeError('Limb capacity must be a positive integer')
  const big=(f)=>rigs.reduce((a,r)=>max(a,r?f(r):0),1)
  const joints=ceil(big(r=>r.joints)/limbLayout.row)*limbLayout.row,pathCount=big(r=>r.paths.length/P),shootCount=big(r=>r.shoots.length/H)
  const poses=new Float32Array(capacity*joints*8)
  const slots=Array.from({length:capacity},(_,i)=>({index:i,first:i*joints,plant:null,rig:null,live:false,near:false,
    turn:new Float32Array(pathCount*3),velocity:new Float32Array(pathCount*3),target:new Float32Array(pathCount*3),choice:new Int8Array(pathCount),
    awake:new Uint8Array(pathCount),process:new Uint8Array(pathCount),tip:new Float32Array(shootCount*3),tipVelocity:new Float32Array(shootCount*3),tipAwake:new Uint8Array(shootCount),tipNear:new Uint8Array(shootCount),settled:false,version:0}))
  const world=Array.from({length:most},body),last=Array.from({length:most},body),local=Array.from({length:most},body),close=new Array(most).fill(null)
  // The resting samples of one limb, carried along with its parent.
  const carried=new Float32Array(3*big(r=>{let m=0;for(let p=6;p<r.paths.length;p+=P)m=max(m,r.paths[p]);return m}))
  const wanted=Array.from({length:most*4},()=>({plant:null,distance:0}))
  const state={contacts:0,bent:0,angle:0}
  let count=0,before=0,remainder=0,started=false
  const base=new Float64Array(8),spring=new Float64Array(6)

  function clear(s){
    const {rig,first}=s
    for(const a of [s.turn,s.velocity,s.target,s.tip,s.tipVelocity])a.fill(0)
    s.awake.fill(0);s.process.fill(0);s.choice.fill(-1);s.tipAwake.fill(0);s.settled=false;s.version++
    poses.fill(0,8*first,8*(first+joints))
    for(let i=first;i<first+(rig?.joints??1);i++)poses[8*i+3]=1
    s.live=false
  }
  // Exact solution of the damped spring over one tick. It meets a body without
  // overshoot, and swings a little past its rest when the body has gone.
  function swing(x,v,i,tx,ty,tz,rate,release,most){
    const pressed=tx*tx+ty*ty+tz*tz>0
    if(!pressed&&!x[i]&&!x[i+1]&&!x[i+2]&&!v[i]&&!v[i+1]&&!v[i+2])return false
    let a,b,c,d
    if(pressed){const e=exp(-rate*tick);a=e*(1+rate*tick);b=e*tick;c=-rate*rate*b;d=e*(1-rate*tick)}
    else{
      const damping=.5,f=release*sqrt(1-damping*damping),decay=exp(-damping*release*tick),p=cos(f*tick)*decay
      b=sin(f*tick)*decay/f;a=p+damping*release*b;c=-release*release*b;d=p-damping*release*b
    }
    spring[0]=tx;spring[1]=ty;spring[2]=tz
    let step=0,speed=0,left=0
    for(let k=0;k<3;k++){
      const o=x[i+k]-spring[k],n=spring[k]+o*a+v[i+k]*b
      v[i+k]=v[i+k]*d+o*c;spring[3+k]=n-x[i+k];step+=spring[3+k]**2;speed+=v[i+k]**2
    }
    const limit=tick*most,f=step>limit*limit?limit/sqrt(step):1,g=speed>most*most?most/sqrt(speed):1
    speed*=g*g
    for(let k=0;k<3;k++){x[i+k]+=spring[3+k]*f;v[i+k]*=g;left+=(x[i+k]-spring[k])**2}
    if(left<1e-7&&speed<1e-5){for(let k=0;k<3;k++){x[i+k]=spring[k];v[i+k]=0}return false}
    return true
  }
  function touched(rig,b0,n){
    const {bounds}=rig
    for(let j=0;j<n;j++){
      const b=local[j]
      if(b.hiX>bounds[b0+8]&&b.loX<bounds[b0+11]&&b.hiY>bounds[b0+9]&&b.loY<bounds[b0+12]&&b.hiZ>bounds[b0+10]&&b.loZ<bounds[b0+13])return true
    }
    return false
  }
  function choose(s,k,n){
    const {rig}=s,{paths,bounds,samples,poses:ready,turns}=rig,p=P*k,b0=B*k,t=3*k
    const first=paths[p+5],many=paths[p+6],own=paths[p+7],limit=bounds[b0+1]
    s.target[t]=s.target[t+1]=s.target[t+2]=0
    carry(base,0,bounds[b0+4],bounds[b0+5],bounds[b0+6],at)
    const mx=at[0],my=at[1],mz=at[2]
    let contacts=0,ready3=false
    for(let j=0;j<n;j++){
      const b=local[j],r=bounds[b0+7]+b.radius+.055
      if(swept(b,mx,my,mz,b.lead)>r*r)continue
      if(!ready3){
        ready3=true
        for(let i=0;i<many;i++){const o=S*(first+i);carry(base,0,samples[o],samples[o+1],samples[o+2],at);carried[3*i]=at[0];carried[3*i+1]=at[1];carried[3*i+2]=at[2]}
      }
      for(let i=0;i<many;i++){
        const q=b.radius+samples[S*(first+i)+3]+.055
        if(swept(b,carried[3*i],carried[3*i+1],carried[3*i+2],b.lead)<q*q)contacts++
      }
    }
    if(!contacts)return 0
    // Only bodies that the limb can meet in any of its poses take part below.
    const wide=bounds[b0+7]+2*bounds[b0+3]*sin(min(PI,1.5*limit)/2)+.085
    let m=0
    for(let j=0;j<n;j++){const b=local[j],r=wide+b.radius;if(swept(b,mx,my,mz,b.route)<r*r||swept(b,mx,my,mz,b.lead)<r*r)close[m++]=b}
    const tx=s.turn[t],ty=s.turn[t+1],tz=s.turn[t+2],bent=tx*tx+ty*ty+tz*tz
    const locked=paths[p+3]<0&&s.choice[k]>=0&&bent>.012*limit*limit
    let best=Infinity,win=locked?s.choice[k]:0
    // The side of the last step first: it mostly wins and ends the others early.
    const start=max(0,s.choice[k])
    if(!locked)for(let v=0;v<sectors;v++){
      const w=(start+v)%sectors
      const o=4*(k*sectors+w)
      // Hold on to the side once taken, or a central hit would dither.
      let loss=turns[o+3]*many*.00012+(bent>.0004?max(0,-(turns[o]*tx+turns[o+1]*ty+turns[o+2]*tz))*.026/(limit*limit):0)
      for(let i=0;i<many&&loss<best;i++){
        const e=own+3*(w*many+i),q=S*(first+i);carry(base,0,ready[e],ready[e+1],ready[e+2],at)
        for(let j=0;j<m;j++){
          const b=close[j],r=b.radius+samples[q+3]+.085,d=swept(b,at[0],at[1],at[2],b.route)
          if(d<r*r)loss+=(r-sqrt(d))**2*samples[q+4]
        }
      }
      if(loss<best){best=loss;win=w}
    }
    s.choice[k]=win
    // The smallest turn that clears every body. A graze only moves the tips.
    let amount=0
    for(let i=0;i<many&&amount<.999;i++){
      const o=S*(first+i),e=own+3*(win*many+i)
      const x=carried[3*i],y=carried[3*i+1],z=carried[3*i+2]
      carry(base,0,ready[e],ready[e+1],ready[e+2],at);const a=at[0]-x,g=at[1]-y,c=at[2]-z
      if(a*a+g*g+c*c<1e-6)continue
      for(let j=0;j<m;j++){
        const b=close[j],r=b.radius+samples[o+3]+.055,d2=swept(b,x,y,z,b.lead)
        if(d2>=r*r)continue
        const envelope=ease(r-sqrt(d2),0,.155)
        if(envelope<=amount)continue
        let lo=amount/envelope,hi=1
        if(swept(b,x+a,y+g,z+c,b.lead)>r*r){
          if(swept(b,x+lo*a,y+lo*g,z+lo*c,b.lead)>=r*r)continue
          for(let q=0;q<5;q++){const f=(lo+hi)/2;if(swept(b,x+f*a,y+f*g,z+f*c,b.lead)<r*r)lo=f;else hi=f}
        }
        amount=max(amount,hi*envelope)
      }
    }
    const o=4*(k*sectors+win)
    for(let j=0;j<3;j++)s.target[t+j]=turns[o+j]*amount
    return contacts
  }
  function tipStep(s,k,n,pace){
    const {rig,tip,tipVelocity}=s,{shoots,tipPoints}=rig,o=H*k,rx=shoots[o],ry=shoots[o+1],rz=shoots[o+2],t=3*k
    const host=shoots[o+4],resting=!tip[t]&&!tip[t+1]&&!tip[t+2]&&!tipVelocity[t]&&!tipVelocity[t+1]&&!tipVelocity[t+2]
    const still=resting&&!(host>=0&&s.process[host])
    if(still){at[0]=rx;at[1]=ry;at[2]=rz}
    else{between(poses,s.first,shoots[o+3],rx,ry,rz,base);carry(base,0,rx,ry,rz,at)}
    let near=false
    const fx=at[0],fy=at[1],fz=at[2],reach=rig.tipReach[k]+.045
    for(let j=0;j<n&&!near;j++){
      const b=local[j],r=reach+b.radius,a=fx-b.x,d=fy-b.y,c=fz-b.z,h=clamp(a*b.ux+d*b.uy+c*b.uz,0,b.length)
      near=(a-h*b.ux)**2+(d-h*b.uy)**2+(c-h*b.uz)**2<r*r
    }
    if(still){
      if(!near)return 0
      between(poses,s.first,shoots[o+3],rx,ry,rz,base)
    }
    let deep=0,wx=0,wy=0,wz=0
    if(near)for(let i=0;i<tipCount;i++){
      const e=3*(tipCount*k+i),x=tipPoints[e],y=tipPoints[e+1],z=tipPoints[e+2]
      carry(base,0,x,y,z,at);const px=at[0],py=at[1],pz=at[2]
      for(let j=0;j<n;j++){
        const b=local[j],r=b.radius+.045
        const a=px-b.x,d=py-b.y,c=pz-b.z,h=clamp(a*b.ux+d*b.uy+c*b.uz,0,b.length)
        let nx=a-h*b.ux,ny=d-h*b.uy,nz=c-h*b.uz;const d2=nx*nx+ny*ny+nz*nz
        if(d2>=r*r)continue
        const depth=r-sqrt(d2);if(depth<=deep)continue
        rotate(base,0,x-rx,y-ry,z-rz,at)
        // Lift a little, and lean back where the body comes from ahead.
        ny+=.015;nx+=b.dx*.12;nz+=b.dz*.12
        const cx=at[1]*nz-at[2]*ny,cy=at[2]*nx-at[0]*nz,cz=at[0]*ny-at[1]*nx,l=sqrt(cx*cx+cy*cy+cz*cz)
        if(l<1e-5)continue
        const f=min(1.15,depth/max(.048,.8*sqrt(at[0]**2+at[1]**2+at[2]**2)))/l
        wx=cx*f;wy=cy*f;wz=cz*f;deep=depth
      }
    }
    const going=swing(tip,tipVelocity,t,wx,wy,wz,46,23,12*pace)
    const x=tip[t],y=tip[t+1],z=tip[t+2],size=sqrt(x*x+y*y+z*z),q=8*(s.first+rig.shootLimb[shoots[o+5]])
    s.tipAwake[k]=going||size?1:0
    if(!size){for(let j=0;j<7;j++)poses[q+j]=base[j];return going?2:0}
    carry(base,0,rx,ry,rz,at);const px=at[0],py=at[1],pz=at[2],f=sin(size/2)/size
    multiply(base,x*f,y*f,z*f,cos(size/2),0,poses,q)
    rotate(poses,q,rx,ry,rz,at)
    poses[q+4]=px-at[0];poses[q+5]=py-at[1];poses[q+6]=pz-at[2]
    return going?2:1
  }
  function parentOf(s,k){
    const r=R*s.rig.paths[P*k]
    between(poses,s.first,s.rig.bounds[B*k],s.rig.rings[r],s.rig.rings[r+1],s.rig.rings[r+2],base)
  }
  function advance(s,n){
    const {rig,turn,target}=s,{paths,bounds}=rig,many=paths.length/P,{cells,carries}=layoutOf(rig)
    let speed=0,live=false,busy=false
    for(let j=0;j<n;j++)speed=max(speed,min(4.5,local[j].speed/recovery))
    // Nobody moves and every spring has come to rest: keep the pose.
    if(s.settled&&speed===0&&n===s.met){state.bent+=s.bent;state.angle=max(state.angle,s.angle);return}
    const pace=.5+.36*speed,ahead=clamp(1.13-.16*speed,.38,1)
    s.met=n;s.bent=0;s.angle=0;s.version++
    for(let k=0;k<many;k++){
      const p=P*k,t=3*k,up=paths[p+3],inherited=up>=0&&s.awake[up]===1
      s.process[k]=s.awake[k]||inherited||touched(rig,B*k,n)?1:0
      if(!s.process[k])continue
      parentOf(s,k)
      let awake=inherited
      state.contacts+=paths[p+6]?choose(s,k,n):0
      const going=swing(turn,s.velocity,t,target[t],target[t+1],target[t+2],bounds[B*k+2],bounds[B*k+2]*.5,(up<0?6:1.65)*pace/(bounds[B*k+3]+.2))
      const size=turn[t]**2+turn[t+1]**2+turn[t+2]**2
      if(going)busy=true
      if(going||size>0){awake=live=true;s.bent++;s.angle=max(s.angle,sqrt(size))}else s.choice[k]=-1
      s.awake[k]=awake?1:0
      if(!carries[k])continue
      // Children meet the body from where the parent is about to be.
      const a=turn[t]+(target[t]-turn[t])*ahead,b=turn[t+1]+(target[t+1]-turn[t+1])*ahead,c=turn[t+2]+(target[t+2]-turn[t+2])*ahead
      posePath(rig,k,poses,s.first,base,a,b,c)
    }
    state.bent+=s.bent;state.angle=max(state.angle,s.angle)
    for(let k=0;k<many;k++)if(s.process[k]){parentOf(s,k);posePath(rig,k,poses,s.first,base,turn[3*k],turn[3*k+1],turn[3*k+2])}
    for(const {list,box} of cells){
      let near=0
      for(let j=0;j<n&&!near;j++){const b=local[j];if(b.hiX>box[0]&&b.loX<box[3]&&b.hiY>box[1]&&b.loY<box[4]&&b.hiZ>box[2]&&b.loZ<box[5])near=1}
      for(let i=0;i<list.length;i++)s.tipNear[list[i]]=near
    }
    for(let k=0,o=4;o<rig.shoots.length;k++,o+=H){
      if(!s.tipNear[k]&&!s.tipAwake[k]&&!(rig.shoots[o]>=0&&s.process[rig.shoots[o]]))continue
      const moved=tipStep(s,k,n,pace)
      if(moved)live=true
      if(moved===2)busy=true
    }
    s.live=live;s.settled=!busy
  }
  // A body in the space of one plant. matrix is its inverse placement, column
  // major, with one scale for the ground and one for the height.
  function toLocal(a,b,m){
    const to=(x,y,z,w,k)=>x*m[k]+y*m[4+k]+z*m[8+k]+w*m[12+k]
    b.x=to(a.x,a.y,a.z,1,0);b.y=to(a.x,a.y,a.z,1,1);b.z=to(a.x,a.y,a.z,1,2)
    b.dx=to(a.dx,a.dy,a.dz,0,0);b.dy=to(a.dx,a.dy,a.dz,0,1);b.dz=to(a.dx,a.dy,a.dz,0,2)
    const u=to(a.ux,a.uy,a.uz,0,0),v=to(a.ux,a.uy,a.uz,0,1),w=to(a.ux,a.uy,a.uz,0,2),l=sqrt(u*u+v*v+w*w)
    b.ux=u/l;b.uy=v/l;b.uz=w/l;b.length=a.length*l;b.radius=a.radius*sqrt(m[0]*m[0]+m[1]*m[1]+m[2]*m[2])
    prepareBody(b)
  }
  // Distance of the foot of a plant, or Infinity where the body cannot touch it.
  function beside({rig:{box},inverse:m},a,pad){
    const s=sqrt(m[0]*m[0]+m[1]*m[1]+m[2]*m[2]),v=m[5]
    const ex=a.x+a.ux*a.length*.5,ey=a.y+a.uy*a.length*.5,ez=a.z+a.uz*a.length*.5
    const x=ex*m[0]+ey*m[4]+ez*m[8]+m[12],y=ex*m[1]+ey*m[5]+ez*m[9]+m[13],z=ex*m[2]+ey*m[6]+ez*m[10]+m[14]
    const r=(a.radius+a.length*.5+pad+a.speed*1.2)*s
    if(x+r<box[0]||x-r>box[3]||z+r<box[2]||z-r>box[5]||y+r*max(1,v/s)<box[1]||y-r*max(1,v/s)>box[4])return Infinity
    return Math.hypot(x,z)/s
  }
  function inside(plant,n,pad){
    let best=Infinity
    for(let j=0;j<n;j++)best=min(best,beside(plant,world[j],pad))
    return best
  }
  function assign(plants,n){
    let want=0
    for(const s of slots)if(s.plant)s.near=inside(s.plant,n,.5)<Infinity
    // A plant keeps its place until it hangs still, so nothing ever jumps.
    for(const s of slots)if(s.plant&&!s.near&&!s.live){s.plant.slot=-1;s.plant=s.rig=null}
    if(!n)return
    for(const p of plants){
      if(!p.rig||p.slot>=0)continue
      const d=inside(p,n,.25)
      if(d===Infinity)continue
      let i=want<wanted.length?want++:-1
      if(i<0)continue
      for(;i>0&&wanted[i-1].distance>d;i--){wanted[i].plant=wanted[i-1].plant;wanted[i].distance=wanted[i-1].distance}
      wanted[i].plant=p;wanted[i].distance=d
    }
    for(let i=0;i<want;i++){
      let free=null
      for(const s of slots)if(!s.plant){free=s;break}
      if(!free)break
      free.plant=wanted[i].plant;free.rig=free.plant.rig;free.plant.slot=free.index;free.near=true;clear(free)
    }
  }
  /**
   * bodies: [{id,x,y,z,radius,height,up}] with x,y,z at the foot.
   * plants: [{rig,inverse,slot:-1}]. Returns whether anything moves.
   */
  function update(seconds,bodies,plants,n=bodies.length){
    n=min(n,most)
    before=count
    for(let i=0;i<before;i++)Object.assign(last[i],world[i])
    count=n
    const dt=min(.1,max(0,seconds))
    for(let i=0;i<n;i++){
      const a=bodies[i],b=world[i],u=a.up,l=u?Math.hypot(u.x??u[0],u.y??u[1],u.z??u[2]):1
      b.ux=u?(u.x??u[0])/l:0;b.uy=u?(u.y??u[1])/l:1;b.uz=u?(u.z??u[2])/l:0
      b.id=a.id;b.radius=a.radius;b.length=max(0,a.height-2*a.radius)
      b.x=a.x+b.ux*a.radius;b.y=a.y+b.uy*a.radius;b.z=a.z+b.uz*a.radius
      let prev=null
      for(let j=0;j<before;j++)if(last[j].id===b.id)prev=last[j]
      b.dx=b.dy=b.dz=0
      if(prev&&seconds>0&&Math.hypot(b.x-prev.x,b.y-prev.y,b.z-prev.z)<max(1.2,12*seconds)){
        const k=1-exp(-seconds/.06),f=recovery/seconds
        b.dx=prev.dx+((b.x-prev.x)*f-prev.dx)*k;b.dy=prev.dy+((b.y-prev.y)*f-prev.dy)*k;b.dz=prev.dz+((b.z-prev.z)*f-prev.dz)*k
        const s=Math.hypot(b.dx,b.dy,b.dz),g=s>.76?.76/s:s<.002?0:1;b.dx*=g;b.dy*=g;b.dz*=g
      }
      b.speed=Math.hypot(b.dx,b.dy,b.dz)
    }
    assign(plants,n)
    let active=false
    for(const s of slots)if(s.plant)active=true
    state.contacts=state.bent=state.angle=0
    if(!active){started=false;remainder=0;return false}
    const total=(started?remainder:0)+dt,steps=started?floor(total/tick+1e-8):dt>0?1:0
    remainder=started?max(0,total-steps*tick):0
    started=true
    for(let k=1;k<=steps;k++){
      const f=dt?clamp(1-(remainder+(steps-k)*tick)/dt,0,1):1
      for(let i=0;i<n;i++){
        const a=world[i]
        a.sx=a.x;a.sy=a.y;a.sz=a.z
        let prev=null
        for(let j=0;j<before;j++)if(last[j].id===a.id)prev=last[j]
        if(prev&&a.speed>0){a.x=prev.x+(a.x-prev.x)*f;a.y=prev.y+(a.y-prev.y)*f;a.z=prev.z+(a.z-prev.z)*f}
      }
      for(const s of slots)if(s.plant){
        // Only bodies within reach of this plant take part.
        let close=0
        if(s.near)for(let i=0;i<n;i++)if(beside(s.plant,world[i],.5)<Infinity)toLocal(world[i],local[close++],s.plant.inverse)
        advance(s,close)
      }
      for(let i=0;i<n;i++){const a=world[i];a.x=a.sx;a.y=a.sy;a.z=a.sz}
    }
    return true
  }
  return {poses,joints,capacity,slots,state,update,
    get moving(){return slots.some(s=>s.live)},
    /** Place of a resting point under the current pose, for tests and tools. */
    locate(slot,limb,x,y,z,out=[0,0,0]){
      between(poses,slots[slot].first,limb,x,y,z,base);carry(base,0,x,y,z,out);return out
    },
    reset(plants=[]){for(const s of slots){if(s.plant)s.plant.slot=-1;s.plant=s.rig=null;s.live=false}for(const p of plants)p.slot=-1;count=before=0;started=false}}
}
