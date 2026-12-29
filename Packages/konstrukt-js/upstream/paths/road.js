import { Assembly, random, vec, xyz } from '../crossings/geometry.js'
import { distance as metres } from '../terrain/site.js'
import { preparePath } from '../stone/path.js'
import { rowAt, point, verifyRoute, face } from './strip.js'
import { addSidewalk, sidewalkThickness } from './sidewalk.js'
import { addStreetDetails, crossingDrop, insertStreetRows, isStreetOpening,
  inletBottom, readStreetDetails, streetPartRole } from './street.js'

const distance = (a,b) => Math.hypot(a.x-b.x,a.z-b.z)
const average = (a,b) => vec((a.x+b.x)/2,(a.y+b.y)/2,(a.z+b.z)/2)
const finitePoint = p => [p?.x,p?.y,p?.z].every(n=>Number.isFinite(n) && Math.abs(n)<=1e5)

export function readProfile(options) {
  function number(key, initial, min, max) {
    const n = options[key] === undefined ? initial : options[key]
    if (!Number.isFinite(n) || n < min || n > max)
      throw new RangeError('Choose '+key+' between '+min+' and '+max+'.')
    return n
  }
  const {profile='street'} = options
  if (!['street','country','path','bridge'].includes(profile))
    throw new RangeError('Choose a street, country road, path or bridge deck.')
  const bridge = profile==='bridge', street=profile==='street', path=profile==='path'
  const width = number('width',path?1.8:3.4,.8,8)
  const shoulderWidth = bridge ? 0 : number('shoulderWidth',street?.32:path?.15:.52,0,1.5)
  const gutterWidth = street ? number('gutterWidth',.22,.08,.5) : 0
  const kerbHeight = street ? number('kerbHeight',.135,.045,.24) : 0
  const kerbWidth = street ? .155 : 0
  const crossfall = bridge ? 0 : number('crossfall',.02,0,.08)
  const blockLength = number('blockLength',.86,.32,1.5)
  const maxGrade = bridge ? .2 : number('maxGrade',.2,0,.5)
  const sidewalk = options.sidewalk ?? 'none'
  if (!['none','left','right','both'].includes(sidewalk))
    throw new RangeError("Choose sidewalk 'none', 'left', 'right' or 'both'.")
  if (!street && (options.sidewalk !== undefined || options.sidewalkPattern !== undefined || options.sidewalkWidth !== undefined))
    throw new RangeError('Sidewalk paving needs a road with profile street.')
  const sidewalkPattern = options.sidewalkPattern ?? 'bond'
  if (!['bond','slabs'].includes(sidewalkPattern))
    throw new RangeError("Choose sidewalkPattern 'bond' or 'slabs'.")
  const sidewalkWidth = number('sidewalkWidth',1.6,1,4)
  const sidewalkSides = {left:sidewalk==='left'||sidewalk==='both',right:sidewalk==='right'||sidewalk==='both'}
  const leftSideWidth = sidewalkSides.left ? sidewalkWidth : shoulderWidth
  const rightSideWidth = sidewalkSides.right ? sidewalkWidth : shoulderWidth
  const leftExtent = width/2 + gutterWidth + kerbWidth + leftSideWidth
  const rightExtent = width/2 + gutterWidth + kerbWidth + rightSideWidth
  const overallWidth = leftExtent + rightExtent
  const sidewalkSeatDepth = sidewalkSides.left||sidewalkSides.right
    ? sidewalkThickness(sidewalkPattern)+.008+.02*sidewalkWidth+.02 : .095
  const sidewalkBounds = Object.fromEntries(['left','right'].map(side=>{
    const sign=side==='right'?1:-1, enabled=sidewalkSides[side]
    const inner=sign*(width/2+gutterWidth+kerbWidth)
    const outer=sign*(width/2+gutterWidth+kerbWidth+(enabled?sidewalkWidth:shoulderWidth))
    return [side,{enabled,width:enabled?sidewalkWidth:0,innerOffset:inner,outerOffset:outer,
      minOffset:Math.min(inner,outer),maxOffset:Math.max(inner,outer)}]
  }))
  // The route compiler and fold check need a centred envelope even when only
  // one verge is paved. The construction cross-section itself remains offset.
  const safetyWidth = 2*Math.max(leftExtent,rightExtent)
  if ((!sidewalkSides.left || !sidewalkSides.right) && shoulderWidth > 0 && shoulderWidth < .06)
    throw new RangeError('Leave at least 60 mm for a shoulder or use zero.')
  for (const key of ['startY','endY']) if (options[key]!==undefined) number(key,0,-1e5,1e5)
  const headroom=metres(options.headroom===undefined?1.9:options.headroom,'headroom')
  return {profile, headroom, width, overallWidth, shoulderWidth, gutterWidth, kerbHeight, kerbWidth,
    crossfall, blockLength, maxGrade, sidewalk, sidewalkPattern, sidewalkWidth, sidewalkSides,
    leftSideWidth, rightSideWidth, leftExtent, rightExtent, safetyWidth, sidewalkBounds,sidewalkSeatDepth}
}

