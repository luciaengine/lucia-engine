// An impostor is mostly empty: a crown and a thin trunk inside a square. The card
// writes depth in the fragment shader, so the GPU cannot reject those pixels early.
// Fitting the card to the silhouette skips them before they are shaded. A single
// tree uses stacked strips. A forest uses one fitted box, which adds no vertices.
//
// The outline comes from the captured pixels, so it also fits atlases saved earlier.
export const outlineStrips = 8
// Table cells of the camera direction, and the largest radius / distance that they cover.
export const outlineTurns = 16
export const outlineRows = 18
export const outlineNear = 0.2
// A fitted card reaches this far, in units of the capture radius. Perspective enlarges
// a sphere by 2% at five radii. The card stays square nearer than that.
const reach = 1.021
const { abs, atan2, ceil, cos, floor, max, min, sin, sqrt, PI } = Math

// Occupied blocks of every capture as [x, y, near depth, far depth], and the left and
// right end of each row of blocks. Both use units of the capture radius.
export function measureOutline(colour, surface, { grid, tile }) {
  const step = ceil(tile / 32),
    across = ceil(tile / step),
    size = grid * tile
  const low = new Float32Array(across * across),
    high = new Float32Array(across * across)
  const views = []
  for (let id = 0; id < grid * grid; id++) {
    low.fill(2)
    high.fill(-2)
    const left = (id % grid) * tile,
      bottom = floor(id / grid) * tile
    for (let y = 0; y < tile; y++) {
      const row = floor(y / step) * across
      let at = 4 * ((bottom + y) * size + left)
      for (let x = 0; x < tile; x++, at += 4) {
        const a = colour[at + 3]
        if (a < 6) continue
        const z = max(-1, min(1, 1 - (2 * surface[at + 2]) / a)),
          cell = row + floor(x / step)
        if (z < low[cell]) low[cell] = z
        if (z > high[cell]) high[cell] = z
      }
    }
    const blocks = [],
      rows = []
    const place = (v) => ((v + 0.5) * step * 2) / tile - 1
    for (let j = 0; j < across; j++) {
      let first = -1,
        last = -1
      for (let i = 0; i < across; i++) {
        const cell = j * across + i
        if (high[cell] < low[cell]) continue
        if (first < 0) first = i
        last = i
      }
      if (first >= 0) rows.push(place(first), place(last), place(j))
    }
    // Depth varies slowly, so four blocks share one range of it.
    for (let j = 0; j < across; j += 2)
      for (let i = 0; i < across; i += 2) {
        let near = 2,
          far = -2
        for (let k = 0; k < 4; k++) {
          if (i + (k & 1) >= across || j + (k >> 1) >= across) continue
          const cell = (j + (k >> 1)) * across + i + (k & 1)
          near = min(near, low[cell])
          far = max(far, high[cell])
        }
        if (far >= near) blocks.push(place(i + 0.5), place(j + 0.5), near, far)
      }
    views.push({ blocks: Float32Array.from(blocks), rows: Float32Array.from(rows) })
  }
  return { views, half: step / tile }
}

const frame = ([x, y, z]) => {
  const l = sqrt(x * x + z * z)
  const right = l > 1e-5 ? [z / l, 0, -x / l] : [1, 0, 0]
  return [right, [y * right[2] - z * right[1], z * right[0] - x * right[2], x * right[1] - y * right[0]]]
}
const dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2]

