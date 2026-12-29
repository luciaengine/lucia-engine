import { Vector3 } from 'three'
import { assembler, dimension, swatch } from './solid.js'
import { railRun } from './rail.js'

const stone={
  sandstone:[0xc3ac85,0xcdb38c,0xbca987,0xb69b77,0xc5ac88],
  limestone:[0xcac5b9,0xc8beac,0xc8bfaf,0xe8dbc4,0xc4bda9]
}
const xyz=({x,y,z})=>({x,y,z})
const level=(y,x)=>typeof y==='function'?y(x):y
const between=(a,b,n)=>Array.from({length:n+1},(_,i)=>a+(b-a)*i/n)

// The first point is the centre of the bottom riser, the second the exit
// from the landing. The two retaining walls turn away from that same exit.
function survey(points,o,ground) {
  const [a,b]=points,L=Math.hypot(b.x-a.x,b.z-a.z)
  if(points.length!==2||L<2-1e-6||L>8+1e-6)throw new RangeError('Choose two points on a straight 2–8 m stair axis.')
  const dx=(b.x-a.x)/L,dz=(b.z-a.z)/L
  const p=(x,z,y)=>new Vector3(a.x+dx*x-dz*z,y,a.z+dz*x+dx*z)
  const grade=(x,z)=>{const q=p(x,z,0);return ground(q.x,q.z)}
  const width=dimension(o.width,1.9,.9,4.2),half=width/2
  const wingSize=dimension(o.wings,1.6,0,4)
  const wings=wingSize===0?0:Math.max(.35,wingSize)
  const target=dimension(o.targetRiser,.16,.12,.22)
  const samples=between(-half,half,Math.ceil(width/.18))
  const across=x=>Math.max(...samples.map(z=>grade(x,z)))
  const toe=across(0)+.01,desired=dimension(o.rise,1.44,.5,3)
  // Fit the flight above the sampled terrain. A landing that would disappear
  // into a bank is raised in full, with equal risers recalculated throughout.
  let rise=Math.max(desired,across(L)+.045-toe)
  const landing=Math.min(.8,L*.23)
  const run=L-landing
  let steps,going,riser
  for(let pass=0;pass<6;pass++){
    if(rise>3.65||rise>run*1.16+.2)throw new RangeError('Use a longer stair or reduce the bank height.')
    steps=Math.max(3,Math.min(24,Math.round(rise/target),Math.floor(run/.16)+1))
    riser=rise/steps
    going=run/(steps-1)
    let required=rise
    for(let i=0;i<steps;i++) {
      const stop=i===steps-1?L:(i+1)*going
      for(const x of between(i*going,stop,Math.max(2,Math.ceil((stop-i*going)/.18))))
        required=Math.max(required,(across(x)+.035-toe)*steps/(i+1))
    }
    if(required<=rise+1e-7)break
    if(pass===5)throw new RangeError('A high spot breaks through a tread. Ease the slope.')
    rise=required
  }
  const deckY=toe+rise
  const cheek=.32,lip=.12
  const top=x=>toe+riser+lip+(rise-riser)*Math.min(1,Math.max(0,x/run))
  const footings=[]
  function bed(x0,x1,z0,z1) {
    const contacts=[]
    for(const x of between(x0,x1,Math.ceil((x1-x0)/.32)))for(const z of between(z0,z1,Math.ceil((z1-z0)/.32)))
      contacts.push(p(x,z,grade(x,z)))
    const base=Math.min(...contacts.map(q=>q.y))-.095
    if(Math.max(...contacts.map(q=>q.y))>deckY+.04||deckY-base>7)
      throw new RangeError('The bank overruns the terrace. Reduce its span or raise the stair.')
    for(const q of contacts)footings.push({position:xyz(q),embed:q.y-base})
    return base
  }
  const foundation=bed(0,L,-half-cheek,half+cheek)
  const sides=[-1,1].map(sign=>{
    const z=sign*(half+cheek/2)
    const outer=sign*(half+cheek+wings)
    const [far,near]=[outer,sign*(half+cheek)].sort((a,b)=>a-b)
    const base=wings?bed(L-cheek,L,far,near):foundation
    return {sign,z,outer,near,far,base}
  })
  const stair={steps,riser,going,landing,rise,wings,run}
  const connectors=[['bottom',0,toe,-1],['top',L,deckY,1]].map(([id,x,y,sign])=>({
    id,position:xyz(p(x,0,y)),direction:{x:dx*sign,y:0,z:dz*sign},width
  }))
  return {a,L,p,half,width,stair,sides,cheek,top,deckY,toe,foundation,connectors,footings}
}

