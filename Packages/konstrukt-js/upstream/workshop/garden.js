import { clamp, signs, stations, xyz, walnut, cedar, ash, moss, granite, iron, brass, canvas } from './frame.js'
import { floor, header, roof } from './roof.js'
import { planterBack, timberArch } from './treillage.js'
import { distance } from '../terrain/site.js'

export function roseArch(f,o) {
  if(o.frame==='timber')return timberArch(f,o)
  const {L}=f, R=clamp(o.width??1.6,.8,4)/2
  const base=f.levels(L,2*R).base
  const rise=Math.min(R*1.05,1.15), spring=base+Math.max(1.48,clamp(o.height??2.55,1.9,4)-rise)
  const color=o.finish==='black'?0x34362f:o.finish==='ivory'?0xe4ddc9:0x335148
  const arch=t=>[spring+rise*Math.sin(t*Math.PI),-R*Math.cos(t*Math.PI)]
  const ribs=stations(-L/2,L/2,Math.max(1,Math.ceil(L/.84)))
  f.plan.guides=[]
  const times=stations(0,1,f.low?12:32)
  for(const [i,x] of ribs.entries()){
    const points=[[x,f.foot(x,-R,.14),-R],...times.map(t=>[x,...arch(t)]),[x,f.foot(x,R,.14),R]]
    f.tube('bow',points,.033,color,'metal',f.low?6:12)
    f.plan.guides.push({id:'arch-'+i,points:points.map(p=>xyz(f.world(p))),radius:.033})
    for(const dir of signs){
      const z=dir*R,y=f.ground(x,z)
      f.tube('shoe',[[x,y-.08,z],[x,y+.10,z]],.063,color)
      f.tube('collar',[[x,spring-.08,z],[x,spring+.02,z]],.044,brass)
    }
  }
  for(const t of stations(0,1,Math.max(4,Math.ceil(2*R/.31)))){
    const [y,z]=arch(t)
    f.tube('arch-tie',[[-L/2-.055,y,z],[L/2+.055,y,z]],.016,color)
  }
  const rings=stations(base+.16,spring-.025,Math.max(3,Math.round((spring-base)/.4)))
  for(const dir of signs){
    const z=dir*R
    for(const y of rings)f.tube('transom',[[-L/2,y,z],[L/2,y,z]],.013,color)
    for(let i=1;i<ribs.length;i++){
      const left=ribs[i-1],right=ribs[i], mid=(left+right)/2
      for(const j of [1,-1]){
        const wire=rings.map((y,k)=>[mid+j*(k%2?1:-1)*(right-left)/2,y,z+j*.008])
        for(let k=1;k<wire.length;k++)f.tube('diamond',[wire[k-1],wire[k]],.009,color,'metal',f.low?4:7)
      }
    }
  }
  for(const dir of signs)f.connector(dir<0?'start':'end',[dir*L/2,base,0],[dir,0,0],2*R-.066)
  f.plan.width=2*R+.126
}

export function pavilion(f,o) {
  const {L}=f,w=clamp(o.width??3.4,1.6,7), h=clamp(o.height??2.35,1.95,3.8)
  const freeboard=distance(o.freeboard??.45,'freeboard')
  let y=f.levels(L,w).base+clamp(o.deckRise??.28,.21,1.5)
  if (f.water) {
    for(const x of stations(-L/2,L/2,Math.ceil(L/.24)))
      for(const z of stations(-w/2,w/2,Math.ceil(w/.24))){
        const water=f.water(x,z)
        if(water!==null)y=Math.max(y,water+freeboard)
      }
  }
  f.plan.deckY=y
  const top=y+h+.16,l=L-.24,d=w-.24
  floor(f,0,0,y,L,w)
  const stationsX=stations(-l/2,l/2,Math.ceil(l/2.95)),stationsZ=stations(-d/2,d/2,d>3.5?3:1)
  // Half-lap the joists into the cross bearers between each column pair.
  for(const x of stationsX)f.beam('cross-bearer',[x,y-.158,-d/2],[x,y-.158,d/2],.094,.115,walnut)
  for(const sign of signs) {
    const z=sign*d/2
    for(const x of stationsX) {
      f.post('column',x,z,top-.084,.144,cedar)
      f.box('column-base',[x,y+.076,z],[.184,.152,.184],walnut)
    }
    for(const zz of stationsZ.slice(1,-1))f.post('gable-post',sign*l/2,zz,top-.084,.144,cedar)
    if(o.railing!=='none' && (o.railing===undefined||o.railing==='both'||o.railing===(sign<0?'left':'right'))){
      for(let j=1;j<stationsX.length;j++){
        const a=stationsX[j-1], b=stationsX[j]
        for(const v of [.15,.89])f.beam('rail',[a,y+v,z],[b,y+v,z],.081,.105,walnut)
        const n=Math.max(2,Math.ceil((b-a)/1.2))
        const bays=stations(a,b,n)
        for(let i=1;i<bays.length;i++){
          for(const k of signs)f.beam('saltire',[bays[i-1],y+(k>0?.15:.89),z+k*.022],[bays[i],y+(k>0?.89:.15),z+k*.022],.055,.046,ash)
        }
      }
    }
    f.connector(sign<0?'start':'end',[sign*L/2,y,0],[sign,0,0],d/(stationsZ.length-1)-.144)
  }
  for(const x of stationsX.slice(1,-1))f.beam('tie',[x,top-.085,-d/2],[x,top-.085,d/2],.15,.12,cedar)
  header(f,0,0,top,l,d,.5)
  roof(f,0,0,top,L+.6,w+.6,clamp(o.rise??1,.45,2),o.roof)
  f.plan.width=w+.6
}

