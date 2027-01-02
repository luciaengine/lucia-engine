import { Assembly, beam, random, strand, tau, up, vec, xyz } from '../crossings/geometry.js'
import { face } from '../paths/strip.js'

const stoneColors={limestone:0xc9bca5,sandstone:0xc69870,slate:0x898581}
const metal=0x5b5949
const point=(x,z,nx,nz)=>d=>[x+nx*d,z+nz*d]
const value=(n,initial,min,max,key)=>{
  if(n===undefined)return initial
  if(!Number.isFinite(n)||n<min||n>max)throw new RangeError('Choose '+key+' between '+min+' and '+max+'.')
  return n
}

// The same radial or mitred cut defines the floor, lining and coping.
// Offset distances are measured from the inner, wetted face outwards.
function perimeter(shape,L,W,stagger=false) {
  const edges=[]
  function run(sample,length,sweep=0){
    const count=Math.max(1,Math.round(length/.53))
    const steps=Math.max(1,Math.ceil(sweep*32/(Math.PI*count)))
    if(stagger&&!sweep&&count>1){
      for(let i=0;i<=count;i++)edges.push([sample(Math.max(0,(i-.5)/count)),sample(Math.min(1,(i+.5)/count))])
    }else for(let i=0;i<count;i++)edges.push(Array.from({length:steps+1},(_,j)=>sample((i+j/steps)/count)))
  }
  const line=(a,b,length)=>run(t=>d=>{
    const [x,z]=a(d),[u,v]=b(d)
    return [x+t*(u-x),z+t*(v-z)]
  },length)
  function arc(x,start,sweep){
    run(t=>{
      const a=start+t*sweep, u=Math.cos(a), v=Math.sin(a)
      return point(x+u*W,v*W,u,v)
    },W*sweep,sweep)
  }
  if(shape==='round')arc(0,0,tau)
  else if(shape==='octagon'){
    const corner=i=>{
      const a=(i-.5)*Math.PI/4, s=1/Math.cos(Math.PI/8)
      const u=Math.cos(a)*s,v=Math.sin(a)*s
      return point(W*u,W*v,u,v)
    }
    for(let i=0;i<8;i++)line(corner(i),corner(i+1),2*W*Math.tan(Math.PI/8))
  }else{
    const right=shape!=='rectangle', left=shape==='capsule'
    const a=right?L-W:L, b=left?W-L:-L
    const end=s=>point(a,W*s,right?0:1,s)
    const start=s=>point(b,W*s,left?0:-1,s)
    if(right)arc(a,-Math.PI/2,Math.PI)
    else line(end(-1),end(1),2*W)
    line(end(1),start(1),a-b)
    if(left)arc(b,Math.PI/2,Math.PI)
    else line(start(1),start(-1),2*W)
    line(start(-1),end(-1),a-b)
  }
  return edges
}