// One bevelled ashlar block, including wedges below the raked cap. Ring
// corners are evaluated on each real cut plane so changing the going cannot
// detach a post shoe or the first landing block.
function block(site,role,x0,x1,z0,z1,base,top,fields={},tone=1) {
  const {p,plan,palette}=site
  const m=site.member(role,fields,swatch(palette,plan.seed+plan.parts.length*991,tone))
  const e=plan.detail==='low'?0:Math.min(.01,(x1-x0)*.09,(z1-z0)*.09,
    (level(top,x0)-level(base,x0))*.18,(level(top,x1)-level(base,x1))*.18)
  const ring=(y,dy=0,inset=0)=>[[x0+inset,z0+inset],[x1-inset,z0+inset],
    [x1-inset,z1-inset],[x0+inset,z1-inset]].map(([x,z])=>p(x,z,level(y,x)+dy))
  const rings=e?[ring(base,0,e),ring(base,e),ring(top,-e),ring(top,0,e)]:[ring(base),ring(top)]
  const [a,b,c,d]=rings[0],[q,r,s,t]=rings.at(-1)
  m.quad(a,b,c,d,.84)
  m.quad(q,t,s,r,1.025)
  for(let i=1;i<rings.length;i++)for(let j=0;j<4;j++) {
    const u=rings[i-1],v=rings[i],k=(j+1)%4
    m.quad(u[j],v[j],v[k],u[k],i===1&&e?.78:.97)
  }
  return m.part.id
}

function retainingSide(site,side,options,capOverhang=.018) {
  const {p,plan,L,cheek:w,top,foundation,stair:{run,going,wings}}=site
  const {sign,z,far,near,base,outer}=side
  const half=w/2, cap=.105
  const stations=between(0,run,Math.max(2,Math.round(run/.55)))
  stations.push(L)
  for(let i=1;i<stations.length;i++) {
    const a=stations[i-1],b=stations[i]
    const rows=Math.max(0,Math.floor((top(a)-cap-foundation-.09)/.225))
    let bed=foundation
    for(let j=0;j<=rows;j++) {
      const last=j===rows
      block(site,'cheek',a,b,z-half,z+half,bed,last?x=>top(x)-cap:bed+.225,{side:sign,course:j},.88)
      bed+=.225
    }
    block(site,'cheek-cap',a,b,z-half-capOverhang,z+half+capOverhang,x=>top(x)-cap,top,{side:sign},1.06)
  }
  if(wings) {
    const y=top(L)-cap
    const rows=Math.max(1,Math.round((y-base)/.218))
    const n=Math.max(1,Math.round(wings/.56))*2
    for(let j=0;j<rows;j++){
      const lo=base+(y-base)*j/rows,hi=base+(y-base)*(j+1)/rows
      for(let k=0;k<n;){
        const next=Math.min(n,k+(!k&&j%2?1:2))
        block(site,'wing',L-w,L,far+wings*k/n,far+wings*next/n,lo,hi,{side:sign,course:j},.92)
        k=next
      }
    }
    const cut=between(far+.018*sign,near+.018*sign,Math.max(1,Math.round(wings/.73)))
    for(let i=1;i<cut.length;i++)
      block(site,'wing-cap',L-w-.02,L+.02,cut[i-1],cut[i],y,top(L),{side:sign},1.05)
  }
  const style=options.railing??'iron'
  if(style==='none')return
  const route=between(Math.min(.13,going/2),run,Math.ceil(run/2.1)).map(x=>p(x,z,top(x)))
  route.push(p(L-half,z,top(L)))
  if(wings)for(const d of between(z,outer-sign*.09,Math.ceil(wings/2.1)).slice(1))route.push(p(L-half,d,top(L)))
  const spans=route.slice(1).map((q,i)=>({from:xyz(route[i]),to:xyz(q)}))
  const rail=railRun(site,{style,height:dimension(options.railingHeight,.87,.62,1.3)},spans)
  plan.rails.push({...rail,side:sign})
}

