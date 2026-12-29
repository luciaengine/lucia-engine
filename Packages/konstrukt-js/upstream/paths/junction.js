import { Assembly, vec, xyz } from '../crossings/geometry.js'
import { bands, course, readProfile, roadEnd } from './road.js'
import { face } from './strip.js'

const sides=[-1,1]
const lerp=(a,b,t)=>a+(b-a)*t

// The through grade is signed along the authored points. Internally a
// left-hand junction is turned 180°, never reflected, so the winding and
// the two crown slopes have the same meaning on both sides.
function survey(points,o,ground,side=o.side??'right') {
  const [a,b]=points, length=Math.hypot(b.x-a.x,b.z-a.z), L=length/2
  if(points.length!==2||length<5-1e-7||length>24+1e-7)
    throw new RangeError('Set two street ends between 5 and 24 m apart.')
  const {branchProfile='path',branchLength=3,cornerRadius=.75,branchAngle:angle=90}=o
  const branchAngle=o.arms===4&&side!==(o.side??'right')?180-angle:angle
  if(!['left','right'].includes(side))throw new RangeError('Choose left or right for the branch.')
  if(!['path','country'].includes(branchProfile))throw new RangeError('Choose a path or country branch.')
  if(!Number.isFinite(cornerRadius)||cornerRadius<.15||cornerRadius>3)
    throw new RangeError('Choose a cornerRadius between 0.15 and 3 m.')
  if(!Number.isFinite(branchLength)||branchLength<1||branchLength>12)
    throw new RangeError('Choose a branchLength between 1 and 12 m from the street edge.')
  if(!Number.isFinite(branchAngle)||branchAngle<50||branchAngle>130)
    throw new RangeError('Use a branchAngle between 50 and 130 degrees from the forward street direction.')
  const main=readProfile({...o,profile:'street'})
  if(main.sidewalk!=='none')throw new RangeError('Stop sidewalk paving at the junction socket.')
  const branch=readProfile({profile:branchProfile,width:o.branchWidth??1.8,
    crossfall:o.branchCrossfall??main.crossfall,shoulderWidth:o.branchShoulderWidth??.15})
  const locked=o.startY!==undefined||o.endY!==undefined
  if(locked&&(o.startY===undefined||o.endY===undefined||o.grade!==undefined||o.levelY!==undefined))
    throw new RangeError('Supply startY and endY together, or use a grade and optional centre levelY.')
  const grade=locked?(o.endY-o.startY)/length:o.grade===undefined?0:o.grade
  if(!Number.isFinite(grade)||Math.abs(grade)>main.maxGrade+1e-9)
    throw new RangeError('The junction grade exceeds maxGrade.')
  const sign=side==='right'?1:-1
  const forward=vec((b.x-a.x)/length,0,(b.z-a.z)/length)
  const X=forward.clone().multiplyScalar(sign), Z=vec(-X.z,0,X.x)
  const center=vec((a.x+b.x)/2,0,(a.z+b.z)/2), slope=grade*sign
  const at=(s,t,y)=>center.clone().addScaledVector(X,s).addScaledVector(Z,t).setY(y+slope*s)
  const A=main.width/2,B=branch.width/2,D=(main.overallWidth-main.width)/2
  const R=cornerRadius+D, E=branchLength
  const c=branchAngle===90?0:sign*Math.cos(branchAngle*Math.PI/180)
  const sin=Math.sqrt(1-c*c)
  const U=X.clone().multiplyScalar(c).addScaledVector(Z,sin)
  const N=X.clone().multiplyScalar(sin).addScaledVector(Z,-c)
  // A skew through path pierces the two street edges at different stations.
  // Translating the actual radii with the mouths keeps the spur axes collinear.
  const shift=o.arms===4?A*c/sin:0
  const branchAt=(u,d,y)=>at(shift+u*c+d*sin,A+u*sin-d*c,y)

  // Each circle is tangent to the curb of the main road and the actual
  // edge of the branch. Skewing a square pad would stretch the sockets.
  const turns=sides.map(side=>({
    side,angle:Math.acos(-side*c),pivot:shift+side*B/sin,
    start:shift+(side*(B+R)+R*c)/sin,finish:(R+side*(B+R)*c)/sin
  }))
  const longest=Math.max(...turns.map(t=>t.finish))
  if(turns.some(t=>Math.abs(t.start)>L-.10+1e-7))
    throw new RangeError('Lengthen the street to leave straight kerbs beyond the returns.')
  if(E<longest+.25-1e-7||branch.shoulderWidth<=0||B+branch.shoulderWidth>=L-.05)
    throw new RangeError('Leave room for the returning kerbs and a shoulder on the branch.')
  const blend=longest+Math.min(.62,(E-longest)*.72)
  const low=Math.max(.09*main.gutterWidth,.04*main.shoulderWidth,.04*branch.shoulderWidth)
  let high=-Infinity, bottom=Infinity
  function measure(p) {
    const y=ground(p.x,p.z)
    high=Math.max(high,y-p.y)
    bottom=Math.min(bottom,y)
  }
  function section(left,right){
    const n=Math.max(1,Math.ceil(left.distanceTo(right)/.16))
    for(let i=0;i<=n;i++)measure(left.clone().lerp(right,i/n))
  }
  function strip(a,b,c,d){
    const n=Math.max(1,Math.ceil(Math.max(a.distanceTo(d),b.distanceTo(c))/.16))
    for(let i=0;i<=n;i++)section(a.clone().lerp(d,i/n),b.clone().lerp(c,i/n))
  }
  for(const [a,b] of [[-A-D,-A],[-A,A],[A,A+D]])
    strip(at(-L,a,0),at(L,a,0),at(L,b,0),at(-L,b,0))
  // Survey the land-side arcs and the tapered shoulders, leaving out the
  // bank behind each turn. The sample Y is the grade plane to subtract.
  const cuts=turns.map(({side,angle,start,finish})=>{
    const foot=at(shift+(side*(B+D)+D*c)/sin,A+D,0)
    const n=Math.ceil(angle*cornerRadius/.13)
    for(let i=0;i<=n;i++){
      const t=angle*i/n
      section(foot,at(start-side*cornerRadius*Math.sin(t),A+R-cornerRadius*Math.cos(t),0))
    }
    return [foot,branchAt(finish,side*(B+D),0),branchAt(blend,side*(B+branch.shoulderWidth),0),
      branchAt(E,side*(B+branch.shoulderWidth),0)]
  })
  for(let i=1;i<4;i++)strip(cuts[0][i-1],cuts[1][i-1],cuts[1][i],cuts[0][i])
  const minimum=high+A*main.crossfall+low+.028
  const level=locked?(o.startY+o.endY)/2:o.levelY===undefined?minimum:o.levelY
  const edge=level-A*main.crossfall, tip=edge+B*branch.crossfall
  // Ease the transverse grade out from the mouth, leaving the high
  // shoulder seated. Each edge has a different run on a skew junction.
  // Finishing this in the last few centimetres would create a steep lip.
  const adjust=Math.abs(slope)*sin*(B+branch.shoulderWidth)
  function release(u,d) {
    const start=d*c/sin
    return (adjust-slope*sin*d)*Math.min(1,Math.max(0,(u-start)/(E-start)))
  }
  const crest=branchAt(E,0,tip+adjust)
  const highest=Math.max(level+Math.abs(grade)*L+main.kerbHeight,crest.y)
  if(!Number.isFinite(level)||level<minimum-1e-7||highest>1e5)
    throw new RangeError('The junction level conflicts with the terrain or local elevation limits.')
  const base=Math.min(bottom-.045,edge-low-.16-Math.abs(grade)*Math.max(L,Math.abs(shift+c*E)+B+D))
  if(base< -1e5||highest-base>30)
    throw new RangeError('Junction fill outside local limits. Move the crossing onto a bank.')
  return {side,sign,main,branch,branchLength,cornerRadius,branchAngle,forward,X,Z,U,N,at,branchAt,length,
    A,B,D,E,L,R,shift,turns,blend,level,edge,tip,base,c,sin,grade,slope,crest,release}
}