function survey(points,o,ground){
  const [a,b]=points, length=Math.hypot(b.x-a.x,b.z-a.z)
  if(points.length!==2||length<1.2-1e-8||length>14+1e-8)
    throw new RangeError('Use two basin ends between 1.2 and 14 m apart.')
  const {shape='round',stone='limestone',source='none',entry=false}=o
  if(!['round','octagon','rectangle','capsule','apse'].includes(shape))throw new RangeError('Unknown basin shape.')
  if(!Object.hasOwn(stoneColors,stone)||typeof stone!=='string')throw new RangeError('Choose limestone, sandstone or slate.')
  if(!['none','jet','wall','tap','bowl'].includes(source))throw new RangeError('Choose none, jet, wall, tap or bowl.')
  if(typeof entry!=='boolean')throw new TypeError('Choose true or false for entry steps.')
  const {tapAt='side',slotDrain=false,timberCoping=false}=o
  if(!['side','start','end'].includes(tapAt)||tapAt!=='side'&&source!=='tap')
    throw new RangeError('Choose a tap fitting for a start or end tapAt.')
  if(typeof slotDrain!=='boolean'||typeof timberCoping!=='boolean')
    throw new TypeError('Choose true or false for slotDrain and timberCoping.')
  if(slotDrain&&(source==='jet'||source==='bowl'))throw new RangeError('The centre pedestal would cover the slot drain.')
  const courseHeight=value(o.courseHeight,.25,.085,.45,'courseHeight')
  const radial=shape==='round'||shape==='octagon'
  const width=radial?length:value(o.width,1.4,.78,6,'width')
  const rim=value(o.rimWidth,.17,.1,.24,'rimWidth')
  const depth=value(o.depth,.29,.12,.65,'depth')
  const fill=value(o.fill,.68,0,1,'fill')
  const L=length/2-rim,W=width/2-rim
  if((shape==='capsule'&&length-width<.35-1e-8)||(shape==='apse'&&2*L-W<.25))
    throw new RangeError('Leave a straight run between basin ends or use a round basin.')
  const bowlHeight=value(o.bowlHeight,.62,.35,1.2,'bowlHeight')
  const bowlRadius=value(o.bowlRatio,.6,.3,.85,'bowlRatio')*Math.min(W,L)
  if(source==='bowl'&&bowlRadius<.16)throw new RangeError('Use a wider basin or a larger bowlRatio for the raised bowl.')
  const x=vec((b.x-a.x)/length,0,(b.z-a.z)/length), z=vec(-x.z,0,x.x)
  const center=vec((a.x+b.x)/2,0,(a.z+b.z)/2)
  const at=(s,t,y)=>center.clone().addScaledVector(x,s).addScaledVector(z,t).setY(y)
  const edges=perimeter(shape,L,W)
  const cuts=edges.flatMap(edge=>edge.slice(0,-1))
  const ring=(d,y)=>cuts.map(c=>at(...c(d),y))
  const outline=ring(rim+.085,0)
  const run=shape==='capsule'?L-W:shape==='apse'?L-W/2:L
  const centreX=shape==='apse'?-W/2:0
  const front=width/2+.085
  const halfStep=Math.min(.59,run*.86)
  const steps=Math.ceil((depth+.1)/.18)
  if(entry&&(radial||halfStep<.28))throw new RangeError('Entry steps need a straight side at least 0.66 m long.')
  if(source==='wall'&&(radial||run<.63))throw new RangeError('A fountain wall needs at least 1.26 m of straight coping.')
  const rear=source==='wall'?run+.09:.18
  let low=Infinity,high=-Infinity
  const measure=p=>{
    const y=ground(p.x,p.z)
    low=Math.min(low,y);high=Math.max(high,y)
    return p.clone().setY(y)
  }
  const contact=outline.map(measure)
  // Probe the interior as well as each edge, omitting unused corners.
  const inside=at(centreX,0,0)
  for(const [i,p] of outline.entries()){
    const q=outline[(i+1)%outline.length]
    const n=Math.ceil(p.distanceTo(q)/.18)
    for(let j=0;j<n;j++){
      const end=p.clone().lerp(q,j/n), k=Math.ceil(inside.distanceTo(end)/.18)
      for(let l=0;l<=k;l++)measure(inside.clone().lerp(end,l/k))
    }
  }
  function apron(half,t0,t1) {
    const n=Math.ceil(half*2/.15),m=Math.ceil(Math.abs(t1-t0)/.15)
    for(let i=0;i<=n;i++)for(let j=0;j<=m;j++){
      const p=measure(at(centreX-half+2*half*i/n,t0+(t1-t0)*j/m,0))
      if(!i||i===n)contact.push(p)
    }
  }
  if(entry)apron(halfStep,front,front+.28*steps)
  if(source==='wall'||source==='tap'&&tapAt==='side')apron(rear,-front,-front-.33)
  const base=low-.08,floor=high+.105,top=floor+depth
  if(base< -1e5||top+1.5>1e5||floor-base>6)throw new RangeError('Move the basin onto a level terrace.')
  const tone=stoneColors[stone]
  return {x,z,at,edges,ring,base,floor,top,contact,shape,source,entry,stone,tone,
    length,width,depth,fill,rim,L,W,front,rear,centreX,halfStep,steps,tapAt,slotDrain,timberCoping,courseHeight,bowlHeight,bowlRadius}
}

