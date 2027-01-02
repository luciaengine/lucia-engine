import { BufferAttribute } from 'three'

// Keep positions and metric UVs in Float32. Normalized shorts need no custom
// shader and survive cloning, section extraction and standard attribute reads.
// Check the complete channel before replacing it. Some leaves and host
// pigments deliberately use values outside the unit interval.
function pack(geometry, name, Type, min, scale) {
  const attr = geometry.attributes[name]
  if (!attr || attr.normalized || !(attr.array instanceof Float32Array)) return
  const src = attr.array, dst = new Type(src.length)
  for (let i = 0; i < src.length; i++) {
    const value = src[i]
    if (!(value >= min && value <= 1)) return
    dst[i] = Math.round(value * scale)
  }
  geometry.setAttribute(name, new BufferAttribute(dst, attr.itemSize, true))
}

export function compactAttributes(geometry, keepNormals) {
  if (geometry.attributes.position.count < 2048) return
  if (!keepNormals) pack(geometry, 'normal', Int16Array, -1, 32767)
  pack(geometry, 'color', Uint16Array, 0, 65535)
}

// Several stone writers emit triangles directly. When a batch needs an
// index, retain a small window of identical corners on each cut. Reset at
// every part boundary so lifting one member can never warp its neighbour.
export function indexMembers(g, parts) {
  const attributes = Object.values(g.attributes)
  const { position } = g.attributes
  const order = new Uint32Array(position.count)
  let count = 0, cursor = 0
  function same(a, b) {
    if (position.getX(a) !== position.getX(b)) return false
    for (const { array, itemSize } of attributes)
      for (let k = 0; k < itemSize; k++)
        if (array[a * itemSize + k] !== array[b * itemSize + k]) return false
    return true
  }
  for (const { triangleStart, triangleCount } of parts) {
    const start = 3 * triangleStart, end = start + 3 * triangleCount
    if (start !== cursor || end > position.count) throw new RangeError('Invalid member corner range.')
    cursor = end
    for (let i = start; i < end; i++) {
      let j = i - 1
      const lo = Math.max(start, i - 12)
      while (j >= lo && !same(i, j)) j--
      order[i] = j < lo ? count++ : order[j]
    }
  }
  if (cursor !== position.count) throw new RangeError('Incomplete member corner ranges.')
  if (count < position.count) for (const [key, attr] of Object.entries(g.attributes)) {
    const array = new attr.array.constructor(count * attr.itemSize)
    const out = new BufferAttribute(array, attr.itemSize, attr.normalized)
    for (let i = 0, j = 0; i < order.length; i++)
      if (order[i] === j) out.copyAt(j++, attr, i)
    g.setAttribute(key, out)
  }
  g.setIndex(new BufferAttribute(count > 65535 ? order : new Uint16Array(order), 1))
}