// Fill the space between the straight lane edges and a quarter-circle
// return. The very same fan triangles drive rendering and floor queries.
function flare(model,pivot,arc,base,color,side) {
  const curve=arc.map(row=>row.center)
  if(side>0)curve.reverse()
  const outline=[pivot,...curve]
  const triangles=curve.slice(1).map((b,i)=>[pivot,curve[i],b])
  const part=model.add('carriageway','stone',color,{from:xyz(curve[0]),to:xyz(curve.at(-1)),side},batch=>{
    const foot=p=>p.clone().setY(base)
    for(const [a,b,c] of triangles){
      const normal=b.clone().sub(a).cross(c.clone().sub(a)).normalize()
      const cap=(p,sign)=>batch.vertex(p,sign===1?normal:vec(0,-1,0),p.x-pivot.x,p.z-pivot.z,sign>0?1:.64)
      batch.indices.push(cap(a,1),cap(b,1),cap(c,1),cap(foot(a),-1),cap(foot(c),-1),cap(foot(b),-1))
    }
    for(const [i,p] of outline.entries()){
      const q=outline[(i+1)%outline.length]
      face(batch,q,p,foot(p),foot(q),p.distanceTo(q),p.y-base,.82)
    }
  })
  for(const tri of triangles)model.plan.surfaces.push({id:part.id,role:'carriageway',points:tri.map(xyz),below:Math.max(...tri.map(v=>v.y))-base})
}

