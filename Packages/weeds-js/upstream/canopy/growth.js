import {stream,tau} from '../random.js'
import {planLimbs,planDome,cloudRoom,raise} from './limbs.js'

// Branches compete for light, year by year. Every leafy node shades a cone
// of cells below it. Every bud reads the light left in its own cell. The sum
// of that light flows down to the foot and back up again, favouring the
// better lit side of each fork, and decides which buds extend. Branches that
// no longer earn their keep are shed. Limbs, gaps and the leafy shell all
// follow from this one rule, so no two crowns repeat a clump.
// CPU only and free of Three.js, so that a worker can run it.

const YOUNG=0,DEAD=2,SNAG=3

// Half width of the crown at relative height t between its base and its top.
export function crownWidth(profile,t){
  if(t<0||t>1)return 0
  const x=t*(profile.length-1),i=Math.min(profile.length-2,Math.floor(x)),u=x-i
  const p=k=>profile[Math.max(0,Math.min(profile.length-1,k))]
  const a=p(i-1),b=p(i),c=p(i+1),d=p(i+2)
  return Math.max(0,b+.5*u*(c-a+u*(2*a-5*b+4*c-d+u*(3*(b-c)+d-a))))
}

function envelope(habit,height,r,neighbours,lean){
  const {base,width,profile,lump=.16}=habit
  // Low frequencies only. A lobe spans a whole limb, never a single shoot.
  const waves=Array.from({length:5},(_,i)=>({k:1+i%3,phase:r()*tau,rise:r.range(-3,3),
    amp:lump*r.range(.4,1)/(1+.35*(i%3))}))
  return (x,y,z,progress)=>{
    const foot=base*height*Math.min(1,progress*1.12)
    const t=(y-foot)/(height-foot)
    if(t<-.02||t>1)return 0
    x-=lean[0]*y*y/height;z-=lean[1]*y*y/height
    const angle=Math.atan2(z,x)
    let scale=1
    for(const w of waves)scale+=w.amp*Math.sin(w.k*angle+w.rise*t*2+w.phase)
    let edge=Math.max(.02*height,width*height*crownWidth(profile,Math.max(0,t))*scale)
    const distance=Math.hypot(x,z)
    for(const [nx,nz,radius] of neighbours){
      const d=Math.hypot(nx,nz)||1,along=(x*nx+z*nz)/d
      // Crowns stop short of each other and leave a narrow gap.
      if(along>0)edge=Math.min(edge,Math.max(.5,d-radius)/Math.max(.05,along/(distance||1)))
    }
    const q=distance/edge
    return q<.8?1:Math.max(0,1-(q-.8)/.28)
  }
}

