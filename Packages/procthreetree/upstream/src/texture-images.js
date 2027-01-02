// Images travel with the recipe. Keeping decoded RGBA in base64 makes the
// same recipe usable synchronously in Node, Studio workers and the browser.
export const channels = {
  albedo: 'Albedo',
  normal: 'Normal',
  orm: 'ORM',
  ao: 'Occlusion',
  roughness: 'Roughness',
  metalness: 'Metalness',
  height: 'Height',
  opacity: 'Opacity',
}

// A tree can hold three pictures of a branch. The first one fills in for the others.
export const cardTargets = ['card', 'card2', 'card3']

export function textureSettings(images) {
  const result = {}
  let bytes = 0
  for (const target of ['bark', 'leaf', ...cardTargets, 'cut']) {
    if (!images[target]) continue
    const maps = {}
    for (const key of Object.keys(channels)) {
      const image = images[target][key]
      if (!image) continue
      const { size, data } = image
      if (typeof data === 'string') bytes += data.length
      if (
        !Number.isInteger(size) ||
        size < 1 ||
        size > 2048 ||
        typeof data !== 'string' ||
        data.length !== Math.ceil((size * size * 4) / 3) * 4 ||
        bytes > 28 * 1024 * 1024 ||
        !/^[a-zA-Z0-9+/]+={0,2}$/.test(data) ||
        (data.length * 3) / 4 - (data.endsWith('==') ? 2 : data.endsWith('=') ? 1 : 0) !==
          size * size * 4
      )
        throw Error('Invalid texture or texture set over 28 MiB')
      maps[key] = { size, data }
    }
    if (Object.keys(maps).length) result[target] = maps
  }
  return result
}

const components = { ao: 0, roughness: 1, metalness: 2, height: 3 }
export function applyImages(p, target, { n, albedo, normal, orm, height }, tiles, stamping = false) {
  const maps = p.images[target]
  if (!maps) return
  const span = tiles ? n / 2 : n
  for (const key of Object.keys(channels)) {
    if (!maps[key] || (stamping && key === 'normal')) continue
    const { size, data } = maps[key]
    const src = atob(data)
    const out = key === 'opacity' || key === 'albedo' ? albedo : key === 'normal' ? normal : orm
    for (const tile of tiles ?? [0]) {
      const start = ((tile >> 1) * n + (tile % 2)) * span
      for (let y = 0; y < span; y++) {
        const row = (size - 1 - Math.floor(((y + 0.5) * size) / span)) * size
        for (let x = 0; x < span; x++) {
          const i = (start + y * n + x) * 4
          const j = (row + Math.floor(((x + 0.5) * size) / span)) * 4
          if (key === 'opacity') out[i + 3] = src.charCodeAt(j)
          else if (Object.hasOwn(components, key)) {
            out[i + components[key]] = src.charCodeAt(j)
            if (key === 'height') height[i / 4] = src.charCodeAt(j) / 255
          } else {
            out[i] = src.charCodeAt(j)
            out[i + 1] = src.charCodeAt(j + 1)
            out[i + 2] = src.charCodeAt(j + 2)
            if (key === 'albedo') out[i + 3] = src.charCodeAt(j + 3)
          }
        }
      }
    }
  }
}