export function shadeSail(f,o) {
  sail(f,o,f.L,clamp(o.width??3.7,1.5,9))
}

// The local back edge is -Z. A ledger takes over those two tie loads
// without spawning a host wall. Bolt positions mark its contact plane.
export function sail(f,o,length,w,play=false) {
  const h=clamp(o.height??2.4,1.9,4),rise=clamp(o.rise??.85,.1,2.1)
  const wall=o.mount==='wall'
  const a=length/2,b=w/2,y=f.levels(length,w).base+h
  const dip=clamp(o.sag??.23,0,.7), color=o.fabric==='sand'?canvas:o.fabric==='sage'?0x7d977f:0xc9603b
  function patch(u,v) {
    const x=2*u-1,z=2*v-1, archU=1-x*x,archV=1-z*z
    if(wall)return [x*(a-.16-.10*a*archV),y+rise*(1-v)-dip*(archU*v+archV)*.5,
      -b+.124+(w-.284)*v-.12*b*archU*v]
    return [x*(a-.16-.12*a*archV),y+rise*(.5+.5*x*z)-dip*(archU+archV)*.5,z*(b-.16-.12*b*archU)]
  }
  const N=f.low?8:22, steps=stations(0,1,N)
  const fabric=[]
  for(let i=0;i<N;i++)for(let j=0;j<N;j++){
    const p=patch(i/N,j/N),q=patch((i+1)/N,j/N),r=patch((i+1)/N,(j+1)/N),s=patch(i/N,(j+1)/N)
    fabric.push([p,s,q],[q,s,r])
  }
  f.sheet('tension-membrane',fabric,color)
  if(wall){
    const Y=y+rise
    const ledger=f.box('sail-ledger',[0,Y,-b+.045],[length+.17,.164,.09],cedar)
    f.plan.wallAnchors=[]
    for(const x of stations(-a+.044,a-.044,Math.max(2,Math.ceil(length/1.36)))){
      f.box('anchor-strap',[x,Y,-b+.097],[.052,.215,.014],iron,'metal')
      for(const s of signs){
        const bolt=f.tube('anchor-bolt',[[x,Y+s*.059,-b-.05],[x,Y+s*.059,-b+.119]],.013,brass,'metal',6)
        f.plan.wallAnchors.push({id:bolt.id,plate:ledger.id,
          position:xyz(f.world([x,Y+s*.059,-b])),direction:xyz(f.rotate([0,0,-1]))})
      }
    }
  }
  for(const u of [0,1]){
    for(const v of [0,1]){
      const p=patch(u,v), sign=2*u-1,x=sign*a, z=(2*v-1)*b
      if(wall&&!v){
        f.tube('shackle',[[p[0],p[1],-b+.082],p],.025,iron)
        f.connector('tie-'+u+'-0',p,[0,0,-1],.11)
        continue
      }
      const top=[x,p[1]+.045,z]
      const timber=wall||play
      f.tube('mast',[[x,f.foot(x,z,.15),z],[x,p[1]+.135,z]],timber?.067:.057,timber?cedar:iron,timber?'wood':'metal')
      if(wall){
        f.box('mast-cap',[x,p[1]+.154,z],[.17,.038,.17],walnut)
        const foot=[x+sign*.46,f.foot(x+sign*.46,z+.28,.08),z+.28]
        const end=[foot[0],foot[1]+.17,foot[2]]
        f.tube('guy-anchor',[foot,end],.024,iron)
        f.tube('guy-rope',[top,end],.009,canvas,'rope')
        f.tube('guy-sleeve',[.68,.78].map(t=>top.map((k,i)=>k*(1-t)+end[i]*t)),.019,brass)
      }
      f.tube('shackle',[p,top],.013,iron)
      f.tube('turnbuckle',[[p[0],p[1],p[2]],[(x+p[0])/2,p[1]+.0225,(z+p[2])/2]],.025,brass)
      f.connector('tie-'+u+'-'+v,top,[sign,0,2*v-1],.11)
    }
    for(const path of [steps.map(t=>patch(u,t)),steps.map(t=>patch(t,u))])f.tube('edge-binding',path,.019,canvas,'fabric',6)
  }
  f.plan.width=Math.max(f.plan.width??0,w+(wall?.4:play?.14:.12))
}

