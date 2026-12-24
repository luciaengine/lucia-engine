import { Color, Vector3 } from 'three'
import { frame } from './surfaces.js'

const turn = Math.PI * (3 - Math.sqrt(5))
const up = new Vector3(0, 1, 0)
const cream = new Color('#fff8e8')
const offset = (p, d, k) => p.clone().addScaledVector(d, k)
const tint = (c, k) => c.clone().multiplyScalar(k)

// Every head is a curved axis with branches at its nodes, and spikelets along
// each branch. The table records what tells one inflorescence from another.
// Head parts are fractions of the head length; spikelets, awns and hairs are
// [length, half width] in metres, so they stay life size on any plant.
//   nodes, whorl   branch positions, and branches at each of them
//   first, last    span of the axis that bears branches
//   reach, taper   branch length at the bottom, and how much of it is lost by the top
//   shape          'cone' (default), 'spindle' or 'even'
//   open, close    branch angle to the axis at the bottom and top, in radians
//   sag, nod       droop of the branches and of the axis
//   oneSided       pull of all branches to the side the head leans to
//   grains, from   spikelets per branch, and where on it they start
//   twig           stalk between branch and spikelet, as a fraction of the branch
//   ranks          press spikelets to the branch in alternating rows
//   hang, loose    pull of the spikelets to the ground, and their scatter
//   awns, awn, knee, flare   awns per spikelet, bent once at most
//   hairs, hair    silky hairs around each spikelet
//   silky          spikelets drawn as single long hairs
//   scales         flat spikelet of overlapping scales, in pairs
//   heads, length, tall, lean, sweep   placing of the heads on the plant
//   pale, dark, glow   seed colour towards cream, shade, and light held by silk
//   green          mix of the seed colour towards the leaf
//   leaves         leaves on the flowering stem
const mist = { nodes: 12, whorl: 3, reach: 0.42, open: 0.95, close: 0.5, taper: 0.72, grains: 6, from: 0.3, twig: 0.24, loose: 0.5, line: 0.00035 }
const plume = { nodes: 34, whorl: 3, reach: 0.3, taper: 0.35, shape: 'spindle', open: 0.48, close: 0.16, sag: 0.35, nod: 0.12, grains: 4, from: 0.3, spikelet: [0.03, 0.0016], loose: 0.4, line: 0.0011, pale: 0.4, bends: 2, glow: 1.2 }
const fingers = { nodes: 1, whorl: 3, first: 0, last: 0.1, reach: 1, taper: 0.1, open: 0.36, close: 0.3, grains: 20, from: 0.06, ranks: 0.24, spikelet: [0.0085, 0.0013], solid: true, line: 0.0007 }
const needles = { nodes: 7, whorl: 2, reach: 0.4, taper: 0.6, open: 0.62, close: 0.25, sag: 0.3, nod: 0.3, grains: 2, from: 0.5, twig: 0.1, spikelet: [0.014, 0.0013], awns: 1, awn: [0.075, 0.00034], knee: 0.55, line: 0.0004 }
const threeAwns = { nodes: 14, whorl: 2, reach: 0.17, taper: 0.45, open: 0.32, close: 0.2, grains: 3, from: 0.2, spikelet: [0.011, 0.0009], awns: 3, awn: [0.022, 0.00032], flare: 0.75, loose: 0.2, line: 0.0005 }