const centreOf=points=>points.reduce((p,q)=>p.add(q),vec(0,0,0)).divideScalar(points.length)
const axisOf=ring=>ring[1].clone().sub(ring[0]).cross(ring[2].clone().sub(ring[0])).normalize()
// Timber replaces whole coping stones. On a short end with only one or
// two cuts the closest piece can straddle the requested sector.
function timberPieces(f) {
  const selected=new Set(), sign=f.tapAt==='end'?-1:1
  let nearest, distance=Infinity
  for(const edge of f.edges){
    const [s,t]=edge[0](0),[a,b]=edge.at(-1)(0)
    const x=(s+a)/2,z=(t+b)/2
    if(sign*x>f.L-.53*f.W&&z<=0 ||
      z<-.92*f.W&&Math.abs(sign*(x-f.centreX)+.37*f.L)<.19*f.L)selected.add(edge)
    const d=Math.hypot(sign*x-f.L,z+.28*f.W)
    if(d<distance){nearest=edge;distance=d}
  }
  if(!selected.size)selected.add(nearest)
  return selected
}
function wallCourse(m,f,role,section,colour,walkable=false){
  const inserts=walkable&&f.timberCoping?timberPieces(f):null
  for(const edge of f.edges){
    const cuts=edge.map(radial=>section.map(([d,y])=>f.at(...radial(d),y)))
    if(m.full){
      // Recess the exposed arrises at each cut. The inner lining and
      // bottom bearing stay continuous around the entire basin.
      const shoulder=(a,b)=>{
        const t=Math.min(.22,.005/a[0].distanceTo(b[0]))
        return a.map((p,i)=>p.clone().lerp(b[i],t))
      }
      const end=radial=>section.map(([d,y])=>f.at(...radial(d>f.rim*.6?d-.004:d),y))
      const first=shoulder(cuts[0],cuts[1]),last=shoulder(cuts.at(-1),cuts.at(-2))
      cuts.splice(cuts.length-1,1,last,end(edge.at(-1)))
      cuts.splice(0,1,end(edge[0]),first)
    }
    const from=centreOf(cuts[0]),to=centreOf(cuts.at(-1))
    const tone=(walkable?.92:.68)+(walkable?.16:.30)*random(m.plan.seed^m.plan.parts.length*9527)
    const timber=inserts?.has(edge)
    const part=m.add(timber?'timber-coping':role,timber?'wood':'stone',timber?0x73432a:colour,
      {from:xyz(from),to:xyz(to)},batch=>{
      for(const [j,cut] of cuts.entries()){
        if(!j)continue
        const a=cuts[j-1],run=a[0].distanceTo(cut[0])
        for(let k=0;k<section.length;k++){
          const h=(k+1)%section.length
          const joint=m.full&&(j===1||j===cuts.length-1)
          face(batch,a[k],cut[k],cut[h],a[h],run,a[k].distanceTo(a[h]),tone*(h===0?.68:joint?.64:1))
        }
      }
      batch.cap(cuts[0],from,axisOf(cuts[0]),false,tone*.73)
      batch.cap(cuts.at(-1),to,axisOf(cuts.at(-1)),true,tone*.73)
    })
    if(walkable)for(let i=1;i<cuts.length;i++){
      const a=cuts[i-1],b=cuts[i]
      m.plan.surfaces.push({id:part.id,role:'coping',points:[a[1],b[1],b.at(-2),a.at(-2)].map(p=>xyz(p.clone().setY(f.top))),below:f.top-f.base})
    }
  }
}
function solid(m,role,colour,lo,hi,material='stone'){
  const center=centreOf(hi)
  return m.add(role,material,colour,{center:xyz(center)},batch=>{
    batch.cap(hi,center,axisOf([center,hi[0],hi[1]]),true)
    batch.cap(lo,centreOf(lo),axisOf([centreOf(lo),lo[0],lo[1]]),false,.66)
    for(const [i,p] of hi.entries()){
      const j=(i+1)%hi.length
      face(batch,p,hi[j],lo[j],lo[i],p.distanceTo(hi[j]),p.y-lo[i].y,.88)
    }
  })
}

