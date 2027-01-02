import { Assembly, beam, member, up, vec, xyz } from './geometry.js'
import { preparePath } from '../stone/path.js'
import { face, verifyRoute } from '../paths/strip.js'
import { deckClearance } from '../terrain/site.js'

const signs = [-1, 1]
const cedar = 0x9b7048, oak = 0x704b31, darkOak = 0x503b2b
const stone = 0x918b7c, roofWood = 0x51483b
const alongCount = (length, step) => Math.max(1, Math.ceil(length / step))
const pointsAt = (count, fn) => Array.from({ length: count + 1 }, (_, i) => fn(i / count, i))

function settings(kind, input) {
  if (kind !== 'timberBridge') throw new RangeError('Unknown timber bridge kind.')
  if (!input || typeof input !== 'object' || Array.isArray(input)) throw new TypeError('Expected timber bridge options.')
  const style = input.style ?? 'covered'
  if (!['covered', 'truss', 'deck'].includes(style)) throw new RangeError('Choose covered, truss or deck style.')
  const detail = input.detail ?? 'full'
  if (!['full', 'low'].includes(detail)) throw new RangeError('Choose full or low detail.')
  function number(key, initial, low, high) {
    const n = input[key] === undefined ? initial : input[key]
    if (!Number.isFinite(n) || n < low || n > high)
      throw new RangeError('Choose ' + key + ' between ' + low + ' and ' + high + '.')
    return n
  }
  const railing = input.railing ?? (style === 'deck' ? 'none' : 'both')
  if (!['both', 'left', 'right', 'none'].includes(railing))
    throw new RangeError('Choose both, left, right or none for railing.')
  const roof = input.roof === undefined ? style === 'covered' : input.roof
  if (typeof roof !== 'boolean') throw new TypeError('roof must be a boolean.')
  const stairs = input.stairs ?? false
  if (typeof stairs !== 'boolean') throw new TypeError('stairs must be a boolean.')
  const supportBents = input.supportBents === undefined ? (style === 'truss' ? 2 : 0) : input.supportBents
  if (!Number.isInteger(supportBents) || supportBents < 0 || supportBents > 4)
    throw new RangeError('Choose supportBents as an integer from 0 to 4.')
  const seed = Number.isFinite(input.seed) ? input.seed | 0 : 7
  for (const key of ['startY', 'endY']) {
    if (input[key] !== undefined && (!Number.isFinite(input[key]) || Math.abs(input[key]) > 1e5))
      throw new RangeError('Choose ' + key + ' as a finite local elevation.')
  }
  return {
    style, detail, seed, railing, roof, stairs, supportBents,
    width: number('width', 2, .8, 3), deckRise: number('deckRise', .28, .12, 1.6),
    plankWidth: number('plankWidth', .18, .10, .32), gap: number('gap', .012, .006, .06),
    bay: number('bay', 1.4, .75, 2.4), railingHeight: number('railingHeight', .95, .65, 1.3),
    trussHeight: number('trussHeight', 1.25, .7, 2.2),
    deckThickness: number('deckThickness', .07, .04, .15),
    stringerDepth: number('stringerDepth', .22, .12, .45),
    clearHeight: number('clearHeight', 2.15, 1.8, 3.5),
    roofRise: number('roofRise', .62, .25, 1.3),
    freeboard: number('freeboard', .45, 0, 5), headroom: number('headroom', 1.9, 0, 6),
    maxGrade: number('maxGrade', .28, .08, .5), camber: number('camber', .04, 0, .35),
    startY: input.startY, endY: input.endY
  }
}

function pathFrame(path, station) {
  const center = path.at(station), normal = path.at(station, 1)
  const across = vec(normal.x - center.x, 0, normal.z - center.z).normalize()
  return { center, across, forward: up.clone().cross(across).normalize() }
}