// Sky light through a lattice of leaf area, nine directions from the zenith
// down to 45 degrees. Transmittance, one in the open.
function createSky(reach,height,cell){
  const nx=Math.ceil(2*reach/cell)+3,ny=Math.ceil(height/cell)+3,plane=nx*nx,shift=[0,0,0]
  const area=new Float32Array(plane*ny),sky=new Float32Array(plane*ny).fill(1),path=new Float32Array(plane*ny)
  const cellOf=(x,y,z)=>{
    const a=Math.floor((x+reach)/cell+shift[0])+1,b=Math.floor(y/cell+shift[1])+1,c=Math.floor((z+reach)/cell+shift[2])+1
    return a<0||b<0||c<0||a>=nx||b>=ny||c>=nx?-1:a+c*nx+b*plane
  }
  return {
    // A new lattice position every year, or the cells print through as
    // level layers of leaves.
    clear(r){area.fill(0);sky.fill(0);for(let k=0;k<3;k++)shift[k]=r()},
    deposit(x,y,z,w){const i=cellOf(x,y,z);if(i>=0)area[i]+=w},
    sweep(){
      let sum=0
      for(let dz=-1;dz<=1;dz++)for(let dx=-1;dx<=1;dx++){
        const length=Math.hypot(dx,1,dz),weight=dx||dz?(dx&&dz?.6:.8):1.4,offset=plane+dx+dz*nx
        sum+=weight
        for(let b=ny-1;b>=0;b--)for(let c=0;c<nx;c++)for(let a=0;a<nx;a++){
          const i=a+c*nx+b*plane
          const out=b===ny-1||a+dx<0||a+dx>=nx||c+dz<0||c+dz>=nx
          const above=out?0:path[i+offset]
          path[i]=above+area[i]*length
          sky[i]+=weight*Math.exp(-above-.35*area[i])
        }
      }
      for(let i=0;i<sky.length;i++)sky[i]/=sum
    },
    read(x,y,z){
      const u=(x+reach)/cell+shift[0]+.5,v=y/cell+shift[1]+.5,w=(z+reach)/cell+shift[2]+.5
      const a=Math.floor(u),b=Math.floor(v),c=Math.floor(w),fx=u-a,fy=v-b,fz=w-c
      if(a<0||b<0||c<0||a+1>=nx||b+1>=ny||c+1>=nx)return 1
      const i=a+c*nx+b*plane,row=i=>sky[i]*(1-fx)+sky[i+1]*fx
      return (row(i)*(1-fz)+row(i+nx)*fz)*(1-fy)+(row(i+plane)*(1-fz)+row(i+plane+nx)*fz)*fy
    }
  }
}

