import { random, xyz } from '../crossings/geometry.js'
import { face, point } from './strip.js'

const GROUT_RECESS = .004
const FALL = .02

export function sidewalkSurfaceY(row, offset, road, side, drop = 0) {
  const bounds = road.sidewalkBounds[side]
  const sign = side === 'right' ? 1 : -1
  const outward = Math.max(0, (offset - bounds.innerOffset) * sign)
  const edge = -road.width * road.crossfall / 2
  return row.center.y + edge + road.kerbHeight - .008 - FALL * outward - drop
}

// Split the last two pieces when the remainder would be a sliver. Joint
// intervals are shared by both neighbours and never extend past an end.
function courses(start, end, pitch, joint, halfBond=false) {
  const result=[]
  let from=start
  for (let cut=start+pitch*(halfBond?.5:1);cut<end-1e-8;cut+=pitch) {
    if (end-cut < pitch*.25) {
      if (cut-from < pitch*.75) break
      cut-=pitch/2
    }
    result.push([from,cut-joint/2,false], [cut-joint/2,cut+joint/2,true])
    from=cut+joint/2
  }
  result.push([from,end,false])
  return result
}

export function sidewalkThickness(pattern) {
  return pattern==='slabs'?.12:.1
}

function pavingPieces(rows,road,side,crossings) {
  const bond=road.sidewalkPattern==='bond'
  const settings=bond
    ? {along:.2,across:.1,joint:.008,tone:0x925c43,grout:0x5d4637,bed:0x75624f}
    : {along:.6,across:.6,joint:.01,tone:0x96938c,grout:0x6a6862,bed:0x77726a}
  settings.thickness=sidewalkThickness(road.sidewalkPattern)
  const {minOffset:low,maxOffset:high,innerOffset}=road.sidewalkBounds[side]
  const sign=side==='right'?1:-1
  const cells=[],joints=[]
  const strips=courses(0,road.sidewalkWidth,settings.across,settings.joint)
  // The tactile panel spans the entire walk. Start each run at the panel
  // edge so no paver or mortar strip goes through it.
  function run(start,end) {
    const whole=courses(start,end,settings.along,settings.joint)
    const staggered=bond?courses(start,end,settings.along,settings.joint,true):whole
    let row=0
    for (const [a,b,seam] of strips) {
      const d0=innerOffset+sign*(sign===1?a:b),d1=innerOffset+sign*(sign===1?b:a)
      if (seam) {
        joints.push({s0:start,s1:end,d0,d1})
        continue
      }
      for (const [s0,s1,grout] of row%2?staggered:whole) {
        const list=grout?joints:cells
        list.push({s0,s1,d0,d1})
      }
      row++
    }
  }
  let start=0
  const panels=crossings.filter(c=>c.side===side).sort((a,b)=>a.at-b.at)
  for(const panel of panels) {
    run(start,panel.tactileStart)
    start=panel.tactileEnd
  }
  run(start,rows.at(-1).s)
  return {settings,cells,joints,low,high}
}

function addBedding(model,rows,road,side,range,dropAt,materialTone,thickness) {
  const {low,high}=range, first=rows[0],last=rows.at(-1)
  const middle=(low+high)/2
  const sign=side==='right'?1:-1
  const bottomY=row=>sidewalkSurfaceY(row,middle,road,side,dropAt(sign,row.s))-thickness
  const axis=row=>xyz(point(row,middle,bottomY(row)))
  const corners=rows.map(row=>({
    top0:point(row,low,sidewalkSurfaceY(row,low,road,side,dropAt(sign,row.s))-thickness),
    top1:point(row,high,sidewalkSurfaceY(row,high,road,side,dropAt(sign,row.s))-thickness),
    bottom0:point(row,low,row.base),bottom1:point(row,high,row.base)
  }))
  const part=model.add('sidewalk-bed','stone',materialTone,{
    from:axis(first),to:axis(last),stationStart:first.s,stationEnd:last.s,side,
    innerOffset:road.sidewalkBounds[side].innerOffset,outerOffset:road.sidewalkBounds[side].outerOffset,
    bearing:'roadbed',paverSeat:thickness
  },batch=>{
    for (let i=1;i<rows.length;i++) {
      const a=corners[i-1],b=corners[i],run=rows[i].s-rows[i-1].s
      face(batch,a.top0,a.top1,b.top1,b.top0,high-low,run,.94,low,rows[i-1].s)
      face(batch,b.top1,a.top1,a.bottom1,b.bottom1,-run,
        Math.max(0,b.top1.y-b.bottom1.y),.7,rows[i].s,high)
      face(batch,a.top0,b.top0,b.bottom0,a.bottom0,run,
        Math.max(0,a.top0.y-a.bottom0.y),.7,rows[i-1].s,low)
      face(batch,a.bottom0,b.bottom0,b.bottom1,a.bottom1,run,high-low,.72,rows[i-1].s,low)
    }
    const a=corners[0],b=corners.at(-1)
    face(batch,a.top1,a.top0,a.bottom0,a.bottom1,-(high-low),
      Math.max(0,a.top0.y-a.bottom0.y),.7,low,rows[0].s)
    face(batch,b.top0,b.top1,b.bottom1,b.bottom0,high-low,
      Math.max(0,b.top1.y-b.bottom1.y),.7,high,rows.at(-1).s)
  })
  return part
}