export function bed(f,o,kind) {
  const pot=kind==='planter', {L}=f, w=clamp(o.width??(pot?.62:1.28),.38,4)
  const h=clamp(o.height??(pot?.59:.72),.26,1.5)
  const {base,bottom}=f.levels(L,w)
  const floor=pot?base+.085:bottom-.055, top=base+h, fill=top-.081
  const side=pot?.041:.052, color=o.finish==='green'?moss:o.finish==='charcoal'?0x45443e:cedar
  const supports=stations(-L/2+.082,L/2-.082,Math.max(1,Math.ceil((L-.164)/1.35)))
  for(const sign of signs) {
    const z=sign*(w/2-.08)
    for(const x of supports) {
      f.post('corner-stile',x,z,top-.012,.079,walnut,pot?.01:.12)
      if(!f.low)f.tube('bolt',[[x,top-.1,sign*(w/2-.015)],[x,top-.1,sign*(w/2+.006)]],.011,iron)
    }
    f.box('rim',[0,top-.018,sign*(w/2-.036)],[L+.038,.036,.108],ash)
    f.beam('rim-end',[sign*(L/2-.036),top-.018,-w/2+.09],[sign*(L/2-.036),top-.018,w/2-.09],.036,.108,ash)
    const n=Math.max(2,Math.round((top-floor)/.15))
    const depth=(top-floor-.028)/n
    for(let i=0;i<n;i++){
      const y=floor+(i+.5)*depth
      f.box('plank',[0,y,sign*(w/2-side/2)],[L,depth-.003,side],color)
      f.beam('end-plank',[sign*(L/2-side/2),y,-w/2+side],[sign*(L/2-side/2),y,w/2-side],depth-.003,side,color)
    }
  }
  if(pot)f.box('base',[0,floor+.02,0],[L-.04,.04,w-.04],walnut)
  if(o.soil!==false) {
    const y0=pot?floor+.04:floor
    f.box('soil',[0,(fill+y0)/2,0],[L-side*2+.002,fill-y0,w-side*2+.002],0x583f30,'soil')
    f.plan.planting=f.deck('planting',0,fill,0,L-.225,w-.225)
  }
  if(o.trellis&&o.trellis!=='none')planterBack(f,o,top,w,color)
  f.plan.width=w+.04
}

// A rounded inside edge and a continuous overhang. Straight runs are real slabs,
// the four curved runs use radial cuts with the same joint at the inner edge.
export function poolCoping(f,o) {
  const {L}=f, w=clamp(o.width??3.1,1.3,12), depth=clamp(o.depth??.36,.15,.85)
  const r=clamp(o.radius??.52,.08,Math.min(w,L)/2-.14), size=clamp(o.slabLength??.62,.24,1.6)
  const {base,bottom}=f.levels(L+2*depth,w+2*depth)
  const y=base+clamp(o.height??.15,.095,.55)
  const h=.085, R=r+depth, gap=.006, a=L/2-r,b=w/2-r
  const tone=o.stone==='slate'?0x5d6869:o.stone==='sandstone'?0xc9986b:0xcfc3ab
  const linerEdge=[], apron=[]
  for(let k=0;k<4;k++){
    const x=k===0||k===3?a:-a,z=k<2?b:-b
    const n=Math.max(3,Math.ceil(Math.PI*.5*(r+depth/2)/size))
    const at=(t,radius,level)=>[x+radius*Math.cos(t),level,z+radius*Math.sin(t)]
    const edge=stations(k*Math.PI/2,(k+1)*Math.PI/2,n)
    for(let i=1;i<edge.length;i++) {
      const corners=(t,v)=>[at(t,r,y),at(v,r,y),at(v,R,y),at(t,R,y)]
      const top=corners(edge[i-1]+gap*.5/(r+depth/2),edge[i]-gap*.5/(r+depth/2))
      const bot=top.map(([xx,yy,zz])=>[xx,yy-h,zz])
      const faces=[top,[...bot].reverse()]
      for(let j=0;j<4;j++)faces.push([bot[j],bot[(j+1)%4],top[(j+1)%4],top[j]])
      f.sheet('radius-slab',faces,tone,'stone',false)
      linerEdge.push(at(edge[i-1],r+.012,y-h+.003))
      apron.push(at(edge[i-1],R-.046,y-h+.012))
    }
    linerEdge.push(at(edge.at(-1),r+.012,y-h+.003))
    apron.push(at(edge.at(-1),R-.046,y-h+.012))
    const u=k%2?b:a, count=Math.max(1,Math.round(2*u/size))
    for(let i=0;i<count;i++){
      const v=-u+(i+.5)*2*u/count, l=2*u/count-gap
      f.box('coping',k%2?[Math.sign(x)*(L+depth)/2,y-h/2,v]:[v,y-h/2,Math.sign(z)*(w+depth)/2],k%2?[depth,h,l]:[l,h,depth],tone,'stone')
    }
  }
  const skin=loop=>loop.map((p,i)=>{
    const q=loop[(i+1)%loop.length]
    return [p,q,[q[0],bottom-.03,q[2]],[p[0],bottom-.03,p[2]]]
  })
  f.sheet('pool-surround',skin(apron),granite,'stone')
  f.sheet('liner',skin(linerEdge),0x587b79,'tile')
  f.plan.waterline=linerEdge.map(([x,yy,z])=>xyz(f.world([x,yy-.008,z])))
  f.plan.width=w+2*depth
}