// Revolve a closed stone profile of [radius, height] pairs about an upright
// axis. Shallow turns share a normal, sharper ones keep a crisp arris.
function turned(m,role,colour,profile,at,sides){
  const cuts=profile.slice(1).map(([r,y],j)=>{
    const dr=r-profile[j][0],dy=y-profile[j][1],d=Math.hypot(dr,dy)
    return {n:[dy/d,-dr/d],d}
  })
  const blend=(a,b)=>{
    if(!b||a.n[0]*b.n[0]+a.n[1]*b.n[1]<.8)return a.n
    const x=a.n[0]+b.n[0],y=a.n[1]+b.n[1],d=Math.hypot(x,y)
    return [x/d,y/d]
  }
  const centre=at(0,0,0)
  return m.add(role,'stone',colour,{center:xyz(at(0,0,profile[0][1]))},batch=>{
    let run=0
    for(const [j,cut] of cuts.entries()){
      const rows=[[profile[j],blend(cut,cuts[j-1])],[profile[j+1],blend(cut,cuts[j+1])]].map(([[r,y],[nr,ny]],e)=>
        Array.from({length:sides+1},(_,i)=>{
          const a=tau*(i%sides)/sides,out=at(Math.cos(a),Math.sin(a),0).sub(centre)
          const p=at(r*Math.cos(a),r*Math.sin(a),y)
          return batch.vertex(p,out.multiplyScalar(nr).setY(ny),tau*Math.max(r,.05)*i/sides,run+e*cut.d,.9+.1*ny)
        }))
      // The centre of a turned cap is a pole. Only one triangle of each
      // strip has area there. Preserve the angular UV split on the fan.
      for(let i=0;i<sides;i++){
        if(profile[j+1][0])batch.indices.push(rows[0][i],rows[1][i],rows[1][i+1])
        if(profile[j][0])batch.indices.push(rows[0][i],rows[1][i+1],rows[0][i+1])
      }
      run+=cut.d
    }
  })
}

// Cut the wet floor at the actual drain lips. Two flanks and two end
// pieces surround a recessed channel. Each grate bar seats on the sides.
function troughFloor(model,f) {
  const {at,base,floor,L,W,ring,rim}=f, y=floor-.042
  const slab=solid(model,'basin-floor',f.tone,ring(rim+.085,base),ring(rim+.085,y))
  const outer=f.edges.flatMap(edge=>edge.slice(0,-1).map(cut=>cut(rim+.085)))
  const half=Math.min(.085,W*.44)
  const reach=Math.min(L*.78,L-half-.055)
  const start=-reach, end=reach
  function split(loop,axis,station,side){
    const result=[]
    const delta=p=>side*(p[axis]-station)
    let a=loop.at(-1),d=delta(a)
    for(const b of loop){
      const e=delta(b)
      if((d< -1e-8&&e>1e-8)||(d>1e-8&&e< -1e-8)){
        const t=d/(d-e)
        result.push([a[0]+(b[0]-a[0])*t,a[1]+(b[1]-a[1])*t])
      }
      if(e>=-1e-8)result.push(b)
      d=e;a=b
    }
    return result
  }
  function block(role,loop,lo,hi,colour,material){
    const outline=h=>loop.map(([s,t])=>at(s,t,h))
    return solid(model,role,colour,outline(lo),outline(hi),material)
  }
  const rect=(a,b)=>[[a,-half],[b,-half],[b,half],[a,half]]
  const mid=split(split(outer,1,-half,1),1,half,-1)
  for(const sign of [-1,1]){
    block('drain-cheek',split(outer,1,half*sign,sign),y,floor,f.tone)
    block('drain-end',split(mid,0,sign===1?end:start,sign),y,floor,f.tone)
  }
  const invert=y+.008
  const pan=block('drain-invert',rect(start,end),y,invert,0x35312d,'metal')
  const slots=Math.max(2,Math.round(2*reach/.134)),pitch=2*reach/slots
  const slotWidth=Math.min(.017,pitch*.2)
  const bars=[]
  for(let i=0;i<=slots;i++){
    const a=i===0?start:start+(i-.5)*pitch+slotWidth/2
    const b=i===slots?end:start+(i+.5)*pitch-slotWidth/2
    bars.push(block('drain-bar',rect(a,b),floor-.019,floor,0x8c8170,'metal').id)
  }
  const drain={from:xyz(at(start,0,floor)),to:xyz(at(end,0,floor)),width:half*2,
    slotWidth,slots,depth:floor-invert,invertId:pan.id,barIds:bars}
  return {slab,drain}
}