export const seedHeads = {
  // Plumes
  'Pampas Grass': { ...plume, nodes: 26, whorl: 3, reach: 0.22, open: 0.42, sag: 0.3, spikelet: [0.1, 0.0066], line: 0.0045, length: 0.3, tall: [0.78, 1], lean: 0.72, pale: 0.85, heads: 0.85, glow: 1.55 },
  'Purple Pampas Grass': { ...plume, nodes: 20, whorl: 3, reach: 0.34, open: 0.5, sag: 0.45, nod: 0.2, spikelet: [0.1, 0.0064], line: 0.0036, tall: [0.76, 1], lean: 0.8, pale: 0.2, heads: 0.75, glow: 1.25 },
  'Kans Grass': { ...plume, reach: 0.24, open: 0.42, spikelet: [0.09, 0.0062], line: 0.004, lean: 0.75, pale: 0.55, glow: 1.4, nodes: 18, heads: 0.75 },
  'Common Reed': { ...plume, nodes: 14, whorl: 3, reach: 0.52, taper: 0.55, shape: 'cone', open: 0.5, close: 0.25, sag: 0.55, nod: 0.3, oneSided: 0.5, grains: 7, from: 0.2, spikelet: [0.042, 0.0034], line: 0.0014, length: 0.21, pale: 0, glow: 1.1 },
  'Cogon Grass': { cylinder: 0.0062, rows: 150, bristles: 2, bristle: [0.013, 0.0006], core: 0.97, length: 0.15, tall: [0.74, 1], lean: 1.9, nod: 0.12, line: 0.0006, pale: 1, glow: 1.75, heads: 0.85 },
  'Ichu Grass': { ...plume, nodes: 20, whorl: 2, reach: 0.22, open: 0.3, nod: 0.25, sag: 0.3, grains: 3, spikelet: [0.014, 0.0011], hairs: 1, hair: [0.028, 0.0005], line: 0.0005, lean: 0.55, pale: 0.35 },
  'Himalayan Fairy Grass': { ...plume, nodes: 5, whorl: 4, last: 0.4, reach: 0.72, taper: 0.2, shape: 'cone', open: 0.5, close: 0.3, sag: 0.6, nod: 0.3, oneSided: 0.3, grains: 10, from: 0.1, spikelet: [0.019, 0.0017], line: 0.0008, sweep: 0.06, pale: 0, heads: 0.75 },
  // Silky finger-like racemes from a short axis
  'Chinese Silver Grass': { ...plume, nodes: 5, whorl: 3, last: 0.34, reach: 0.86, taper: 0.2, shape: 'cone', open: 0.52, close: 0.18, sag: 0.42, nod: 0.16, oneSided: 0.15, grains: 15, from: 0.06, spikelet: [0.03, 0.0026], loose: 0.3, line: 0.0015, pale: 0.15, glow: 1.25, leaves: 1 },
  'Amur Silvergrass': { ...plume, nodes: 6, whorl: 3, last: 0.4, reach: 0.72, taper: 0.2, shape: 'cone', open: 0.42, close: 0.15, sag: 0.5, nod: 0.3, oneSided: 0.4, grains: 9, from: 0.05, spikelet: [0.05, 0.0046], line: 0.0022, glow: 1.5, length: 0.19, pale: 0.75, loose: 0.3, tall: [0.84, 1] },
  'Silver Beardgrass': { ...plume, nodes: 7, whorl: 2, last: 0.6, reach: 0.42, taper: 0.4, shape: 'cone', open: 0.32, close: 0.12, sag: 0.05, nod: 0.05, grains: 7, from: 0.1, spikelet: [0.008, 0.0009], hairs: 1, hair: [0.015, 0.0007], line: 0.0005, length: 0.14, pale: 0.5 },
  // Smooth racemes lined with spikelets
  'Big Bluestem': { ...fingers, whorl: 4, reach: 0.92, open: 0.42, grains: 19, spikelet: [0.017, 0.0029], awns: 1, awn: [0.014, 0.0004], length: 0.1, tall: [0.84, 1], lean: 0.8, leaves: 2 },
  'Common Finger Grass': { ...fingers, nodes: 2, whorl: 5, last: 0.12, reach: 0.95, open: 0.62, close: 0.4, sag: 0.12, grains: 24, spikelet: [0.0075, 0.0011], length: 0.15, tall: [0.84, 1] },
  'Seashore Paspalum': { ...fingers, whorl: 2, reach: 1, open: 0.72, grains: 18, spikelet: [0.0042, 0.0011], length: 0.17, tall: [0.82, 1], line: 0.0005 },
  'Bahia Grass': { ...fingers, whorl: 2, reach: 1, open: 0.62, sag: 0.12, grains: 22, spikelet: [0.0048, 0.0011], length: 0.17, tall: [0.84, 1] },
  'Blanket Grass': { ...fingers, whorl: 3, reach: 1, open: 0.5, grains: 18, spikelet: [0.003, 0.0005], length: 0.22, tall: [0.84, 1], line: 0.0004 },
  Dallisgrass: { ...fingers, nodes: 5, whorl: 1, last: 0.8, reach: 0.44, taper: 0.25, open: 1.15, close: 0.8, sag: 0.55, nod: 0.35, grains: 22, spikelet: [0.0085, 0.0029], green: 0.3, length: 0.2, tall: [0.78, 1], line: 0.0008 },
  'Brownseed Paspalum': { ...fingers, nodes: 7, whorl: 1, last: 0.85, reach: 0.38, taper: 0.4, open: 0.95, close: 0.6, sag: 0.15, nod: 0.1, grains: 18, spikelet: [0.0052, 0.0014], length: 0.2 },
  'Paspalum fasciculatum': { ...fingers, nodes: 13, whorl: 1, last: 0.85, reach: 0.42, taper: 0.55, open: 0.8, close: 0.4, sag: 0.12, nod: 0.15, grains: 16, spikelet: [0.0075, 0.0017], length: 0.16 },
  'Water Paspalum': { ...fingers, nodes: 11, whorl: 2, last: 0.95, reach: 0.4, taper: 0.5, open: 1.05, close: 0.6, sag: 0.05, grains: 5, spikelet: [0.0075, 0.0011], length: 0.2, tall: [0.8, 1], line: 0.0006 },
  'Blue Grama': { ...fingers, whorl: 1, last: 0, reach: 1, open: 1.25, sag: -0.3, grains: 40, from: 0.02, ranks: 0, comb: 1, spikelet: [0.0085, 0.0011], solid: false, hairs: 1, hair: [0.006, 0.0004], length: 0.13, tall: [0.86, 1], line: 0.0006 },
  'Echinolaena inflexa': { ...fingers, whorl: 1, last: 0, reach: 1, open: 1.7, sag: 0.15, grains: 14, from: 0.05, ranks: 0, comb: 0.45, spikelet: [0.0125, 0.002], solid: true, hairs: 2, hair: [0.006, 0.0004], length: 0.085, tall: [0.8, 1], pale: 0.1 },
  // Loose panicles with long awns
  'Purple Needlegrass': { ...needles, nodes: 6, reach: 0.46, nod: 0.5, sag: 0.5, spikelet: [0.02, 0.0024], length: 0.26, tall: [0.66, 1], awn: [0.075, 0.00055], knee: 0.35, stream: 0.3, pale: 0.08 },
  'Chilean Needle Grass': { ...needles, nodes: 7, reach: 0.34, nod: 0.45, spikelet: [0.02, 0.0022], length: 0.25, awn: [0.07, 0.00055], knee: 0.35, stream: 0.3, open: 0.45, pale: 0.2 },
  'Chinese Feather Grass': { ...needles, nodes: 6, whorl: 2, reach: 0.3, open: 0.24, grains: 2, spikelet: [0.03, 0.0014], awn: [0.2, 0.0005], knee: 0.35, sweep: 0.06, stream: 0.5, length: 0.24, pale: 0.35 },
  'Black Speargrass': { ...fingers, whorl: 1, last: 0, reach: 0.42, open: 0.06, sag: 0, grains: 14, spikelet: [0.012, 0.0014], awns: 1, awn: [0.075, 0.0005], knee: 0.6, flare: 0.35, stream: 0.4, length: 0.17, dark: 0.7 },
  'Spear Beardgrass': { ...fingers, whorl: 1, last: 0, reach: 0.6, open: 0.05, sag: 0.05, grains: 26, spikelet: [0.015, 0.002], awns: 1, awn: [0.07, 0.0007], knee: 0.35, flare: 0.3, stream: 0.3, length: 0.19, tall: [0.84, 1], lean: 0.75, pale: 0.12, leaves: 2 },
  'Esparto Grass': { ...needles, nodes: 17, whorl: 3, reach: 0.24, taper: 0.4, open: 0.18, close: 0.1, sag: 0, nod: 0.05, grains: 3, from: 0.2, twig: 0, loose: 0.12, spikelet: [0.028, 0.0017], awn: [0.045, 0.0004], knee: 0.2, length: 0.27, tall: [0.86, 1], lean: 0.5, line: 0.0008 },
  'Giant Feather Grass': { ...needles, nodes: 9, whorl: 3, reach: 0.44, open: 0.9, close: 0.45, sag: 0.35, nod: 0.25, grains: 4, from: 0.35, twig: 0.16, hang: 1.1, spikelet: [0.032, 0.0042], awn: [0.07, 0.0006], knee: 0, tall: [0.82, 1], length: 0.23, line: 0.0008, pale: 0.12, lean: 0.75 },
  Wiregrass: { ...threeAwns, nodes: 14, whorl: 2, grains: 2, heads: 0.85, length: 0.3, tall: [0.8, 1], reach: 0.06, open: 0.25, nod: 0.1, spikelet: [0.012, 0.0011], awn: [0.02, 0.0004] },
  'Aristida laevis': { ...threeAwns, nodes: 18, reach: 0.12, open: 0.2, spikelet: [0.013, 0.001], awn: [0.028, 0.00034], length: 0.28 },
  'Aristida rufescens': { ...threeAwns, nodes: 11, reach: 0.34, open: 0.36, grains: 4, awn: [0.03, 0.0004], spikelet: [0.012, 0.0011], length: 0.24 },
  Cheatgrass: { ...needles, nodes: 8, whorl: 2, reach: 0.44, taper: 0.4, open: 0.9, close: 0.5, sag: 1.15, nod: 0.62, oneSided: 0.55, grains: 2, from: 0.68, twig: 0.12, hang: 1.4, spikelet: [0.017, 0.0022], awns: 3, awn: [0.013, 0.0003], knee: 0, flare: 0.16, length: 0.25, tall: [0.72, 1.04], heads: 0.8, pale: 0.15 },
  'Canada Wild Rye': { ...needles, nodes: 26, whorl: 3, reach: 0.045, taper: 0.4, open: 0.5, close: 0.3, sag: 0, nod: 0.75, grains: 1, from: 0.6, twig: 0, spikelet: [0.02, 0.0036], awns: 2, awn: [0.034, 0.0006], knee: 0.5, flare: 0.3, loose: 0.3, length: 0.19, tall: [0.74, 1.04], pale: 0.15, green: 0.2 },
  'Bottlebrush Grass': { ...needles, nodes: 15, whorl: 3, reach: 0.02, taper: 0, open: 1.25, close: 1.05, sag: 0, nod: 0.05, grains: 1, twig: 0, spikelet: [0.015, 0.0024], solid: true, awns: 2, awn: [0.028, 0.0008], knee: 0, flare: 0.14, loose: 0.15, length: 0.16, pale: 0.1, line: 0.001 },
  'Wallaby Grass': { ...needles, nodes: 9, whorl: 2, reach: 0.2, taper: 0.6, open: 0.35, close: 0.15, sag: 0, nod: 0.05, grains: 2, twig: 0, spikelet: [0.012, 0.0022], awns: 1, awn: [0.009, 0.0003], knee: 0, hairs: 4, hair: [0.009, 0.0009], length: 0.15, pale: 0.35, glow: 1.2 },
  'False Brome': { ...needles, nodes: 9, whorl: 1, reach: 0.03, taper: 0, open: 0.4, close: 0.2, sag: 0, nod: 0.42, grains: 1, from: 0.5, twig: 0, alternate: true, spikelet: [0.031, 0.0021], solid: true, awns: 2, awn: [0.011, 0.0003], knee: 0, flare: 0.1, length: 0.2, tall: [0.74, 1.02], lean: 0.75, pale: 0.05, green: 0.2 },
  'California Oatgrass': { ...needles, nodes: 4, whorl: 1, reach: 0.38, taper: 0.3, open: 0.7, close: 0.2, sag: 0, nod: 0.05, grains: 1, from: 0.7, twig: 0, spikelet: [0.019, 0.0036], solid: true, awns: 2, awn: [0.012, 0.0004], knee: 0.6, flare: 0.25, length: 0.13, tall: [0.8, 1], pale: 0.25 },
  'Weeping Grass': { ...needles, nodes: 13, whorl: 1, reach: 0.12, taper: 0.4, open: 0.4, sag: 0.5, nod: 0.5, grains: 2, hang: 0.4, spikelet: [0.012, 0.0009], awns: 2, awn: [0.013, 0.0002], knee: 0, flare: 0.1, length: 0.26, tall: [0.9, 1.04] },
  'Jaragua Grass': { ...needles, nodes: 5, whorl: 2, reach: 0.42, taper: 0.45, open: 0.4, close: 0.2, sag: 0.3, nod: 0.2, grains: 7, from: 0.62, twig: 0, ranks: 0.2, spikelet: [0.012, 0.0024], awn: [0.018, 0.0003], knee: 0.5, length: 0.27, line: 0.0006, leaves: 2 },
  // Fine open panicles
  'Pink Muhly': { ...mist, nodes: 13, whorl: 3, reach: 0.3, open: 0.85, close: 0.4, taper: 0.6, grains: 6, twig: 0.3, from: 0.15, spikelet: [0.0085, 0.0008], line: 0.00026, heads: 0.62, pale: 0.12, glow: 1.15, lean: 0.75 },
  'Tufted Hairgrass': { ...mist, nodes: 11, reach: 0.38, sag: 0.2, spikelet: [0.0065, 0.0009], line: 0.00028, heads: 0.85, pale: 0.1, lean: 0.8 },
  'Snow Tussock': { ...mist, nodes: 10, whorl: 2, reach: 0.4, open: 0.6, close: 0.3, sag: 0.4, nod: 0.4, grains: 5, twig: 0.14, spikelet: [0.013, 0.0021], line: 0.0005, length: 0.24, tall: [0.82, 1.02], lean: 1.1, pale: 0.1, heads: 1.5 },
  'Wavy Hair-grass': { ...mist, nodes: 9, whorl: 2, reach: 0.34, open: 0.7, spikelet: [0.0065, 0.0009], line: 0.00024, length: 0.27, heads: 0.85 },
  'Indian Ricegrass': { ...mist, nodes: 7, whorl: 2, reach: 0.6, open: 0.95, grains: 6, twig: 0.42, from: 0.45, spikelet: [0.0065, 0.0014], line: 0.0003, pale: 0.2 },
  Switchgrass: { ...mist, nodes: 10, whorl: 3, reach: 0.5, open: 0.8, taper: 0.75, grains: 5, twig: 0.2, spikelet: [0.0085, 0.0016], line: 0.0005, leaves: 2, heads: 0.85 },
  'Natal Grass': { ...mist, nodes: 8, whorl: 2, reach: 0.34, open: 0.5, sag: 0.25, nod: 0.12, grains: 5, twig: 0.14, spikelet: [0.0075, 0.0022], hairs: 2, hair: [0.0095, 0.0009], line: 0.0003, length: 0.19, pale: 0.12, heads: 0.8 },
  'Bristle-leaved Redtop': { ...mist, nodes: 8, whorl: 2, reach: 0.3, open: 0.42, nod: 0.22, sag: 0.2, grains: 5, twig: 0.12, spikelet: [0.0075, 0.0021], hairs: 2, hair: [0.0095, 0.0009], line: 0.0003, length: 0.17, tall: [0.8, 1], pale: 0.1, heads: 0.8 },
  'Molasses Grass': { ...mist, nodes: 12, whorl: 3, reach: 0.28, open: 0.5, close: 0.25, sag: 0.1, nod: 0.1, grains: 5, twig: 0.16, spikelet: [0.0052, 0.0011], awns: 1, awn: [0.012, 0.00018], knee: 0, line: 0.0003, length: 0.2, heads: 0.5, tall: [0.7, 1], dark: 0.12 },
  'Weeping Lovegrass': { ...mist, nodes: 12, whorl: 2, reach: 0.34, open: 0.6, close: 0.3, sag: 0.22, nod: 0.36, grains: 7, twig: 0.1, spikelet: [0.014, 0.0019], line: 0.00045, length: 0.29, tall: [0.8, 1.02], lean: 1.05, green: 0.6 },
  Stinkgrass: { ...mist, nodes: 8, whorl: 2, reach: 0.34, open: 0.8, close: 0.5, taper: 0.55, grains: 4, twig: 0.12, from: 0.35, spikelet: [0.011, 0.0021], scales: 3, line: 0.0003, length: 0.22, tall: [0.6, 1], pale: 0.05, heads: 0.85 },
  'Wood Millet': { ...mist, nodes: 7, whorl: 4, reach: 0.4, open: 1.15, close: 0.7, taper: 0.55, sag: 0.45, nod: 0.12, grains: 4, twig: 0.1, from: 0.5, hang: 0.5, spikelet: [0.011, 0.0027], line: 0.0006, green: 0.2, length: 0.27, tall: [0.86, 1] },
  'Frost Grass': { ...mist, nodes: 11, whorl: 3, reach: 0.4, open: 0.6, close: 0.3, grains: 5, twig: 0.06, spikelet: [0.014, 0.0022], hairs: 1, hair: [0.012, 0.0006], awns: 1, awn: [0.01, 0.0004], line: 0.0006, tall: [0.86, 1] },
  'Japanese Forest Grass': { ...mist, nodes: 5, whorl: 1, reach: 0.36, open: 0.6, nod: 0.3, grains: 3, twig: 0.1, spikelet: [0.012, 0.0012], line: 0.0003, length: 0.16, tall: [0.6, 0.8] },
  'Hawaiian Lovegrass': { ...mist, nodes: 15, whorl: 3, reach: 0.12, taper: 0.4, open: 0.45, close: 0.3, nod: 0.12, grains: 3, twig: 0.1, spikelet: [0.0095, 0.0018], line: 0.0004, heads: 0.75 },
  // Flat, overlapping scales on hanging threads
  'Northern Sea Oats': { nodes: 13, whorl: 1, reach: 0.17, taper: 0.35, open: 0.95, close: 0.7, sag: 1.1, nod: 0.75, alternate: true, grains: 1, from: 1, hang: 3, spikelet: [0.031, 0.0068], scales: 6, line: 0.0006, length: 0.27, tall: [0.74, 1.05], lean: 0.75, pale: 0.12 },
  'Quaking Grass': { nodes: 6, whorl: 2, reach: 0.46, taper: 0.55, open: 1.0, close: 0.5, sag: 0.1, nod: 0.1, grains: 2, from: 0.62, twig: 0.2, hang: 2.4, spikelet: [0.0105, 0.0029], scales: 4, heart: true, line: 0.0003, length: 0.24, pale: 0.12 },
  // One-sided flag of hanging spikes
  'Sideoats Grama': { nodes: 20, whorl: 1, first: 0.02, reach: 0.028, taper: 0.4, shape: 'even', open: 1.3, close: 1, oneSided: 1, sag: 0.4, nod: 0.28, grains: 2, from: 0.5, hang: 2.1, loose: 0.4, spikelet: [0.0125, 0.0021], solid: true, line: 0.0008, length: 0.26, tall: [0.86, 1.02], pale: 0.08, heads: 0.8 },
  // Dense cylinders
  'Alpine Timothy': { cylinder: 0.0056, rows: 125, scale: 0.8, bristle: [0.0062, 0.00034], bristles: 1, length: 0.07, tall: [0.72, 1], lean: 0.6, core: 0.62, stout: true, line: 0.0008, heads: 0.78 },
  'Common Bristle Grass': { cylinder: 0.0054, rows: 170, bristle: [0.0085, 0.00036], bristles: 2, length: 0.17, tall: [0.84, 1], nod: 0.12, core: 0.8, lean: 0.8, pale: 0.05 },
  'West Indian Marsh Grass': { cylinder: 0.0034, rows: 96, bristle: [0.0075, 0.0007], bristles: 1, length: 0.18, tall: [0.86, 1], nod: 0.08, core: 0.8 },
  'Pine Muhly': { ...mist, nodes: 24, whorl: 2, reach: 0.085, taper: 0.55, open: 0.3, close: 0.2, grains: 3, twig: 0.05, spikelet: [0.0105, 0.0011], line: 0.0004, length: 0.33, tall: [0.8, 1], lean: 0.72, pale: 0.28 },
  'Seashore Dropseed': { ...mist, nodes: 12, whorl: 2, reach: 0.08, taper: 0.5, open: 0.25, close: 0.15, grains: 3, twig: 0.05, spikelet: [0.0072, 0.0012], line: 0.0004, length: 0.19, tall: [0.8, 1], pale: 0.2 },
  // A round burr of long bracts that breaks off and blows along the dune
  'Beach Spinifex': { burr: 78, length: 0.19, tall: [0.8, 1], lean: 1.5, line: 0.0018, pale: 0.4 },
  // Small one-sided clusters along a thin stem, with sticky purple awns
  Basketgrass: { nodes: 7, whorl: 3, last: 0.95, reach: 0.045, taper: 0.4, open: 0.6, close: 0.4, oneSided: 0.6, grains: 1, spikelet: [0.0042, 0.0009], solid: true, awns: 1, awn: [0.0095, 0.0002], flare: 0.3, awnColour: '#8d3a4c', line: 0.0004, length: 0.27, tall: [0.8, 1] },
}