// Positive offsets point towards +Z on a +X run. Each band is a
// piecewise-linear cross section. Neighbouring strips share the same cut.
export function bands(o) {
  const {profile, width, crossfall, gutterWidth:g, kerbHeight:h, kerbWidth:k,
    leftSideWidth, rightSideWidth, sidewalkSides} = o
  const t = width/2, edge = -t*crossfall
  const colour = profile==='path' ? 0xb69c78 : profile==='country' ? 0x746e64 : 0x514f4b
  const strips = [{role:'carriageway',color:colour,section:crossfall ? [[-t,edge],[0,0],[t,edge]] : [[-t,0],[t,0]]}]
  for (const side of [-1,1]) {
    function add(role,color,section) {
      if (side<0) section=section.reverse().map(([d,y])=>[-d,y])
      strips.push({role,color,section,side})
    }
    const a=t+g, b=a+k
    if (g) {
      add('gutter',0x958a79,[[t,edge],[t+g*.64,edge-.09*g],[a,edge]])
      add('kerb',0xc7bba4,[[a,edge+h-.016],[a+.014,edge+h],[b-.008,edge+h],[b,edge+h-.008]])
    }
    const w=side<0?leftSideWidth:rightSideWidth
    if (w && !sidewalkSides[side<0?'left':'right'])
      add('shoulder',profile==='path'?0x92816a:0xaa9575,[[b,edge],[b+w,edge-.04*w]])
  }
  return strips
}

