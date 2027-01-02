import { Assembly, beam, strand, tau, up, vec, xyz } from '../crossings/geometry.js'
import { ashlar, planView, slab } from '../river/ashlar.js'
import { axes, bar, collar, finish, heart, iron, oak, plank, timber, wear } from '../river/parts.js'
import { frame, rotor } from '../workshop/mill-parts.js'

export const rad = Math.PI / 180
export const sides = [-1,1]
export const samples = (n, fn) => Array.from({length:n}, (_, i) => fn(i))
export const idsFrom = (m, start) => m.plan.parts.slice(start).map(p=>p.id)
export const vector = p => vec(p.x,p.y,p.z)
export const shift = (p, axis, d) => vector(p).addScaledVector(axis,d)

// Rubbed working faces and the stain on the feet stay on the timber when
// the drive turns. Each part owns a disjoint range of the colour buffer.
export function finishMachine(f) {
  const machine = f.m.plan[f.m.plan.kind]
  const built = finish(f.m, machine.waterY ?? -Infinity)
  const meshes = new Map(built.group.children.map(o => [o.name,o]))
  const p = vec(), n = vec()
  for (const part of built.plan.parts) {
    const tread = part.role === 'tread', polished = /-lining$|^drive-cog$|^hammer-face$|^anvil-table$|^trip-dog$/.test(part.role)
    if (!tread && !polished) continue
    const { geometry:g, position } = meshes.get(part.material)
    const { position:vertices, normal, color } = g.attributes
    const seen = new Set(), end = (part.triangleStart + part.triangleCount)*3
    for (let j=part.triangleStart*3;j<end;j++) {
      const i = g.index.array[j]
      if (seen.has(i)) continue
      seen.add(i)
      p.fromBufferAttribute(vertices,i).add(position)
      n.fromBufferAttribute(normal,i)
      const buff = tread ? (p.sub(machine.wheel.pivot).dot(n) < -1 ? .215 : -.077) : .137
      const k = 1+buff
      color.setXYZ(i,color.getX(i)*k+buff*.087,color.getY(i)*k+buff*.079,color.getZ(i)*k+buff*.067)
    }
  }
  return built
}

export function survey(kind, points, o, heightAt, limits, seed) {
  const site = axes(points, limits), detail = o.detail ?? 'full'
  if (o.brake !== undefined && typeof o.brake !== 'boolean') throw new TypeError('Expected brake to be a boolean.')
  const m = new Assembly({ kind, anchors:points, closed:false, detail, seed:o.seed ?? seed,
    axisLength:site.length, parts:[], connectors:[], footings:[], surfaces:[] })
  return { ...site, m, seed:m.plan.seed, ground:heightAt ?? (()=>0),
    density:(full, medium, low) => detail === 'full' ? full : detail === 'medium' ? medium : low }
}

export function level(f, centres, gap, fixedY) {
  const bed = (x,z) => {
    const p = f.at(x,z)
    return f.ground(p.x,p.z)
  }
  const base = fixedY ?? Math.max(...centres.map(p=>bed(...p))) + gap
  const p = (x,y,z) => f.at(x,z,base+y)
  const plane = z => frame(p(0,0,z), f.u, up, f.v)
  const board = (role, x, y, X, Y, z, width, height, color = oak) =>
    timber(f.m,role,p(x,y,z),p(X,Y,z),width,height,f.v,color)
  const tie = (role, x, y, z, Z, width, height, color = heart) =>
    timber(f.m,role,p(x,y,z),p(x,y,Z),width,height,f.u,color)
  function foot(x,z,w,d,y=0) {
    const surface = bed(x,z)
    if (surface > base + y - .018) throw new RangeError('The ground rises above a machine sill.')
    const block = ashlar(f.m,'foundation',planView(f),slab(x-w/2,x+w/2,z-d/2,z+d/2),surface-.36,base+y)
    f.m.plan.footings.push({id:block.id,position:xyz(f.at(x,z,surface)),embed:.36})
    return block
  }
  return {...f,base,bed,p,board,tie,foot,plane}
}

// The same swept section carries the mill wheel, gears and windlasses.
// Supply circumradii for round journals and across-flat radii for hubs.
export function spindle(f, shaft, station=0) {
  const {m,u,v} = f, turn = shaft.angle * rad
  const {part,disc} = rotor(m,frame(shift(shaft.pivot,v,-station),u,up,v),turn,shaft.partIds=[])
  function drum(role, radius, from, to, color=oak, material='wood', n=f.density(32,20,12), flat=false) {
    part(role,material,color,disc(flat ? radius : radius*Math.cos(Math.PI/n),n),0,from,to,{grain:'n'})
    return m.plan.parts.at(-1)
  }
  return {part,disc,drum,turn}
}