function fittings(m,f) {
  const {at,z,base,floor,top,depth,front,entry,steps,halfStep,centreX:u,rear,source,tone}=f
  const box=(role,cx,cz,l,w,lo,hi,colour=tone)=>{
    const ring=y=>[[-1,-1],[1,-1],[1,1],[-1,1]].map(([i,j])=>at(cx+i*l/2,cz+j*w/2,y))
    const part=solid(m,role,colour,ring(lo),ring(hi))
    if(role==='entry-step')m.plan.surfaces.push({id:part.id,role:'step',points:ring(hi).map(xyz),below:hi-lo})
    return part
  }
  if(entry){
    const t=front-.085
    box('entry-step',u,front+.14*steps,halfStep*2,.28*steps,base,floor)
    for(let i=1;i<steps;i++){
      const d=.28*(steps-i)+.085
      box('entry-step',u,t+d/2,halfStep*2,d,floor+depth*(i-1)/steps,floor+depth*i/steps)
    }
    m.plan.connectors.push({id:'entry',position:xyz(at(u,front+.28*steps,floor)),direction:xyz(z),width:halfStep*2})
  }
  if(source==='none')return []
  const pipe=(path,dir,diameter)=>{
    const tip=path.at(-1),bore=diameter*.74
    strand(m,'spout',metal,path,diameter,{material:'metal',sides:m.full?16:9,stripe:false,
      info:{boreDiameter:bore}})
    m.plan.connectors.push({id:'spout',position:xyz(tip),direction:xyz(dir),width:diameter,boreDiameter:bore})
  }
  if(source==='jet'){
    const r=Math.min(.32,f.W*.36,f.L*.36),n=24
    const loop=(radius,y)=>Array.from({length:n},(_,i)=>at(u+Math.cos(tau*i/n)*radius,Math.sin(tau*i/n)*radius,y))
    const foot=loop(r,floor)
    solid(m,'jet-pedestal',tone,foot,loop(r,top+.018))
    solid(m,'jet-cap',tone,loop(r*1.05,top+.018),loop(r*1.05,top+.076))
    pipe([at(u,0,top+.076),at(u,0,top+.21)],up,Math.min(.083,r*.7))
    return [foot.map(xyz)]
  }

  if(source==='bowl'){
    // One turned foot carries a hollow bowl. The rim is level, so water
    // that fills it spills evenly into the basin below.
    const R=f.bowlRadius,rimY=top+f.bowlHeight,wall=Math.min(.055,R*.16)
    const body=Math.min(.32,R*.5,f.bowlHeight*.55),foot=Math.min(.34,R*.55),seat=rimY-body
    const mid=(s,t,y)=>at(u+s,t,y),sides=m.full?36:12,arc=m.full?8:3
    const base=top+.02,stem=seat-base
    turned(m,'bowl-pedestal',tone,[[0,floor],[foot,floor],[foot,base],[foot*.84,base+stem*.1],[foot*.62,base+stem*.2],
      [foot*.46,base+stem*.4],[foot*.44,base+stem*.6],[foot*.58,base+stem*.82],[foot*.8,base+stem*.94],[foot*.8,seat],[0,seat]],mid,sides)
    const curve=(r0,r1,y0,y1)=>Array.from({length:arc+1},(_,i)=>{
      const a=i*Math.PI/2/arc
      return [r0+(r1-r0)*Math.sin(a),y1-(y1-y0)*Math.cos(a)]
    })
    const lip=wall*.9,inner=R-wall,dish=seat+wall
    turned(m,'bowl',tone,[[0,seat],...curve(foot*.66,R-.012,seat,rimY-lip),[R,rimY-lip],[R,rimY-.008],[R-.008,rimY],
      ...curve(0,inner,dish,rimY).reverse()],mid,sides)
    const levelY=rimY-.012,water=inner*Math.sqrt(1-((rimY-levelY)/(rimY-dish))**2)
    const pipeAt=y=>at(u,0,y)
    pipe([pipeAt(dish-.01),pipeAt(rimY+.075)],up,Math.min(.06,R*.16))
    f.bowl={center:xyz(pipeAt(levelY)),levelY,radius:R,
      waterline:Array.from({length:24},(_,i)=>xyz(mid(Math.cos(tau*i/24)*water,Math.sin(tau*i/24)*water,levelY)))}
    return [Array.from({length:24},(_,i)=>xyz(mid(Math.cos(tau*i/24)*foot,Math.sin(tau*i/24)*foot,floor)))]
  }
  if(source==='tap'&&f.tapAt!=='side'){
    // A compact pedestal on the end stone. The support stays within the
    // annular coping even on a narrow semicircular end.
    const sign=f.tapAt==='start'?-1:1,center=sign*(f.L+f.rim*.48)
    const size=Math.min(.184,f.rim*.76),w=Math.min(.23,f.rim*.87)
    const height=top+.32
    box('tap-base',center,0,size,w,top,top+.036)
    box('tap-post',center,0,size*.9,w*.9,top+.036,height+.126)
    box('tap-cap',center,0,size+.036,w+.036,height+.126,height+.18)
    const inward=(d,h=height,t=0)=>at(center-sign*d,t,h)
    const front=size*.45,reach=f.rim*.48+Math.min(.24,.62*f.L)
    const D=m.full?16:8
    const fitting=(role,a,b,d)=>strand(m,role,metal,[a,b],d,{material:'metal',stripe:false,sides:D})
    fitting('tap-collar',inward(front),inward(front+.035),Math.min(w*.8,.105))
    const path=[inward(front+.035)]
    for(let i=0;i<=6;i++){
      const a=i*Math.PI/12
      path.push(inward(reach-.052+.052*Math.sin(a),height-.052+.052*Math.cos(a)))
    }
    path.push(inward(reach,height-.105))
    pipe(path,up.clone().negate(),.045)
    fitting('tap-stem',inward(0,height+.18),inward(0,height+.249),.037)
    fitting('tap-handle',inward(0,height+.24,-.059),inward(0,height+.24,.059),.023)
    return []
  }
  const back=-front-.15
  const y=top+(source==='wall'?.47:.36)
  if(source==='tap'){
    box('tap-base',u,back,.36,.30,base,top)
    box('tap-post',u,back,.305,.275,top,y+.18)
    box('tap-cap',u,back,.37,.325,y+.18,y+.245)
  }else{
    // A continuous crest over a coursed back. Sample the moulding and
    // the heads of the wall stones on the same upright planes.
    const half=rear-.17, span=half*2
    const count=Math.ceil(span/.62)
    const head=y+.085
    const crest=t=>head+.1+.26*Math.exp(-((t/Math.min(.64,half*.64))**2))
    for(const sign of [-1,1]){
      const x=u+sign*(half+.085)
      box('wall-pier',x,back,.17,.3,base,head+.16)
      box('pier-cap',x,back,.17,.33,head+.16,head+.235)
    }
    const courses=Math.max(2,Math.round((head-floor)/.26))
    for(let j=0;j<courses;j++){
      const n=j%2?count+1:count
      for(let i=0;i<n;i++)box('back-stone',u-half+span*(i+.5)/n,back,span/n,.245,
        j?floor+(head-floor)*j/courses:base,floor+(head-floor)*(j+1)/courses)
    }
    const rows=Math.max(20,count*4)
    for(let i=0;i<rows;i++){
      const a=half*(2*i/rows-1), b=half*(2*(i+1)/rows-1)
      const cut=(w,h)=>[a,b,b,a].map((t,j)=>at(u+t,back+(j<2?-w:w),h(t)))
      solid(m,'back-crest',tone,cut(.1225,()=>head),cut(.1225,crest))
      solid(m,'wall-cornice',tone,cut(.147,crest),cut(.147,t=>crest(t)+.072))
    }
    box('spout-stone',u,back+.148,.42,.051,top+.02,head+.052)
  }
  const frontFace=back+(source==='wall'?.1735:.1375)
  const reach=-f.W+Math.min(.26,.65*f.W)
  const collar=at(u,frontFace,y)
  strand(m,'tap-collar',metal,[collar,at(u,frontFace+.048,y)],.147,
    {material:'metal',stripe:false,sides:m.full?20:10})
  const path=[at(u,frontFace+.048,y)]
  for(let i=0;i<=6;i++){
    const a=i*Math.PI/12
    path.push(at(u,reach-.059+.059*Math.sin(a),y-.059+.059*Math.cos(a)))
  }
  path.push(at(u,reach,y-.11))
  pipe(path,up.clone().negate(),.056)
  if(source==='tap'){
    const mount=(reach+frontFace)/2
    strand(m,'tap-stem',metal,[at(u,mount,y+.019),at(u,mount,y+.11)],.025,{material:'metal',stripe:false})
    beam(m,'tap-handle','metal',metal,at(u-.075,mount,y+.105),at(u+.075,mount,y+.105),.022,.025,{bevel:.005})
  }
  return []
}