// Leafy shoots replace the basal tussock on canes, creepers and annuals whose
// leaves stand on the stems. `runner` spreads the shoots along rooting stolons.
//   shoots, tall, tilt   number, length range in plant heights, lean from upright
//   leaves, from, leaf   leaves per shoot, the first one, and [length, half width, droop]
//   angle                of the leaf to the stem; fan crowds them at the tip
//   old                  share of withered lower leaves; light brightens hairy ones
//   tufted               share of the basal leaves that remain
export const leafyShoots = {
  'Common Reed': { shoots: 17, tall: [0.66, 0.86], tilt: 0.06, leaves: 9, from: 0.2, leaf: [0.21, 0.0062, 0.3], angle: 0.72, stem: 0.0036, root: 0.34 },
  'Amur Silvergrass': { shoots: 27, tall: [0.5, 0.74], tilt: 0.09, leaves: 8, from: 0.1, leaf: [0.32, 0.0062, 0.75], angle: 0.62, stem: 0.0032, root: 0.36 },
  'Frost Grass': { shoots: 18, tall: [0.6, 0.82], tilt: 0.13, leaves: 7, from: 0.08, leaf: [0.25, 0.0085, 0.3], angle: 1.12, stem: 0.0026, root: 0.26 },
  'Kuma Bamboo': { shoots: 27, tall: [0.42, 0.84], tilt: 0.16, leaves: 7, from: 0.06, fan: true, leaf: [0.33, 0.023, 0.24], angle: 1.02, stem: 0.0028, root: 0.6, margin: '#fffbe6', shape: 0.45, light: 1.3 },
  Basketgrass: { shoots: 34, runner: 0.86, tall: [0.4, 0.68], tilt: 0.85, leaves: 7, from: 0.05, leaf: [0.25, 0.021, 0.3], angle: 1.1, stem: 0.0034, shape: 0.62, wave: 0.12 },
  'Seashore Paspalum': { shoots: 60, runner: 0.92, tall: [0.24, 0.52], tilt: 0.45, leaves: 7, from: 0.1, leaf: [0.34, 0.0075, 0.12], angle: 0.72, stem: 0.0052 },
  'Seashore Dropseed': { shoots: 38, runner: 0.88, tall: [0.42, 0.8], tilt: 0.16, leaves: 7, from: 0.1, leaf: [0.25, 0.0066, 0.08], angle: 0.72, stem: 0.003 },
  'Beach Spinifex': { shoots: 48, runner: 0.92, tuft: 4, tall: [0.1, 0.2], tilt: 0.5, leaves: 9, from: 0, leaf: [0.78, 0.0058, 0.5], angle: 0.5, stem: 0.005, ropes: 0.0036, shape: 0.26, light: 1.4, old: 0.06 },
  'Water Paspalum': { shoots: 26, runner: 0.92, tall: [0.4, 0.72], tilt: 0.45, leaves: 7, from: 0.16, leaf: [0.36, 0.0145, 0.4], angle: 0.9, stem: 0.0058, ropes: 0.0042 },
  'West Indian Marsh Grass': { shoots: 34, tall: [0.6, 0.86], tilt: 0.3, leaves: 7, from: 0.2, leaf: [0.27, 0.0135, 0.4], angle: 0.72, stem: 0.0052, root: 0.55 },
  'Echinolaena inflexa': { shoots: 52, tall: [0.42, 0.84], tilt: 0.42, leaves: 7, from: 0.12, leaf: [0.17, 0.0115, 0.12], angle: 0.95, stem: 0.0028, root: 0.62 },
  Stinkgrass: { shoots: 20, tall: [0.42, 0.8], tilt: 0.72, leaves: 4, from: 0.1, leaf: [0.3, 0.0068, 0.4], angle: 0.7, stem: 0.0034, root: 0.12, tufted: 0.35 },
  'Molasses Grass': { shoots: 46, tall: [0.4, 0.78], tilt: 0.52, leaves: 6, from: 0.12, leaf: [0.21, 0.0072, 0.4], angle: 0.9, stem: 0.0022, root: 0.6, tufted: 0.25 },
  'Wood Millet': { shoots: 15, tall: [0.4, 0.7], tilt: 0.2, leaves: 4, from: 0.18, leaf: [0.3, 0.0076, 0.75], angle: 0.75, stem: 0.0026, root: 0.4, tufted: 0.42 },
  'Big Bluestem': { shoots: 12, tall: [0.42, 0.62], tilt: 0.12, leaves: 5, from: 0.1, leaf: [0.28, 0.0042, 0.8], angle: 0.6, stem: 0.0022, root: 0.3, tufted: 0.8 },
}