export function journal(f, shaft, x, y, z, radius, cap, half=.18, depth=.226) {
  const {m,p,u,v,density} = f, n = density(32,16,8), center = p(x,y,z), bore = radius/Math.cos(Math.PI/n)
  const square = [], ring = []
  for (let i=0; i<n; i++) {
    const a = i*tau/n, c = Math.cos(a), s = Math.sin(a), r = half/Math.max(Math.abs(c),Math.abs(s))
    square.push([r*c,r*s])
    ring.push([bore*c,bore*s])
  }
  const block = collar(m,'journal-box','wood',wear,frame(center,u,up,v),square,ring,-depth/2,depth/2)
  if (m.full) for (const sign of sides) {
    const x0 = x + sign * half * .807, h = y + half
    beam(m,'box-strap','metal',iron,p(x0,h+.006,z-depth/2),p(x0,h+.006,z+depth/2),.041,.012,{across:u})
    for(const side of sides) {
      const a = z + side * (depth/2+.006)
      beam(m,'box-strap','metal',iron,p(x0,y-half,a),p(x0,h+.012,a),.041,.012,{across:u})
      bar(m,'strap-nail',p(x0,y+.61*half,a),p(x0,y+.61*half,a+.017*side),.023)
    }
  }
  const bearing = {id:block.id, supportId:cap.id, center:xyz(center), position:xyz(p(x,y-half,z)),radius}
  shaft.bearings.push(bearing)
  return bearing
}

export const stop = .052, thread = .026
// A travelling screw pushes a separate shoe against the plane of the
// brake disc. Even on a polygonal disc the stop is independent of phase.
export function brake(f, rotor, x, y, edge, closed) {
  const {m,p,board,tie,u,v} = f, travel = closed ? stop : 0
  rotor.drum('brake-disc',.424,edge,edge+.119,heart)
  rotor.drum('brake-flange',.418,edge-.022,edge,iron,'metal')
  const h = x - .284, z = edge-.022
  tie('brake-bracket',x-.534,y-.26,z-.464,edge+.231,.146,.16)
  board('screw-bed',x-.607,y-.159,x-.137,y-.159,z-.314,.209,.042,plank)
  // Tie the overhanging bracket back across the end grain into the
  // bearing cap. The two bolts straddle the shoulder of that joint.
  beam(m,'brake-strap','metal',iron,p(x-.534,y-.173,z-.16),p(x-.534,y-.173,edge+.49),
    .092,.014,{across:u})
  for (const d of [z-.092,edge+.412])
    bar(m,'strap-bolt',p(x-.534,y-.166,d),p(x-.534,y-.144,d),.048)
  beam(m,'nut-strap','metal',iron,p(h-.135,y+.145,z-.314),p(h+.135,y+.145,z-.314),
    .069,.014,{across:v})
  if (m.plan.detail !== 'low') for (const s of sides) {
    const a = h + .102*s
    bar(m,'nut-bolt',p(a,y-.203,z-.314),p(a,y+.169,z-.314),.032)
  }
  const n = f.density(24,16,8)
  const contour = r => samples(n,i=>{
    const a=i*tau/n, c=Math.cos(a), s=Math.sin(a)
    const w=r || .138/Math.max(Math.abs(c),Math.abs(s))
    return [w*c,w*s]
  })
  const bore = (m.full ? .048 : .0395)/Math.cos(Math.PI/n)
  collar(m,'brake-nut','wood',oak,frame(p(h,y,z-.314),u,up,v),contour(),contour(bore),-.102,.102)
  const start = m.plan.parts.length, face = z-stop+travel
  board('brake-lining',h-.088,y,h+.088,y,face-.023,.046,.202,wear)
  board('brake-shoe',h-.098,y,h+.098,y,face-.079,.066,.215,oak)
  // A bored thrust cup travels with the shoe while the screw turns
  // inside it. The rear lip clears the nut even at the open stop.
  collar(m,'thrust-cup','metal',iron,frame(p(h,y,face),u,up,v),
    contour(.075),contour(.044),-.148,-.112)
  const partIds = idsFrom(m,start), screw = m.plan.parts.length
  const hub = p(h,y,face-.672), a = travel*tau/thread
  bar(m,'brake-screw',p(h,y,face-.649),p(h,y,face-.112),.079,'metal',iron,{},16)
  if (m.full) {
    const perTurn = 14
    const path = samples(15*perTurn+1,i => {
      const t = i/perTurn, q = t*tau+a
      return p(h+.043*Math.cos(q),y+.043*Math.sin(q),face-.592+thread*t)
    })
    strand(m,'screw-thread',iron,path,.01,{material:'metal',sides:5,stripe:false})
  }
  const grip = d => hub.clone().addScaledVector(u,d*Math.cos(a)).addScaledVector(up,d*Math.sin(a))
  timber(m,'brake-grip',grip(-.182),grip(.182),.046,.048,v,wear)
  return { pivot:xyz(hub), axis:xyz(v), travel, stop, pitch:thread, face:xyz(p(h,y,z)), partIds,
    screwIds:idsFrom(m,screw) }
}
