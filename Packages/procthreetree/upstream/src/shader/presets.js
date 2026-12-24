// Presets are ordinary editable graphs. All colours and shape coefficients live
// on nodes so a saved example keeps working when the preset library changes.
const node = (id, type, inputs = {}, params = {}) => ({ id, type, inputs, params })
const number = (id, value) => ({
  ...node(id, 'value', {}, { value }),
  label:
    {
      finish: 'Roughness',
      depth: 'Relief',
      metal: 'Metallic',
      spin: 'Twist',
      width: 'Spread',
      turn: 'Twist',
      fan: 'Spread',
      spiral: 'Twist',
    }[id] ?? 'Number',
})
const ramp = (id, x, [shadows, midtones, lights], midpoint = 0.5) =>
  node(id, 'ramp', { x }, { shadows, midtones, lights, midpoint })
const palette = (a, b, c) => [a, b, c].map((hex) => '#' + hex)
const bands = (x, steps) => node('steps', 'bands', { x }, { steps })
const scale = (id, x, k, bias = 0) => node(id, 'scale', { x }, { scale: k, bias })
const material = (albedo, roughness = 0.9, relief = 0.3) => [
  number('finish', roughness),
  number('depth', relief),
  node('out', 'surface', { albedo, roughness: 'finish', relief: 'depth' }),
]
const sampled = () => [node('base', 'texture'), node('tone', 'luma', { color: 'base' })]
const shades = (colors, steps = 4, mid = 0.5) => [
  ...sampled(),
  bands('tone', steps),
  ramp('paint', 'steps', colors, mid),
]
const paint = (colors, steps = 4, mid = 0.5, relief = 0.3) => [
  ...shades(colors, steps, mid),
  ...material('paint', 0.91, relief),
]
function outlined(colors, ink, steps = 5) {
  return [
    node('steps', 'cel', {}, { steps }),
    ramp('paint', 'steps', colors),
    node('edge', 'edge', {}, { pixels: 1 }),
    node('line', 'color', {}, { color: '#' + ink }),
    node('ink', 'mix', { a: 'paint', b: 'line', mask: 'edge' }, { amount: steps === 3 ? 0.35 : 0.76 }),
    ...material('ink', 0.95, 0.12),
  ]
}
function key(colors, steps = 3) {
  return [
    node('sun', 'light', {}, { azimuth: 32, elevation: 52 }),
    bands('sun', steps),
    ramp('shade', 'steps', colors),
  ]
}
const cel = () => key(palette('9495c5', 'dedadc', 'fffdee'))
const curve = (bend, spread, twist) => [
  node('height', 'height'),
  node('crown', 'power', { x: 'height' }, { power: 1.6 }),
  scale('arc', 'crown', bend),
  number('width', spread),
  number('turn', twist),
]
const shape = { bend: 'arc', spread: 'width', twist: 'turn' }
const vertex = (tint = 'shade', ports = shape) => node('out', 'vertex', { tint, ...ports })
function print(colors, across, along) {
  return [
    ...shades(colors, 4),
    node('dark', 'invert', { x: 'tone' }),
    node('stroke', 'lines', {}, { across, along, width: 0.19 }),
    node('marks', 'multiply', { a: 'stroke', b: 'dark' }),
    node('ink', 'color', {}, { color: colors[0] }),
    node('paper', 'mix', { a: 'paint', b: 'ink', mask: 'marks' }),
    ...material('paper', 1, 0),
  ]
}
function speckle(colors, accent, frequency, amount, metallic = 0) {
  const output = material('coat', 0.46, 1.35)
  if (metallic) {
    output.at(-1).inputs.metallic = 'oxide'
    output.at(-1).inputs.height = 'scales'
    output.unshift(
      scale('oxide', 'mask', -0.56, metallic),
      node('grain', 'grain'),
      node('scales', 'multiply', { a: 'grain', b: 'mask' }),
    )
  }
  return [
    ...sampled(),
    ramp('paint', 'tone', colors),
    node('flecks', 'noise', {}, { frequency }),
    node('mask', 'range', { x: 'flecks' }, { low: 0.48, high: 0.73 }),
    node('dust', 'color', {}, { color: '#' + accent }),
    node('coat', 'mix', { a: 'paint', b: 'dust', mask: 'mask' }, { amount }),
    ...output,
  ]
}
function celCrown(colors, width, steps, light, spread = 0.12) {
  return [
    node('clusters', 'canopy', {}, light),
    { ...node('steps', 'bands', { x: 'clusters' }, { steps }), label: 'Leaf bands' },
    { ...ramp('canopy', 'steps', colors, 0.49), label: 'Foliage palette' },
    node('sun', 'light', {}, { azimuth: -55, elevation: 43 }),
    node('woodTone', 'bands', { x: 'sun' }, { steps: 3 }),
    { ...ramp('bark', 'woodTone', palette('67558a', 'cd8297', 'ffe298')), label: 'Bark palette' },
    node('leaf', 'foliage'),
    node('pigment', 'mix', { a: 'bark', b: 'canopy', mask: 'leaf' }),
    node('colour', 'linear', { color: 'pigment' }),
    { ...number('blade', width), label: 'Leaf scale' },
    number('width', spread),
    vertex('colour', { spread: 'width', blade: 'blade' }),
  ]
}
function graph(name, leaf, bark, vertex) {
  return { version: 1, name, leaf, bark, vertex }
}
const mono = palette('111e31', '85918d', 'fff7df')
export const shaderPresets = {
  anime: {
    ...graph(
      'Anime canopy',
      outlined(palette('e1f5eb', 'fffff4', 'fffffd'), '83adc2', 3),
      paint(palette('41254a', 'b16b65', 'ffdfa2'), 4, 0.46, 0.05),
      celCrown(palette('17375a', '35a16c', 'e2f579'), 1.96, 3, {
        radius: 0.055,
        shade: 0.67,
        azimuth: -49,
        elevation: 57,
        grouping: 0.96,
      }),
    ),
    output: { unlit: true },
  },
  realism: graph(
    'Woodland daylight',
    [
      node('base', 'texture'),
      {
        ...node(
          'pigment',
          'grade',
          { color: 'base' },
          { saturation: 0.87, contrast: 1.04, brightness: 0.066 },
        ),
        label: 'Leaf pigment',
      },
      node('grain', 'grain'),
      { ...node('veins', 'range', { x: 'grain' }, { low: 0.05, high: 0.48 }), label: 'Raised veins' },
      node('rough', 'roughness'),
      { ...scale('cuticle', 'rough', 0.62, 0.2), label: 'Leaf wax' },
      scale('ridge', 'veins', 0.13),
      node('finish', 'add', { a: 'cuticle', b: 'ridge' }),
      number('depth', 0.84),
      node('out', 'surface', { albedo: 'pigment', roughness: 'finish', relief: 'depth' }),
    ],
    [
      node('base', 'texture'),
      {
        ...node(
          'grade',
          'grade',
          { color: 'base' },
          { saturation: 0.82, contrast: 1.08, brightness: 0.04 },
        ),
        label: 'Bark pigment',
      },
      node('grain', 'grain'),
      { ...node('plates', 'range', { x: 'grain' }, { low: 0.18, high: 0.74 }), label: 'Bark ridges' },
      {
        ...ramp('weather', 'plates', palette('aba296', 'f2f2eb', 'ffffff'), 0.4),
        label: 'Crevice tint',
      },
      node('tone', 'multiplyColor', { a: 'grade', b: 'weather' }),
      node('occlusion', 'occlusion'),
      { ...scale('cavity', 'plates', 0.32, 0.68), label: 'Crevice depth' },
      node('ambient', 'multiply', { a: 'occlusion', b: 'cavity' }),
      node('rough', 'roughness'),
      scale('pores', 'plates', -0.12, 0.08),
      node('finish', 'add', { a: 'rough', b: 'pores' }),
      number('depth', 1.34),
      node('out', 'surface', { albedo: 'tone', ao: 'ambient', roughness: 'finish', relief: 'depth' }),
    ],
    [
      node('sky', 'sky', {}, { radius: 0.023, density: 0.23, grouping: 0.42 }),
      { ...node('exposure', 'range', { x: 'sky' }, { low: 0.03, high: 0.78 }), label: 'Sky contrast' },
      {
        ...ramp('canopy', 'exposure', palette('436577', 'b6e9ed', 'fffdc2'), 0.46),
        label: 'Leaf light',
      },
      { ...ramp('bark', 'exposure', palette('858f98', 'dedbd5', 'fff4db'), 0.44), label: 'Wood light' },
      node('leaf', 'foliage'),
      node('balance', 'mix', { a: 'bark', b: 'canopy', mask: 'leaf' }),
      node('energy', 'linear', { color: 'balance' }),
      node('original', 'tint'),
      {
        ...node('tint', 'mix', { a: 'original', b: 'energy' }, { amount: 0.84 }),
        label: 'Ambient shading',
      },
      node('height', 'height'),
      { ...scale('blade', 'height', -0.25, 1.36), label: 'Leaf scale' },
      vertex('tint', { blade: 'blade' }),
    ],
  ),
  sakura: {
    ...graph(
      'Cherry blossom',
      outlined(palette('eac2d5', 'fff4ed', 'fffef1'), 'c65b96', 3),
      paint(palette('311b40', '815779', 'd38d77'), 4),
      celCrown(
        palette('332452', 'f885ae', 'fff2e4'),
        1.97,
        4,
        { radius: 0.054, shade: 0.5, azimuth: -56, elevation: 48, grouping: 0.9 },
        0.33,
      ),
    ),
    output: { unlit: true },
  },
  woodcut: graph('Two-tone woodcut', print(mono, 24, 38), print(mono, 55, -7), [
    ...key(palette('797d84', 'dadcdc', 'ffffff'), 2),
    vertex('shade', {}),
  ]),
  aurora: graph(
    'Polar night',
    speckle(palette('250753', '1ecde1', 'bcffda'), 'f3ffa0', 16, 0.84),
    paint(palette('090d29', '362695', '80dfff'), 6, 0.43, 1.4),
    [
      ...curve(-0.07, -0.28, 0.28),
      ramp('sky', 'height', palette('951cff', '008adc', 'aaffe4'), 0.62),
      node('leaf', 'foliage'),
      node('white', 'color', {}, { color: '#ffffff' }),
      node('glaze', 'mix', { a: 'white', b: 'sky', mask: 'leaf' }, { amount: 0.88 }),
      vertex('glaze'),
    ],
  ),
  ember: {
    ...graph(
      'Ember crown',
      outlined(palette('fdb77c', 'fffadd', 'fffbff'), 'b24c18', 3),
      speckle(palette('321727', '714442', 'b04730'), 'ff661d', 8, 0.6),
      [
        ...celCrown(palette('5b1434', 'fc4f16', 'ffed8a'), 1.83, 5, {
          radius: 0.076,
          shade: 0.6,
          azimuth: -56,
          elevation: 48,
          grouping: 0.96,
        }).slice(0, -2),
        node('height', 'height'),
        node('cone', 'range', { x: 'height' }, { low: 0.3, high: 0.9 }),
        scale('width', 'cone', -0.56),
        node('curl', 'wave', { x: 'height' }, { cycles: 1.25 }),
        scale('turn', 'curl', 0.11),
        vertex('colour', { blade: 'blade', spread: 'width', twist: 'turn' }),
      ],
    ),
    output: { unlit: true },
  },
  copper: graph(
    'Patinated copper',
    speckle(palette('113435', '2ab398', '85fff5'), 'ffaa5d', 9, 0.96, 0.83),
    speckle(palette('211729', 'b4592f', 'ffe5a5'), '148971', 5, 0.97, 0.96),
    [...curve(0.03, 0.09, 0.04), ...key(palette('427568', 'f4d8ac', 'ffffff'), 6), vertex()],
  ),
  porcelain: graph(
    'Cobalt porcelain',
    print(palette('142574', '377ed4', 'f4fbff'), 31, 18),
    speckle(palette('253982', 'b0dcff', 'fff5e0'), 'ffffff', 17, 0.8),
    [
      node('height', 'height'),
      node('wave', 'wave', { x: 'height' }, { cycles: 2 }),
      scale('width', 'wave', 0.55, -0.32),
      number('spin', 0.19),
      ...cel(),
      vertex('shade', { spread: 'width', twist: 'spin' }),
    ],
  ),
  gale: graph(
    'Wind-carved silhouette',
    [
      node('base', 'texture'),
      node('dry', 'grade', { color: 'base' }, { brightness: 0.04, contrast: 1.25, saturation: 0.72 }),
      ...material('dry', 0.82, 0.86),
    ],
    [
      ...sampled(),
      ramp('sun', 'tone', palette('213442', '9c7e60', 'ffde90')),
      node('tint', 'mix', { a: 'base', b: 'sun' }, { amount: 0.63 }),
      ...material('tint', 0.84, 1.3),
    ],
    [
      ...curve(0.39, -0.09, 0.026),
      scale('back', 'height', -0.13),
      node('out', 'vertex', { ...shape, sweep: 'back' }),
    ],
  ),
}