function makeRoute(points, o, heightAt, terrain) {
  const path = preparePath(points, o.width)
  if (path.closed) throw new RangeError('A timber bridge needs two different landings.')
  if (path.length < 1.8 - 1e-8 || path.length > 80 + 1e-8)
    throw new RangeError('Use a timber bridge span between 1.8 and 80 m.')
  if (typeof heightAt !== 'function') throw new TypeError('heightAt must be a function.')
  const ground = (x, z) => {
    const y = heightAt(x, z)
    if (!Number.isFinite(y) || Math.abs(y) > 1e5)
      throw new TypeError('heightAt(x, z) must return a finite local height in metres.')
    return y
  }
  const frame = station => pathFrame(path, station)
  const at = (station, offset = 0, y = 0) => {
    const p = path.at(station, offset)
    return vec(p.x, y, p.z)
  }
  const rows=pointsAt(Math.ceil(path.length/.16),t=>{
    const station=t*path.length
    return {center:at(station),across:frame(station).across}
  })
  verifyRoute(rows,o.width/2+(o.roof?.18:0))
  return { ...path, ground, frame, at, terrain }
}

function surveyLandings(site, o) {
  const { length, at, frame, ground } = site
  const half = o.width / 2
  const landings = [0, length].map((station, i) => {
    const yGround = Math.max(...[-1, -.5, 0, .5, 1].map(t => {
      const p = at(station, t * half)
      return ground(p.x, p.z)
    }))
    const fixed = i ? o.endY : o.startY
    const elevation = fixed ?? yGround + o.deckRise
    if (elevation < yGround + o.deckThickness + .01)
      throw new RangeError('The fixed deck landing is below the surveyed bank.')
    const f = frame(station)
    const direction = f.forward.clone().multiplyScalar(i ? 1 : -1)
    return { station, yGround, elevation, external: fixed !== undefined, direction }
  })
  const baseline = s => landings[0].elevation +
    (landings[1].elevation - landings[0].elevation) * s / length
  const weight = s => 4 * (s / length) * (1 - s / length)
  const baseDeck = s => baseline(s) + o.camber * weight(s)
  const count = alongCount(length, .2)
  for (let i = 1; i <= count; i++) {
    const a = length * (i - 1) / count, b = length * i / count
    if (Math.abs(baseDeck(b) - baseDeck(a)) > o.maxGrade * (b - a) + 1e-7)
      throw new RangeError('The timber bridge deck exceeds maxGrade.')
  }
  return { landings, baseline, weight, baseDeck }
}

function deckBoards(site, o, baseDeck) {
  const count = Math.max(2, Math.round((site.length + o.gap) / (o.plankWidth + o.gap)))
  const plankWidth = (site.length - (count - 1) * o.gap) / count
  const half = o.width / 2, boards = []
  const at = (s,d) => xyz(site.at(s,d,baseDeck(s)))
  for (let i=0;i<count;i++) {
    const a=i*(plankWidth+o.gap), b=i===count-1?site.length:a+plankWidth
    const points=[at(a,-half),at(b,-half),at(b,half),at(a,half)]
    boards.push({a,b,station:(a+b)/2,plankWidth,points,
      below:o.deckThickness+o.stringerDepth+.035,joint:i>0})
  }
  return boards
}

// Four surveyed corners determine the same diagonal used by walk panels.
// A horizontal box at the centre of a bend would collide on one edge and
// leave an oversized gap on the other. The roof reuses these upright cuts.
export function plate(model,role,color,top,depth,info,wearingFace) {
  const [a,b,c,d]=top
  const foot=top.map((p,i)=>p.clone().addScaledVector(up,-(typeof depth==='number'?depth:depth[i])))
  const [e,f,g,h]=foot
  const from=xyz(a.clone().lerp(d,.5)),to=xyz(b.clone().lerp(c,.5))
  return model.add(role,'wood',color,{from,to,...info},batch=>{
    const quad=(p,q,r,s,tone)=>face(batch,p,q,r,s,p.distanceTo(q),p.distanceTo(s),tone)
    if(wearingFace)wearingFace(batch,a,d,c,b)
    else quad(a,d,c,b,1)
    quad(e,f,g,h,.71)
    quad(a,b,f,e,.84)
    quad(c,d,h,g,.84)
    quad(d,a,e,h,.76)
    quad(b,c,g,f,.76)
  })
}