// The double terrace uses one shared rise schedule, measured over both flights
// and the recessed court. Each flight still seats its own walls and footings
// against the actual terrain on its side of the axis.
function surveyDouble(points,o,ground) {
  const [a,b]=points,L=Math.hypot(b.x-a.x,b.z-a.z)
  if(points.length!==2||L<2-1e-6||L>8+1e-6)throw new RangeError('Choose two points on a straight 2–8 m stair axis.')
  const dx=(b.x-a.x)/L,dz=(b.z-a.z)/L
  const p=(x,z,y)=>new Vector3(a.x+dx*x-dz*z,y,a.z+dz*x+dx*z)
  const actual=(q)=>{
    const y=ground(q.x,q.z)
    if(!Number.isFinite(y))throw new TypeError('heightAt must return a finite terrain height.')
    return y
  }
  const width=dimension(o.width,1.9,.9,4.2),half=width/2
  const cheek=.32, courtWidth=dimension(o.courtWidth,2.8,1.6,5)
  const wings=dimension(o.wings,1.6,0,4)
  // The clear court is measured between the inner faces of the two cheeks.
  const offset=courtWidth/2+half+cheek
  const bodyWidth=2*(offset+half+cheek)
  const totalWidth=bodyWidth+2*wings
  if(bodyWidth>16+1e-7||totalWidth>16+1e-7)throw new RangeError('Keep the double terrace within a 16 m overall span.')
  const lateral=between(-totalWidth/2,totalWidth/2,Math.ceil(totalWidth/.18))
  const across=x=>Math.max(...lateral.map(z=>actual(p(x,z,0))))
  const toe=across(0)+.01,desired=dimension(o.rise,1.44,.5,3)
  const target=dimension(o.targetRiser,.16,.12,.22)
  const landing=Math.min(.8,L*.23),run=L-landing
  let rise=Math.max(desired,across(L)+.045-toe)
  let steps,going,riser
  for(let pass=0;pass<6;pass++) {
    if(rise>3.65||rise>run*1.16+.2)throw new RangeError('Use a longer stair or reduce the bank height.')
    steps=Math.max(3,Math.min(24,Math.round(rise/target),Math.floor(run/.16)+1))
    riser=rise/steps
    going=run/(steps-1)
    let required=rise
    for(let i=0;i<steps;i++) {
      const stop=i===steps-1?L:(i+1)*going
      for(const x of between(i*going,stop,Math.max(2,Math.ceil((stop-i*going)/.18))))
        required=Math.max(required,(across(x)+.035-toe)*steps/(i+1))
    }
    if(required<=rise+1e-7)break
    if(pass===5)throw new RangeError('A high spot breaks through a tread. Ease the slope.')
    rise=required
  }
  const deckY=toe+rise,lip=0
  const top=x=>toe+riser+(rise-riser)*Math.min(1,Math.max(0,x/run))
  const stair={steps,riser,going,landing,rise,wings,run,width,layout:'double',courtWidth,totalWidth}
  const footings=[]
  function bed(flightP,x0,x1,z0,z1) {
    const contacts=[]
    for(const x of between(x0,x1,Math.ceil((x1-x0)/.32)))for(const z of between(z0,z1,Math.ceil((z1-z0)/.32)))
      contacts.push(flightP(x,z,actual(flightP(x,z,0))))
    const base=Math.min(...contacts.map(q=>q.y))-.095
    if(Math.max(...contacts.map(q=>q.y))>deckY+.04||deckY-base>7)
      throw new RangeError('The bank overruns the terrace. Reduce its span or raise the stair.')
    for(const q of contacts)footings.push({position:xyz(q),embed:q.y-base})
    return base
  }
  const flights=[-1,1].map((side,index)=>{
    const centerOffset=side*offset
    const fp=(x,z,y)=>p(x,z+centerOffset,y)
    const foundation=bed(fp,0,L,-half-cheek,half+cheek)
    const sides=[-1,1].map(sign=>{
      const z=sign*(half+cheek/2)
      const outer=sign*(half+cheek+wings)
      const [far,near]=[outer,sign*(half+cheek)].sort((u,v)=>u-v)
      const base=wings?bed(fp,L-cheek,L,far,near):foundation
      return {sign,z,outer,near,far,base}
    })
    return {id:side<0?'left':'right',side,centerOffset,innerSide:-side,outerSide:side,p:fp,foundation,sides}
  })
  const courtFloor=x=>{
    const samples=between(-courtWidth/2,courtWidth/2,Math.ceil(courtWidth/.16))
    return Math.max(...samples.map(z=>actual(p(x,z,0))))+.018
  }
  // The wall thickness occupies the transition between the open lower court
  // and the upper landing. Keeping one station for both prevents hairline gaps.
  const wallDepth=Math.min(.24,landing*.48)
  const courtEnd=run-wallDepth/2,upperStart=run+wallDepth/2
  const wallBase=x=>{
    const samples=between(-courtWidth/2,courtWidth/2,Math.ceil(courtWidth/.18))
    return Math.min(...samples.map(z=>actual(p(x,z,0))))-.11
  }
  const contacts=[]
  for(const x of between(run-wallDepth/2,run+wallDepth/2,Math.max(1,Math.ceil(wallDepth/.12))))
    for(const z of between(-courtWidth/2,courtWidth/2,Math.ceil(courtWidth/.32))) {
      const q=p(x,z,actual(p(x,z,0))), base=wallBase(x)
      contacts.push({position:xyz(q),embed:q.y-base})
    }
  footings.push(...contacts)
  const direction={x:dx,y:0,z:dz}
  const connectors=[
    ...flights.flatMap(f=>[
      {id:`bottom-${f.id}`,position:xyz(f.p(0,0,toe)),direction:{x:-dx,y:0,z:-dz},width},
      {id:`top-${f.id}`,position:xyz(f.p(L,0,deckY)),direction,width}
    ]),
    {id:'bottom',position:xyz(p(0,0,courtFloor(0))),direction:{x:-dx,y:0,z:-dz},width:courtWidth},
    {id:'top',position:xyz(p(L,0,deckY)),direction,width:courtWidth},
    {id:'court',position:xyz(p(courtEnd/2,0,courtFloor(courtEnd/2))),direction,width:courtWidth}
  ]
  return {a,L,p,half,width,stair,flights,cheek,top,deckY,toe,foundation:Math.min(...flights.map(f=>f.foundation)),
    connectors,footings,courtWidth,totalWidth,offset,courtFloor,courtEnd,upperStart,wallDepth,wallBase,lip}
}

