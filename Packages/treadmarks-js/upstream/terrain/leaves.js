import {
  BufferGeometry, DataTexture, DoubleSide, Float32BufferAttribute, LinearFilter,
  LinearMipmapLinearFilter,
} from 'three'
import { clamp, grain, hash, smooth } from './profiles.js'
import { complete } from './stages.js'

export const autumn = [0xdba043, 0xc07b36, 0x93492b, 0xb54d1e, 0xc49432, 0x754028, 0x86653a, 0xf0b451]

export const species = ['Beech', 'Oak', 'Maple', 'Willow']
export const leafColours = [
  [0xc98d36, 0xb77a21, 0x9b622f, 0xd8a547, 0x8e5732, 0xc4812f],
  [0x94613c, 0x76513a, 0x6a4830, 0x834326, 0x613f2a, 0xa26231],
  [0xa0441e, 0xcd6026, 0xcf8822, 0xad3815, 0x84381e, 0xdd8831],
  [0xb0993f, 0xb88729, 0xdcc168, 0xb08541, 0x8d7723, 0x93724d],
]

// Four charts, each with a different vein network, torn edges and decay.
// The blade outline and raised margins are geometry, not alpha cutouts.
export const leafSurface = seed => complete(leafStages(seed))

export function * leafStages(seed) {
  const size = 192, rows = 256, data = new Uint8Array(4 * size * rows * 4)
  function chart(kind) {
    const salt = seed + kind * 127
    const age = [.43, .83, .31, .55][kind], pairs = [9, 6, 5, 17][kind]
    for (let j = 0; j < rows; j++) for (let i = 0; i < size; i++) {
      const k = ((j + (kind >> 1) * rows) * size * 2 + i + (kind % 2) * size) * 4
      const t = j / rows, x = i / size - .5, u = Math.abs(x * 2)
      const pores = grain(u * 35, t * 57, salt + 2)
      const mottle = grain(x * 7, t * 11, salt)
      const branch = t * pairs - u * (1.55 - .47 * t) + .29 * u * u + .19 * mottle + (x > 0 ? .43 : 0)
      const network = Math.abs(branch - Math.round(branch))
      const vein = smooth(.131, .011, network) * (1 - .63 * u)
      const capillary = smooth(.12, 0, Math.abs(7 * network - Math.round(7 * network))) * .069
      const rib = smooth(.047 - .024 * t, .005, u + .006 * pores)
      const damage = .66 * mottle + .52 * pores + .193 * u * u
      const spot = smooth(.209, .48, damage) * age
      const border = smooth(.72, 1, u + pores * .26)
      const tone = .706 + mottle * .44 + pores * .18 + .18 * vein + .285 * rib + capillary -
        .72 * spot - .217 * border + .089 * (hash(i, j, salt) - .5)
      data[k] = 255 * clamp(tone)
      data[k + 1] = 255 * clamp(tone + .16 * rib - .2 * border - .11 * spot)
      data[k + 2] = 255 * clamp(tone + .32 * vein + .24 * rib)
      data[k + 3] = 255 * (1 - smooth(.62, .68, damage + .196 * age) * smooth(.08, .27, u))
    }
  }
  for (let kind = 0; kind < 4; kind++) { chart(kind); yield }
  const map = new DataTexture(data, size * 2, rows * 2)
  map.name = 'Leaf veins and decay'
  map.generateMipmaps = true
  map.magFilter = LinearFilter
  map.minFilter = LinearMipmapLinearFilter
  map.needsUpdate = true
  return { map, bumpMap: map, bumpScale: .00014, alphaTest: .39, side: DoubleSide, roughness: .78 }
}

// Relative widths and longitudinal pull of the palmate lobes.
const mapleX = [0,.10,.23,.31,.29,.43,.28,.22,.35,.365,.466,.349,.27,.25,.139,.149,.196,.137,.15,.079,.062,.047,.004]
const mapleZ = [0,.013,.028,.005,.033,.011,.106,.139,.147,.179,.251,.259,.313,.387,.346,.488,.561,.571,.678,.683,.809,.86,1]

export function leafGeometry(kind = 0, wing = 0) {
  const positions = [], uv = [], indices = []
  const rows = 22, cols = wing ? 4 : 7
  const curl = [.032, .086, .052, .121][kind]
  for (let i = -1; i <= rows; i++) {
    const t = Math.max(0, i / rows)
    const blade = Math.sin(Math.PI * (.986 * t + .007))
    for (let j = 0; j < cols; j++) {
      const lane = wing === 1 ? j : j - 3
      const edge = Math.abs(lane) === 3
      const u = Math.sign(lane) * (edge ? .99 : Math.abs(lane) === 2 ? 1 : Math.abs(lane) * .5)
      const q = Math.abs(u), phase = t * 31 + (u < 0 ? .42 : -.39)
      let width, tip = 0
      if (kind === 1) {
        width = (.276 + .081 * t) * blade ** .52 * (.768 + .232 * Math.sin(phase - 1.77))
        tip = .037 * Math.sin(phase)
      } else if (kind === 2) {
        width = mapleX[Math.max(0, i)] * (.968 + .035 * u)
        tip = (mapleZ[Math.max(0, i)] - t) * .61
      } else if (kind === 3) {
        width = .12 * blade ** .81 * (.83 + .28 * t)
        tip = .03 * t
      } else {
        width = (.31 + .096 * (.5 - t)) * blade ** .727 * (i % 2 ? .917 : 1)
        tip = .038 * blade
      }
      if (i < 1) { width = .008; tip = 0 }
      const x = u * width + .037 * t * t * q
      const roll = .68 + .46 * Math.sin(phase * .364 + kind) + .32 * u * Math.cos(11 * t)
      const bend = .192 * (t - .47) ** 2 + .009 * Math.sin(8 * t + kind)
      const y = q * (bend + curl * q * roll * blade) + .025 * u * Math.sin(13 * t) * blade
      // Fold the outer edge down through the thickness of the lamina.
      positions.push(x, (i < 1 ? .003 * q : y) - (edge ? .0068 : 0),
        i < 0 ? (kind === 2 ? -.74 : -.633) : t - .5 + tip * q)
      uv.push(((kind % 2) + .5 + u * .486) * .5, ((kind >> 1) + .012 + .976 * t) * .5)
      if (i === rows || j + 1 === cols) continue
      const k = (i + 1) * cols + j
      indices.push(k, k + cols, k + 1, k + 1, k + cols, k + cols + 1)
    }
  }
  const geo = new BufferGeometry()
  geo.name = species[kind] + ' leaf'
  geo.setAttribute('position', new Float32BufferAttribute(positions, 3))
  geo.setAttribute('uv', new Float32BufferAttribute(uv, 2))
  geo.setIndex(indices)
  geo.computeVertexNormals()
  return geo
}