function section(site, station, offset, y, across, vertical = up) {
  const center = site.at(station, offset, y)
  return { center, across: across?.clone() ?? site.frame(station).across, vertical: vertical.clone() }
}

function walkQuad(model, part, points, role = 'deck', below = 0) {
  return model.plan.surfaces.push({ id: part.id, role, points: points.map(xyz), below })
}

function addDeck(model, site, o, deckY, boards) {
  for(const board of boards){
    const plank=plate(model,'deck-plank',cedar,board.points.map(p=>vec(p.x,p.y,p.z)),o.deckThickness,
      {station:board.station,stationStart:board.a,stationEnd:board.b})
    model.plan.surfaces.push({id:plank.id,role:'deck',points:board.points,below:board.below,
      a:board.a,b:board.b,joint:board.joint})
  }
}

function addFooting(model, site, station, side, deckY, o) {
  const half = o.width / 2 - .22
  const f = site.frame(station), offset = side * half
  const soilPoint = site.at(station, offset)
  const groundY = site.ground(soilPoint.x, soilPoint.z)
  const top = site.at(station, offset, deckY(station) - o.deckThickness - o.stringerDepth)
  const bottom = site.at(station, offset, Math.min(groundY - .24, top.y - .28))
  const abutment = beam(model, 'abutment', 'stone', stone, bottom, top, .38, .44,
    { across: f.across, bevel: .018, info: { station, side, groundY } })
  model.plan.footings.push({ id: abutment.id,
    position: { x: soilPoint.x, y: groundY, z: soilPoint.z }, embed: groundY - bottom.y })
}

// A fixed end bears on an existing socket. Keep posts and cross beams
// within the landing plane, leaving the plank ends exactly at the seam.
function stationsBetween(site,o,count,inset) {
  const start=o.startY===undefined?0:inset
  const end=site.length-(o.endY===undefined?0:inset)
  return pointsAt(count,t=>start*(1-t)+end*t)
}

function addStringers(model, site, o, deckY) {
  const offsets = [-o.width / 2 + .20, o.width / 2 - .20]
  if (o.width > 2.25) offsets.splice(1, 0, 0)
  const step = .32
  const stations = pointsAt(alongCount(site.length, step), t => site.length * t)
  for (const offset of offsets) {
    const sections = stations.map(s => section(site, s, offset,
      deckY(s) - o.deckThickness - o.stringerDepth / 2, site.frame(s).across))
    member(model, 'stringer', 'wood', darkOak, sections, .17, o.stringerDepth,
      { bevel: .012, info: { side: Math.sign(offset) || 0 } })
  }
  const bayCount = Math.max(1, Math.ceil(site.length / o.bay))
  for (const s of stationsBetween(site,o,bayCount,.081)) {
    const f = site.frame(s), y = deckY(s) - o.deckThickness - .055
    const a = site.at(s, -o.width / 2 + .12, y), b = site.at(s, o.width / 2 - .12, y)
    beam(model, 'cross-bearer', 'wood', oak, a, b, .14, .16,
      { across: f.forward, info: { station: s } })
  }
}

function sideEnabled(railing, side) {
  return railing === 'both' || railing === (side < 0 ? 'left' : 'right')
}

function addGuard(model, site, o, deckY, side) {
  if (!sideEnabled(o.railing, side)) return
  const offset = side * (o.width / 2 - .09)
  const step = model.full ? .32 : .52
  const stations = pointsAt(alongCount(site.length, step), t => site.length * t)
  const top = stations.map(s => section(site, s, offset, deckY(s) + o.railingHeight,
    site.frame(s).across))
  member(model, 'handrail', 'wood', oak, top, .09, .09, { bevel: .01 })
  const lower = stations.map(s => section(site, s, offset, deckY(s) + .20, site.frame(s).across))
  member(model, 'lower-rail', 'wood', darkOak, lower, .065, .085)
  const spacing = model.full ? .28 : .42
  const count = Math.max(1, Math.ceil(site.length / spacing))
  for (const s of stationsBetween(site,o,count,.032)) {
    const f = site.frame(s)
    beam(model, 'guard-post', 'wood', cedar,
      site.at(s, offset, deckY(s) - .035), site.at(s, offset, deckY(s) + o.railingHeight - .035),
      .052, .058, { across: f.across, bevel: .003, info: { station: s, side } })
  }
}

