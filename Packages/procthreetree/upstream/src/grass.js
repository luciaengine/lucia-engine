import * as T from 'three'
import { groundSettings, generateGroundMaps, groundSample } from './ground.js'
import { random } from './rules.js'

// Limits are per tile, independent of the requested area or density. Each
// blade ends at a single tip so even the cheapest tier avoids a blunt quad.
const budgets = { mobile: [1200, 4, 2], balanced: [3200, 6, 3], high: [6400, 8, 4] }
const tau = Math.PI * 2
const clamp = (x) => Math.min(1, Math.max(0, x))

export function grassGeometry(input = {}, single = false) {
  const p = groundSettings(input)
  const [budget, blades, steps] = budgets[p.quality]
  const n = single ? 1 : Math.floor(Math.sqrt(Math.min(budget, p.size * p.size * p.density)))
  const max = n * n * blades
  const triangleLimit = budget * blades * (2 * steps - 1)
  // Spend spare triangles on folded midribs and longer arcs, not extra overdraw.
  const folded = p.quality !== 'mobile' && max * (4 * (steps + 2) - 2) <= triangleLimit
  const rows = folded ? steps + 2 : steps
  const stride = folded ? 3 : 2
  const capacity = max * (stride * rows + 1)
  const pos = new Float32Array(capacity * 3),
    nor = new Float32Array(capacity * 3),
    color = new Float32Array(capacity * 3)
  const uv = new Float32Array(capacity * 2),
    index = new (capacity > 65534 ? Uint32Array : Uint16Array)(max * (stride - 1) * (2 * rows - 1) * 3)
  const green = new T.Color(p.green),
    tips = new T.Color(p.tips),
    straw = new T.Color('#cfaa60'),
    dryTips = new T.Color('#e4cd8f')
  const root = new T.Color(),
    tip = new T.Color(),
    c = new T.Color()
  const cell = random(p.seed + 339),
    sample = {}
  let v = 0,
    k = 0,
    count = 0
  for (let i = 0; i < n * n; i++) {
    const u = ((i % n) + 0.07 + 0.86 * cell()) / n,
      t = (Math.floor(i / n) + 0.07 + 0.86 * cell()) / n
    groundSample(p, u, t, sample)
    if (!single && cell() > sample.cover) continue
    const x = single ? 0 : (u - 0.5) * p.size,
      z = single ? 0 : (0.5 - t) * p.size
    const rand = random(Math.imul(i + 1, 15991) + p.seed),
      angle = rand() * tau
    const vigor = single ? 1 : 0.64 + 0.6 * sample.vigor
    const patchHeight = p.height * (1 + (vigor - 0.95 + (rand() - 0.5) * 0.48) * p.variation)
    const phase = rand(),
      spread = Math.min(0.074, patchHeight * 0.27)
    const stems = blades - Math.floor(rand() * blades * 0.32)
    for (let j = 0; j < stems; j++) {
      const a = angle + j * 2.399963 + rand() * 0.39,
        dx = Math.cos(a),
        dz = Math.sin(a)
      const outer = j / blades
      const length = patchHeight * (0.68 + rand() * 0.64) * (1 - outer ** 2 * 0.52)
      const width = p.width * (0.33 + rand() * 0.35)
      const bend = p.bend * (0.28 + 0.81 * rand() + (0.29 * j) / blades)
      const twist = (rand() - 0.5) * 1.74,
        slant = rand() * 0.16
      const x0 = x + spread * dx * rand(),
        z0 = z + spread * dz * rand()
      const dry = clamp(
        (single ? p.dryness : sample.dry) + ((rand() - 0.5) * 0.61 + outer ** 4 * 0.58) * p.variation,
      )
      const shade = 1 + p.variation * (rand() - 0.5) * 0.57
      root
        .copy(green)
        .lerp(straw, dry * dry)
        .multiplyScalar(shade)
      tip.copy(tips).lerp(dryTips, dry).multiplyScalar(shade)
      const start = v
      for (let row = 0; row <= rows; row++) {
        const f = row / rows
        const along = length * f * (slant + bend * f * 0.74),
          y = length * f * (1 - bend * bend * f * f * 0.33)
        const half = width * (1 - f ** 1.62) * (0.68 + 0.38 * Math.sin(Math.PI * f)),
          side = a + twist * f
        const sx = -Math.sin(side),
          sz = Math.cos(side)
        const slope = 0.24 + slant + 1.48 * bend * f
        const rise = 1 - 0.9 * bend * bend * f * f
        c.copy(root)
          .lerp(tip, f * f * 0.9)
          .multiplyScalar(0.19 + 0.84 * Math.sqrt(f))
        for (let col = 0; col < (row === rows ? 1 : stride); col++) {
          const h = row === rows ? 0 : (2 * col) / (stride - 1) - 1
          const fold = folded ? 0.41 : 0.21
          const ridge = folded ? Math.abs(h) * fold * half : 0
          const q = v * 3
          pos[q] = x0 + dx * along + sx * half * h - Math.cos(side) * ridge
          pos[q + 1] = y
          pos[q + 2] = z0 + dz * along + sz * half * h - Math.sin(side) * ridge
          const nx = -Math.cos(side) * rise - sx * h * fold
          const nz = -Math.sin(side) * rise - sz * h * fold
          const inv = 1 / Math.hypot(nx, slope, nz)
          nor[q] = nx * inv
          nor[q + 1] = slope * inv
          nor[q + 2] = nz * inv
          const tint = h === 0 ? 1.19 : 0.94 + h * 0.085
          color[q] = c.r * tint
          color[q + 1] = c.g * tint
          color[q + 2] = c.b * tint
          uv[v * 2] = phase
          uv[v * 2 + 1] = f
          v++
        }
        if (row)
          for (let col = 0; col < stride - 1; col++) {
            const b = start + stride * (row - 1) + col
            index[k++] = b
            index[k++] = b + 1
            index[k++] = row === rows ? v - 1 : b + stride
            if (row < rows) {
              index[k++] = b + 1
              index[k++] = b + stride + 1
              index[k++] = b + stride
            }
          }
      }
      count++
    }
  }
  const g = new T.BufferGeometry()
  for (const [key, array, size] of [
    ['position', pos, 3],
    ['normal', nor, 3],
    ['color', color, 3],
    ['uv', uv, 2],
  ])
    g.setAttribute(key, new T.BufferAttribute(array.slice(0, v * size), size))
  g.setIndex(new T.BufferAttribute(index.slice(0, k), 1))
  g.userData.blades = count
  g.computeBoundingSphere()
  g.boundingSphere.radius += p.height * 0.36
  return g
}