// A section cut inside a curved segment stays on the straight chord
// between its surveyed ends. Re-normalizing the transverse vector here
// would push the pavers off the edge of their bedding.
function pavementRows(rows,side,dropAt) {
  const sign=side==='right'?1:-1
  const cache=new Map()
  function section(station) {
    let hit=cache.get(station)
    if (hit) return hit
    let lo=0,hi=rows.length-1
    while (lo<hi) {
      const mid=(lo+hi)>>1
      if (rows[mid].s<station) lo=mid+1
      else hi=mid
    }
    const b=rows[lo]
    if (Math.abs(b.s-station)<1e-8 || lo===0) hit={...b,next:lo+1}
    else {
      const a=rows[lo-1],f=(station-a.s)/(b.s-a.s)
      hit={s:station,center:a.center.clone().lerp(b.center,f),
        across:a.across.clone().lerp(b.across,f),
        bottom:a.bottom+f*(b.bottom-a.bottom),next:lo}
    }
    hit.drop=dropAt(sign,station)
    cache.set(station,hit)
    return hit
  }
  return section
}

// Close every visible edge against the actual bed. Only the hidden sole
// of a paver is omitted in low detail.
export function pavingSides(batch,top,depth,tone,{lo=true,hi=true,start=true,end=true,sole=false,base}={}) {
  if (!(lo||hi||start||end||sole)) return
  const [a,b,c,d]=top
  const lower=(p,i)=>p.clone().setY(base?base[i]:p.y-depth)
  const A=lower(a,0),B=lower(b,0),C=lower(c,1),D=lower(d,1)
  const run=a.distanceTo(d),width=a.distanceTo(b)
  if (lo) face(batch,a,d,D,A,run,a.y-A.y,tone)
  if (hi) face(batch,c,b,B,C,-run,c.y-C.y,tone)
  if (start) face(batch,b,a,A,B,-width,b.y-B.y,tone)
  if (end) face(batch,d,c,C,D,width,d.y-D.y,tone)
  if (sole) face(batch,A,D,C,B,run,width,tone*.94)
}

function tileRecords(plan,id,rows,section,road,side,cells,recess) {
  const tiles=[]
  function surface(row,d) {
    return point(row,d,sidewalkSurfaceY(row,d,road,side,row.drop)-recess)
  }
  for(const [index,{s0,s1,d0,d1}] of cells.entries()) {
    let a=section(s0)
    while(a.s<s1-1e-8) {
      const next=rows[a.next]
      const b=section(next && next.s<s1-1e-8 ? next.s : s1)
      const top=[surface(a,d0),surface(a,d1),surface(b,d1),surface(b,d0)]
      const below=Math.max(top[0].y-a.bottom,top[1].y-a.bottom,top[2].y-b.bottom,top[3].y-b.bottom)
      plan.surfaces.push({id,role:'sidewalk',points:top.map(xyz),below})
      tiles.push({index,s0:a.s,s1:b.s,d0,d1,top,start:a.s<=s0+1e-8,end:b.s>=s1-1e-8})
      a=b
    }
  }
  return tiles
}