function addCovered(model, site, o, deckY) {
  const postOffset = o.width/2-.124, eaveOffset = o.width/2+.18
  const bays=Math.max(2,Math.round(site.length/o.bay))
  const stations=stationsBetween(site,o,bays,.087)
  const eaveY=s=>deckY(s)+o.clearHeight
  const crown=(s,d)=>eaveY(s)+.087+o.roofRise*(postOffset-Math.abs(d))/eaveOffset
  const roof=(s,d,h,projection=0)=>site.at(s,d,crown(s,d)+h).addScaledVector(site.frame(s).forward,projection)
  const ends=(s,amount)=>s===stations[0]?(o.startY===undefined?-amount:-.087):
    s===stations.at(-1)?(o.endY===undefined?amount:.087):0
  for(const side of signs){
    const offset=side*postOffset
    for(const s of stations){
      const f=site.frame(s)
      beam(model,'portal-post','wood',oak,
        site.at(s,offset,deckY(s)-.045),site.at(s,offset,eaveY(s)-.064),.16,.17,
        {across:f.across,bevel:.01,info:{station:s,side}})
    }
    const eaves=stations.map(s=>section(site,s,offset,eaveY(s)))
    member(model,'eave-beam','wood',darkOak,eaves,.15,.17,{bevel:.012,info:{side}})
    for(let i=0;i<bays;i++){
      const a=stations[i],b=stations[i+1]
      const archSections=pointsAt(model.full?10:4,t=>{
        const s=a+(b-a)*t
        // Spring from one post and reach the actual chord of its header.
        const spring=deckY(s)+o.railingHeight+.12
        const rise=eaveY(a)*(1-t)+eaveY(b)*t-.142-spring
        return {center:eaves[i].center.clone().lerp(eaves[i+1].center,t)
          .setY(spring+rise*Math.sin(Math.PI*t)),across:site.frame(s).across}
      })
      member(model,'arcade-rib','wood',oak,archSections,.105,.13,
        {bevel:.006,info:{bay:i,side,stationStart:a,stationEnd:b}})
    }
  }
  if(!o.roof)return
  for(const s of stations){
    const f=site.frame(s)
    beam(model,'roof-tie','wood',darkOak,site.at(s,-postOffset,eaveY(s)),site.at(s,postOffset,eaveY(s)),
      .12,.14,{across:f.forward,info:{station:s}})
    for(const side of signs){
      // Plumb cuts keep both rafters out of each other's half of the ridge.
      const across=f.forward.clone().multiplyScalar(-side)
      const sections=[.052,eaveOffset-.02].map(d=>({center:roof(s,side*d,.031),across,vertical:up}))
      member(model,'rafter','wood',oak,sections,.096,.12,{bevel:.006,info:{station:s,side}})
    }
  }
  const ridge=(h,extra)=>stations.map(s=>({
    center:roof(s,0,h,ends(s,extra)),across:site.frame(s).across,vertical:up
  }))
  member(model,'ridge-beam','wood',darkOak,ridge(.004,.07),.122,.245,{bevel:.006})
  for(const side of signs)for(let i=0;i<bays;i++){
    const a=stations[i], b=stations[i+1]
    const info={bay:i,side,stationStart:a,stationEnd:b}
    // Panel ends and shingle courses share the same bay cuts. Only the two
    // exposed gables get an overhang. Both slopes reach the ridge axis.
    const corners=(lo,hi,low,high,extra)=>{
      const p=(s,d,h)=>roof(s,d*side,h,ends(s,extra))
      return side>0?[p(a,lo,low),p(b,lo,low),p(b,hi,high),p(a,hi,high)]
        :[p(a,hi,high),p(b,hi,high),p(b,lo,low),p(a,lo,low)]
    }
    // A projecting shelf may clear a pedestrian and still cut through a
    // sloping eave. Test both roof planes all the way to their outer edges.
    for(const mesh of site.terrain?.meshes??[]){
      if(mesh.lift(corners(0,eaveOffset,.216,.165,.157),{below:.37})>0)
        throw new RangeError('The pitched roof meets a terrain solid. Move the bridge or reduce its height.')
    }
    plate(model,'roof-panel',roofWood,corners(0,eaveOffset,.119,.119,.125),.035,info)
    const n=model.full?Math.max(3,Math.round(eaveOffset/.205)):2
    for(let j=0;j<n;j++){
      const lo=eaveOffset*j/n,hi=eaveOffset*(j+1)/n
      const top=corners(lo,hi,.144,.165,.135)
      const color=[0x675342,0x574738,0x695a47,0x584e42][(i*5+j*3)%4]
      plate(model,'roof-course',color,top,side>0?[.025,.025,.046,.046]:[.046,.046,.025,.025],{...info,course:j})
    }
  }
  member(model,'ridge-cap','wood',darkOak,ridge(.158,.157),.165,.115,{bevel:.012})
}