function survey(points,o,options,heightAt,kind) {
  const {safetyWidth,blockLength,maxGrade}=o, half=safetyWidth/2
  const {startY,endY}=options
  const path = preparePath(points,safetyWidth)
  if (path.closed && (startY!==undefined || endY!==undefined))
    throw new RangeError('Closed roads have no end elevations.')
  const details=readStreetDetails(kind,options,o,path.length)
  const blocks=Math.max(1,Math.round(path.length/blockLength))
  const steps=Math.max(2,Math.ceil(path.length/blocks/.2))
  const count=blocks*steps, ds=path.length/count
  const rows=Array.from({length:count+1},(_,i)=>rowAt(path,i*ds))
  if (path.closed) rows[count]={...rows[0],s:path.length}
  if (details) insertStreetRows(rows,details.stations)
  const last=rows.length-1
  verifyRoute(rows,half)
  // Sample the rims and every profile break as well as the interior. Pinning
  // a centre height must never bury the gutter on a cross slope.
  const offsets = new Map()
  for (const {section} of bands(o)) for (let j=1;j<section.length;j++) {
    const [a,ya]=section[j-1], [b,yb]=section[j]
    const n=Math.max(1,Math.ceil((b-a)/.19))
    for (let k=0;k<=n;k++) {
      const t=a+(b-a)*k/n
      offsets.set(t,Math.min(offsets.get(t)??Infinity,ya+(yb-ya)*k/n))
    }
  }
  const sidewalkOffsets=[]
  for (const side of ['left','right']) if (o.sidewalkSides[side]) {
    const bounds=o.sidewalkBounds[side]
    const n=Math.max(1,Math.ceil(o.sidewalkWidth/.19))
    for (let k=0;k<=n;k++) {
      const d=bounds.innerOffset+(bounds.outerOffset-bounds.innerOffset)*k/n
      const outward=Math.abs(d-bounds.innerOffset)
      sidewalkOffsets.push({d,y:-o.width*o.crossfall/2+o.kerbHeight-.008-.02*outward,side})
    }
  }
  const elevations=[]
  for (const row of rows) {
    let high=-Infinity, low=Infinity
    for (const [t,offset] of offsets) {
      const p=point(row,t,0), ground=heightAt(p.x,p.z)
      high=Math.max(high,ground-offset)
      low=Math.min(low,ground)
    }
    for (const {d,y,side} of sidewalkOffsets) {
      const p=point(row,d,0),ground=heightAt(p.x,p.z)
      const drop=crossingDrop(side==='right'?1:-1,row.s,details?.crossings??[],o.kerbHeight)
      high=Math.max(high,ground-y+drop)
      low=Math.min(low,ground)
    }
    row.low=low
    // Two locked sockets also define the intended grade between them.
    // Do not dip to the soil datum in a short, level approach.
    const design=startY!==undefined && endY!==undefined
      ? startY+(endY-startY)*row.s/path.length : -Infinity
    elevations.push(Math.max(high+.028,design))
  }
  if (startY!==undefined) elevations[0]=Math.max(elevations[0],startY)
  if (endY!==undefined) elevations[last]=Math.max(elevations[last],endY)
  // Least upper envelope respecting the grade. A second sweep propagates
  // the higher side of the common seam around a closed route.
  for (let pass=0;pass<(path.closed?2:1);pass++) {
    for (let i=1;i<=last;i++) elevations[i]=Math.max(elevations[i],elevations[i-1]-maxGrade*(rows[i].s-rows[i-1].s))
    for (let i=last;i>0;i--) elevations[i-1]=Math.max(elevations[i-1],elevations[i]-maxGrade*(rows[i].s-rows[i-1].s))
    if (path.closed) elevations[0]=elevations[last]=Math.max(elevations[0],elevations[last])
  }
  for (const [i,y] of [[0,startY],[last,endY]]) if (y!==undefined) {
    if (elevations[i]>y+1e-7) throw new RangeError('The fixed road end conflicts with the terrain or maximum grade.')
    elevations[i]=y
  }
  for (const [i,row] of rows.entries()) {
    row.center.y=elevations[i]
    row.base=row.center.y-o.width*o.crossfall/2-.04*o.shoulderWidth-o.sidewalkSeatDepth
    row.bottom=Math.min(row.low-.045,row.base-.065)
    if (row.bottom < -1e5 || row.center.y+o.kerbHeight>1e5 || row.center.y-row.bottom>30)
      throw new RangeError('Road fill outside local limits. Use a bridge for deep crossings.')
  }
  return {rows,steps,anchors:path.anchors,closed:path.closed,length:path.length,details}
}

// A surveyed crossing specifies every chord of the upper road. Preserve
// those cuts exactly, including an asymmetric crown and internal grade breaks.
export function roadOnBridge(plan,options={}) {
  const {paving,deckPanels}=plan?.arch??plan?.culvert??{}
  if (paving!==false || !Array.isArray(deckPanels) || !deckPanels.length)
    throw new TypeError('Use a masonry arch or culvert built with paving: false.')
  if (!options || typeof options!=='object' || Object.keys(options).some(k=>!['detail','seed'].includes(k)))
    throw new TypeError('The bridge supplies the road dimensions. Choose only detail and seed.')
  if (options.seed!==undefined && (!Number.isInteger(options.seed)||options.seed<0||options.seed>0xffffffff))
    throw new RangeError('Use an unsigned 32-bit seed.')
  const pair=(a,b)=>[xyz(a),xyz(b)]
  const {points:p}=deckPanels[0]
  const sections=[pair(p[0],p[3]),...deckPanels.map(({points:q})=>pair(q[1],q[2]))]
  const points=sections.map(([a,b])=>({x:(a.x+b.x)/2,z:(a.z+b.z)/2}))
  return {kind:'road',points,options:{...options,profile:'bridge',width:plan.connectors[0].width,sections}}
}