function emit(model,strip,rows,level) {
  const split=['kerb','gutter'].includes(strip.role)
  for(let i=0;i<rows.length-1;){
    const next=split?i+1:rows.length-1
    course(model,strip,rows.slice(i,next+1),model.plan.parts.length,level)
    i=next
  }
}

// Keep the street profile around the bend, then feather the gutter depth,
// kerb rise and total strip width into the gravel shoulder. Never lay a
// second lane or a hidden kerb across the opening.
function returnAt(model,f,turn,near,color) {
  const {at,X,Z,N,A,B,D,L,R,blend,edge,base,main,branch,branchAt,slope}=f
  const {side,angle,start,pivot}=turn
  const shoulder=branch.shoulderWidth
  const n=Math.max(4,Math.ceil(R*angle*2/(model.full?.38:.77)))
  const arc=Array.from({length:n+1},(_,i)=>{
    const u=i===n?f.sin:Math.sin(angle*i/n),v=i===n?-side*f.c:Math.cos(angle*i/n)
    const lift=f.release(turn.finish,side*B)*(1-v)/(1+side*f.c)
    return {center:at(start-side*R*u,A+R-R*v,edge+lift),
      across:X.clone().multiplyScalar(side*u).addScaledVector(Z,v),taper:0}
  })
  flare(model,at(pivot,A,edge),arc,base,color,side)
  const count=Math.ceil((L-side*start)/main.blockLength)
  const straight=Array.from({length:count},(_,i)=>({
    center:at(lerp(side*L,start,i/count),A,edge),across:Z,taper:0
  }))
  const rows=[...straight,...arc,{center:branchAt(blend,side*B,edge),
    across:N.clone().multiplyScalar(side*shoulder/D),taper:1}]
  if(side>0)rows.reverse()
  let s=0
  for(const [i,row] of rows.entries()){
    if(i)s+=row.center.distanceTo(rows[i-1].center)
    Object.assign(row,{s,base,cut:true})
  }
  for(const band of near){
    const section=band.section.map(([x,h])=>[x-A,h+A*main.crossfall])
    emit(model,{...band,section,side},rows,(r,d,h)=>
      r.center.y+slope*d*r.across.dot(X)+lerp(h,f.release(blend,side*(B+shoulder*d/D))-.04*shoulder*d/D,r.taper))
  }
}

function branchInfo(f,id) {
  const {at,shift,A,edge,branchAt,R,sin,tip,blend,release}=f
  return {id,side:f.side,branchAngle:f.branchAngle,
    origin:xyz(at(shift,A,edge)),
    crown:xyz(branchAt(R/sin,0,tip+release(R/sin,0))),
    transition:xyz(branchAt(blend,0,tip+release(blend,0)))}
}