function addTrusses(model, site, o, deckY) {
  const bays = Math.max(2, Math.round(site.length / o.bay)), stations = stationsBetween(site,o,bays,.056)
  for (const side of signs) {
    const offset = side * (o.width / 2 - .075)
    const lowerY = s => deckY(s) + .13, upperY = s => deckY(s) + o.trussHeight
    member(model, 'truss-chord', 'wood', darkOak,
      stations.map(s => section(site, s, offset, lowerY(s), site.frame(s).across)), .11, .13,
      { bevel: .01, info: { side, chord: 'lower' } })
    member(model, 'truss-chord', 'wood', oak,
      stations.map(s => section(site, s, offset, upperY(s), site.frame(s).across)), .12, .14,
      { bevel: .01, info: { side, chord: 'upper' } })
    for (let i = 0; i <= bays; i++) {
      const s = stations[i], f = site.frame(s)
      beam(model, 'truss-post', 'wood', oak, site.at(s, offset, deckY(s) - .04),
        site.at(s, offset, upperY(s) - .055), .075, .085, { across: f.across, info: { side, station: s } })
      if (i === bays) continue
      const next = stations[i + 1]
      const layer = .07 * side
      beam(model, 'truss-diagonal', 'wood', darkOak,
        site.at(s, offset + layer, lowerY(s) + .065),
        site.at(next, offset + layer, upperY(next) - .07), .085, .095,
        { across: f.across, info: { side, bay: i, diagonal: 1 } })
      beam(model, 'truss-diagonal', 'wood', oak,
        site.at(s, offset - layer, upperY(s) - .07),
        site.at(next, offset - layer, lowerY(next) + .065), .085, .095,
        { across: f.across, info: { side, bay: i, diagonal: -1 } })
    }
  }
}