export function growFrame(habit,{seed=1,height=18,years=habit.years,neighbours=[],lean}={}){
  const r=stream(seed+77),step=habit.internode*height/18
  const tilt=lean??[r.range(-1,1)*habit.lean,r.range(-1,1)*habit.lean]
  // One tree in five keeps the wilder frame of an old solitary.
  const wild=habit.wild&&seed%5===3,dome=habit.plan&&{...habit.plan,...habit.forms?.[seed%5]},stem=(habit.plan?.stem??0)*height,plan=dome&&raise(wild?planLimbs(habit.wild,height,r):planDome(dome,height,r),habit.plan.stem,height,r),whole=height+stem
  const room=plan?cloudRoom(plan.clouds,wild?habit.wild:dome,r):envelope(habit,height,r,neighbours,tilt)
  const cell=step*1.05,reach=(plan?Math.max(...plan.clouds.map(c=>Math.max(Math.abs(c[0]),Math.abs(c[2]))+1.4*c[3])):habit.width*1.45*height)+2*cell
  const nx=Math.ceil(2*reach/cell),ny=Math.ceil((1.12*height+stem)/cell)+3,plane=nx*nx
  const shade=new Float32Array(plane*ny)
  const depth=habit.shadeDepth??6,strength=Array.from({length:depth+1},(_,q)=>habit.shade*habit.shadeFall**-q)

  const cap=90000
  const P=new Float32Array(cap*3),D=new Float32Array(cap*3),light=new Float32Array(cap),flow=new Float32Array(cap)
  const parent=new Int32Array(cap),main=new Int32Array(cap).fill(-1),side=new Int32Array(cap).fill(-1)
  const born=new Int16Array(cap),order=new Uint8Array(cap),state=new Uint8Array(cap),size=new Int32Array(cap)
  const budLight=new Float32Array(cap),sideLight=new Float32Array(cap),leafy=new Uint8Array(cap),rank=new Int32Array(cap)
  let n=0

  const index=(x,y,z)=>{
    const a=Math.floor((x+reach)/cell),b=Math.floor(y/cell)+1,c=Math.floor((z+reach)/cell)
    return a<1||c<1||b<1||a>=nx-1||c>=nx-1||b>=ny-1?-1:a+c*nx+b*plane
  }
  function cast(i,sign){
    const at=index(P[3*i],P[3*i+1],P[3*i+2])
    if(at<0)return
    const b=Math.floor(at/plane),c=Math.floor(at%plane/nx),a=at%nx
    // Cones of one depth would space the shoots into level layers.
    const reachDown=2+(Math.imul(i+1,2654435761)>>>8)%(depth-1)
    for(let q=0;q<=reachDown&&b-q>=0;q++){
      const s=sign*strength[q]
      for(let z=Math.max(0,c-q);z<=Math.min(nx-1,c+q);z++){
        const row=(b-q)*plane+z*nx
        for(let x=Math.max(0,a-q);x<=Math.min(nx-1,a+q);x++)shade[row+x]+=s
      }
    }
  }
  // The cones above only reach a few shoots down. Once a year the sky is
  // also followed through the whole crown on a coarser lattice, so that
  // nothing keeps growing in the dark middle.
  const deep=createSky(reach,1.12*height+stem,2.6*cell)
  // A leafy node does not shade itself.
  function read(x,y,z,own){
    const at=index(x,y,z)
    return at<0?0:Math.max(0,1-Math.max(0,shade[at]-own*strength[0]))*deep.read(x,y,z)
  }
  function add(from,x,y,z,dx,dy,dz,level,year){
    const i=n++
    P[3*i]=x;P[3*i+1]=y;P[3*i+2]=z;D[3*i]=dx;D[3*i+1]=dy;D[3*i+2]=dz
    parent[i]=from;born[i]=year;order[i]=level;state[i]=YOUNG
    rank[i]=from<0?0:rank[from]+1
    leafy[i]=1;cast(i,1)
    return i
  }
  add(-1,0,0,0,0,1,0,0,0)
  const golden=habit.roll??2.4,v=[0,0,0],phase=r()*tau
  // Direction of a lateral bud. Beech, linden and elm lay their shoots out
  // in flat sprays; oak and birch turn around the axis.
  function lateral(i){
    const dx=D[3*i],dy=D[3*i+1],dz=D[3*i+2]
    let ax=-dz,az=dx
    const l=Math.hypot(ax,az)
    if(l<.05){ax=1;az=0}else{ax/=l;az/=l}
    // b completes the frame and points up on a slanted branch.
    let bx=-dy*az*1,by=dx*az-dz*ax,bz=dy*ax
    if(by<0){bx=-bx;by=-by;bz=-bz}
    const flat=order[i]?habit.flat??0:0
    const turn=rank[i]*golden+phase,sign=rank[i]%2?1:-1
    const c=(1-flat)*Math.cos(turn)+flat*sign,s=(1-flat)*Math.sin(turn)+flat*.12
    const length=Math.hypot(c,s)||1,a=habit.angle*r.range(.8,1.2)
    const ca=Math.cos(a),sa=Math.sin(a)/length
    v[0]=ca*dx+sa*(c*ax+s*bx);v[1]=ca*dy+sa*s*by;v[2]=ca*dz+sa*(c*az+s*bz)
  }
  // Returns the first new node.
  function extend(from,dx,dy,dz,level,count,length,year){
    let at=from,first=-1
    for(let k=0;k<count&&n<cap-200;k++){
      const x=P[3*at],y=P[3*at+1],z=P[3*at+2]
      const c=index(x+dx*step,y+dy*step,z+dz*step)
      if(c<0)break
      // Lean towards the brighter neighbouring cells.
      const gx=shade[c-1]-shade[c+1],gy=shade[c-plane]-shade[c+plane],gz=shade[c-nx]-shade[c+nx]
      const g=Math.hypot(gx,gy,gz)||1,w=habit.seek*(level?1:.35),j=habit.crook*(level?1:.45)
      dx+=w*gx/g+r.range(-j,j);dy+=w*gy/g+(level?habit.up:habit.upright)+r.range(-j,j)*.8;dz+=w*gz/g+r.range(-j,j)
      // Flat sprays level out as they reach away from the trunk.
      if(level&&habit.flat)dy-=habit.flat*.22*(dy-.12)
      const l=Math.hypot(dx,dy,dz)||1
      dx/=l;dy/=l;dz/=l
      const next=add(at,x+dx*length,y+dy*length,z+dz*length,dx,dy,dz,level,year)
      if(first<0)first=next
      else main[at]=next
      at=next
    }
    return first
  }
  const drop=i=>{
    if(leafy[i]){leafy[i]=0;cast(i,-1)}
    state[i]=DEAD
  }
  // Lay the frame down as old wood. Every elbow and end can still sprout.
  const frame=new Uint8Array(cap),thick=new Uint8Array(cap),places=[]
  for(const limb of plan?.limbs??[]){
    let at=limb.from?places[limb.from[0]][limb.from[1]]:0
    const own=[at],line=[[P[3*at],P[3*at+1],P[3*at+2]]],elbows=new Set()
    for(let i=1;i<limb.points.length;i++){
      const a=limb.points[i-1],d=limb.points[i].map((v,k)=>v-a[k]),parts=Math.max(1,Math.round(Math.hypot(...d)/step))
      for(let j=1;j<=parts;j++)line.push(a.map((v,k)=>v+d[k]*j/parts+(j<parts?r.range(-.1,.1)*step:0)))
      elbows.add(line.length-1)
    }
    // Decades of wood have rounded the elbows.
    for(let turn=0;turn<2;turn++)for(let i=1,last=line[0];i<line.length-1;i++){
      const now=line[i]
      line[i]=now.map((v,k)=>.5*v+.25*(last[k]+line[i+1][k]));last=now
    }
    // One fork to a node. A second one moves along the parent.
    while(side[at]>=0&&main[at]>=0)at=main[at]
    for(let i=1;i<line.length;i++){
      const [x,y,z]=line[i],d=line[i].map((v,k)=>v-line[i-1][k]),l=Math.hypot(...d),next=add(at,x,y,z,d[0]/l,d[1]/l,d[2]/l,limb.level,0)
      frame[next]=1;parent[next]=at
      if(main[at]<0)main[at]=next
      else side[at]=next
      at=next
      if(elbows.has(i))own.push(at)
    }
    places.push(own)
  }
  const stubs=[]
  let top=0
  for(let year=1;year<=years&&n<cap-4000;year++){
    const progress=year/years
    // Every living tip leafs out each spring, older wood behind it is bare.
    for(let i=0;i<n;i++)if(leafy[i]&&main[i]>=0&&year-born[i]>habit.leafYears){leafy[i]=0;cast(i,-1)}
    deep.clear(r)
    for(let i=0;i<n;i++)if(leafy[i])deep.deposit(P[3*i],P[3*i+1],P[3*i+2],habit.veil)
    deep.sweep()
    // Light travels to the foot.
    light.fill(0,0,n);size.fill(0,0,n)
    for(let i=n-1;i>=0;i--){
      if(state[i]===DEAD)continue
      const x=P[3*i],y=P[3*i+1],z=P[3*i+2]
      const open=main[i]<0||side[i]<0?read(x,y,z,leafy[i])*room(x,y,z,progress):0
      budLight[i]=main[i]<0?open:0
      // Dormant buds on old wood no longer wake.
      sideLight[i]=side[i]===-1&&i>1&&year-born[i]<habit.budYears?open*.82:0
      light[i]+=budLight[i]+sideLight[i];size[i]+=1
      const p=parent[i]
      if(p>=0){light[p]+=light[i];size[p]+=size[i]}
    }
    // Shed whole branches from the inside out. The clear stem rises too.
    const clear=habit.base*height*habit.clear*Math.min(1,progress*1.05)
    for(let i=1;i<n;i++){
      const p=parent[i]
      if(state[i]===DEAD)continue
      if(state[p]===DEAD){drop(i);continue}
      if(frame[i]||side[p]!==i||year-born[i]<habit.patience)continue
      if(light[i]/size[i]<habit.shed||order[p]===0&&P[3*p+1]<clear){
        if(size[i]>6&&light[i]/size[i]<habit.shed&&r()<.5)stubs.push([p,P[3*i],P[3*i+1],P[3*i+2],D[3*i],D[3*i+1],D[3*i+2],order[i]])
        side[p]=-2;drop(i)
      }
    }
    // ... and back up again. Weak buds pause, strong ones run on.
    flow[0]=Math.min(habit.vigour*light[0],habit.budget??1e9)
    const last=n,apical=habit.apical+(habit.apicalOld-habit.apical)*Math.min(1,progress/(habit.turnover??.6))
    for(let i=0;i<last;i++){
      if(state[i]===DEAD)continue
      const share=order[i]?habit.branchApical??.52:apical
      const m=main[i]>=0?light[main[i]]:budLight[i],s=side[i]>=0?light[side[i]]:sideLight[i]
      const total=share*m+(1-share)*s
      if(!total)continue
      const toMain=flow[i]*share*m/total,toSide=flow[i]-toMain
      if(main[i]>=0)flow[main[i]]=toMain
      else if(m>0){
        const count=Math.min(habit.maxRun,Math.floor(toMain+r()*.7))
        if(count)main[i]=extend(i,D[3*i],D[3*i+1],D[3*i+2],order[i],count,step*r.range(.86,1.14),year)
      }
      if(side[i]>=0)flow[side[i]]=toSide
      else if(s>0){
        const count=Math.min(habit.maxRun,Math.floor(toSide+r()*.5))
        if(count){
          lateral(i)
          side[i]=extend(i,v[0],v[1],v[2],Math.min(6,order[i]+1),count,step*r.range(.82,1.08),year)
        }
      }
    }
    for(let i=last;i<n;i++)top=Math.max(top,P[3*i+1])
  }
  // Limbs broke off along the old wood and left thick stubs.
  const old=[]
  for(let i=1;i<n;i++)if(frame[i]&&order[i]===1&&side[i]<0&&main[i]>=0&&state[i]!==DEAD&&rank[i]>4)old.push(i)
  for(let k=0;k<habit.snags&&old.length;k++){
    const [i]=old.splice(Math.floor(r()*old.length),1)
    lateral(i)
    let at=i
    const parts=1+Math.floor(r()*2.5)
    for(let j=0;j<parts;j++){
      const y=v[1]+.25
      at=add(at,P[3*at]+v[0]*step,P[3*at+1]+y*step,P[3*at+2]+v[2]*step,v[0],y,v[2],2,0)
      leafy[at]=0;cast(at,-1);state[at]=SNAG;thick[at]=j===parts-1?r.range(13,24):0
    }
  }
  // Leave broken stubs where a few large limbs died last.
  for(const [p,x,y,z,dx,dy,dz,level] of habit.snags?stubs.slice(-6*habit.snags):[]){
    if(state[p]===DEAD||r()>.3||leafy[p])continue
    let at=add(p,x,y,z,dx,dy,dz,level,0)
    leafy[at]=0;cast(at,-1);state[at]=SNAG
    if(r()<.6){
      at=add(at,x+step*dx,y+step*(dy-.12),z+step*dz,dx,dy-.12,dz,level,0)
      leafy[at]=0;cast(at,-1);state[at]=SNAG
    }
  }
  // Compact in growth order. Parents still precede their children.
  const map=new Int32Array(n).fill(-1),nodes=[],scale=whole/Math.max(top,.6*whole)
  for(let i=0;i<n;i++){
    if(state[i]===DEAD)continue
    const p=parent[i]
    if(p>=0&&map[p]<0)continue
    map[i]=nodes.length
    const x=P[3*i],y=P[3*i+1],z=P[3*i+2]
    nodes.push({x:x*scale,y:y*scale,z:z*scale,dx:D[3*i],dy:D[3*i+1],dz:D[3*i+2],
      parent:p<0?-1:map[p],order:order[i],age:years-born[i],light:read(x,y,z,leafy[i]),
      dead:state[i]===SNAG,thick:thick[i],frame:frame[i]===1,kids:[],radius:0})
    if(p>=0)nodes[map[p]].kids.push(map[i])
  }
  return {nodes,step:step*scale,height:whole,grown:n,top}
}