function buildDouble(kind,points,o,heightAt) {
  const detail=o.detail??'full',stoneType=o.stone??'sandstone'
  if(!['full','low'].includes(detail))throw new RangeError('Choose full or low detail.')
  if(!Object.hasOwn(stone,stoneType))throw new RangeError('Choose limestone or sandstone.')
  if(!['iron','cross','pipe','none'].includes(o.railing??'iron'))throw new RangeError('Choose iron, pipe, cross or no railing.')
  const site=surveyDouble(points,o,heightAt)
  const {p,stair,footings,connectors,deckY,width,half,L,courtWidth,courtEnd,upperStart,wallDepth,wallBase,top,lip}=site
  const lowerCorners=[[0,-courtWidth/2],[courtEnd,-courtWidth/2],[courtEnd,courtWidth/2],[0,courtWidth/2]]
    .map(([x,z])=>xyz(p(x,z,site.courtFloor(x))))
  const upperCorners=[[upperStart,-courtWidth/2],[L,-courtWidth/2],[L,courtWidth/2],[upperStart,courtWidth/2]]
    .map(([x,z])=>xyz(p(x,z,deckY)))
  const axisStart=xyz(p(0,0,site.toe)),axisEnd=xyz(p(L,0,deckY))
  const backwallStation=(site.courtEnd+site.upperStart)/2
  const plan={kind,anchors:points,closed:false,axisLength:L,seed:o.seed??1,width:site.totalWidth,detail,deckY,
    stair,footings,connectors,surfaces:[],parts:[],rails:[],
    terrace:{layout:'double',courtWidth,courtLength:courtEnd,flightWidth:width,
      axis:{start:axisStart,end:axisEnd},
      flights:site.flights.map(f=>({id:f.id,centerOffset:f.centerOffset,innerSide:f.innerSide,
        entry:xyz(f.p(0,0,site.toe)),exit:xyz(f.p(L,0,deckY))})),
      lowerCourt:{from:0,to:courtEnd,floorStartY:site.courtFloor(0),floorEndY:site.courtFloor(courtEnd),corners:lowerCorners},
      upperLanding:{from:upperStart,to:L,y:deckY,corners:upperCorners},
      backwall:{station:backwallStation,bottomY:wallBase(backwallStation),topY:deckY+lip,depth:wallDepth,
        corners:[p(site.courtEnd,-courtWidth/2,deckY),p(site.upperStart,-courtWidth/2,deckY),
          p(site.upperStart,courtWidth/2,deckY),p(site.courtEnd,courtWidth/2,deckY)].map(xyz)}}}
  const builder=assembler(plan,p(0,0,site.toe))
  const palette=stone[stoneType]
  Object.assign(site,{plan,member:builder.member,palette})
  const member=(s,flight)=>((role,fields,color,material)=>s.member(role,{...fields,flight},color,material))
  // The lower court is a single fitted slab; its top follows the surveyed
  // ground along the axis and remains a real walk surface, not a decal.
  const courtId=block(site,'court-floor',0,courtEnd,-courtWidth/2,courtWidth/2,
    x=>site.courtFloor(x)-.14,x=>site.courtFloor(x),{area:'lower-court'},.98)
  plan.surfaces.push({id:courtId,role:'court-floor',points:lowerCorners})
  // The upper shared platform is at the same deck line as both flight exits.
  const landingId=block(site,'upper-landing',upperStart,L,-courtWidth/2,courtWidth/2,
    deckY-.14,deckY,{area:'upper-court'},1.06)
  plan.surfaces.push({id:landingId,role:'upper-landing',points:upperCorners})
  // Back wall is laid in bonded, bevelled courses. The coping also provides a
  // continuous bearing seat for the rail between the two stair flights.
  const rows=Math.max(2,Math.ceil((deckY-site.courtFloor(site.courtEnd))/0.34))
  const columns=Math.max(3,Math.ceil(courtWidth/.68))
  for(let row=0;row<rows;row++)for(let col=0;col<columns;col++) {
    const z0=-courtWidth/2+courtWidth*col/columns,z1=-courtWidth/2+courtWidth*(col+1)/columns
    const base=x=>site.wallBase(x)+(deckY-site.wallBase(x))*row/rows
    const upper=x=>site.wallBase(x)+(deckY-site.wallBase(x))*(row+1)/rows
    block(site,'court-backwall',site.courtEnd,site.upperStart,z0,z1,base,upper,{course:row,bay:col},.92+(row%2)*.025)
  }
  const railStyle=o.railing??'iron'
  for(const f of site.flights) {
    const flightSite={...site,p:f.p,foundation:f.foundation,stair:{...stair,wings:stair.wings},
      member:member(site,f.id)}
    for(let i=0;i<stair.steps;i++) {
      const last=i===stair.steps-1
      const a=i*stair.going,b=last?L:a+stair.going
      const y=last?deckY:site.toe+stair.riser*(i+1)
      const thick=Math.min(.084,stair.riser*.61)
      block(flightSite,'riser',a,b,-half,half,f.foundation,y-thick,{step:i,flight:f.id},.82)
      const role=last?'landing':'tread'
      const id=block(flightSite,role,a-.023,b,-half,half,y-thick,y,{step:i,flight:f.id},1.07)
      plan.surfaces.push({id,role,flight:f.id,points:[[a,-half],[b,-half],[b,half],[a,half]].map(([x,z])=>xyz(f.p(x,z,y)))})
    }
    for(const side of f.sides) {
      const outer=side.sign===f.outerSide
      const wallSite={...flightSite,stair:{...stair,wings:outer?stair.wings:0}}
      retainingSide(wallSite,side,{...o,railing:'none'},0)
    }
  }
  if(railStyle!=='none') {
    for(const f of site.flights) {
      const flightSite={...site,p:f.p,foundation:f.foundation,stair:{...stair,wings:stair.wings},
        member:member(site,f.id)}
      const inner=f.sides.find(side=>side.sign===f.innerSide)
      const route=between(Math.min(.13,stair.going/2),stair.run,Math.ceil(stair.run/2.1))
        .map(x=>f.p(x,inner.z,site.top(x)))
      const spans=route.slice(1).map((q,i)=>({from:xyz(route[i]),to:xyz(q)}))
      const rail=railRun(flightSite,{style:railStyle,height:dimension(o.railingHeight,.87,.62,1.3)},spans,true)
      plan.rails.push({...rail,side:f.innerSide,flight:f.id,role:'inner-stair'})
    }
    const left=site.flights[0],right=site.flights[1]
    const leftSide=left.sides.find(side=>side.sign===left.innerSide)
    const rightSide=right.sides.find(side=>side.sign===right.innerSide)
    const from=xyz(left.p(stair.run,leftSide.z,site.top(stair.run)))
    const to=xyz(right.p(stair.run,rightSide.z,site.top(stair.run)))
    const sharedPostRoles=new Set(['rail-post','rail-shoe','ferrule','post-cap'])
    const empty={part:{},quad(){},tri(){},boardFace(){}}
    const crossSite={...site,member:(role,fields,color,material)=>
      sharedPostRoles.has(role)&&[0,1].includes(fields.post)?empty:site.member(role,fields,color,material)}
    const rail=railRun(crossSite,{style:railStyle,height:dimension(o.railingHeight,.87,.62,1.3)},[{from,to}],true)
    plan.rails.push({...rail,side:0,role:'upper-court'})
  }
  return builder.finish()
}