function addTrestles(model, site, o, deckY) {
  for (let i = 0; i < o.supportBents; i++) {
    const station = site.length * (i + 1) / (o.supportBents + 1)
    const f = site.frame(station), yTop = deckY(station) - o.deckThickness - .08
    const footOffset = .52, topOffset = .15
    const legs = []
    for (const side of signs) {
      const foot = site.at(station, side * footOffset)
      const groundY = site.ground(foot.x, foot.z)
      const base = site.at(station, side * footOffset, groundY - .25)
      const pad = beam(model, 'trestle-footing', 'stone', stone, base,
        site.at(station, side * footOffset, groundY + .12), .31, .34,
        { across: f.across, bevel: .012, info: { station, side, groundY } })
      model.plan.footings.push({ id: pad.id, position: { x: foot.x, y: groundY, z: foot.z }, embed: .25 })
      const crown = site.at(station, side * topOffset, yTop)
      beam(model, 'trestle-leg', 'wood', darkOak, base.clone().addScaledVector(up, .25), crown,
        .18, .19, { across: f.across, bevel: .01, info: { station, side } })
      legs.push(site.at(station, side * footOffset * .78, groundY + (yTop - groundY) * .52))
    }
    beam(model, 'trestle-tie', 'wood', oak,
      site.at(station, -topOffset, yTop), site.at(station, topOffset, yTop), .15, .17,
      { across: f.forward, info: { station } })
    beam(model, 'trestle-brace', 'wood', oak, legs[0], legs[1], .105, .12,
      { across: f.forward, info: { station } })
  }
}

function addStairs(model, site, o, landings, deckY) {
  if (!o.stairs) return []
  const stairs = [], half = o.width / 2, tread = .28, maxRiser = .19
  for (const end of [0, 1]) {
    const landing = landings[end], station = landing.station, f = site.frame(station)
    if(landing.external)continue
    const outward = landing.direction.clone()
    let count = Math.max(1, Math.ceil((landing.elevation - landing.yGround) / maxRiser))
    let groundY = landing.yGround, run = count * tread
    for (let pass = 0; pass < 3; pass++) {
      const foot = site.at(station, 0).addScaledVector(outward, run)
      groundY = Math.max(...[-1, -.5, 0, .5, 1].map(t => {
        const p = foot.clone().addScaledVector(f.across, t * half)
        return site.ground(p.x, p.z)
      }))
      const needed = Math.ceil(Math.max(0, landing.elevation - groundY - .012) / maxRiser)
      if (needed === count) break
      count = Math.max(1, needed)
      run = count * tread
    }
    const bottomY = groundY + .012, rise = (landing.elevation - bottomY) / count
    if (rise < .045 || rise > maxRiser + 1e-6) continue
    const footCenter = site.at(station, 0).addScaledVector(outward, run)
    for (const side of signs) {
      const offset = side * (half - .14)
      const soil = footCenter.clone().addScaledVector(f.across, offset)
      const baseY = site.ground(soil.x, soil.z)
      const pad = beam(model, 'stair-footing', 'stone', stone,
        soil.clone().setY(baseY - .18), soil.clone().setY(baseY + .02), .25, .26,
        { across: f.across, bevel: .01, info: { end: end ? 'end' : 'start', side, groundY: baseY } })
      model.plan.footings.push({ id: pad.id,
        position: { x: soil.x, y: baseY, z: soil.z }, embed: .18 })
      const lower = footCenter.clone().addScaledVector(f.across, offset).setY(baseY + .10)
      const upper = site.at(station, offset, landing.elevation - o.deckThickness - .15)
      beam(model, 'stair-stringer', 'wood', darkOak, lower, upper, .13, .16,
        { across: f.across, bevel: .01, info: { end: end ? 'end' : 'start', side } })
    }
    for (let i = 0; i < count; i++) {
      const distance = (i + .5) * tread, topY = landing.elevation - (i + 1) * rise
      const center = site.at(station, 0).addScaledVector(outward, distance)
      let required = -Infinity
      for (const side of signs) for (const endRun of [-tread / 2, tread / 2]) {
        const p = center.clone().addScaledVector(f.across, side * half)
          .addScaledVector(outward, endRun)
        required = Math.max(required, site.ground(p.x, p.z) + .008)
      }
      if (topY < required - 1e-5)
        throw new RangeError('The stair approach intersects the surveyed bank. Move the landing or shorten the stair run.')
      const memberCenter = center.clone().setY(topY - o.deckThickness / 2)
      const topCenter = center.clone().setY(topY)
      const left = memberCenter.clone().addScaledVector(f.across, -half)
      const right = memberCenter.clone().addScaledVector(f.across, half)
      const stair = member(model, 'stair-tread', 'wood', cedar,
        [
          { center: left, across: f.forward.clone().negate(), vertical: up },
          { center: right, across: f.forward.clone().negate(), vertical: up }
        ], tread - .012, o.deckThickness, { bevel: .004, grainAcross: true,
          info: { end: end ? 'end' : 'start', step: i, station } })
      const corners = [
        topCenter.clone().addScaledVector(f.across, -half).addScaledVector(outward, tread / 2),
        topCenter.clone().addScaledVector(f.across, -half).addScaledVector(outward, -tread / 2),
        topCenter.clone().addScaledVector(f.across, half).addScaledVector(outward, -tread / 2),
        topCenter.clone().addScaledVector(f.across, half).addScaledVector(outward, tread / 2)
      ]
      walkQuad(model, stair, corners, 'tread', o.deckThickness)
    }
    stairs.push({ end: end ? 'end' : 'start', count, run, topY: landing.elevation, groundY })
  }
  return stairs
}

