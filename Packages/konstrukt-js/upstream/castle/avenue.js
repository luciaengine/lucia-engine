import { DoubleSide, MeshStandardMaterial } from 'three'
import { NOISE } from './textures.js'

export function canopyMaterial() {
  const mat = new MeshStandardMaterial({ color: 0x637831, side: DoubleSide, roughness: 1 })
  mat.onBeforeCompile = shader => {
    shader.vertexShader = shader.vertexShader.replace('#include <common>', `
      #include <common>
      varying vec3 crown;
      varying vec2 tint;
      attribute vec2 wear;`).replace('#include <begin_vertex>', `
      #include <begin_vertex>
      crown=position; tint=wear;`)
    shader.fragmentShader = shader.fragmentShader.replace('#include <common>', `
      #include <common>
      ${NOISE}
      varying vec3 crown;
      varying vec2 tint;`).replace('#include <color_fragment>', `
      vec2 p=crown.xz+vec2(.55,.91)*crown.y;
      float sprig=fb(p*3.1), leaves=vn(p*16.);
      float cluster=fb(p*1.14);
      if(cluster*.58+sprig*.45+leaves*.3<.45)discard;
      diffuseColor.rgb*=mix(vec3(.64,.82,.59),vec3(1.37,1.08,.88),tint.x)
        *(.14+cluster*.64+sprig*.72+leaves*.76)*(.39+.61*tint.y);`)
  }
  return mat
}

const tau = Math.PI * 2
function branch(s, a, b, r, tip) {
  const at = (c, radius, i) => [c[0] + radius * Math.cos(i * tau / 6), c[1], c[2] + radius * Math.sin(i * tau / 6)]
  for (let i = 0; i < 6; i++) {
    const P = [at(a, r, i), at(b, tip, i), at(b, tip, i + 1), at(a, r, i + 1)]
    s.quad('timber', P, [[0, 0], [0, 3], [.27, 3], [.27, 0]])
  }
}

export function tree(s, [x, z], random, full, size = 1, base = 0) {
  const h = size * (6 + random() * 2.4), shade = random()
  const fork = [x, base + h * .42, z]
  branch(s, [x, base, z], [x, base + h, z], .32 * size, .12)
  const count = full ? 13 : 6
  const spread = .77 + random() * .57, lean = (random() - .5) * size * 2
  for (let k = 0; k < count; k++) {
    const a = k * 2.4, r = k ? size * (1.14 + random() * 1.52) : 0
    const c = [x + lean + Math.cos(a) * r * spread, base + h + size * (k ? random() * 4.65 - 2.7 : 1.5), z + Math.sin(a) * r]
    if (k) branch(s, fork, c, .13 * size, .042)
    const radius = size * (full ? 1.05 + random() * .9 : 1.37 + random() * 1.01)
    for (let t = 0; t < (full ? 16 : 7); t++) {
      const az = t * 2.4, e = random() * 2 - 1
      const w = radius * Math.sqrt(1 - e * e), u = .38 + random() * .46
      const x = c[0] + w * Math.sin(az), y = c[1] + e * radius * 1.24, z = c[2] + w * Math.cos(az)
      const dx = Math.cos(az) * u, dz = -Math.sin(az) * u
      const P = [[x - dx, y, z - dz], [x, y + u, z], [x + dx, y, z + dz], [x, y - u, z]]
      s.quad('canopy', P, [[0, 0], [1, 0], [1, 1], [0, 1]], P.map(() => [shade, .55 + e * .4]))
    }
    const rows = [], n = full ? 6 : 4
    for (let j = 0; j < 5; j++) {
      const row = [], phi = (j - 2) * Math.PI / 4
      for (let i = 0; i < n; i++) {
        const angle = a + i * tau / n + j * .34, width = radius * Math.cos(phi) * (.67 + random() * .65)
        row.push([c[0] + width * Math.cos(angle), c[1] + radius * (1.17 + .26 * Math.cos(a)) * Math.sin(phi), c[2] + width * Math.sin(angle)])
      }
      rows.push(row)
    }
    for (let j = 0; j < 4; j++) for (let i = 0; i < n; i++) {
      const next = (i + 1) % n, P = [rows[j][i], rows[j + 1][i], rows[j + 1][next], rows[j][next]]
      const normals = P.map(p => {
        const d = p.map((v, i) => v - c[i]), length = Math.hypot(...d)
        return d.map(v => v / length)
      })
      s.quad('canopy', P, P.map(([x, , z]) => [x, z]), P.map(p => [shade, .5 + (p[1] - c[1]) / radius * .4]), normals)
    }
  }
}