// The captures the shader blends for one camera direction, with their weights. A single
// view must carry at least this much weight to pass the coverage cutoff by itself.
const visible = 0.33
function shown([x, y, z], { system, grid, yaw = 0 }) {
  const turn = (yaw * PI) / 180,
    last = grid - 1
  const c = cos(turn), s = sin(turn)
  ;[x, z] = [x * c - z * s, z * c + x * s]
  const around = atan2(x, z) / (2 * PI)
  if (system === 'ring' || system === 'ringBlend') {
    const count = grid * grid,
      at = floor(around * count)
    return [at, at + 1].map((v) => (v + count) % count)
  }
  let u, v
  if (system === 'latitude') {
    u = ((around + 1) % 1) * grid
    v = (Math.asin(y) / PI + 0.5) * last
  } else {
    if (system !== 'sphere') y = max(0, y)
    const l = abs(x) + abs(y) + abs(z)
    x /= l
    z /= l
    if (system === 'sphere') {
      if (y < 0) [x, z] = [(1 - abs(z)) * (x < 0 ? -1 : 1), (1 - abs(x)) * (z < 0 ? -1 : 1)]
      u = (0.5 + 0.5 * x) * last
      v = (0.5 + 0.5 * z) * last
    } else {
      u = (0.5 + 0.5 * (x + z)) * last
      v = (0.5 + 0.5 * (x - z)) * last
    }
  }
  const a = system === 'latitude' ? floor(u) : min(floor(u), grid - 2),
    b = min(floor(v), grid - 2)
  const f = min(1, u - a),
    g = min(1, v - b),
    out = []
  for (let k = 0; k < 4; k++) {
    const i = k & 1, j = k >> 1
    const bilinear = (i ? f : 1 - f) * (j ? g : 1 - g)
    const triangle = i !== j ? (i ? f > g : g >= f) && abs(f - g) : i ? min(f, g) : 1 - max(f, g)
    if (max(bilinear, triangle) >= visible || (i === (f > 0.5 ? 1 : 0) && j === (g > 0.5 ? 1 : 0)))
      out.push(((a + i) % grid) + grid * (b + j))
  }
  return out
}

