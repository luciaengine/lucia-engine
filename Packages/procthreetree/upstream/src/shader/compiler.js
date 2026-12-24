import { shaderNodes, shaderStages, shaderGraph, stageNodes, sortedNodes } from './schema.js'
const clamp = (x, a = 0, b = 1) => Math.max(a, Math.min(b, x))
const pi2 = Math.PI * 2
const num = (x) => (Number.isInteger(x) ? x + '.0' : String(x))
const rgb = (hex) => [1, 3, 5].map((i) => parseInt(hex.slice(i, i + 2), 16) / 255)
const vec = (a) => 'vec3(' + a.map(num).join(',') + ')'

// One typed instruction emits both the worker operation and its GLSL ES expression.
// Source text contains only compiler-assigned register names and validated numbers.
function instruction(node, index, slots, r, env, stage) {
  const d = index * 3
  const { type, params: p, inputs } = node
  const loc = (k) => slots.get(inputs[k]) ?? 0,
    ref = (k) => 'r' + loc(k)
  const a = loc('a') * 3,
    b = loc('b') * 3,
    x = loc('x') * 3,
    c = loc('color') * 3,
    m = loc('mask') * 3
  const A = ref('a'),
    B = ref('b'),
    X = ref('x'),
    C = ref('color')
  const scalar = (expr, f) => [
    expr,
    () => {
      r[d] = f()
    },
  ]
  const color = (expr, f) => [
    expr,
    () => {
      r[d] = f(0)
      r[d + 1] = f(1)
      r[d + 2] = f(2)
    },
  ]
  const luma = () => r[c] * 0.2126 + r[c + 1] * 0.7152 + r[c + 2] * 0.0722
  switch (type) {
    case 'value':
      return scalar(num(p.value), () => p.value)
    case 'color': {
      const value = rgb(p.color)
      return color(vec(value), (i) => value[i])
    }
    case 'texture':
      return color('texel.rgb', (i) => env.pixels[env.j + i] / 255)
    case 'alpha':
      return scalar('texel.a', () => env.pixels[env.j + 3] / 255)
    case 'grain':
      return scalar('orm.a', () => env.orm[env.j + 3] / 255)
    case 'normalMap':
      return color('normalRGB', (i) => env.normal[env.j + i] / 255)
    case 'metal':
      return scalar('orm.b', () => env.orm[env.j + 2] / 255)
    case 'cel': {
      const k = p.steps - 1,
        span = p.high - p.low
      const v = 'dot(texel.rgb,tgWeights)'
      const linear = span
        ? 'smoothstep(0.0,1.0,(' + v + ' - ' + num(p.low) + ')/' + num(span) + ')'
        : 'step(' + num(p.low) + ',' + v + ')'
      return scalar('floor(' + linear + '*' + num(k) + '+0.5)/' + num(k), () => {
        const d = env.pixels,
          j = env.j,
          u = (d[j] * 0.2126 + d[j + 1] * 0.7152 + d[j + 2] * 0.0722) / 255
        if (!span) return +(u >= p.low)
        const t = clamp((u - p.low) / span)
        return Math.round(t * t * (3 - 2 * t) * k) / k
      })
    }
    case 'linear':
      return color('tgLinear(' + C + ')', (i) =>
        r[c + i] <= 0.04045 ? r[c + i] / 12.92 : Math.pow((r[c + i] + 0.055) / 1.055, 2.4),
      )
    case 'srgb':
      return color('tgSRGB(' + C + ')', (i) =>
        r[c + i] <= 0.0031308 ? r[c + i] * 12.92 : 1.055 * Math.pow(r[c + i], 1 / 2.4) - 0.055,
      )
    case 'red':
    case 'green':
    case 'blue': {
      const i = ['red', 'green', 'blue'].indexOf(type)
      return scalar(C + '.' + 'rgb'[i], () => r[c + i])
    }
    case 'rgb': {
      const keys = ['red', 'green', 'blue'],
        pos = keys.map((k) => loc(k) * 3)
      return color('vec3(' + keys.map(ref).join(',') + ')', (i) => r[pos[i]])
    }
    case 'normalXY': {
      const y = loc('y') * 3
      return [
        'normalize(vec3(vec2(' + X + ',' + ref('y') + ')*' + num(p.strength) + ',1.0))*0.5+0.5',
        () => {
          const u = r[x] * p.strength,
            v = r[y] * p.strength,
            k = 0.5 / Math.sqrt(u * u + v * v + 1)
          r[d] = u * k + 0.5
          r[d + 1] = v * k + 0.5
          r[d + 2] = k + 0.5
        },
      ]
    }
    case 'roughness':
      return scalar('orm.g', () => env.orm[env.j + 1] / 255)
    case 'occlusion':
      return scalar('orm.r', () => env.orm[env.j] / 255)
    case 'u':
      return scalar('uv.x', () => env.u)
    case 'v':
      return scalar('uv.y', () => env.v)
    case 'height':
      return scalar('h', () => env.h)
    case 'foliage':
      return scalar('leaf', () => env.leaf)
    case 'normalY':
      return scalar('n.y * 0.5 + 0.5', () => env.ny * 0.5 + 0.5)
    case 'radius':
      return scalar('radial', () => env.radius)
    case 'sky':
    case 'canopy': {
      const slot = env.nextField ?? 0
      env.nextField = slot + 1
      return scalar('field.' + 'xyzw'[slot], () => env.field[(env.j / 3) * 4 + slot])
    }
    case 'light': {
      const az = (p.azimuth * pi2) / 360,
        el = (p.elevation * pi2) / 360
      const dir = [Math.sin(az) * Math.cos(el), Math.sin(el), Math.cos(az) * Math.cos(el)]
      return scalar('max(0.0,dot(n,' + vec(dir) + '))', () =>
        Math.max(0, env.nx * dir[0] + env.ny * dir[1] + env.nz * dir[2]),
      )
    }
    case 'tint':
      return color('original', (i) => env.colors[env.j + i])
    case 'add':
      return scalar(A + ' + ' + B, () => r[a] + r[b])
    case 'subtract':
      return scalar(A + ' - ' + B, () => r[a] - r[b])
    case 'multiply':
      return scalar(A + ' * ' + B, () => r[a] * r[b])
    case 'min':
      return scalar('min(' + A + ',' + B + ')', () => Math.min(r[a], r[b]))
    case 'max':
      return scalar('max(' + A + ',' + B + ')', () => Math.max(r[a], r[b]))
    case 'invert':
      return scalar('1.0 - ' + X, () => 1 - r[x])
    case 'scale':
      return scalar(X + ' * ' + num(p.scale) + ' + ' + num(p.bias), () => r[x] * p.scale + p.bias)
    case 'range': {
      const span = p.high - p.low
      if (!span) return scalar('step(' + num(p.low) + ',' + X + ')', () => +(r[x] >= p.low))
      return scalar('smoothstep(0.0,1.0,(' + X + ' - ' + num(p.low) + ') / ' + num(span) + ')', () => {
        const v = clamp((r[x] - p.low) / span)
        return v * v * (3 - 2 * v)
      })
    }
    case 'bands': {
      const k = p.steps - 1
      return scalar(
        'floor(clamp(' + X + ',0.0,1.0)*' + num(k) + '+0.5)/' + num(k),
        () => Math.round(clamp(r[x]) * k) / k,
      )
    }
    case 'power':
      return scalar('pow(clamp(' + X + ',0.0,1.0),' + num(p.power) + ')', () =>
        Math.pow(clamp(r[x]), p.power),
      )
    case 'wave':
      return scalar(
        '0.5 + 0.5*sin(6.28318531*(' + X + '*' + num(p.cycles) + '+' + num(p.phase) + '))',
        () => 0.5 + 0.5 * Math.sin(pi2 * (r[x] * p.cycles + p.phase)),
      )
    case 'noise': {
      const f = p.frequency * pi2,
        off = p.phase * pi2
      return scalar('tgNoise(uv*' + num(f) + '+' + num(off) + ')', () => {
        const u = env.u * f + off,
          v = env.v * f + off
        return (
          0.5 +
          0.32 * Math.sin(u + 1.7 * Math.sin(v)) * Math.cos(v + Math.sin(u)) +
          0.18 * Math.sin(2 * u + 3 * v)
        )
      })
    }
    case 'lines':
      return scalar(
        '1.0-step(' + num(p.width) + ',fract(dot(uv,vec2(' + num(p.across) + ',' + num(p.along) + '))))',
        () => {
          const z = env.u * p.across + env.v * p.along
          return +(z - Math.floor(z) < p.width)
        },
      )
    case 'edge': {
      const k = p.pixels
      return scalar('tgEdge(atlas,uv,' + num(k) + ')', () => {
        const { j, pixels, n } = env,
          col = (j >> 2) % n
        if (col < k || col >= n - k || j < n * k * 4 || j >= 4 * n * (n - k)) return 1
        return (
          1 -
          Math.min(
            pixels[j + 3 - k * 4],
            pixels[j + 3 + k * 4],
            pixels[j + 3 - n * k * 4],
            pixels[j + 3 + n * k * 4],
          ) /
            255
        )
      })
    }
    case 'luma':
      return scalar('dot(' + C + ',tgWeights)', luma)
    case 'ramp': {
      const lo = rgb(p.shadows),
        mid = rgb(p.midtones),
        hi = rgb(p.lights),
        k = p.midpoint
      return color(
        'tgRamp(' + X + ',' + vec(lo) + ',' + vec(mid) + ',' + vec(hi) + ',' + num(k) + ')',
        (i) => {
          const f = clamp(r[x])
          return f < k
            ? lo[i] + ((mid[i] - lo[i]) * f) / k
            : mid[i] + ((hi[i] - mid[i]) * (f - k)) / (1 - k)
        },
      )
    }
    case 'mix':
      return color(
        'mix(' +
          A +
          ',' +
          B +
          ',' +
          (m ? 'clamp(' + ref('mask') + ',0.0,1.0)*' : '') +
          num(p.amount) +
          ')',
        (i) => r[a + i] + (r[b + i] - r[a + i]) * (m ? clamp(r[m]) : 1) * p.amount,
      )
    case 'multiplyColor':
      return color(A + ' * ' + B, (i) => r[a + i] * r[b + i])
    case 'grade':
      return color(
        '(mix(vec3(dot(' +
          C +
          ',tgWeights)),' +
          C +
          ',' +
          num(p.saturation) +
          ')-0.5)*' +
          num(p.contrast) +
          ' + ' +
          num(0.5 + p.brightness),
        (i) => {
          const v = luma()
          return (v + (r[c + i] - v) * p.saturation - 0.5) * p.contrast + 0.5 + p.brightness
        },
      )
    default:
      throw Error('Cannot compile ' + type + ' in ' + stage)
  }
}