function bridgeSurvey(points,o,options) {
  const {sections}=options
  if (!Array.isArray(sections) || sections.length!==points.length || options.startY!==undefined || options.endY!==undefined)
    throw new TypeError('Use roadOnBridge to retain the measured deck sections.')
  let length=0
  const rows=sections.map((pair,i)=>{
    if (!Array.isArray(pair) || pair.length!==2 || !pair.every(finitePoint))
      throw new TypeError('Each bridge section needs two finite positions.')
    const [a,b]=pair, center=average(a,b)
    if (Math.abs(a.y-b.y)>1e-7 || Math.abs(distance(a,b)-o.width)>1e-7 || distance(points[i],center)>1e-7)
      throw new RangeError('Keep the road centred on the horizontal bridge sections in the survey frame.')
    if (i) length+=distance(points[i-1],points[i])
    return {s:length,center,across:vec(b.x-a.x,0,b.z-a.z).normalize(),base:center.y-.08}
  })
  verifyRoute(rows,o.width/2)
  return {rows,steps:Math.max(1,Math.round(o.blockLength*rows.length/length)),anchors:points,closed:false,length}
}

// All bands on a station share the same simplification, so the shoulder
// cannot peel away from the lane in a bend. Keep the full survey for walking.
function markCuts(rows,steps,half,tolerance) {
  function keep(i,k) {
    const a=rows[i], b=rows[k]
    a.cut=b.cut=true
    let split, worst=tolerance
    for (let j=i+1;j<k;j++) {
      const r=rows[j], f=(r.s-a.s)/(b.s-a.s)
      const error=a.center.clone().lerp(b.center,f).distanceTo(r.center)
        + half*a.across.clone().lerp(b.across,f).distanceTo(r.across)
        + Math.abs((a.bottom??0)*(1-f)+(b.bottom??0)*f-(r.bottom??0))
      if (error>worst) {worst=error;split=j}
    }
    if (split) {keep(i,split);keep(split,k)}
  }
  for (let i=0;i<rows.length-1;i+=steps) keep(i,Math.min(rows.length-1,i+steps))
}

// Split off a narrow end of each dressed block. Darkening the actual
// cut keeps the joint visible without a second face over the stone.
function joint(a,b) {
  const f=Math.min(.18,.005/(b.s-a.s))
  const mix=(p,q)=>p.map((v,i)=>v.clone().lerp(q[i],f))
  return {s:a.s+(b.s-a.s)*f,top:mix(a.top,b.top),bottom:mix(a.bottom,b.bottom)}
}

function splitSection(strip,openings) {
  const section=strip.section.map(p=>[...p])
  const {role,side}=strip
  for (const opening of openings) {
    const matches=role==='carriageway' ? opening.type==='inlet'
      : role==='gutter' ? opening.type==='inlet' && side===(opening.side==='right'?1:-1)
      : role==='shoulder' ? opening.type==='tactile' && side===(opening.side==='right'?1:-1) : false
    if (!matches) continue
    const low=Math.min(section[0][0],section.at(-1)[0]), high=Math.max(section[0][0],section.at(-1)[0])
    for (const x of [opening.low,opening.high]) {
      if (x<=low+1e-8 || x>=high-1e-8 || section.some(([d])=>Math.abs(d-x)<1e-8)) continue
      for (let i=1;i<section.length;i++) {
        const [a,y0]=section[i-1],[b,y1]=section[i]
        if (x>Math.min(a,b) && x<Math.max(a,b)) {
          section.splice(i,0,[x,y0+(y1-y0)*(x-a)/(b-a)])
          break
        }
      }
    }
  }
  return section.sort((a,b)=>a[0]-b[0])
}