function area(points){
  const origin=points[0]
  let a=0
  for(const [i,p] of points.entries()){
    const q=points[(i+1)%points.length]
    a+=(p.x-origin.x)*(q.z-origin.z)-(q.x-origin.x)*(p.z-origin.z)
  }
  return Math.abs(a/2)
}
function contains(ring,x,z){
  let inside=false
  for(let i=0,j=ring.length-1;i<ring.length;j=i++){
    const a=ring[i], b=ring[j]
    if((a.z>z)!==(b.z>z) && x<(b.x-a.x)*(z-a.z)/(b.z-a.z)+a.x)inside=!inside
  }
  return inside
}

// Hosts can change the fill without rebuilding a single masonry member.
// The boundary is the actual segmented wet face, including displaced water.
export function createBasinWater(source,fill){
  const b=source?.basin
  if(!b?.outline?.length)throw new TypeError('Supply a basin plan or placement.')
  if(b.up&&Math.abs(b.up.y-1)>1e-10)throw new RangeError('Query water in the upright basin frame.')
  const depth=value(fill,b.fill,0,1,'fill')*b.depth
  const levelY=b.center.y+depth
  const level=ring=>ring.map(p=>({...p,y:levelY}))
  const waterline=depth?level(b.outline):[]
  const holes=depth?b.holes.map(level):[]
  return {waterline,holes,area:b.area,depth,levelY,volume:b.area*depth,
    waterAt:(x,z)=>depth&&contains(waterline,x,z)&&!holes.some(h=>contains(h,x,z))?levelY:null}
}