function emitPaving(batch,tiles,settings,range,length,full,seed,recess) {
  const depth=settings.thickness-recess
  for (const {index,s0,s1,d0,d1,top,start,end} of tiles) {
    const delta=random(seed^Math.imul(index+1,0x45d9f3b))-.5
    const tone=recess?.96+delta*.08:.95+delta*.11
    face(batch,...top,d1-d0,s1-s0,tone,d0,s0)
    pavingSides(batch,top,depth,tone*.68,{
      lo:!recess||d0<=range.low+1e-8, hi:!recess||d1>=range.high-1e-8,
      start:start&&(!recess||s0<1e-8), end:end&&(!recess||s1>length-1e-8),
      sole:full&&!recess
    })
  }
}

// Preserve changes of grade, crown, curve and bedding depth. Intermediate
// collinear samples carry no additional shape, even on a constant incline.
function profileBreaks(rows,side,dropAt) {
  const sign=side==='right'?1:-1
  const drops=rows.map(r=>dropAt(sign,r.s))
  return rows.filter((r,i)=>{
    if(!i||i===rows.length-1||r.streetDetail)return true
    const a=rows[i-1],b=rows[i+1],f=(r.s-a.s)/(b.s-a.s)
    const curved=(x,y,z)=>Math.abs(x+(z-x)*f-y)>1e-10
    return curved(drops[i-1],drops[i],drops[i+1])||curved(a.bottom,r.bottom,b.bottom)
      ||a.center.clone().lerp(b.center,f).distanceToSquared(r.center)>1e-20
      ||a.across.clone().lerp(b.across,f).distanceToSquared(r.across)>1e-20
  })
}

export function addSidewalk(model,survey,road,side,crossings=[],dropAt=()=>0) {
  const rows=profileBreaks(survey,side,dropAt)
  const {settings,cells,joints,low,high}=pavingPieces(rows,road,side,crossings)
  const range={low,high}
  const bounds=road.sidewalkBounds[side]
  const tileLength=settings.along,tileWidth=settings.across
  const bed=addBedding(model,rows,road,side,range,dropAt,settings.bed,settings.thickness)
  const routeLength=rows.at(-1).s
  const section=pavementRows(rows,side,dropAt)
  const seed=model.plan.seed??7
  const part=model.add('sidewalk','stone',settings.tone,{
    from:xyz(point(rows[0],(low+high)/2,sidewalkSurfaceY(rows[0],(low+high)/2,road,side))),
    to:xyz(point(rows.at(-1),(low+high)/2,sidewalkSurfaceY(rows.at(-1),(low+high)/2,road,side))),
    stationStart:0,stationEnd:routeLength,side,pattern:road.sidewalkPattern,
    innerOffset:bounds.innerOffset,outerOffset:bounds.outerOffset,width:road.sidewalkWidth,
    tileLength,tileWidth,thickness:settings.thickness,jointWidth:settings.joint,
    tileCount:cells.length,bedding:bed.id,crossfall:FALL
  },batch=>emitPaving(batch,tiles,settings,range,routeLength,model.full,seed,0))
  const tiles=tileRecords(model.plan,part.id,rows,section,road,side,cells,0)
  const grout=model.add('sidewalk-joint','stone',settings.grout,{
    from:xyz(point(rows[0],(low+high)/2,sidewalkSurfaceY(rows[0],(low+high)/2,road,side)-GROUT_RECESS)),
    to:xyz(point(rows.at(-1),(low+high)/2,sidewalkSurfaceY(rows.at(-1),(low+high)/2,road,side)-GROUT_RECESS)),
    stationStart:0,stationEnd:routeLength,side,pattern:road.sidewalkPattern,
    jointWidth:settings.joint,recess:GROUT_RECESS,
    bedding:bed.id,jointCount:joints.length
  },batch=>emitPaving(batch,groutTiles,settings,range,routeLength,model.full,seed,GROUT_RECESS))
  const groutTiles=tileRecords(model.plan,grout.id,rows,section,road,side,joints,GROUT_RECESS)
  model.plan.sidewalks ??= []
  model.plan.sidewalks.push({side,pattern:road.sidewalkPattern,width:road.sidewalkWidth,
    innerOffset:bounds.innerOffset,outerOffset:bounds.outerOffset,minOffset:low,maxOffset:high,
    tileLength,tileWidth,thickness:settings.thickness,jointWidth:settings.joint,
    partId:part.id,jointPartId:grout.id,beddingId:bed.id,tileCount:cells.length,jointCount:joints.length})
  return part
}