// Vertex-only breeze. The UV packs a shared tuft phase and the blade
// coordinate, keeping the entire root stationary. No per-frame vertex writes.
export function grassMaterial(p, field = false) {
  const material = new T.MeshStandardMaterial({
    name: 'Grass',
    vertexColors: true,
    roughness: 0.84,
    side: T.DoubleSide,
  })
  const time = { value: 0 },
    gust = { value: p.height * p.wind }
  material.updateWind = (seconds, strength = p.wind) => {
    time.value = seconds
    gust.value = p.height * strength
  }
  material.customProgramCacheKey = () => (field ? 'fieldGrass' : 'tileGrass')
  material.onBeforeCompile = (shader) => {
    Object.assign(shader.uniforms, { grassTime: time, grassWind: gust })
    shader.vertexShader =
      'uniform float grassTime,grassWind;\n' +
      shader.vertexShader.replace(
        '#include <begin_vertex>',
        `
      #include <begin_vertex>
      vec2 gRoot=position.xz;
      #ifdef USE_INSTANCING
        gRoot+=instanceMatrix[3].xz;
      #endif
      float gPhase=dot(gRoot,vec2(1.5,.64));
      float gWave=sin(2.2*grassTime+gPhase)+.38*sin(4.1*grassTime+uv.x*6.28+2.3*gPhase);
      vec2 gFlow=vec2(.105*gWave+.052,.061*cos(gPhase+1.75*grassTime));
      #ifdef USE_INSTANCING
        gFlow=vec2(dot(gFlow,normalize(instanceMatrix[0].xz)),dot(gFlow,normalize(instanceMatrix[2].xz)));
      #endif
      transformed.xz+=grassWind*gFlow*uv.y*uv.y;
      ${
        field
          ? `
        vec4 gWorld=modelMatrix*instanceMatrix*vec4(position,1.);
        float gFade=1.-smoothstep(10.,16.,distance(cameraPosition,gWorld.xyz));
        transformed.y*=gFade;
      `
          : ''
      }
    `,
      )
    // Keep thin blades readable in backlight without a transparency pass.
    shader.fragmentShader = shader.fragmentShader.replace(
      '#include <opaque_fragment>',
      'outgoingLight+=diffuseColor.rgb*.14;\n#include <opaque_fragment>',
    )
  }
  return material
}

export function groundMaterial(maps, vertexColors = false) {
  return new T.MeshStandardMaterial({
    name: 'Ground',
    map: maps.albedo,
    normalMap: maps.normal,
    roughnessMap: maps.orm,
    aoMap: maps.orm,
    vertexColors,
  })
}

export function createGrassTile(input = {}, resolution = 256) {
  const p = groundSettings(input)
  const maps = generateGroundMaps(p, resolution)
  const group = new T.Group()
  group.name = 'Grass tile'
  group.userData.treegenGround = p
  group.maps = maps
  const floor = new T.Mesh(
    new T.PlaneGeometry(p.size, p.size).rotateX(-Math.PI / 2),
    groundMaterial(maps),
  )
  floor.name = 'Soil'
  floor.receiveShadow = true
  group.add(floor)
  const g = grassGeometry(p)
  const blades = g.userData.blades
  if (blades) {
    const grass = new T.Mesh(g, grassMaterial(p))
    grass.name = 'Grass'
    grass.receiveShadow = true
    group.add(grass)
  } else g.dispose()
  group.stats = { blades, triangles: g.index.count / 3 + 2, drawCalls: group.children.length }
  group.updateWind = (seconds, strength) => group.children[1]?.material.updateWind(seconds, strength)
  group.dispose = () => {
    for (const child of group.children) {
      child.geometry.dispose()
      child.material.dispose()
    }
    for (const t of Object.values(maps)) t.dispose()
    group.clear()
  }
  return group
}