export function course(model,strip,rows,index,level=(r,x,h)=>r.center.y+h,openings=[]) {
  const {role,color,side}=strip
  const sourceRole=strip.sourceRole??role
  const section=splitSection(strip,openings)
  const bed=role==='roadbed'
  const first=rows[0],last=rows.at(-1),end=section.length-1
  const mid=(section[0][0]+section[end][0])/2
  const axis=r=>xyz(point(r,mid,bed?r.base:level(r,mid,section[0][1])))
  const rings=rows.map(row=>{
    const top=section.map(([x,h])=>point(row,x,bed?row.base:level(row,x,h)))
    const bottom=section.map(([x])=>point(row,x,bed?row.bottom:row.base))
    return {s:row.s,top,bottom}
  })
  const info={from:axis(first),to:axis(last),stationStart:first.s,stationEnd:last.s,...(side?{side}:{})}
  const cutOut=(a,b,j)=>openings.length && isStreetOpening(sourceRole,side,a.s,b.s,section[j][0],section[j+1][0],openings)
  const part=model.add(role,'stone',color,info,batch=>{
    const variation=sourceRole==='carriageway'?.015:.15
    const colorScale=1+(random(model.plan.seed ^ (index*233+(side??0)*7))-.5)*variation
    const cuts=rings.filter((_,i)=>rows[i].cut)
    // A transverse joint would change the diagonal of a tapered return.
    // Leave that last stone intact so the visible ramp and floor coincide.
    const dressed=model.full && first.taper===last.taper && (sourceRole==='kerb' || sourceRole==='gutter')
    if (dressed) cuts.splice(1,0,joint(cuts[0],cuts[1]))
    for (let i=1;i<cuts.length;i++) {
      const a=cuts[i-1], b=cuts[i], run=b.s-a.s
      const tone=dressed && i===1 ? colorScale*.46 : colorScale
      for (let j=0;j<end;j++) {
        const d=section[j][0], span=section[j+1][0]-d
        if (!cutOut(a,b,j))
          face(batch,a.top[j],a.top[j+1],b.top[j+1],b.top[j],span,run,tone,d,a.s)
        face(batch,a.bottom[j],b.bottom[j],b.bottom[j+1],a.bottom[j+1],run,span,.64*tone,a.s,d)
      }
      // Remove the cheeks inside a recess too. Otherwise the former
      // gutter dividers pass through the open grate and its frame.
      if(!cutOut(a,b,0))face(batch,a.top[0],b.top[0],b.bottom[0],a.bottom[0],run,a.top[0].y-a.bottom[0].y,.83*tone,a.s)
      if(!cutOut(a,b,end-1))face(batch,b.top[end],a.top[end],a.bottom[end],b.bottom[end],-run,b.top[end].y-b.bottom[end].y,.83*tone,b.s)
    }
    for (const [i,{top,bottom}] of [rings[0],rings.at(-1)].entries()) {
      for (let j=0;j<end;j++) {
        const k=i?rings.length-2:0
        if(cutOut(rings[k],rings[k+1],j))continue
        const a=i?j:j+1, b=i?j+1:j
        face(batch,top[a],top[b],bottom[b],bottom[a],section[b][0]-section[a][0],top[a].y-bottom[a].y,.75*colorScale)
      }
    }
  })
  if (!bed) for (let i=1;i<rings.length;i++) {
    const a=rings[i-1], b=rings[i]
    for (let j=0;j<end;j++) {
      const points=[a.top[j],b.top[j],b.top[j+1],a.top[j+1]].map(xyz)
      if (cutOut(a,b,j)) continue
      // Ground roads are solid down to the underside of the fill. Only a
      // bridge deck can have a real passage beneath the wearing course.
      const lo=rows[i-1].bottom??rows[i-1].base, hi=rows[i].bottom??rows[i].base
      const below=Math.max(points[0].y-lo,points[3].y-lo,points[1].y-hi,points[2].y-hi)
      model.plan.surfaces.push({id:part.id,role,points,below})
    }
  }
}

