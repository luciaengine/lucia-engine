const limestone = 0xcbb89a, sandstone = 0xb69c79, brick = 0xb25c3d, mortar = 0x817566
const castIron = 0x333632

// A lathed or square section. Widths are half-extents for the square profiles.
// Adjacent mouldings live in a single mesh part with a hard crease at each step.
export function profile(f, role, pos, levels, color, material, sides = 4) {
  const section = sides === 4 ? [[-1,-1],[1,-1],[1,1],[-1,1]] :
    Array.from({length: sides}, (_, i) => [Math.cos(i * 2 * Math.PI / sides), Math.sin(i * 2 * Math.PI / sides)])
  const ring = ([y, radius]) => section.map(([x, z]) => pos(x * radius, y, z * radius))
  let bottom = ring(levels[0])
  const faces = [bottom]
  for (const step of levels.slice(1)) {
    const top = ring(step)
    for (let i = 0; i < sides; i++) {
      const j = (i + 1) % sides
      faces.push([bottom[i], top[i], top[j], bottom[j]])
    }
    bottom = top
  }
  faces.push(bottom.slice().reverse())
  return f.sheet(role, faces, color, material, false)
}

// The support must enclose the complete end face, including the corner of
// the coping on the inside of a turn. Inset the end into the pier's core.
export function seat(frame, pier, halfDepth) {
  const c = Math.abs(frame.tx * pier.frame.tx + frame.tz * pier.frame.tz)
  const s = Math.sqrt(Math.max(0, 1 - c * c))
  return (pier.size * .5 - .018 - Math.min(c, s) * halfDepth) / Math.max(c, s)
}

// The mortar bed is continuous. The exposed units overlap the bed and break
// bond at alternate courses. Keep the end units at least half a block long.
export function plinth(f, o, bay, low, high) {
  const {id, frame, a, b, span} = bay
  const stone = o.masonry === 'stone', h = f.plan.courseHeight
  const origin = f.plan.anchors[0]
  const datum = f.ground(origin.x, origin.z) + o.plinth
  const top = datum + h * Math.round((high + o.plinth - datum) / h)
  const cap = .071, courses = Math.ceil((top - cap - low + .11) / h)
  if (courses > 40) throw new RangeError('The ground changes too quickly across a masonry bay.')
  const base = top - cap - courses * h
  const depth = Math.min(.215, Math.min(a.size, b.size) * .54)
  const start = seat(frame, a, depth * .5 + .017)
  const end = span - seat(frame, b, depth * .5 + .017)
  const color = stone ? limestone : brick
  function block(role, x0, x1, y, height, thickness, tone) {
    const member = f.beam(role, frame.pos(x0, y), frame.pos(x1, y), height, thickness, tone, 'stone')
    member.parent = id
    return member
  }
  const core = block('plinth-core', start, end, (base + top - cap) * .5,
    courses * h + .006, f.low ? depth : depth - .014, f.low ? color : mortar)
  core.supports = [a.id, b.id]
  if (!f.low) {
    const units = Math.max(1, Math.round((end - start) / (stone ? .42 : .255)))
    const width = (end - start) / units
    for (let k = 0; k < courses; k++) {
      const stagger = k % 2 && units > 1 ? .5 : 0
      for (let i = 0; i < units + stagger; i++) {
        const x0 = Math.max(start, start + (i - stagger) * width)
        const x1 = Math.min(end, start + (i + 1 - stagger) * width)
        const unit = block(stone ? 'ashlar' : 'brick', x0 + .004, x1 - .004,
          base + (k + .5) * h, h - .008, depth, color)
        unit.course = k
      }
    }
  }
  const coping = block('coping', start + .005, end - .005, top - cap * .5, cap, depth + .034, sandstone)
  coping.supports = [a.id, b.id]
  return {courses, plinthTop: top}
}

function crown(f, p, o, masonry) {
  const r = p.size / 2, y = p.topY, P = p.frame.pos
  const mat = masonry ? 'stone' : 'metal', color = masonry ? limestone : castIron
  const scale = masonry ? 1 : .45
  const cap = f.low
    ? [[y - .02, r], [y + .052 * scale, r + .042 * scale]]
    : [[y - .068 * scale, r], [y - .04 * scale, r + .021 * scale],
       [y - .02 * scale, r + .021 * scale], [y - .013 * scale, r + .05 * scale],
       [y + .028 * scale, r + .05 * scale], [y + .052 * scale, r + .026 * scale]]
  profile(f, 'pier-cap', P, cap, color, mat).parent = p.id
  if (o.finial === 'flat') return
  const base = y + .05 * scale
  if (o.finial === 'pyramid') {
    profile(f, 'pyramid', P, [[base, r + .022 * scale], [base + .65 * r, .009]], color, mat).parent = p.id
    return
  }
  const radius = r * (masonry ? .49 : .84)
  const turns = f.low
    ? [[0,.70],[.46,.63],[1.25,1],[1.96,.79],[2.28,.26]]
    : [[0,.84],[.23,.84],[.34,.53],[.58,.5],[.86,.82],[1.22,.99],[1.61,.96],[1.94,.79],[2.2,.46],[2.29,.17]]
  profile(f, 'ball', P, turns.map(([level, size]) => [base + level * radius, size * radius]),
    color, mat, f.low ? 6 : 12).parent = p.id
}

export function pier(f, p, o) {
  const masonry = o.masonry !== 'none', clay = o.masonry === 'brick'
  const {pos, tangent} = p.frame
  const w = p.size, r = w / 2
  let low = p.groundY
  for (const x of [-r, r]) for (const z of [-r, r]) {
    const foot = pos(x, 0, z)
    low = Math.min(low, f.ground(foot[0], foot[2]))
  }
  const footY = low - (p.jamb ? .55 : .36)
  const shade = clay ? brick : limestone
  const dressed = masonry && !f.low
  const size = dressed ? w - .014 : w
  const shaft = f.beam(masonry ? 'pier' : 'post', pos(0, footY), pos(0, p.topY),
    size, size, masonry ? (dressed ? mortar : shade) : castIron, masonry ? 'stone' : 'metal', tangent)
  shaft.id = p.id
  shaft.groundY = p.groundY
  f.plan.footings.push({id: p.id, position: {x: p.x, y: p.groundY, z: p.z}, embed: p.groundY - footY})
  if (dressed) {
    const bottom = p.groundY + .15, height = p.topY - .045 - bottom
    const rows = Math.max(1, Math.round(height / (clay ? .078 : .222)))
    if (rows > 65) throw new RangeError('The terrain rises above the pilaster.')
    const h = height / rows
    const baseWidth = w + (p.jamb ? 0 : .041)
    f.beam('pier-base', pos(0, low - .08), pos(0, bottom), baseWidth, baseWidth, sandstone, 'stone', tangent).parent = p.id
    for (let i = 0; i < rows; i++) {
      const y = bottom + i * h
      if (clay) {
        const along = i % 2 === 0
        for (const direction of [-1, 1]) {
          const d = direction * (w + .008) / 4
          const P = level => pos(along ? d : 0, level, along ? 0 : d)
          f.beam('pier-brick', P(y + .004), P(y + h - .004), along ? r - .004 : w, along ? w : r - .004,
            shade, 'stone', tangent).parent = p.id
        }
      } else {
        f.beam('pier-block', pos(0, y + .004), pos(0, y + h - .004), w, w, shade, 'stone', tangent).parent = p.id
      }
    }
  }
  crown(f, p, o, masonry)
  return {id: p.id, x: p.x, z: p.z, groundY: p.groundY, station: p.station, topY: p.topY, footY, size: w, jamb: p.jamb}
}