export function buildTimberBridge(kind, points, options = {}, heightAt = () => 0, site) {
  const o = settings(kind, options), path = makeRoute(points, o, heightAt, site)
  const { landings, baseDeck } = surveyLandings(path, o)
  if(o.stairs && landings.every(l=>l.external))
    throw new RangeError('Stairs need at least one free bridge landing.')
  const initialBoards = deckBoards(path, o, baseDeck)
  const below = o.deckThickness + o.stringerDepth + .035
  const clearance = deckClearance(site ?? {soil:path.ground,meshes:[]}, initialBoards, o, below, true)
  const deckY = s => baseDeck(s) + clearance.lift
  for (const landing of landings) landing.elevation += clearance.lift
  const boards = deckBoards(path, o, deckY)
  const sectionCount = alongCount(path.length, .4)
  const sections = pointsAt(sectionCount, t => {
    const station = path.length * t, f = path.frame(station)
    return { station,
      center: xyz(path.at(station, 0, deckY(station))),
      left: xyz(path.at(station, -o.width / 2, deckY(station))),
      right: xyz(path.at(station, o.width / 2, deckY(station))),
      across: xyz(f.across), forward: xyz(f.forward), deckY: deckY(station) }
  })
  const plan = {
    kind, width: o.width, length: path.length, anchors: path.anchors, closed: false,
    detail: o.detail, seed: o.seed, parts: [], connectors: [], surfaces: [], footings: [],
    clearance, profile: { startY: deckY(0), endY: deckY(path.length), fitLift: clearance.lift },
    timberBridge: { style: o.style, roof: o.roof, railing: o.railing, supportBents: o.supportBents,
      stairs: o.stairs, deckThickness: o.deckThickness, plankWidth: o.plankWidth, gap: o.gap,
      sections }
  }
  const model = new Assembly(plan)
  for (const landing of landings) for (const side of signs) {
    if (!landing.external) addFooting(model, path, landing.station, side, deckY, o)
  }
  addDeck(model, path, o, deckY, boards)
  addStringers(model, path, o, deckY)
  const bayCount = Math.max(2, Math.round(path.length / o.bay))
  if (o.style !== 'truss') for (const side of signs) addGuard(model, path, o, deckY, side)
  if (o.style === 'covered' || o.roof) addCovered(model, path, o, deckY)
  if (o.style === 'truss') addTrusses(model, path, o, deckY)
  addTrestles(model, path, o, deckY)
  const stairPlan = addStairs(model, path, o, landings, deckY)
  const ends = [0, path.length]
  for (let i = 0; i < ends.length; i++) {
    const station = ends[i], landing = landings[i]
    plan.connectors.push({ id: i ? 'end' : 'start', position: xyz(path.at(station, 0, deckY(station))),
      direction: xyz(landing.direction), width: o.width,
      timberBridge: { style: o.style, width: o.width, deckThickness: o.deckThickness } })
  }
  plan.timberBridge = { ...plan.timberBridge, bayCount, stairApproaches: stairPlan,
    sections, deckLine: sections.map(s => s.center) }
  return model.compile()
}