export function buildBasin(kind,points,options={},heightAt=()=>0){
  const f=survey(points,options,heightAt)
  const {at,base,floor,top,ring,length,width,depth,fill,rim,shape,stone,source,tone}=f
  const plan={kind,anchors:points,length,width,closed:false,parts:[],connectors:[],surfaces:[],
    footings:f.contact.map(p=>({position:xyz(p),embed:p.y-base})),detail:options.detail??'full',seed:options.seed??7}
  const model=new Assembly(plan)
  const wet=ring(0,floor).map(xyz)
  const {slab,drain}=f.slotDrain?troughFloor(model,f):{
    slab:solid(model,'basin-floor',tone,ring(rim+.085,base),ring(rim+.085,floor))}
  plan.surfaces.push({id:slab.id,role:'floor',points:wet,below:floor-base})
  const cap=top-Math.min(.095,depth*.34)
  const bevel=model.full?.009:.002
  const courses=Math.ceil((cap-floor)/f.courseHeight)
  const staggered=courses>1?{...f,edges:perimeter(f.shape,f.L,f.W,true)}:f
  for(let j=0;j<courses;j++){
    const lo=floor+(cap-floor)*j/courses, hi=floor+(cap-floor)*(j+1)/courses
    wallCourse(model,j%2?staggered:f,'basin-wall',[[0,lo],[0,hi],[rim-bevel,hi],
      [rim,hi-bevel],[rim,lo+bevel],[rim-bevel,lo]],tone)
  }
  wallCourse(model,f,'coping',[[0,cap],[0,top-bevel],[bevel,top],[rim+.02-bevel,top],
    [rim+.02,top-bevel],[rim+.02,cap]],tone,true)
  const holes=fittings(model,f)
  const areaM2=area(wet)-holes.reduce((sum,h)=>sum+area(h),0)
  plan.basin={shape,stone,source,center:xyz(at(0,0,floor)),depth,fill,rimWidth:rim,outline:wet,holes,
    courses,timberCoping:f.timberCoping,...(source==='tap'?{tapAt:f.tapAt}:{}),...(drain?{drain}:{}),...(f.bowl?{bowl:f.bowl}:{}),
    area:areaM2,volume:areaM2*depth*fill}
  if(fill)plan.waterline=createBasinWater(plan).waterline
  return model.compile()
}