// Corrections to the shared tussock: number, width, height and arch of the leaves.
export const tussocks = {
  Cheatgrass: { count: 0.62, size: 0.42, rise: 0.8, root: 0.7 },
  'Japanese Forest Grass': { count: 2.6, size: 0.45, rise: 0.62, arch: 1.05, root: 1.35, push: 0.16, low: 3 },
  'Weeping Lovegrass': { size: 0.72, arch: 1.15 },
  'Wood Millet': { size: 0.5, arch: 1.5 },
  'Amur Silvergrass': { count: 0 },
  'Esparto Grass': { size: 0.75 },
  'Pine Muhly': { size: 0.8 },
  'Snow Tussock': { count: 1.15, size: 0.72, root: 0.9, arch: 0.85, low: 3 },
  'Alpine Timothy': { count: 0.92 },
  'Cogon Grass': { count: 0.72, size: 0.4, rise: 0.8, root: 4, arch: 1.5, upright: 0.5 },
  'Japanese Blood Grass': { count: 0.9, size: 0.48, rise: 0.98, root: 4, arch: 1.5, low: 9, upright: 0.35 },
  'Pampas Grass': { count: 1.25, size: 0.66, arch: 1.2 },
}

export function seedHead({ tube, bead, strip }, o, { base, axis, side, length, height, colour, stem, line, vary, rng }) {
  const metres = 1 / height
  const thin = Math.max(line, (o.line ?? 0.0005) * metres)
  const fine = (w) => Math.max(line * 0.8, w * metres)
  const around = frame(axis)
  const seed = colour.clone().lerp(cream, o.pale ?? 0).multiplyScalar((1 - 0.5 * (o.dark ?? 0)) * (line ? 1 : (o.glow ?? 1)))
  const silk = seed.clone().lerp(cream, 0.42)
  const awnColour = o.awnColour ? new Color(o.awnColour) : o.dark ? tint(seed, 0.55) : seed.clone().lerp(cream, 0.24)
  const nod = o.nod ?? 0
  const at = (t) =>
    offset(base, axis, length * t * (1 - 0.3 * nod * t))
      .addScaledVector(side, length * nod * 0.72 * t * t)
      .addScaledVector(up, -length * nod * 0.62 * t ** 3)

  function hair(from, dir, len, width, c) {
    strip([from, offset(from, dir, len)], [fine(width), fine(width) * 0.2], perpendicular(dir), c)
  }
  function perpendicular(dir) {
    return frame(dir)(Math.PI * 2 * rng())
  }

  function spikelet(pos, dir) {
    const [size, wide] = o.spikelet
    const len = size * metres * (0.85 + 0.3 * rng())
    const w = fine(wide)
    const c = tint(seed, vary(1.4))
    const tip = offset(pos, dir, len)
    if (o.silky) {
      hair(pos, dir, len, wide, c)
    } else if (o.scales) {
      // Two rows of keeled scales, folded over a shared flat midline.
      const plane = perpendicular(dir)
      const face = plane.clone().cross(dir)
      for (let j = 0; j < o.scales; j++) {
        const t = j / o.scales
        const root = offset(pos, dir, len * t * 0.78)
        const broad = o.heart ? 1 - 0.55 * t : 0.62 + 0.8 * t * (1 - t) - 0.25 * t
        for (const sign of [-1, 1]) {
          const reach = plane.clone().multiplyScalar(sign * w * broad)
          const middle = root.clone().add(reach).addScaledVector(dir, len * 0.16)
          const end = root.clone().addScaledVector(reach, o.heart ? 0.42 : 0.86).addScaledVector(dir, len * (o.heart ? 0.4 : 0.42))
          strip([offset(root, face, w * 0.12 * (1 - t)), middle, end], [w * 0.2, w * 0.52 * broad, w * 0.08], plane, tint(c, 0.78 + 0.34 * ((j + (sign > 0)) % 2)))
        }
      }
    } else if (o.solid && o.grains > 3) {
      // Pressed rows overlap, so that only the pointed half of each one shows.
      tube(offset(pos, dir, len * 0.1), tip, w, w * 0.14, c, 3)
    } else if (o.solid) {
      const mid = offset(pos, dir, len * 0.4)
      tube(pos, mid, w * 0.3, w, tint(c, 0.86), 3)
      tube(mid, tip, w, w * 0.12, c, 3)
    } else {
      const flat = perpendicular(dir)
      strip([pos, offset(pos, dir, len * 0.45), tip], [w * 0.25, w, w * 0.12], flat, c)
    }
    if (o.hairs) {
      const ring = frame(dir)
      for (let j = 0; j < o.hairs; j++) {
        const lean = offset(dir, ring(j * turn + 6 * rng()), 0.35 + 0.3 * rng()).normalize()
        hair(offset(pos, dir, len * 0.12), lean, o.hair[0] * metres * vary(1.2), o.hair[1], silk)
      }
    }
    if (o.awns) {
      const ring = frame(dir)
      const start = 6 * rng()
      for (let j = 0; j < o.awns; j++) {
        const ray = ring(start + (j * 2 * Math.PI) / o.awns)
        const lean = offset(dir, ray, (o.flare ?? 0.1) * vary()).normalize()
        const reach = o.awn[0] * metres * vary()
        const bend = o.knee ?? 0
        const elbow = offset(tip, lean, reach * (bend ? 0.38 : 0.5))
        const beyond = offset(lean, ray, bend)
        if (o.stream) beyond.addScaledVector(side, o.stream)
        const end = offset(elbow, beyond.normalize(), reach * (bend ? 0.62 : 0.5))
        const width = fine(o.awn[1])
        if (bend || o.stream) strip([tip, elbow, end], [width, width * 0.8, width * 0.2], perpendicular(lean), awnColour)
        else strip([tip, end], [width, width * 0.2], perpendicular(lean), awnColour)
      }
    }
  }

  if (o.burr) {
    const heart = offset(base, axis, length * 0.4)
    tube(base, heart, thin, thin, stem, 4)
    bead(heart, axis, length * 0.1, length * 0.1, seed, 5, 3)
    for (let j = 0; j < o.burr; j++) {
      const z = 1 - (2 * (j + 0.5)) / o.burr
      const ray = around(j * turn).multiplyScalar(Math.sqrt(1 - z * z)).addScaledVector(axis, z)
      const reach = length * 0.62 * vary(1.2)
      const flat = perpendicular(ray)
      const c = tint(seed, vary())
      strip([heart, offset(heart, ray, reach * 0.3), offset(heart, ray, reach)], [thin * 0.8, thin, thin * 0.16], flat, c)
    }
    return
  }

  if (o.cylinder) {
    // A solid core of packed spikelets under a coat of bristles.
    const wide = Math.max(o.cylinder * metres, line * 1.6)
    const steps = 7
    const profile = (t) => wide * (o.stout ? Math.sin(Math.PI * (0.13 + 0.77 * t)) ** 0.6 : Math.min(1, 0.55 + 4 * t, 0.35 + 3.2 * (1 - t)))
    for (let j = 0; j < steps; j++)
      tube(at(j / steps), at((j + 1) / steps), profile(j / steps) * 0.86, profile((j + 1) / steps) * 0.86, tint(seed, o.core), 7)
    for (let j = 0; j < o.rows; j++) {
      const t = (j + 0.5) / o.rows
      const ray = around(j * turn)
      const node = at(t)
      const grain = offset(node, ray, profile(t) * 0.8)
      const dir = offset(axis, ray, 0.75).normalize()
      const size = (o.scale ?? 1) * wide * 0.62 * Math.sqrt(170 / o.rows)
      const widths = o.scale ? [size * 0.5, size * 0.06] : [size * 0.2, size * 0.42, size * 0.06]
      const scale = o.scale ? [grain, offset(grain, dir, size * 1.5)] : [grain, offset(grain, dir, size * 0.7), offset(grain, dir, size * 1.5)]
      strip(scale, widths, around(j * turn + Math.PI / 2), tint(seed, vary(1.5)))
      for (let k = 0; k < o.bristles; k++)
        hair(grain, offset(axis, around(j * turn + k - 0.5), 0.9 + 0.3 * rng()).normalize(), o.bristle[0] * metres * vary(), o.bristle[1], silk)
    }
    return
  }

  const { nodes, whorl = 1, first = 0, last = 1, taper = 0.5, sag = 0, from = 0.3, loose = 0.2 } = o
  const close = o.close ?? o.open
  if (last > 0) {
    const steps = nod > 0.2 ? 6 : 3
    for (let j = 0; j < steps; j++) tube(at((last * j) / steps), at((last * (j + 1)) / steps), thin * (1.5 - (0.8 * j) / steps), thin * (1.5 - (0.8 * (j + 1)) / steps), stem, 3)
  }
  for (let i = 0; i < nodes; i++) {
    const t = first + (last - first) * (nodes > 1 ? i / (nodes - 1) : 1)
    const node = at(t)
    const ahead = nodes > 1 ? at(Math.min(1, t) + 0.02).sub(at(Math.min(1, t) - 0.02)).normalize() : axis
    const swell = o.shape === 'spindle' ? Math.sin(Math.PI * (0.16 + 0.76 * t)) ** 0.8 * (1 - taper * t) : o.shape === 'even' ? 1 - taper * t ** 6 : 1 - taper * t
    for (let k = 0; k < whorl; k++) {
      const spin = o.alternate ? i * Math.PI : i * turn + (k * 2 * Math.PI) / whorl + (rng() - 0.5) * 0.7
      const ray = o.alternate ? side.clone().cross(up).multiplyScalar(i % 2 ? 1 : -1).addScaledVector(side, 0.3).normalize() : around(spin)
      if (o.oneSided) ray.lerp(side, o.oneSided).normalize()
      const angle = (o.open + (close - o.open) * t) * vary(0.7)
      const reach = length * o.reach * swell * vary(0.9)
      const way = ahead.clone().multiplyScalar(Math.cos(angle)).addScaledVector(ray, Math.sin(angle)).normalize()
      const along = (u) => offset(node, way, reach * u).addScaledVector(up, -reach * sag * 0.6 * u * u)
      const across = way.clone().cross(ray)
      if (across.lengthSq() < 1e-6) across.copy(perpendicular(way))
      across.normalize()
      const bent = Math.abs(sag) > 0.1
      const path = bent ? (o.bends === 2 || reach * height < 0.12 ? [node, along(0.5), along(1)] : [node, along(0.33), along(0.67), along(1)]) : [node, along(1)]
      // Turn the ribbon at random so that it never shows its edge on one side only.
      const flat = across.clone().applyAxisAngle(way, Math.PI * rng())
      strip(path, path.map((_, j) => thin * (1 - (0.55 * j) / (path.length - 1))), flat, o.glow ? seed : stem)
      const under = up.clone().addScaledVector(way, -up.dot(way)).normalize().negate()
      for (let g = 0; g < o.grains; g++) {
        const u = o.grains === 1 ? 1 : from + ((1 - from) * (g + 1)) / o.grains
        const pos = along(u)
        const tangent = offset(way, up, -sag * 1.2 * u).normalize()
        let dir
        if (o.comb) dir = tangent.clone().multiplyScalar(0.55).addScaledVector(under, o.comb).addScaledVector(across, 0.16 * (g % 2 ? 1 : -1))
        else if (o.ranks) dir = tangent.clone().addScaledVector(frame(tangent)(g * 2.09 + spin), o.ranks)
        else {
          dir = tangent.clone().addScaledVector(frame(tangent)(g * turn + 6 * rng()), loose * (0.5 + rng()))
          if (o.twig && !o.solid && !o.scales && !o.awns && !o.hairs && !o.hang) {
            // On the finest heads a spikelet and its stalk share one tapering ribbon.
            const twig = dir.normalize()
            const stalk = reach * o.twig * (1.25 - 0.8 * u) * vary()
            const size = o.spikelet[0] * metres * vary()
            const wide = fine(o.spikelet[1])
            strip([pos, offset(pos, twig, stalk + size * 0.4), offset(pos, twig, stalk + size)], [thin * 0.5, wide, wide * 0.15], perpendicular(twig), tint(seed, vary(1.4)))
            continue
          }
          if (o.twig) {
            const twig = tangent.clone().addScaledVector(frame(tangent)(g * turn + 2 * rng()), 0.8).normalize()
            const stalk = reach * o.twig * (1.25 - 0.8 * u) * vary()
            strip([pos, offset(pos, twig, stalk)], [thin * 0.55, thin * 0.4], perpendicular(twig), stem)
            pos.addScaledVector(twig, stalk)
          }
        }
        if (o.hang) dir.addScaledVector(up, -o.hang)
        spikelet(pos, dir.normalize())
      }
    }
  }
}