// Left, right, low and high edges of every strip for each camera direction.
export function outlineTable(outline, captures, options) {
  const { system, tile } = options
  const strips = outlineStrips,
    { views, half } = outline,
    width = outlineTurns * strips,
    table = new Float32Array(4 * width * outlineRows)
  const flat = system === 'billboard'
  const axes = captures.map((d) => [...frame(d.toArray()), d.toArray()])
  const direction = (turn, row) => {
    const a = (2 * PI * turn) / outlineTurns,
      e = (PI * row) / outlineRows - PI / 2
    return [sin(a) * cos(e), sin(e), cos(a) * cos(e)]
  }
  // Half a block, a filtered texel, and what the edge moves inside a cell of directions.
  const pad = half + 1.5 / tile + 0.012,
    step = (2 * reach) / strips
  function put(at, left, right, low, high) {
    low = max(-reach, low - pad)
    high = min(reach, high + pad)
    left = max(-reach, left - pad)
    right = min(reach, right + pad)
    const to = min(strips - 1, floor((high + reach) / step))
    for (let i = floor((low + reach) / step); i <= to; i++) {
      const c = at + 4 * i,
        bottom = i * step - reach
      if (left < table[c]) table[c] = left
      if (right > table[c + 1]) table[c + 1] = right
      if (low < table[c + 2]) table[c + 2] = max(bottom, low)
      if (high > table[c + 3]) table[c + 3] = min(bottom + step, high)
    }
  }
  const m = new Float64Array(36),
    lay = new Float64Array(16),
    corners = flat ? 1 : 4
  for (let row = 0; row < outlineRows; row++)
    for (let turn = 0; turn < outlineTurns; turn++) {
      // The card never sees a pole exactly, where its frame would flip.
      const eyes = [0, 1, 2, 3].map((k) =>
        direction(turn + (k & 1), min(outlineRows - 0.01, max(0.01, row + (k >> 1)))),
      )
      for (const eye of eyes) eye.axes = frame(eye)
      const taps = new Set(flat ? [0] : [])
      let far = false
      for (const eye of flat ? [] : [...eyes, direction(turn + 0.5, row + 0.5)])
        for (const id of shown(eye, options)) {
          taps.add(id)
          if (dot(axes[id][2], eye) < 0.72) far = true
        }
      const at = 4 * (row * width + turn * strips)
      for (let i = 0; i < strips; i++)
        table.set(far ? [-reach, reach, i * step - reach, (i + 1) * step - reach] : [9, -9, 9, -9], at + 4 * i)
      if (far) continue
      for (const id of taps) {
        const [r, up, d] = axes[id],
          { blocks, rows } = views[id]
        // The captured picture as it lies on the card, sheared by the change of direction.
        for (let c = 0; c < corners; c++) {
          if (flat) lay.set([1, 0, 0, 1])
          else {
            const [u, v] = eyes[c].axes
            const a = dot(r, u), b = dot(r, v), e = dot(up, u), f = dot(up, v)
            const det = max(0.5, a * f - b * e)
            lay.set([f / det, -b / det, -e / det, a / det], 4 * c)
          }
        }
        for (let k = 0; k < rows.length; k += 3) {
          let left = 9, right = -9, low = 9, high = -9
          for (let c = 0; c < 4 * corners; c += 4)
            for (let e = 0; e < 2; e++) {
              const x = rows[k + e] * lay[c] + rows[k + 2] * lay[c + 1],
                y = rows[k + e] * lay[c + 2] + rows[k + 2] * lay[c + 3]
              if (x < left) left = x
              if (x > right) right = x
              if (y < low) low = y
              if (y > high) high = y
            }
          put(at, left, right, low, high)
        }
        if (flat) continue
        // Parallax correction moves each block to where the model really is. What is
        // near the camera looks larger, so cover the near and the far end.
        eyes.forEach((eye, c) => {
          const [u, v] = eye.axes
          m.set([dot(r, u), dot(up, u), dot(d, u), dot(r, v), dot(up, v), dot(d, v), dot(r, eye), dot(up, eye), dot(d, eye)], 9 * c)
        })
        for (let k = 0; k < blocks.length; k += 4) {
          let left = 9, right = -9, low = 9, high = -9
          const px = blocks[k], py = blocks[k + 1]
          for (let c = 0; c < 36; c += 9)
            for (let e = 2; e < 4; e++) {
              const z = blocks[k + e]
              let x = px * m[c] + py * m[c + 1] + z * m[c + 2],
                y = px * m[c + 3] + py * m[c + 4] + z * m[c + 5]
              const zoom = 1 / (1 - outlineNear * (px * m[c + 6] + py * m[c + 7] + z * m[c + 8]))
              for (let n = 0; n < 2; n++, x *= zoom, y *= zoom) {
                if (x < left) left = x
                if (x > right) right = x
                if (y < low) low = y
                if (y > high) high = y
              }
            }
          put(at, left - half, right + half, low - half, high + half)
        }
      }
    }
  return { data: table, width, height: outlineRows, strips }
}

// One box around all strips, for crowds of small cards.
export function outlineBox({ data, height, strips }) {
  const out = new Float32Array(4 * outlineTurns * height)
  for (let i = 0; i < out.length; i += 4) {
    out.set([9, -9, 9, -9], i)
    for (let k = i * strips; k < (i + 4) * strips; k += 4) {
      if (data[k + 1] < data[k]) continue
      out[i] = min(out[i], data[k])
      out[i + 1] = max(out[i + 1], data[k + 1])
      out[i + 2] = min(out[i + 2], data[k + 2])
      out[i + 3] = max(out[i + 3], data[k + 3])
    }
  }
  return { data: out, width: outlineTurns, height, strips: 1 }
}

// Share of the square card that the fitted card still covers, averaged over all turns.
export function outlineCover({ data, width }, elevation = 0) {
  const row = min(outlineRows - 1, floor(((elevation + PI / 2) / PI) * outlineRows))
  let sum = 0
  for (let i = 0; i < width; i++) {
    const [left, right, low, high] = data.subarray(4 * (row * width + i))
    if (right > left) sum += (right - left) * (high - low)
  }
  return min(1, sum / outlineTurns / 4)
}