// A centred socket on its own would leave a step at the lane edges.
// Hand the next run its transverse profile, independent of direction.
export function roadEnd(o,id,center,direction) {
  const road=o.profile==='bridge' ? undefined : {
    profile:o.profile, crossfall:o.crossfall, shoulderWidth:o.shoulderWidth,
    ...(o.sidewalk!=='none'?{sidewalk:o.sidewalk,sidewalkPattern:o.sidewalkPattern,
      sidewalkWidth:o.sidewalkWidth}:{}),
    ...(o.kerbHeight ? {gutterWidth:o.gutterWidth,kerbHeight:o.kerbHeight} : {})
  }
  return {id,position:xyz(center),direction:xyz(direction),width:o.width,...(road?{road}:{})}
}

export function buildRoad(kind,points,options={},heightAt=()=>0,site) {
  const o=readProfile(options)
  const bridge=o.profile==='bridge'
  const surveyed=bridge ? bridgeSurvey(points,o,options) : survey(points,o,options,heightAt,kind)
  const {rows,steps,anchors,closed,length}=surveyed
  const details=bridge ? readStreetDetails(kind,options,o,length) : surveyed.details
  if (bridge && details) insertStreetRows(rows,details.stations)
  const half=o.safetyWidth/2
  const plan={kind,anchors,closed,length,width:o.width,seed:options.seed??7,detail:options.detail??'full',
    connectors:[],surfaces:[],parts:[],road:{...o,sections:rows.map(r=>({
      station:r.s, center:xyz(r.center), across:xyz(r.across)
    }))},...(details?{streetDetails:{
      inlets:details.inlets.map(inlet=>({id:inlet.id,at:inlet.at,side:inlet.side,length:inlet.length,
        bottom:inletBottom(rows,o,inlet)})),
      crossings:details.crossings.map(({id,at,side,width,ramp,tactileLength,low,high})=>({id,at,side,width,ramp,tactileLength,low,high}))
    }}:{})}
  if (!closed) [rows[0],rows.at(-1)].forEach(({center,across},i)=>{
    const direction=vec(across.z,0,-across.x).multiplyScalar(i?1:-1)
    plan.connectors.push(roadEnd(o,i?'end':'start',center,direction))
  })
  const model=new Assembly(plan)
  markCuts(rows,steps,half,model.full || bridge ? 1e-8 : .002)
  for (const row of rows) if (row.streetDetail) row.cut=true
  const strips=bands(o)
  if (!bridge) strips.unshift({role:'roadbed',color:0x826b55,section:[[-o.leftExtent,0],[o.rightExtent,0]]})
  for (const strip of strips) {
    const run=steps*(['kerb','gutter'].includes(strip.role)?1:3)
    for (let i=0;i<rows.length-1;) {
      const renderRole=streetPartRole(strip.role,strip.side,rows[i].s,rows[i+1].s,details?.crossings??[])
      let end=i+1
      while (end<rows.length-1 && end-i<run
        && streetPartRole(strip.role,strip.side,rows[end].s,rows[end+1].s,details?.crossings??[])===renderRole) end++
      if (details) rows[i].cut=rows[end].cut=true
      const partStrip=renderRole===strip.role?strip:{...strip,sourceRole:strip.role,role:renderRole}
      const level=strip.role==='kerb' && details
        ? (r,x,h)=>r.center.y+h-crossingDrop(strip.side,r.s,details.crossings,o.kerbHeight)
        : undefined
      course(model,partStrip,rows.slice(i,end+1),i,level,details?.openings??[])
      i=end
    }
  }
  for (const side of ['left','right']) if (o.sidewalkSides[side])
    addSidewalk(model,rows,o,side,details?.crossings??[],(s,station)=>crossingDrop(s,station,details?.crossings??[],o.kerbHeight))
  addStreetDetails(model,rows,o,details)
  for (const mesh of site?.meshes??[]) for (const {points} of plan.surfaces) {
    if (mesh.lift(points,{above:o.headroom})>0)
      throw new RangeError('Rock intersects the road or its headroom. Reroute the road or adjust its elevations.')
  }
  return model.compile()
}
