import { shaderPresets } from './presets.js'

export const shaderStages = ['leaf', 'bark', 'vertex']
export const nodeLimit = 40
export const isLightField = (node) => node.type === 'canopy' || node.type === 'sky'
const scalar = 'float',
  colour = 'color'
const spec = (label, category, output, inputs = {}, params = {}, scope = 'any') => ({
  label,
  category,
  output,
  inputs,
  params,
  scope,
})
const n = (value, min = 0, max = 1, step = 0.01) => ({ value, min, max, step })
const c = (value) => ({ value })
const source = (label, scope = 'surface', type = scalar) => spec(label, 'Inputs', type, {}, {}, scope)
const binary = (name) => spec(name, 'Math', scalar, { a: scalar, b: scalar })
export const shaderNodes = {
  texture: source('Base colour', 'surface', colour),
  alpha: source('Leaf alpha', 'leaf'),
  grain: source('Surface height'),
  normalMap: source('Normal map', 'surface', colour),
  metal: source('Metallic'),
  cel: spec(
    'Cel tones',
    'Inputs',
    scalar,
    {},
    { steps: n(5, 2, 32, 1), low: n(0.06, -1, 1), high: n(0.9, 0, 2) },
    'surface',
  ),
  roughness: source('Roughness'),
  occlusion: source('Occlusion'),
  u: source('UV · X'),
  v: source('UV · Y'),
  height: source('Tree height', 'profile'),
  foliage: source('Foliage mask', 'vertex'),
  tint: source('Vertex colour', 'vertex', colour),
  light: spec(
    'Key light',
    'Inputs',
    scalar,
    {},
    { azimuth: n(40, -180, 180, 1), elevation: n(50, -90, 90, 1) },
    'vertex',
  ),
  sky: spec(
    'Sky visibility',
    'Inputs',
    scalar,
    {},
    {
      radius: n(0.032, 0.018, 0.16, 0.001),
      density: n(0.54, 0, 3),
      grouping: n(0.48),
    },
    'vertex',
  ),
  canopy: spec(
    'Canopy light',
    'Inputs',
    scalar,
    {},
    {
      radius: n(0.048, 0.018, 0.16, 0.001),
      azimuth: n(-57, -180, 180, 1),
      elevation: n(51, -90, 90, 1),
      shade: n(0.85, 0, 4),
      grouping: n(0.65),
    },
    'vertex',
  ),
  normalY: source('Up facing', 'vertex'),
  radius: source('Distance to axis', 'vertex'),
  value: spec('Number', 'Constants', scalar, {}, { value: n(0.5, -4, 4) }),
  color: spec('Colour', 'Constants', colour, {}, { color: c('#97d690') }),
  add: binary('Add'),
  multiply: binary('Multiply'),
  subtract: binary('Subtract'),
  min: binary('Minimum'),
  max: binary('Maximum'),
  invert: spec('One minus', 'Math', scalar, { x: scalar }),
  scale: spec('Scale & bias', 'Math', scalar, { x: scalar }, { scale: n(1, -8, 8), bias: n(0, -4, 4) }),
  range: spec(
    'Smooth range',
    'Math',
    scalar,
    { x: scalar },
    { low: n(0.15, -2, 2), high: n(0.85, -2, 2) },
  ),
  power: spec('Power', 'Math', scalar, { x: scalar }, { power: n(2, 0.1, 8) }),
  bands: spec('Cel bands', 'Math', scalar, { x: scalar }, { steps: n(4, 2, 32, 1) }),
  wave: spec('Sine wave', 'Pattern', scalar, { x: scalar }, { cycles: n(2, 0.1, 24, 0.1), phase: n(0) }),
  noise: spec(
    'Tile noise',
    'Pattern',
    scalar,
    {},
    { frequency: n(7, 1, 64, 1), phase: n(0.1) },
    'surface',
  ),
  lines: spec(
    'Hatching',
    'Pattern',
    scalar,
    {},
    { across: n(12, -128, 128, 1), along: n(24, -128, 128, 1), width: n(0.12, 0.01, 0.99) },
    'surface',
  ),
  edge: spec('Inside outline', 'Pattern', scalar, {}, { pixels: n(2, 1, 12, 1) }, 'leaf'),
  linear: spec('sRGB to linear', 'Colour', colour, { color: colour }),
  srgb: spec('Linear to sRGB', 'Colour', colour, { color: colour }),
  red: spec('Red channel', 'Colour', scalar, { color: colour }),
  green: spec('Green channel', 'Colour', scalar, { color: colour }),
  blue: spec('Blue channel', 'Colour', scalar, { color: colour }),
  rgb: spec('Combine RGB', 'Colour', colour, { red: scalar, green: scalar, blue: scalar }),
  normalXY: spec(
    'Normal from XY',
    'Material',
    colour,
    { x: scalar, y: scalar },
    { strength: n(1, 0, 4) },
    'surface',
  ),
  luma: spec('Luminance', 'Colour', scalar, { color: colour }),
  ramp: spec(
    'Colour ramp',
    'Colour',
    colour,
    { x: scalar },
    {
      shadows: c('#142938'),
      midtones: c('#339669'),
      lights: c('#f7eb8d'),
      midpoint: n(0.5, 0.02, 0.98),
    },
  ),
  mix: spec('Mix colours', 'Colour', colour, { a: colour, b: colour, mask: scalar }, { amount: n(1) }),
  grade: spec(
    'Colour grade',
    'Colour',
    colour,
    { color: colour },
    { saturation: n(1, 0, 3), contrast: n(1, 0, 3), brightness: n(0, -1, 1) },
  ),
  multiplyColor: spec('Multiply colour', 'Colour', colour, { a: colour, b: colour }),
  surface: spec(
    'Surface output',
    'Output',
    null,
    {
      albedo: colour,
      roughness: scalar,
      relief: scalar,
      normal: colour,
      metallic: scalar,
      ao: scalar,
      height: scalar,
      opacity: scalar,
    },
    {},
    'surface',
  ),
  vertex: spec(
    'Vertex output',
    'Output',
    null,
    { tint: colour, bend: scalar, sweep: scalar, twist: scalar, spread: scalar, blade: scalar },
    {},
    'vertex',
  ),
}
export const outputType = (stage) => (stage === 'vertex' ? 'vertex' : 'surface')
export const socketTypes = (type, stage) => {
  const { inputs } = shaderNodes[type]
  if (type === 'surface' && stage === 'bark') {
    const { opacity, ...bark } = inputs
    return bark
  }
  return inputs
}
export function available(type, stage) {
  if (!Object.hasOwn(shaderNodes, type)) return false
  const { scope } = shaderNodes[type]
  return (
    scope === 'any' ||
    scope === stage ||
    (stage === 'vertex' ? scope === 'profile' : scope === 'surface')
  )
}
function object(value, fields, where) {
  if (!value || typeof value !== 'object' || Array.isArray(value))
    throw TypeError('Expected an object at ' + where)
  for (const k of Object.keys(value))
    if (!Object.hasOwn(fields, k)) throw Error('Unknown ' + where + ' field ' + k)
}
const allowed = { id: 1, type: 1, inputs: 1, params: 1, x: 1, y: 1, label: 1 }
function title(s) {
  if (typeof s !== 'string' || !s.trim() || s.length > 54 || /[\x00-\x1f]/.test(s))
    throw Error('Use a name of 1–54 characters')
  return s.trim()
}
function cleanNode(stage, row) {
  object(row, allowed, stage)
  const { id, type } = row
  if (
    typeof id !== 'string' ||
    !/^[a-zA-Z][a-zA-Z0-9_]{0,31}$/.test(id) ||
    id === 'constructor' ||
    id === 'prototype'
  )
    throw Error('Invalid node ID in ' + stage)
  if (typeof type !== 'string' || !available(type, stage))
    throw Error('Unsupported ' + stage + ' node ' + id)
  const spec = shaderNodes[type],
    params = {},
    inputs = row.inputs === undefined ? {} : row.inputs
  object(inputs, socketTypes(type, stage), id + ' input')
  if (row.params !== undefined) object(row.params, spec.params, id + ' parameter')
  for (const [name, setting] of Object.entries(spec.params)) {
    const value = Object.hasOwn(row.params ?? {}, name) ? row.params[name] : setting.value
    if (
      typeof setting.value === 'string'
        ? typeof value !== 'string' || !/^#[0-9a-f]{6}$/i.test(value)
        : !Number.isFinite(value) ||
          value < setting.min ||
          value > setting.max ||
          (setting.step === 1 && !Number.isInteger(value))
    )
      throw Error('Invalid ' + id + '.' + name)
    params[name] = value
  }
  const out = { id, type, inputs: { ...inputs }, params }
  if (row.label !== undefined) out.label = title(row.label)
  for (const key of ['x', 'y'])
    if (row[key] !== undefined) {
      if (!Number.isFinite(row[key]) || Math.abs(row[key]) > 20000) throw Error('Invalid node position')
      out[key] = Math.round(row[key])
    }
  return out
}
// Check every wire, including inactive branches, before accepting an edit.
export function sortedNodes(stage, nodes) {
  const table = new Map(nodes.map((node) => [node.id, node])),
    seen = new Set(),
    busy = new Set(),
    order = []
  if (table.size !== nodes.length) throw Error('Duplicate node ID in ' + stage)
  const sinks = nodes.filter((n) => n.type === outputType(stage))
  if (sinks.length !== 1) throw Error('Expected one output in ' + stage)
  function visit(node) {
    if (seen.has(node)) return
    if (busy.has(node)) throw Error('Cycle at ' + node.id)
    busy.add(node)
    for (const [port, id] of Object.entries(node.inputs)) {
      const source = table.get(id)
      if (!source) throw Error('Missing source at ' + node.id + '.' + port)
      if (shaderNodes[source.type].output !== socketTypes(node.type, stage)[port])
        throw Error('Wrong socket type at ' + node.id + '.' + port)
      visit(source)
    }
    busy.delete(node)
    seen.add(node)
    order.push(node)
  }
  visit(sinks[0])
  const active = order.slice()
  nodes.forEach(visit)
  // Only height-dependent offsets are allowed. UV seams, normals or material IDs
  // must never move duplicate vertices apart at a branch junction.
  if (stage === 'vertex') {
    if (active.filter(isLightField).length > 4)
      throw Error('Up to four combined sky and canopy light fields can drive an output')
    const deps = new Set()
    function check(id) {
      if (deps.has(id)) return
      deps.add(id)
      const node = table.get(id)
      if (shaderNodes[node.type].scope === 'vertex')
        throw Error('Shape requires height or constants at ' + node.id)
      Object.values(node.inputs).forEach(check)
    }
    for (const [k, id] of Object.entries(sinks[0].inputs)) if (k !== 'tint') check(id)
  }
  return active
}
export const mapSizes = [128, 256, 512, 1024, 2048, 4096]
export const passEnabled = (graph, stage) => graph.output?.[stage] !== false
export const sourceId = (stage, id) => (id.includes(':') ? id : stage + ':' + id)
export const localId = (stage, id) => (id.startsWith(stage + ':') ? id.slice(stage.length + 1) : id)
export function shaderSize(recipe, stage) {
  const defaults = (stage === 'bark' && recipe.barkResolution) || recipe.resolution
  return (
    (recipe.shader && passEnabled(recipe.shader, stage) && recipe.shader.output?.[stage + 'Size']) ||
    defaults
  )
}
// Cross-output wires share a single constant or whole expression. Texture
// samples and vertex attributes stay in their source domain.
export function stageNodes(graph, stage, includeMuted = false) {
  const nodes = graph[stage]
  if (!includeMuted && !passEnabled(graph, stage))
    return [{ id: 'out', type: outputType(stage), inputs: {}, params: {} }]
  const remote = new Map()
  function resolve(ref) {
    if (!ref.includes(':') || remote.has(ref)) return
    const [from, id, ...rest] = ref.split(':')
    if (rest.length || !shaderStages.includes(from) || from === stage)
      throw Error('Invalid shared source ' + ref)
    const other = graph[from].find((n) => n.id === id)
    if (!other || shaderNodes[other.type].scope !== 'any')
      throw Error('Share constants or independent math and colour nodes across outputs at ' + ref)
    const inputs = Object.fromEntries(
      Object.entries(other.inputs).map(([k, v]) => [k, localId(stage, sourceId(from, v))]),
    )
    remote.set(ref, { ...other, id: ref, inputs })
    for (const value of Object.values(inputs)) resolve(value)
  }
  for (const n of nodes) for (const src of Object.values(n.inputs)) resolve(src)
  return remote.size ? [...nodes, ...remote.values()] : nodes
}
export function shaderGraph(input) {
  if (typeof input === 'string') {
    if (!Object.hasOwn(shaderPresets, input)) throw Error('Unknown shader preset ' + input)
    input = shaderPresets[input]
  }
  object(input, { version: 1, name: 1, leaf: 1, bark: 1, vertex: 1, output: 1 }, 'graph')
  if (input.version !== 1) throw Error('Expected shader graph version 1')
  const result = { version: 1, name: title(input.name ?? 'Untitled') }
  for (const stage of shaderStages) {
    const rows = input[stage] === undefined ? [{ id: 'out', type: outputType(stage) }] : input[stage]
    if (!Array.isArray(rows) || rows.length > nodeLimit)
      throw Error('Maximum ' + nodeLimit + ' nodes per stage')
    const nodes = rows.map((row) => cleanNode(stage, row))
    for (const n of nodes)
      for (const key in n.inputs) {
        const id = n.inputs[key]
        if (typeof id !== 'string') throw Error('Expected a source ID at ' + n.id + '.' + key)
        n.inputs[key] = localId(stage, id)
      }
    result[stage] = nodes
  }
  if (input.output !== undefined) {
    object(
      input.output,
      { leaf: 1, bark: 1, vertex: 1, x: 1, y: 1, leafSize: 1, barkSize: 1, unlit: 1 },
      'output',
    )
    for (const [key, value] of Object.entries(input.output)) {
      if (
        key === 'unlit' || shaderStages.includes(key)
          ? typeof value !== 'boolean'
          : key.endsWith('Size')
            ? ![0, ...mapSizes].includes(value)
            : !Number.isFinite(value) || Math.abs(value) > 20000
      )
        throw Error('Invalid output ' + key)
    }
    result.output = { ...input.output }
  }
  for (const key of shaderStages) sortedNodes(key, stageNodes(result, key, true))
  if (JSON.stringify(result).length > 40000) throw Error('Shader graph is too large')
  return result
}
export function shaderKey(graph, stage) {
  if (!graph) return ''
  const live = sortedNodes(stage, stageNodes(graph, stage))
  if (live.length === 1) return ''
  return JSON.stringify(live.map(({ id, type, params, inputs }) => [id, type, params, inputs]))
}