// Pipe model. The exponent is solved so that the foot has the girth of the
// species while every shoot tip keeps the thickness of a real twig.
export function thicken(nodes,foot,tip=.0032,heavy=1){
  const load=new Float64Array(nodes.length)
  function run(e){
    load.fill(0)
    for(let i=nodes.length-1;i>=0;i--){
      if(!nodes[i].kids.length)load[i]=(tip*(nodes[i].thick||(nodes[i].dead?5:1)))**e
      const p=nodes[i].parent
      if(p>=0)load[p]+=load[i]*1.004
    }
    return load[0]**(1/e)
  }
  let lo=1.5,hi=5
  for(let i=0;i<26;i++){const e=(lo+hi)/2;if(run(e)>foot)lo=e;else hi=e}
  run(hi)
  for(let i=0;i<nodes.length;i++)nodes[i].radius=load[i]**(1/hi)
  // Old limbs carry wood from branches they have long lost.
  if(heavy>1)for(const n of nodes){
    const p=nodes[n.parent]
    if(p&&n.frame&&n.order)n.radius=Math.min(n.radius*heavy,p.radius*(p.order<n.order?.7:.982))
  }
  return hi
}

// Buds leave at wide angles and leaders die, which makes every twig a zigzag
// of elbows. Later wood has grown over most of that.
export function straighten(nodes,turns=3,limit=.09){
  const next=nodes.map(n=>n.kids.reduce((b,k)=>b<0||nodes[k].radius>nodes[b].radius?k:b,-1))
  for(let turn=0;turn<turns;turn++){
    const to=nodes.map((n,i)=>{
      const p=nodes[n.parent],c=nodes[next[i]]
      if(!p||!c||n.radius>limit)return null
      const w=n.frame?.3:.62
      return [n.x+w*((p.x+c.x)/2-n.x),n.y+w*((p.y+c.y)/2-n.y),n.z+w*((p.z+c.z)/2-n.z)]
    })
    to.forEach((t,i)=>{if(t)[nodes[i].x,nodes[i].y,nodes[i].z]=t})
  }
  for(const n of nodes){
    const p=nodes[n.parent]
    if(!p)continue
    const x=n.x-p.x,y=n.y-p.y,z=n.z-p.z,l=Math.hypot(x,y,z)
    if(l>1e-6){n.dx=x/l;n.dy=y/l;n.dz=z/l}
  }
}

// Long, thin wood hangs under its own weight. Turn each section and carry
// the rest of the branch along.
export function settle(nodes,{droop=0,limit=.012,sag=0}){
  if(!droop&&!sag)return
  const old=nodes.map(n=>[n.x,n.y,n.z])
  for(let i=1;i<nodes.length;i++){
    const n=nodes[i],p=nodes[n.parent],a=old[i],b=old[n.parent]
    let x=a[0]-b[0],y=a[1]-b[1],z=a[2]-b[2]
    const length=Math.hypot(x,y,z)
    n.hang=(p.hang??0)+(n.order?droop*Math.max(0,1-n.radius/limit)*.16:0)
    const pull=Math.min(2.6,n.hang)+(n.order?sag*Math.max(0,1-n.radius/.09)*.3:0)
    y-=pull*length
    const l=length/(Math.hypot(x,y,z)||1)
    n.x=p.x+x*l;n.y=Math.max(.6,p.y+y*l);n.z=p.z+z*l
    n.dx=x*l/length;n.dy=y*l/length;n.dz=z*l/length
  }
}