function program(stage, active, env) {
  const values = new Float64Array(active.length * 3 + 3),
    slots = new Map(),
    code = [],
    steps = []
  for (const node of active) {
    const kind = shaderNodes[node.type].output
    if (!kind) continue
    const index = slots.size + 1
    const [expr, fn] = instruction(node, index, slots, values, env, stage)
    const color = kind === 'color'
    const source = Object.entries(shaderNodes[node.type].inputs).reduce(
      (s, [port, t]) => (t === 'color' && !node.inputs[port] ? s.replace(/\br0\b/g, 'vec3(0.0)') : s),
      expr,
    )
    // Avoid substituting a missing scalar mask in a colour expression.
    const j = index * 3
    if (color) {
      steps.push(() => {
        fn()
        values[j] = clamp(values[j])
        values[j + 1] = clamp(values[j + 1])
        values[j + 2] = clamp(values[j + 2])
      })
    } else
      steps.push(() => {
        fn()
        values[j] = clamp(values[j], -64, 64)
      })
    code.push(
      '  ' +
        (color ? 'vec3' : 'float') +
        ' r' +
        index +
        ' = clamp(' +
        source +
        ',' +
        (color ? '0.0,1.0' : '-64.0,64.0') +
        ');',
    )
    slots.set(node.id, index)
  }
  return {
    r: values,
    run() {
      for (let i = 0; i < steps.length; i++) steps[i]()
    },
    code: code.join('\n'),
    slot: (id) => (slots.get(id) ?? 0) * 3,
    ref: (id) => 'r' + (slots.get(id) ?? 0),
  }
}
export function compileStage(stage, nodes, env = {}) {
  const ordered = sortedNodes(stage, nodes)
  const out = ordered.pop().inputs
  const compile = (ports) => {
    const keep = new Set(ports.map((key) => out[key]).filter(Boolean))
    for (let i = ordered.length - 1; i >= 0; i--)
      if (keep.has(ordered[i].id)) for (const id of Object.values(ordered[i].inputs)) keep.add(id)
    const prog = program(
      stage,
      ordered.filter((row) => keep.has(row.id)),
      env,
    )
    const port = (key) => prog.slot(out[key]),
      get = (key) => prog.ref(out[key])
    return { ...prog, port, get, enabled: keep.size > 0 }
  }
  if (stage === 'vertex')
    return { profile: compile(['bend', 'sweep', 'twist', 'spread', 'blade']), tone: compile(['tint']) }
  return compile(Object.keys(out))
}
const glslHeader = `// TreeGen graph v1. GLSL ES 3.00, highp. Texture colours are sRGB.
// atlas is the original albedo with leaf alpha. ORM is linear.
// Vertex tint is a linear multiplier. Input position is in object space.
const vec3 tgWeights=vec3(.2126,.7152,.0722);
vec3 tgLinear(vec3 x){return mix(pow((x+.055)/1.055,vec3(2.4)),x/12.92,lessThanEqual(x,vec3(.04045)));}
vec3 tgSRGB(vec3 x){return mix(1.055*pow(x,vec3(1./2.4))-.055,x*12.92,lessThanEqual(x,vec3(.0031308)));}
float tgNoise(vec2 p){return .5+.32*sin(p.x+1.7*sin(p.y))*cos(p.y+sin(p.x))+.18*sin(2.*p.x+3.*p.y);}
float tgEdge(sampler2D atlas,vec2 uv,float k){
 vec2 d=k/vec2(textureSize(atlas,0));
 if(any(lessThan(uv,d))||any(greaterThan(uv,1.-d)))return 1.;
 return 1.-min(min(texture(atlas,uv-vec2(d.x,0)).a,texture(atlas,uv+vec2(d.x,0)).a),
 min(texture(atlas,uv-vec2(0,d.y)).a,texture(atlas,uv+vec2(0,d.y)).a));
}
vec3 tgRamp(float x,vec3 a,vec3 b,vec3 c,float k){
 return mix(mix(a,b,clamp(x/k,0.,1.)),c,clamp((x-k)/(1.-k),0.,1.));
}`
function surfaceSource(stage, p) {
  const rows = [
    'void ' +
      (stage === 'leaf' ? 'tgLeaf' : 'tgBark') +
      '(sampler2D atlas, vec2 uv, inout vec4 texel, inout vec4 orm, inout vec3 normalRGB, out float relief){',
    '  float r0 = 0.0;',
    p.code,
  ]
  for (const [key, dst] of [
    ['albedo', 'texel.rgb'],
    ['roughness', 'orm.g'],
    ['ao', 'orm.r'],
    ['metallic', 'orm.b'],
    ['height', 'orm.a'],
    ['normal', 'normalRGB'],
    ['opacity', 'texel.a'],
  ])
    if (p.port(key))
      rows.push('  ' + dst + (key === 'opacity' ? ' *= ' : ' = ') + 'clamp(' + p.get(key) + ',0.0,1.0);')
  return rows
    .concat(
      '  relief = ' + (p.port('relief') ? 'clamp(' + p.get('relief') + ',0.0,4.0)' : '1.0') + ';',
      '}',
    )
    .join('\n')
}
function vertexSource({ profile: p, tone: t }) {
  return `vec3 tgPosition(vec3 position,float span){
 float h=clamp(position.y/span,0.,1.);
 float r0=0.;
${p.code}
 float a=6.28318531*h*clamp(${p.get('twist')},-1.,1.);
 float c=cos(a),s=sin(a);
 vec2 xz=mat2(c,s,-s,c)*position.xz*(1.+h*clamp(${p.get('spread')},-.85,2.));
 xz+=span*h*clamp(vec2(${p.get('bend')},${p.get('sweep')}),-.6,.6);
 return vec3(xz.x,position.y,xz.y);
}
vec3 tgNormal(vec3 p,vec3 normal,float span){
 float e=span*.0002;
 vec3 a=tgPosition(p,span);
 vec3 x=(tgPosition(p+vec3(e,0,0),span)-a)/e;
 vec3 y=(tgPosition(p+vec3(0,e,0),span)-a)/e;
 vec3 z=(tgPosition(p+vec3(0,0,e),span)-a)/e;
 return normalize(cross(y,z)*normal.x+cross(z,x)*normal.y+cross(x,y)*normal.z);
}
vec3 tgTint(vec3 position,vec3 n,vec3 original,float leaf,float span,vec4 field){
 float h=clamp(position.y/span,0.,1.);
 float radial=length(position.xz)/span;
 float r0=0.;
${t.code}
 return ${t.enabled ? t.get('tint') : 'original'};
}`
}
export function shaderGLSL(input) {
  const graph = shaderGraph(input)
  const [leaf, bark, vertex] = shaderStages.map((stage) => compileStage(stage, stageNodes(graph, stage)))
  return {
    common: glslHeader,
    vertex: vertexSource(vertex),
    leaf: surfaceSource('leaf', leaf),
    bark: surfaceSource('bark', bark),
  }
}
