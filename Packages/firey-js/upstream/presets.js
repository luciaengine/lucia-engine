// Linear radiance. Keep the line colour in the mantle. Only the hottest
// regions approach white. Palettes are art controls, not temperature scales.
const hue = (edge, body, core, light) => Object.freeze({
  edge: Object.freeze(edge), body: Object.freeze(body), core: Object.freeze(core), light
})
export const palettes = Object.freeze({
  flame: hue([1.86,.043,.001], [5.2,.887,.031], [9.5,4.8,1.06], 0xff8935),
  gas: hue([.014,.055,1.3], [.048,.45,3.8], [.68,2.4,6], 0x4c86ff),
  copper: hue([.009,.8,.42], [.019,2.4,1.1], [1.32,5,3.2], 0x27efab),
  sodium: hue([1.4,.35,.002], [3.7,1.83,.012], [6.8,5.1,.48], 0xffc124),
  lithium: hue([1.36,.006,.013], [3.6,.049,.19], [6.4,1.1,1.32], 0xff3754),
  potassium: hue([.43,.017,.83], [1.88,.26,2.66], [4.96,2.29,5.2], 0xd887ff),
  strontium: hue([1.68,.016,.005], [4.2,.19,.012], [7,1.8,.59], 0xff5124),
  boron: hue([.16,1.2,.007], [.66,3.3,.018], [2.26,5.8,1.3], 0x9bef38),
  jet: hue([.191,.185,1.76], [.82,.864,3.87], [6.82,4.19,3.68], 0xfd935b),
  methane: hue([.088,.298,1.35], [.046,1.01,3.92], [2.83,6.84,10.2], 0x6bbaff),
  vacuum: hue([.13,.061,.41], [.26,.47,1.91], [4.1,2.65,4.97], 0x8e9def),
  xenon: hue([.015,.203,.954], [.012,.924,1.98], [1.69,3.66,6.9], 0x437cfa),
  arc: hue([.16,.19,1.4], [1.36,2.6,6.1], [16,20,24], 0xb9dbff),
  wisp: hue([.21,.02,1.4], [.04,1.25,4.65], [.7,6.4,5.7], 0x38d6ff)
})

export const qualities = Object.freeze({
  preview: Object.freeze({ slices: 16, particles: .55, dpr: 1 }),
  balanced: Object.freeze({ slices: 32, particles: 1, dpr: 1.25 }),
  high: Object.freeze({ slices: 56, particles: 1.55, dpr: 1.6 })
})

// Width and height bound a volume in metres. Arrays of ports are in the
// local frame of the emitter. Fixture dimensions stay independent of VFX.
function preset(kind, width, height, speed, smoke, sparks, light, palette = 'flame', sound = 'wood') {
  return Object.freeze({ kind, width, height, speed, smoke, sparks, light, palette, sound })
}
export const firePresets = Object.freeze({
  spark:    preset('spark', .023, .06, 1, .014, 32, .7, 'flame', 'arc'),
  match:    preset('wick', .02, .041, 1.45, .035, 0, .8, 'flame', 'match'),
  lighter:  preset('wick', .016, .036, 1.22, 0, 0, .78, 'flame', 'lighter'),
  candle:   preset('wick', .0133, .0352, .88, 0, 0, .85, 'flame', 'wick'),
  lamp:     preset('wick', .029, .057, 1, .014, 0, 1.15, 'flame', 'oil'),
  torch:    preset('wood', .35, .63, 1.2, .26, 22, 1.55, 'flame', 'torch'),
  sconce:   preset('wood', .31, .56, 1.22, .21, 17, 1.6, 'flame', 'sconce'),
  campfire: preset('wood', 1.08, 1.31, 1.01, .284, 67, 2.45),
  barrel:   preset('wood', .76, 1.05, .96, .64, 62, 1.7, 'flame', 'barrel'),
  brazier:  preset('wood', .96, 1.08, 1.06, .23, 46, 1.95, 'flame', 'brazier'),
  stove:    preset('wood', .48, .47, 1.1, .04, 23, 1.25, 'flame', 'stove'),
  embers:   preset('ember', .82, .74, .88, .128, 9, .188, 'flame', 'embers'),
  gas:      preset('gas', .014, .03, 1.7, 0, 0, .37, 'gas', 'gas'),
  balloon:  preset('jet', .91, 2.9, 1.44, .012, 0, 1.38, 'flame', 'blast'),
  wall:     preset('wood', 1.78, 2.68, .87, .35, 151, 2.1, 'flame', 'wall'),
  dragon:   preset('jet', 2.8, 6.7, 1.32, .35, 97, 1.1, 'flame', 'dragon'),
  magic:    preset('magic', .68, 1.12, .74, .088, 58, 1.86, 'wisp', 'magic'),
  forge:    preset('wood', .57, .46, 1.4, .18, 68, 2.5, 'flame', 'forge'),
  weld:     preset('arc', .057, .046, 2, .288, 135, 8.7, 'arc', 'arc'),
  afterburner: preset('afterburner', 3.08, 6.7, 1.15, 0, 0, .34, 'jet', 'afterburner'),
  methalox: preset('methalox', 2.89, 7.6, 1.45, 0, 0, .31, 'methane', 'methalox'),
  vacuum:   preset('vacuum', 5.62, 9.7, .61, 0, 0, .097, 'vacuum', 'vacuum'),
  hall:     preset('hall', 1.66, 2.68, .47, 0, 0, .085, 'xenon', 'hall'),
  forest:   preset('wood', 5.2, 9.4, .57, .94, 172, 1.2, 'flame', 'wild'),
  city:     preset('wood', 5.4, 8.6, .69, 1, 142, 1.22, 'flame', 'city')
})