function emitBranch(model,f,through) {
  const {at,X,U,N,A,B,R,blend,E,base,edge,tip,branch,turns,c,sin,grade,slope,crest,branchAt}=f
  const spur=bands(branch)
  if(grade&&!branch.crossfall)spur[0].section.splice(1,0,[0,0])
  const row=(s,center,across)=>({s,center,across,cut:true,base})

  // The mouth follows the main street. The next cut connects the two
  // *different* tangent stations of the branch. Both edge vertices touch
  // the actual return and the final cut is perpendicular to the spur.
  const path=[
    row(0,at(f.shift,A,edge),X.clone().multiplyScalar(-1/sin)),
    row(R/sin,branchAt(R/sin,0,tip),N.clone().negate().addScaledVector(U,-(B+R)*c/(B*sin))),
    row(blend,branchAt(blend,0,tip),N.clone().negate()),
    row(E,crest,N.clone().negate())
  ]
  const cross=(r,d,h)=>{
    if(r.s===E)return r.center.y+h
    const u=r.s===R/sin?r.s-d*(B+R)*c/(B*sin):r.s
    return r.center.y+slope*d*r.across.dot(X)+(r.s===0?0:h+f.release(u,-d))
  }
  emit(model,spur[0],path,cross)
  for(const band of spur.slice(1))emit(model,band,path.slice(2),cross)
  const near=through.filter(b=>b.side===1)
  for(const turn of turns)returnAt(model,f,turn,near,spur[0].color)
}

export function buildJunction(kind,points,options={},heightAt=()=>0,site) {
  const {arms:count=3,side='right'}=options
  if(count!==3&&count!==4)throw new RangeError('Choose 3 or 4 arms for a road junction.')
  const four=count===4
  const arms=[survey(points,options,heightAt)]
  if(four)arms.push(survey(points,options,heightAt,side==='right'?'left':'right'))
  const f=arms[0]
  const {at,Z,forward,sign,L,length,main,branch,grade}=f
  // Both mouths share one continuous crown, bearing level and underside.
  // The higher survey wins even when the obstacle is on the far branch.
  const level=Math.max(...arms.map(a=>a.level)),base=Math.min(...arms.map(a=>a.base))
  const cuts=[-L,0,L]
  for(const a of arms){
    const lift=level-a.level
    a.crest.y+=lift
    a.level=level
    a.edge+=lift
    a.tip+=lift
    a.base=base
    const top=Math.max(level+Math.abs(grade)*L+main.kerbHeight,a.crest.y)
    if(top>1e5||top-base>30)throw new RangeError('Junction fill outside local limits. Move the crossing onto a bank.')
    cuts.push(a.shift*a.sign*sign)
    for(const turn of a.turns)cuts.push(turn.start*a.sign*sign,turn.pivot*a.sign*sign)
  }
  const stations=cuts.sort((a,b)=>a-b).filter((s,i)=>!i||s-cuts[i-1]>1e-6)
  const across=xyz(Z.clone().multiplyScalar(sign))
  const sections=stations.map(s=>({station:s*sign+L,center:xyz(at(s,0,level)),across:{...across}}))
  if(sign<0)sections.reverse()
  const branches=arms.map((a,i)=>branchInfo(a,i?'opposite':'branch'))
  const primary=branches[0]
  const plan={kind,anchors:points,closed:false,length,width:main.width,detail:options.detail??'full',
    seed:options.seed??7,parts:[],surfaces:[],connectors:[
      roadEnd(main,'start',at(-sign*L,0,level),forward.clone().negate()),
      roadEnd(main,'end',at(sign*L,0,level),forward),
      ...arms.map((a,i)=>roadEnd(a.branch,branches[i].id,a.crest,a.U))
    ],junction:{center:xyz(at(0,0,level)),branchOrigin:primary.origin,branchCrown:primary.crown,
      branchTransition:primary.transition,branches,arms:count,side:f.side,branchLength:f.branchLength,
      cornerRadius:f.cornerRadius,grade,sections,branchAngle:f.branchAngle,
      streetWidth:main.overallWidth,branchWidth:branch.overallWidth}}
  const model=new Assembly(plan)
  const through=bands(main)
  const row=s=>({s:s+L,center:at(s,0,level),across:Z,cut:true,base})
  emit(model,through[0],stations.map(row))
  if(!four){
    const count=Math.ceil(length/main.blockLength)
    const far=Array.from({length:count+1},(_,i)=>row(length*i/count-L))
    for(const band of through.filter(b=>b.side===-1))emit(model,band,far)
  }
  for(const a of arms)emitBranch(model,a,through)
  for(const mesh of site?.meshes??[])for(const {points} of plan.surfaces){
    if(mesh.lift(points,{above:main.headroom})>0)
      throw new RangeError('Rock intersects the junction or its headroom. Move the crossing or raise the pad.')
  }
  return model.compile()
}
