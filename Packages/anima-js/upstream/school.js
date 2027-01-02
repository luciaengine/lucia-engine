import { Vector3 } from 'three'
import { clamp, makeFrame, TAU } from './frame.js'
import { makeAquaticInstances } from './aquatic-instances.js'
import { strokes } from './swim.js'

const {cos,sin,min,max,sqrt,floor}=Math
const empty=Object.freeze([]),still=Object.freeze({})
const distant={eye:new Vector3(1e12,1e12,1e12),nearSpans:0,visible:()=>true}

function sphere(s){
  if(s==null||!Number.isFinite(s.radius)||s.radius<0||!Number.isFinite(s.x)||!Number.isFinite(s.y)||!Number.isFinite(s.z))
    throw new TypeError('Expected a finite exclusion sphere')
}

// Positions are world metres. The two optional height functions return the
// highest ground / lowest surface over a disk of the requested radius.
// Sweeping that disk between samples protects the nose and tail on a slope.
export function makeFishSchool(parent,model,{count,seed=1,bounds,groundAt,surfaceAt,origin,heading=0,
  tick=1/30,obstacles=empty,predator=null}={}){
  const key=model?.key
  if(key!=='atlantic-herring'&&key!=='atlantic-mackerel')throw new TypeError('Expected Atlantic herring or mackerel')
  if(!Number.isSafeInteger(count)||count<1||count>8192||!Number.isSafeInteger(seed)||
     !(tick>0&&tick<=1/20)||!Number.isFinite(heading))throw new RangeError('Invalid school size, seed, heading or tick')
  if(groundAt!=null&&typeof groundAt!=='function'||surfaceAt!=null&&typeof surfaceAt!=='function')
    throw new TypeError('Expected height queries')
  const {minX,maxX,minY,maxY,minZ,maxZ}=bounds??{}
  const L=model.span,spec=strokes[key],speed=spec.speed*L,pad=.56*L
  const x0=minX+pad,x1=maxX-pad,y0=minY+pad,y1=maxY-pad,z0=minZ+pad,z1=maxZ-pad
  if(!Number.isFinite(x0+x1+y0+y1+z0+z1)||!(x0<x1&&y0<y1&&z0<z1))throw new RangeError('Water volume is too small')
  const x=new Float64Array(count),y=new Float64Array(count),z=new Float64Array(count)
  const vx=new Float64Array(count),vy=new Float64Array(count),vz=new Float64Array(count)
  const dx=new Float64Array(count),dy=new Float64Array(count),dz=new Float64Array(count)
  const phase=new Float64Array(count),tempo=new Float32Array(count),bank=new Float32Array(count)
  const valid=new Uint8Array(count),next=new Int32Array(count)
  const neighbours=new Uint16Array(count)
  const fx=new Float64Array(count),fy=new Float64Array(count),fz=new Float64Array(count)
  const sx=new Float64Array(count),sy=new Float64Array(count),sz=new Float64Array(count)
  // Only close pairs can collide on the next tick. Retain their indices
  // during the steering query rather than walking the grid a second time.
  const pairs=new Uint16Array(count*32)
  const cell=1.86*L,inv=1/cell,gap=1.02*L
  // A wrapped power-of-two grid keeps storage proportional to population,
  // even when a small shoal lives in a very large bay. Reject distant
  // occupants of the same bucket with the actual 3D distance.
  const bits=max(2,Math.ceil(Math.log2(count*3)/3)),mask=(1<<bits)-1
  const head=new Int32Array(1<<(bits*3)).fill(-1)
  const occupied=new Uint16Array(count)
  let buckets=0
  const hash=(i,j,k)=>(i&mask)|((j&mask)<<bits)|((k&mask)<<(2*bits))
  const random=()=>((seed=(Math.imul(seed,1664525)+1013904223)>>>0)/4294967296)
  const volume=1.49*L*Math.cbrt(count*3/(2*TAU)),center=new Vector3()
  const cx=origin?.x??(x0+x1)*.5,cy=origin?.y??(y0+y1)*.5,cz=origin?.z??(z0+z1)*.5
  if(!Number.isFinite(cx+cy+cz))throw new TypeError('Expected a finite school origin')
  const rx=min(volume*1.67,(x1-x0)*.5),ry=min(volume*.6,(y1-y0)*.5),rz=min(volume,(z1-z0)*.5)
  const time={seconds:0,steps:0,remainder:0}
  let solid,threat,steering,disposed=false
  function input(frame){
    solid=frame.obstacles??obstacles
    threat=frame.predator===undefined?predator:frame.predator
    if(!Array.isArray(solid))throw new TypeError('Expected obstacle spheres')
    for(let i=0;i<solid.length;i++)sphere(solid[i])
    if(threat)sphere(threat)
    if(frame.heading!=null&&!Number.isFinite(frame.heading))throw new RangeError('Expected a finite school heading')
    steering=frame
  }
  input(still)
  function bottom(a,b,r){
    if(!groundAt)return y0
    const height=groundAt(a,b,r,time.seconds)
    if(!Number.isFinite(height))throw new RangeError('Expected finite bed height')
    return max(y0,height+pad)
  }
  function top(a,b,r){
    if(!surfaceAt)return y1
    const height=surfaceAt(a,b,r,time.seconds)
    if(!Number.isFinite(height))throw new RangeError('Expected finite water height')
    return min(y1,height-pad)
  }
  function overlaps(a,b,c){
    for(let j=threat?-1:0;j<solid.length;j++){
      const s=j<0?threat:solid[j]
      if((s.x-a)**2+(s.y-b)**2+(s.z-c)**2<(s.radius+pad)**2)return true
    }
    return false
  }
  function insert(i){
    const h=hash(floor(x[i]*inv),floor(y[i]*inv),floor(z[i]*inv))
    if(head[h]<0)occupied[buckets++]=h
    next[i]=head[h];head[h]=i
  }
  function crowded(a,b,c,space=gap,bins=head){
    const X=floor(a*inv),Y=floor(b*inv),Z=floor(c*inv)
    for(let k=Z-1;k<=Z+1;k++)for(let j=Y-1;j<=Y+1;j++)for(let h=X-1;h<=X+1;h++){
      for(let q=bins[hash(h,j,k)];q>=0;q=next[q])
        if((x[q]-a)**2+(y[q]-b)**2+(z[q]-c)**2<space*space)return true
    }
    return false
  }
  // Reject overlapping seeds once, before allocating any GPU resources.
  for(let i=0;i<count;i++){
    let found=false
    for(let attempt=0;attempt<360;attempt++){
      const u=2*random()-1,v=2*random()-1,w=2*random()-1
      if(u*u+v*v+w*w>1&&attempt<120)continue
      const spread=1+attempt*.004
      const a=attempt<160?cx+u*rx*spread:x0+random()*(x1-x0)
      const c=attempt<160?cz+w*rz*spread:z0+random()*(z1-z0)
      if(a<x0||a>x1||c<z0||c>z1)continue
      const low=bottom(a,c,pad),high=top(a,c,pad)
      const b=attempt<160?cy+v*ry*spread:low+random()*(high-low)
      if(!(low<=b&&b<=high)||overlaps(a,b,c)||crowded(a,b,c))continue
      x[i]=a;y[i]=b;z[i]=c;valid[i]=1;insert(i);found=true;break
    }
    if(!found)throw new RangeError('Not enough open water to seed the school')
    const angle=heading+(random()-.5)*.24
    tempo[i]=.93+.14*random();phase[i]=random()
    vx[i]=speed*tempo[i]*cos(angle);vy[i]=speed*(random()-.5)*.065;vz[i]=speed*tempo[i]*sin(angle)
    center.x+=x[i];center.y+=y[i];center.z+=z[i]
  }
  center.multiplyScalar(1/count)
  const group=makeAquaticInstances(parent,model,count,true)
  const pose={...makeFrame(),bank:0,cycle:0,amplitude:1}
  const wall=3.1*L,probe=1.86*L,lookAhead=pad+probe
  const push=(d,lo,hi)=>min(1,max(0,(lo+wall-d)/wall))-min(1,max(0,(d-hi+wall)/wall))
  function gather(){
    neighbours.fill(0);fx.fill(0);fy.fill(0);fz.fill(0)
    sx.fill(0);sy.fill(0);sz.fill(0)
    let end=0
    const align=.54/speed,cohere=.21/L
    // Visit each occupied cell once. The cell itself and the forward
    // half of its neighbourhood cover every unordered pair exactly once.
    for(let b=0;b<buckets;b++){
      const here=occupied[b],X=here&mask,Y=(here>>bits)&mask,Z=here>>(bits*2)
      for(let k=0;k<=1;k++)for(let j=k?-1:0;j<=1;j++)for(let h=k||j?-1:0;h<=1;h++){
        const start=head[hash(X+h,Y+j,Z+k)]
        if(start<0)continue
        const same=start===head[here]
        for(let i=head[here];i>=0;i=next[i])for(let q=same?next[i]:start;q>=0;q=next[q]){
          const u=x[q]-x[i],v=y[q]-y[i],w=z[q]-z[i],d2=u*u+v*v+w*w
          if(d2>=cell*cell)continue
          neighbours[i]++;neighbours[q]++
          fx[i]+=vx[q]*align+u*cohere;fx[q]+=vx[i]*align-u*cohere
          fy[i]+=vy[q]*align+v*cohere;fy[q]+=vy[i]*align-v*cohere
          fz[i]+=vz[q]*align+w*cohere;fz[q]+=vz[i]*align-w*cohere
          if(d2<(1.23*gap)**2){
            const d=sqrt(max(d2,1e-14)),repel=(1.23*gap-d)/(gap*d)
            sx[i]-=repel*u;sy[i]-=repel*v;sz[i]-=repel*w
            sx[q]+=repel*u;sy[q]+=repel*v;sz[q]+=repel*w
          }
          if(d2<(1.36*gap)**2&&end<pairs.length){pairs[end++]=i;pairs[end++]=q}
        }
      }
    }
    return end
  }
  function steer(){
    const cx=center.x,cy=center.y,cz=center.z,clock=time.seconds
    // A common direction carries a rolling turn through the local alignment
    // field. Hosts may instead steer the shoal with an absolute bearing.
    const bearing=steering.heading??(heading+.63*sin(.34*clock)+.39*sin(.17*clock))
    const gx=cos(bearing)+1.85*push(cx,x0+rx*.85,x1-rx*.85)
    const gz=sin(bearing)+1.85*push(cz,z0+rz*.85,z1-rz*.85)
    for(let i=0;i<count;i++){
      const a=x[i],b=y[i],c=z[i]
      const invN=1/max(1,neighbours[i])
      const ax=cx-a,ay=cy-b,az=cz-c
      const pull=(.16+.42*min(1.7,(ax*ax+ay*ay*2+az*az)/(volume*volume)))/max(volume,L)
      let u=.47*gx+fx[i]*invN+ax*pull+sx[i]*2.7+2.7*push(a,x0,x1)
      let w=.47*gz+fz[i]*invN+az*pull+sz[i]*2.7+2.7*push(c,z0,z1)
      // Start to climb before a steep edge reaches the body margin.
      // If the route is blocked, turn parallel to the edge as well.
      const bed=bottom(a,c,lookAhead),roof=top(a,c,lookAhead)
      let v=fy[i]*invN+ay*pull*1.7+sy[i]*2.7+2.7*push(b,bed,roof)
      if(b<bed){
        u+=clamp((bottom(max(x0,a-probe),c,pad)-bottom(min(x1,a+probe),c,pad))/L,-2.4,2.4)
        w+=clamp((bottom(a,max(z0,c-probe),pad)-bottom(a,min(z1,c+probe),pad))/L,-2.4,2.4)
      }
      if(b>roof){
        u+=clamp((top(min(x1,a+probe),c,pad)-top(max(x0,a-probe),c,pad))/L,-2.4,2.4)
        w+=clamp((top(a,min(z1,c+probe),pad)-top(a,max(z0,c-probe),pad))/L,-2.4,2.4)
      }
      let alarm=0
      for(let j=threat?-1:0;j<solid.length;j++){
        const s=j<0?threat:solid[j],r=s.radius+pad,range=j<0?5.2*L:2.9*L
        const ex=a-s.x,ey=b-s.y,ez=c-s.z,d2=ex*ex+ey*ey+ez*ez
        if(d2>=(r+range)**2)continue
        const d=sqrt(max(1e-12,d2)),danger=clamp(1-(d-r)/range)
        // Shed to either side of the projected track, leaving a clear
        // route round the sphere even for a head-on encounter.
        const side=ex*vz[i]-ez*vx[i]>=0?1:-1
        const divert=danger*clamp(-(ex*vx[i]+ez*vz[i])/(d*speed))*side*2.3/speed
        const away=danger*danger*(j<0?5.3:2.6)/d
        u+=away*ex+divert*vz[i];v+=away*ey;w+=away*ez-divert*vx[i]
        if(j<0)alarm=danger
      }
      const catchup=min(.35,max(-.22,(ax*gx+az*gz)*.18/max(volume,L)))
      const cruise=speed*tempo[i]*(1+1.26*alarm+catchup)
      const gain=cruise/sqrt(max(.000001,u*u+v*v+w*w)),response=min(1,(4.3+6*alarm)*tick)
      dx[i]=vx[i]+response*(gain*u-vx[i])
      dy[i]=vy[i]+response*(gain*v-vy[i])
      dz[i]=vz[i]+response*(gain*w-vz[i])
    }
  }
  function separate(end){
    // Predict all centres before resolving close pairs. Each unordered
    // pair contributes once and both members receive the same correction.
    for(let p=0;p<end;p+=2){
      const i=pairs[p],q=pairs[p+1]
      const u=x[i]-x[q]+tick*(dx[i]-dx[q]),v=y[i]-y[q]+tick*(dy[i]-dy[q]),w=z[i]-z[q]+tick*(dz[i]-dz[q])
      const d2=u*u+v*v+w*w
      if(d2>=gap*gap)continue
      const d=sqrt(max(d2,1e-14)),k=.5*(gap-d)/(tick*d)
      dx[i]+=k*u;dy[i]+=k*v;dz[i]+=k*w
      dx[q]-=k*u;dy[q]-=k*v;dz[q]-=k*w
    }
  }
  function advance(i){
    const yaw=(vx[i]*dz[i]-vz[i]*dx[i])/(speed*speed)
    bank[i]+=min(1,7*tick)*(min(.47,max(-.47,-yaw*1.2/tick))-bank[i])
    vx[i]=dx[i];vy[i]=dy[i];vz[i]=dz[i]
    const effort=sqrt(dx[i]**2+dy[i]**2+dz[i]**2)/speed
    phase[i]+=spec.hz*tick*(.43*tempo[i]+.57*min(2.4,max(.4,effort)))
    phase[i]-=floor(phase[i])
    center.x+=x[i];center.y+=y[i];center.z+=z[i]
    insert(i)
  }
  function relocate(i,a,b,c){
    x[i]=a;y[i]=b;z[i]=c
    advance(i)
  }
  const delayed=new Uint16Array(count),reserved=new Int32Array(head.length),directions=new Float64Array(42*3)
  for(let k=0;k<42;k++){
    const h=1-2*k/41,r=sqrt(1-h*h)
    directions[3*k]=r*cos(k*2.399963)
    directions[3*k+1]=h
    directions[3*k+2]=r*sin(k*2.399963)
  }
  function free(i,a,b,c,fromY){
    if(a<x0||a>x1||b<y0||b>y1||c<z0||c>z1||overlaps(a,b,c)||
      crowded(a,b,c,.98*L)||crowded(a,b,c,.98*L,reserved))return false
    // Narrow the sweep near a ledge. Each substep still covers the
    // continuous motion, including the body margin at both ends.
    const u=a-x[i],v=b-fromY,w=c-z[i],h=.5*sqrt(u*u+w*w)
    const parts=h<.08*L?1:12,radius=pad+h/parts
    for(let k=0;k<parts;k++){
      const t=(k+.5)/parts,mx=x[i]+t*u,mz=z[i]+t*w
      const lower=fromY+min(v*k,v*(k+1))/parts,upper=fromY+max(v*k,v*(k+1))/parts
      if(bottom(mx,mz,radius)>lower||top(mx,mz,radius)<upper)return false
    }
    return true
  }
  function escape(i){
    // A barrier may arrive on top of several fish in one tick. Resolve
    // these after the ordinary moves so each exit has unoccupied water.
    const lo=bottom(x[i],z[i],pad),hi=top(x[i],z[i],pad),fromY=clamp(y[i],lo,hi)
    let a=clamp(x[i]+tick*dx[i],x0,x1),b=clamp(y[i]+tick*dy[i],lo,hi),c=clamp(z[i]+tick*dz[i],z0,z1)
    if(lo<=hi){
      for(let j=threat?-1:0;j<solid.length;j++){
        const s=j<0?threat:solid[j],r=s.radius+pad
        const u=a-s.x,v=b-s.y,w=c-s.z,d2=u*u+v*v+w*w
        if(d2>=r*r)continue
        const f=(r+.00001)/sqrt(max(d2,1e-14))
        a=clamp(s.x+u*f,x0,x1);b=clamp(s.y+v*f,lo,hi);c=clamp(s.z+w*f,z0,z1)
      }
      if(free(i,a,b,c,fromY))return relocate(i,a,b,c)
      const safe=!overlaps(x[i],fromY,z[i])
      if(safe){
        // A shelf blocks horizontal travel. Keep the vertical component
        // of the stroke instead of jumping to another water column.
        dx[i]*=-.47;dz[i]*=-.47
        const lift=clamp(y[i]+tick*dy[i],lo,hi)
        if(!overlaps(x[i],lift,z[i])&&!crowded(x[i],lift,z[i],.98*L)&&!crowded(x[i],lift,z[i],.98*L,reserved))
          return relocate(i,x[i],lift,z[i])
        a=x[i];b=fromY;c=z[i];dy[i]=0
      }
      // Expand around the radial exit. Reject a tangential detour that
      // would carry the head or tail through a shelf between the samples.
      for(let r=(safe?.04:.12)*gap;r<(safe?.11:4.2)*gap;r*=1.53){
        for(let k=0;k<directions.length;k+=3){
          const ex=a+r*directions[k],ey=b+r*directions[k+1],ez=c+r*directions[k+2]
          if(free(i,ex,ey,ez,fromY))return relocate(i,ex,ey,ez)
        }
      }
      if(safe)return relocate(i,x[i],fromY,z[i])
      for(let j=threat?-1:0;j<solid.length;j++){
        const s=j<0?threat:solid[j],r=s.radius+pad+.00002
        if((s.x-x[i])**2+(s.y-fromY)**2+(s.z-z[i])**2>=r*r)continue
        for(let k=0;k<directions.length;k+=3){
          const ex=s.x+r*directions[k],ey=s.y+r*directions[k+1],ez=s.z+r*directions[k+2]
          if(free(i,ex,ey,ez,fromY))return relocate(i,ex,ey,ez)
        }
      }
    }
    valid[i]=0
    dx[i]*=-.36;dz[i]*=-.36;dy[i]=0
    advance(i)
  }
  function move(){
    buckets=0;head.fill(-1);center.set(0,0,0)
    let waiting=0
    for(let i=0;i<count;i++){
      const a=max(x0,min(x1,x[i]+tick*dx[i])),b=max(y0,min(y1,y[i]+tick*dy[i])),c=max(z0,min(z1,z[i]+tick*dz[i]))
      const midX=.5*(a+x[i]),midZ=.5*(c+z[i])
      const reach=pad+sqrt((a-midX)**2+(c-midZ)**2)
      const low=bottom(midX,midZ,reach),high=top(midX,midZ,reach)
      valid[i]=1
      if(y[i]<low||y[i]>high||b<low||b>high||overlaps(a,b,c))delayed[waiting++]=i
      else {
        x[i]=a;y[i]=b;z[i]=c
        advance(i)
      }
    }
    if(waiting){
      // Do not take a neighbour's station while it is still waiting for
      // an exit. Pending and completed fish use disjoint lists of indices.
      reserved.fill(-1)
      for(let j=waiting-1;j>=0;j--){
        const i=delayed[j],h=hash(floor(x[i]*inv),floor(y[i]*inv),floor(z[i]*inv))
        next[i]=reserved[h];reserved[h]=i
      }
      for(let j=0;j<waiting;j++){
        const i=delayed[j],h=hash(floor(x[i]*inv),floor(y[i]*inv),floor(z[i]*inv))
        reserved[h]=next[i]
        escape(i)
      }
    }
    center.multiplyScalar(1/count)
  }
  function step(seconds,environment=still){
    if(disposed)throw new Error('Disposed school')
    if(!Number.isFinite(seconds)||seconds<0)throw new RangeError('Expected non-negative elapsed seconds')
    input(environment)
    const elapsed=time.remainder+seconds,n=floor(elapsed/tick+1e-9)
    if(!Number.isSafeInteger(time.steps+n))throw new RangeError('Elapsed time exceeds the fixed-step clock')
    time.remainder=max(0,elapsed-n*tick)
    for(let k=0;k<n;k++){
      time.seconds=++time.steps*tick
      const end=gather()
      steer()
      separate(end)
      move()
    }
    return n
  }
  function submit(view=null){
    if(disposed)throw new Error('Disposed school')
    group.reset(view??distant)
    for(let i=0;i<count;i++){
      if(!valid[i])continue
      pose.position.set(x[i],y[i],z[i])
      pose.forward.set(vx[i],vy[i],vz[i])
      pose.bank=bank[i]+.047*sin(phase[i]*TAU)
      pose.cycle=phase[i]
      group.place(pose)
    }
    return group.finish()
  }
  function dispose(){
    if(!disposed)group.dispose()
    disposed=true
  }
  return {model,count,tick,center,root:group.root,stats:group.stats,step,submit,dispose,
    state:{x,y,z,vx,vy,vz,phase,bank,valid},get seconds(){return time.seconds}}
}