export function build(kind,points,o,heightAt=()=>0) {
  const layout=o.layout??'single'
  if(!['single','double'].includes(layout))throw new RangeError('Choose single or double terrace layout.')
  if(layout==='double')return buildDouble(kind,points,o,heightAt)
  const detail=o.detail??'full',stoneType=o.stone??'sandstone'
  if(!Object.hasOwn(stone,stoneType))throw new RangeError('Choose limestone or sandstone.')
  if(!['iron','cross','pipe','none'].includes(o.railing??'iron'))throw new RangeError('Choose iron, pipe, cross or no railing.')
  const site=survey(points,o,heightAt)
  const {p,stair,footings,connectors,deckY,width,half,foundation,toe,L}=site
  const plan={kind,anchors:points,closed:false,axisLength:L,seed:o.seed??1,width,detail,deckY,
    stair,footings,connectors,surfaces:[],parts:[],rails:[]}
  const builder=assembler(plan,p(0,0,toe))
  Object.assign(site,{plan,member:builder.member,palette:stone[stoneType]})
  for(let i=0;i<stair.steps;i++){
    const last=i===stair.steps-1
    const a=i*stair.going,b=last?L:a+stair.going
    const y=last?deckY:toe+stair.riser*(i+1)
    const thick=Math.min(.084,stair.riser*.61)
    block(site,'riser',a,b,-half,half,foundation,y-thick,{step:i},.82)
    const role=last?'landing':'tread'
    const id=block(site,role,a-.023,b,-half,half,y-thick,y,{step:i},1.07)
    plan.surfaces.push({id,role,points:[[a,-half],[b,-half],[b,half],[a,half]].map(([x,z])=>xyz(p(x,z,y)))})
  }
  for(const side of site.sides)retainingSide(site,side,o)
  return builder.finish()
}
