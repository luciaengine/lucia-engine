// Inflorescences of trees whose flowers or fruit define the species. Lengths
// inside a head are relative to each other; `size` is its longest side in
// leaf lengths. `per` counts heads per leafy shoot, `wood` per bearing limb.
// `outer` moves them from inner shoots to the surface of the crown. `far`
// overrides values in the reduced heads away from the inspected sprays.
// `bare` is the share of leaves held back while the tree flowers. A colour is
// given only where the recipe's tip colour describes new growth, not petals.
import { floweringShape } from './plants/catalog.js'
import { coastFlowers, coastFlowerOrgans } from './plants/countries/new-zealand/coast-models.js'
import { giantFlowers, giantFlowerOrgans } from './plants/countries/new-zealand/giants-models.js'
import { forestFlowers } from './plants/countries/new-zealand/forest-models.js'

const coral = {
  head: 'spike', kind: 'sabre', n: [15, 34], f: 0.5, r: 0.045, from: 0.32, lean: -0.25, leanTip: 1, taper: 0.2,
  shrink: 0.5, wide: 0.17, spin: Math.PI / 2, stemWidth: 0.02, stalk: '#7c5136', size: 1.5, per: 0.42, pose: 'up', bare: 0.78,
}
const ipe = {
  head: 'ball', kind: 'bell', n: [11, 17], f: 0.13, r: 0.17, stem: 0.24, cover: 0.86, long: 2.1, throat: 0.52, lip: 1.15,
  waist: 0.34, lobe: 0.8, size: 1.55, per: 0.85, pose: 'out', bare: 0.86, stalk: '#7c6137',
}
const cherry = {
  head: 'ball', kind: 'open', style: 'notch', wide: 0.45, n: [5, 6], f: 0.24, r: 0.42, stem: 0.06, cover: 0.62, cup: 0.32,
  stamens: [0, 9], stamen: 0.34, stamenSpread: 0.36, size: 0.72, per: 2.6, along: [0.12, 1], pose: 'out', bare: 0.72,
}
const cyme = {
  head: 'flat', kind: 'open', style: 'round', wide: 0.47, n: [11, 19], f: 0.15, r: 0.4, rise: 0.22, stem: 0.32, cup: 0.36,
  stamens: [0, 8], stamen: 0.5, stamenSpread: 0.5, anther: '#c9657e',
}
const salver = {
  kind: 'open', petals: 8, style: 'strap', wide: 0.25, cup: 0.12, curl: -0.25, tube: 0.72, bore: 0.075, tubeColour: '#c8d49a',
  boss: '#f0d06a', bossSize: 0.07, bossHeight: 0.2, stem: 0.02, size: 0.95, per: 0.42, pose: 'out', pale: 0.6, w: 0.5,
}
const bellflower = {
  kind: 'bell', f: 0.3, long: 2, throat: 0.8, lip: 1.02, waist: 0.6, lobe: 0.78, stem: 0.12, size: 0.62, per: 0.75, pose: 'hang', pale: 0.45,
}
const brides = {
  head: 'ball', kind: 'open', petals: 4, style: 'strap', wide: 0.24, tube: 1.3, bore: 0.09, n: [18, 34], f: 0.14, r: 0.13, cup: 0.05,
  stem: 0.24, cover: 0.62, stamens: [1, 1], stamen: 1.7, stamenSpread: 0.05, filament: '#ffffff', anther: '#f4f2d8', stamenWidth: 0.05,
  size: 0.95, per: 0.5, pose: 'out', pale: 0.7,
}
const magnolia = {
  kind: 'open', petals: 9, style: 'round', wide: 0.36, cup: 0.55, curl: -0.25, fold: 0.42, boss: '#cbb45f', bossSize: 0.09,
  bossHeight: 0.24, bossAt: 0.14, stem: 0.12, pale: 0.55, pose: 'out',
}
const chain = {
  head: 'spike', kind: 'pea', n: [15, 30], f: 0.13, r: 0.1, from: 0.14, lean: 0.1, leanTip: 0.5, shrink: 0.55, taper: 0.5,
  stemWidth: 0.009, pose: 'down', tilt: 0.15, spin: Math.PI,
}
const panicle = {
  head: 'cone', kind: 'open', n: [16, 34], f: 0.12, r: 0.27, from: 0.2, lean: 0.55, style: 'round', wide: 0.46, cup: 0.4, pose: 'up',
}
const froth = { kind: 'floret', style: 'round', wide: 0.42, cup: 0.3, f: 0.075 }
const golden = { kind: 'puff', hairs: [11, 40], hair: 0.17, core: 0.72 }

// prettier-ignore
const flowers = {
  // Magnolias and their relatives
  'Southern Magnolia': {...magnolia, size: 1.6, per: 0.3, boss: '#c9b14c', cup: .42},
  'Sweetbay Magnolia': {...magnolia, size: 0.95, per: 0.36, cup: .8, wide: .4, stem: 0.4},
  'Star Magnolia': {...magnolia, outer: .3, colour: '#fffaf6', petals: 11, whorls: 1, style: 'strap', wide: .15, cup: .3, curl: -.5, fold: .3, size: 1.7, per: 2.2, bare: 0.9, along: [.3, 1]},
  'Kobushi Magnolia': {...magnolia, colour: '#fffcf5', petals: 6, style: 'strap', wide: .23, cup: .42, curl: -.2, fold: .3, size: 1.25, per: 1.6, bare: .85, along: [.35, 1]},
  'Dove Tree': {kind: 'veil', face: 1.1, colour: '#fffef4', boss: '#5a2c2c', f: .6, stem: .3, size: 1.75, per: 0.75, along: [.35, 1], pose: 'hang', tilt: .25, light: 1.25},
  // Coral trees and other bird-pollinated legumes
  'Sacred Coral Tree': {...coral, bare: .86, size: 1.9, per: 0.6},
  'Erythrina velutina': {...coral, wide: .27, n: [9, 20], arch: 1.1, r: .06, per: 0.75, size: 1.45, bare: .74},
  'Mountain Immortelle': {...coral, n: [15, 30], f: .3, wide: .23, from: .4, size: 1.6, per: 0.8, lean: .1, bare: .8},
  'Swamp Immortelle': {...coral, colour: '#f0673c', tips: '#eb3919', n: [12, 26], f: .32, wide: .3, arch: .9, size: 1.6, per: 0.7, lean: .1, bare: .35},
  'Andean Coral Tree': {...coral, n: [17, 34], f: .24, wide: .22, from: .22, size: 1.9, per: 0.6, lean: .25, bare: .3},
  'Brazilian Coral Tree': {...coral, colour: '#cf1420', tips: '#f03222', n: [22, 36], f: .36, wide: .15, arch: .25, from: .3, lean: -.05, leanTip: 1.1, size: 1.63, per: 1.9, along: [.6, 1], outer: .5, bare: .5},
  'Flame of the Forest': {...coral, colour: '#f8611b', tips: '#f45a16', n: [10, 18], f: .36, far: {f: .46}, wide: .3, arch: 1.35, r: .07, from: .1, lean: .5, calyx: 0, size: 1, per: 4.2, along: [0, .85], wood: 7, pose: 'out', bare: .9},
  'Weeping Boer-bean': {head: 'ball', kind: 'open', colour: '#b3141f', petals: 5, style: 'round', wide: .4, cup: .85, n: [11, 20], f: .2, r: .24, stem: .16, cover: .9, stamens: [3, 8], stamen: 1.5, stamenSpread: .4, filament: '#c81e2c', size: 1.5, per: 0.42, wood: 2, pose: 'out'},
  'Yellow Delonix': {...cyme, petals: 5, style: 'claw', wide: .42, cup: .28, n: [5, 7], f: .24, r: .26, marked: '#fff2b0', stamens: [4, 9], stamen: 1.15, stamenSpread: .4, filament: '#d9a13a', anther: '#a4502a', size: 1.5, per: 0.95, pose: 'out', bare: .25},
  // Trumpets
  'Golden Trumpet Tree': {...ipe, stemWidth: .025, size: 1.35, per: 1.8, along: [0, .72]},
  'Yellow Ipê': ipe,
  'Handroanthus chrysanthus': ipe,
  'Pink Lapacho': {...ipe, colour: '#d24f9c', tips: '#ef80bc', eye: '#f0c85c', eyeReach: .3, per: 1.15, along: [.5, 1]},
  'Pink Trumpet Tree': {...ipe, colour: '#ea86c0', tips: '#f3a7c7', eye: '#f0cf70', eyeReach: .3, per: 1.25, along: [.5, 1], bare: .75},
  'Silver Trumpet Tree': {...ipe, bare: .8},
  Jacaranda: {...panicle, kind: 'bell', colour: '#8f7cf0', tips: '#9265e2', n: [13, 26], f: .085, r: .23, long: 2.5, throat: .72, lip: 1.2, lobe: .8, lean: -.1, leanTip: .7, size: 1.8, per: 1.1, along: [.6, 1], bare: 0.68},
  'Jacaranda copaia': {...panicle, kind: 'bell', colour: '#a08aec', tips: '#a383ed', n: [11, 34], f: 0.065, r: .24, long: 2.4, throat: .75, lip: 1.3, lobe: .8, lean: .2, leanTip: .9, size: 1.86, per: 0.85},
  'Empress Tree': {...panicle, kind: 'bell', colour: '#b592dc', n: [12, 30], f: .06, r: .16, long: 2.5, throat: .74, lip: 1.2, eye: '#f3e6f2', lean: -.1, size: 1.8, per: 0.8, bare: 0.78},
  'Northern Catalpa': {...panicle, kind: 'bell', colour: '#fffdf8', n: [8, 22], f: 0.15, r: .24, long: 1, throat: .85, lip: 1.25, lobe: 1, frill: 1.9, eye: '#f7e3a0', lean: .4, size: 1.65, per: 0.74, bare: .18, light: 1.25},
  'African Tulip Tree': {head: 'flat', kind: 'bell', colour: '#f0401a', n: [6, 11], f: .17, r: .3, rise: .1, stem: .42, long: 1.6, throat: .95, lip: 1.12, waist: .8, eye: '#e8801c', lobe: .55, lobeCup: .9, size: 1.15, per: 0.5, pose: 'up'},
  'Tree Fuchsia': {head: 'ball', kind: 'bell', colour: '#e4491f', n: [5, 9], f: .1, r: .28, stem: .05, cover: .8, long: 3.8, throat: .8, lip: 1, waist: .55, lobes: 0, size: 0.9, per: .5, wood: 5, pose: 'down'},
  'Illawarra Flame Tree': {...panicle, kind: 'bell', n: [14, 28], f: .085, r: .28, long: 1.25, throat: .95, lip: 1.02, waist: .8, lobe: .45, lean: -.3, leanTip: .5, far: {n: [11, 28], f: .1, long: 1.1}, size: 1.75, per: 1.75, along: [.1, 1], bare: .85},
  'Red Cinchona': {...panicle, kind: 'floret', f: .055, n: [30, 60], r: .28, style: 'point', wide: .3, tube: 0, size: 1.75, per: .6, lean: .7, outer: .8, light: 1.7},
  // South African shrubs and small trees
  'White Gardenia': {...salver, size: 1.55, per: 0.6},
  'Horned Gardenia': {...salver, petals: 6, wide: .34, style: 'round', tube: .5, per: 0.6, size: 1.45},
  'Bushveld Gardenia': {...salver, colour: '#fffdf2', petals: 7, wide: .4, style: 'round', tube: .6, per: 0.6, size: 1.45},
  'Bell Gardenia': {...bellflower, size: 1, per: 1},
  'Wild Gardenia': {kind: 'open', pale: .4, petals: 5, style: 'point', wide: .3, cup: .35, curl: -.5, tube: .6, bore: .2, eye: '#c98a80', clawAt: .25, f: .4, stem: .1, size: 1.6, per: 1.4, along: [.5, 1], pose: 'out', light: 1.35},
  'Snuff-box Tree': {kind: 'open', petals: 10, style: 'round', wide: .33, cup: .14, stamens: [18, 60], stamen: .3, stamenSpread: .34, filament: '#f0b428', anther: '#f5b81e', boss: '#eeb02a', bossSize: .14, stem: 0.3, pale: .7, size: 1.45, per: 0.6, pose: 'out'},
  "Weeping Bride's Bush": {...brides, size: 1.75, per: 2, n: [16, 34], f: 0.17, along: [.5, 1], pose: 'sun', outer: .85, bare: .2, light: 1.45},
  "Large-leaved Bride's Bush": {...brides, size: 1.9, per: 2.2, n: [16, 34], f: 0.17, along: [.5, 1], pose: 'sun', outer: .85, bare: .2, light: 1.45},
  "Cat's Whiskers Tree": {...brides, colour: '#fffdf4', petals: 5, tube: .7, n: [10, 30], f: .13, stamens: [2, 4], stamen: 2.1, stamenSpread: .6, anther: '#7a3a4c', size: 1.8, per: 0.75, light: 1.3},
  'Forest Elder': {head: 'flat', ...froth, colour: '#fffbe6', n: [62, 120], f: .058, r: .46, rise: .38, stem: .2, size: 1.9, per: 0.6, pose: 'out'},
  'Pompon Tree': {head: 'ball', kind: 'open', colour: '#ee9ac8', petals: 5, style: 'strap', wide: .22, tube: 1.1, bore: .1, n: [11, 32], f: 0.19, r: .13, stem: .16, cover: .78, size: 1.4, per: 0.62, along: [.7, 1], pose: 'out'},
  'Powder-puff Tree': {head: 'spike', kind: 'puff', colour: '#ffc9d3', n: [9, 14], hairs: [15, 34], hair: .055, core: .1, airy: true, boss: '#d98a92', anther: '#fff3e2', f: 0.16, r: .05, from: .12, taper: 0, shrink: .3, size: 2.9, per: 1.2, pose: 'down', tilt: .15, filament: '#ff9fb2'},
  'Hiccup Nut': {head: 'ball', kind: 'puff', colour: '#f0481f', n: [6, 13], hairs: [10, 26], hair: .1, core: .2, airy: true, hairCover: .7, f: .22, r: .26, stem: .22, cover: .85, size: 1.35, per: 0.7, pose: 'out'},
  'Carnival Ochna': {head: 'ball', kind: 'fruit', colour: '#1c1a1f', n: [3, 5], f: 0.1, r: .2, stem: .3, cover: .55, sides: [5, 9], sepals: '#d6291f', size: 0.95, per: 0.69, along: [.3, 1], pose: 'hang'},
  'Beacon Tree': {head: 'spike', kind: 'puff', colour: '#e52a18', n: [13, 30], hairs: [9, 18], hair: .085, core: .3, hairCover: .55, anther: '#a01c1c', f: .17, r: .1, from: .3, lean: .25, shrink: .3, taper: .1, size: 1.8, per: 0.6, pose: 'up', bare: .3},
  'Common Carissa': {head: 'ball', kind: 'open', colour: '#fffdf8', petals: 5, style: 'strap', wide: .27, tube: .8, tubeColour: '#eab6b4', n: [4, 9], f: 0.26, r: .16, stem: .2, cover: .6, size: 1.25, per: 0.72, along: [.4, 1], pose: 'out'},
  'Wild Pear': {...cyme, wide: .5, n: [12, 20], f: .17, r: .38, stem: .2, rise: .3, boss: '#f2c65a', bossSize: .13, far: {boss: undefined, f: .19}, pale: .6, size: 1.25, per: 2.9, along: [.05, 1], pose: 'out', bare: .93, light: 1.4},
  'Toad Tree': {head: 'flat', kind: 'open', colour: '#fffdf2', petals: 5, style: 'strap', wide: .28, curl: -.3, tube: .5, n: [5, 7], f: .21, r: .26, stem: .3, rise: .15, size: 1.25, per: 0.8, pose: 'out'},
  'Kei White Bauhinia': {head: 'flat', kind: 'open', colour: '#fffefa', petals: 5, style: 'claw', wide: .24, cup: .3, curl: -.4, n: [3, 4], f: .34, r: .2, stem: .22, rise: .16, stamens: [3, 6], stamen: .85, stamenSpread: .5, filament: '#f0d6dc', anther: '#a5525c', size: 1.42, per: .55, pose: 'out'},
  'Lemon Pistil-bush': {head: 'ball', kind: 'lipped', colour: '#fffdf4', eye: '#c98ab0', n: [4, 7], f: .34, r: .12, stem: .14, cover: .8, stalk: '#8fa45a', size: .82, per: 1.6, along: [.3, 1], pose: 'sun', outer: .7, light: 1.4},
  'Large-leaved Curry Bush': {head: 'flat', kind: 'open', colour: '#ffcf12', petals: 5, style: 'round', wide: .5, cup: .42, curl: -.2, n: [3, 4], f: .28, r: .2, stem: .22, rise: .14, stamens: [10, 30], stamen: .5, stamenSpread: .42, anther: '#f09a14', size: 1.29, per: .75, pose: 'out'},
  'Wild Laburnum': {...chain, colour: '#ffd21c', n: [14, 26], f: .14, size: 1.38, per: .75},
  'Cape Chestnut': {...panicle, petals: 5, style: 'strap', wide: .12, cup: .3, curl: -.95, n: [11, 20], f: .19, r: .23, stamens: [4, 7], stamen: .95, stamenSpread: .55, filament: '#fbd9e6', anther: '#8e3558', stamenWidth: .045, size: 1.6, per: 0.95},
  // Cherries, hawthorns, apples and pears
  'Cherry Bloom': {...cherry, whorls: 2, petals: 7, wide: .36, n: [5, 8], f: .23, r: .3, cover: .85, stem: .16, cup: .2, stamens: 0, pale: .25, size: 1.15, per: 1.7, pose: 'hang', bare: .78},
  'Japanese Cherry': {...cherry, size: 1.05, per: 3, pale: .2, bare: 0.86},
  'Fuji Cherry': {...cherry, size: 1.25, per: 2.2, pose: 'hang', eye: '#e58aa4', clawAt: .3, n: [3, 4], bare: 0.92},
  'Bird Cherry': {...chain, kind: 'open', style: 'round', wide: .46, colour: '#fffdf8', n: [12, 32], f: 0.12, r: .1, cup: .3, stamens: [0, 5], stamen: .4, far: {f: .18}, size: 1.9, per: 1, along: [.5, 1], pose: 'hang', outer: .8, bare: 0.45, light: 1.45},
  'Mahaleb Cherry': {...cyme, colour: '#fffef8', style: 'round', n: [6, 9], f: .19, r: .3, anther: '#f2d070', size: 1.5, per: 0.95, along: [.2, 1], pose: 'out', bare: .25},
  'European Crab Apple': {...cyme, colour: '#ffe9ec', eye: '#fff7f2', n: [5, 6], f: .25, r: .28, cup: .4, anther: '#f0c95c', size: 1.5, per: 1.1, along: [.2, 1], pose: 'out'},
  'Almond-leaved Pear': {...cyme, colour: '#fffdf8', n: [6, 9], f: .2, r: .32, anther: '#b04a62', size: 1.5, per: 0.72, along: [.2, 1], pose: 'out'},
  'Cherry Plum': {...cherry, colour: '#ffe3e8', eye: '#d9728c', n: [2, 3], stem: .04, r: .3, f: .26, size: 0.83, per: 2, bare: .3},
  'Midland Hawthorn': {...cyme, n: [7, 9], f: .2, size: 1.3, per: 1.65, along: [.3, 1], pose: 'out', pale: .85, outer: .6, bare: .35, light: 1.35},
  'Saw-Toothed Hawthorn': {...cyme, n: [8, 17], f: .18, size: 1.7, per: 1.35, along: [.3, 1], pose: 'out', pale: .85, bare: .35, light: 1.5},
  'Common Hawthorn': {...cyme, n: [8, 17], f: .18, size: 1.7, per: 1.5, along: [.3, 1], pose: 'out', pale: .85, bare: .35, light: 1.5},
  "Quince 'Vranja'": {kind: 'open', style: 'round', wide: .5, cup: .75, curl: -.3, fold: .35, eye: '#fff8f4', stamens: [5, 16], stamen: .42, stamenSpread: .24, stem: .1, pale: .15, size: 1.14, per: .85, along: [.45, 1], pose: 'out'},
  Serviceberry: {head: 'spike', kind: 'open', petals: 5, style: 'strap', wide: .23, cup: .22, curl: -.25, n: [9, 11], f: .27, r: .17, from: .16, lean: .25, leanTip: 1, taper: .3, shrink: .2, stamens: [0, 6], stamen: .25, anther: '#d9c06a', stalk: '#8f9a5c', bare: .4},
  // Ashes, dogwoods, elder
  'Manna Ash': {head: 'cone', ...froth, colour: '#fffbea', style: 'strap', wide: .2, n: [22, 110], f: 0.095, r: .34, from: .12, size: 1.7, per: 0.6, pose: 'out', light: 1.25},
  'Pacific Dogwood': {kind: 'open', petals: 5, style: 'round', wide: .37, cup: .1, fold: .12, boss: '#8f9d45', bossSize: .16, stem: .1, pale: .4, size: 1.35, per: 2.3, along: [.35, 1], pose: 'sun', outer: .85, bare: .3, light: 1.4},
  'Cornelian Cherry': {head: 'ball', kind: 'floret', petals: 4, style: 'point', wide: .3, n: [11, 22], f: .13, r: .26, stem: .16, cover: .86, size: 0.35, per: 4, along: [.05, 1], pose: 'out', bare: .94},
  'Black Elder': {head: 'flat', ...froth, n: [36, 110], f: 0.075, r: .46, rise: .12, stem: 0.6, pale: .35, size: 1.25, per: 0.75, pose: 'up'},
  'Japanese Pagoda Tree': {head: 'cone', kind: 'pea', colour: '#fbf6d6', n: [26, 46], f: .1, r: .27, from: .12, lean: .3, wide: .5, far: {kind: 'floret', n: 22, f: .066}, size: 1.3, per: .6, pose: 'up', outer: .85, light: 1.4},
  // Hanging chains
  'Indian Laburnum': {...chain, kind: 'open', colour: '#ffd620', style: 'round', wide: .43, cup: .3, n: [13, 26], f: .1, r: .13, stamens: [2, 5], stamen: .8, stamenSpread: .25, filament: '#f7cf3a', anther: '#a8752a', size: 1.35, per: .9, along: [.3, 1], bare: .45},
  'Black Locust': {...chain, colour: '#fffdf5', eye: '#e9e6a0', n: [13, 32], f: .18, r: .09, size: 2, per: 1.2, along: [.4, 1], bare: .35, light: 1.3},
  Kōwhai: {head: 'ball', kind: 'bell', colour: '#fccb16', n: [5, 8], f: .12, r: .26, stem: .1, cover: .7, long: 3, throat: .75, lip: .8, waist: .6, lobe: .5, lobeCup: 1.1, size: 0.85, per: 1, along: [.3, 1], pose: 'down', bare: .35},
  'Japanese Snowbell': {kind: 'bell', colour: '#fffefa', f: .3, long: 1, throat: .9, lip: 1.15, waist: .7, lobe: .85, lobeCup: .7, boss: '#f2bc3c', stem: .45, stalk: '#87a25c', size: 0.95, per: 1.8, along: [.12, 1], pose: 'down', light: 1.35},
  'Japanese Stewartia': {kind: 'open', colour: '#fffdf6', petals: 5, style: 'round', wide: .5, cup: .48, curl: -.2, fold: .3, stamens: [14, 44], stamen: .36, stamenSpread: .28, filament: '#fdf6dc', anther: '#f1ae26', stem: 0.3, size: 1.35, per: 0.7, along: [.4, 1], pose: 'out'},
  'Golden Rain Tree': {head: 'cone', kind: 'floret', colour: '#ffda1e', petals: 4, style: 'strap', wide: .26, eye: '#e0561a', clawAt: .22, far: {eye: undefined, petals: 5, n: 22}, n: [28, 90], f: 0.072, r: .3, from: .1, size: 1.8, per: 0.6, pose: 'up'},
  'Judas Tree': {head: 'ball', kind: 'pea', colour: '#e0549f', n: [5, 9], f: .3, r: .2, stem: .08, cover: .85, size: 1.2, per: 3, wood: 6, along: [.05, 1], pose: 'out', bare: 0.9},
  'Orchid Tree': {kind: 'open', colour: '#f6b9dc', petals: 5, style: 'round', wide: 0.36, cup: .3, curl: -.3, marked: '#c43c8e', stamens: [3, 5], stamen: .72, stamenSpread: .16, filament: '#fbd8ea', anther: '#c98a6a', stamenWidth: .025, stem: .08, size: 1.3, per: 1.1, along: [.4, 1], pose: 'out', bare: 0.62},
  // Brushes, puffs and cones
  'Firewood Banksia': {head: 'spike', kind: 'puff', solid: 'acorn', colour: '#d8495a', tips: '#d24350', core0: '#c23a48', core1: '#e6b9b0', n: [30, 130], hairs: [2, 3], hair: 0.1, hairCover: .4, f: .15, r: .22, from: 0.3, taper: .55, shrink: .25, lean: .25, stemWidth: .03, size: 1.15, per: 0.42, pose: 'up'},
  'Coast Banksia': {head: 'spike', kind: 'puff', solid: 'cylinder', colour: '#f1e08e', tips: '#f4e4a6', core0: '#cbb95a', core1: '#dcd07c', n: [36, 140], hairs: [2, 3], hair: 0.09, hairCover: .4, f: .15, r: .18, from: 0.28, taper: .1, shrink: .1, lean: .2, stemWidth: .03, size: 1.15, per: 0.45, pose: 'up'},
  'Old Man Banksia': {head: 'spike', kind: 'puff', solid: 'cylinder', colour: '#d9d2a4', core0: '#9a8f5a', core1: '#b7b48c', n: [36, 140], hairs: [2, 3], hair: 0.09, hairCover: .4, f: .15, r: .2, from: 0.28, taper: .1, shrink: .1, lean: .2, stemWidth: .03, size: 1.1, per: 0.36, pose: 'up'},
  'Malay Apple': {kind: 'puff', colour: '#f02a8c', light: 1.4, hairs: [22, 56], hair: 0.055, core: .1, hairCover: .8, f: .5, stem: .1, anther: '#ff6cb6', size: 1.7, per: 0.4, wood: 8, pose: 'out', along: [0.05, 0.5]},
  Nance: {head: 'spike', kind: 'open', petals: 5, style: 'claw', wide: .46, cup: .4, n: [12, 24], f: .16, r: .13, from: .2, lean: .35, leanTip: 1, colour: '#ffc21f', tips: '#ffb327', boss: '#e08a1e', bossSize: .2, size: 1.4, per: 0.8, pose: 'up'},
  'Vochysia divergens': {head: 'spike', kind: 'floret', colour: '#ffcb1c', tips: '#f2c832', petals: 4, style: 'strap', wide: .24, n: [42, 84], f: .1, r: .09, from: .12, lean: .3, shrink: .5, taper: .4, size: 1.76, per: .95, pose: 'up'},
  'Silky Oak': {head: 'spike', kind: 'puff', colour: '#f39a1c', n: [14, 30], hairs: [5, 9], hair: .11, hairCover: .35, anther: '#ffc23a', f: .19, r: .02, from: .14, lean: .85, taper: 0, shrink: .2, size: 1.5, per: .85, pose: 'sun', outer: .85, light: 1.4},
  'Chinese Fringetree': {head: 'cone', kind: 'open', petals: 4, style: 'strap', wide: .1, cup: .3, curl: -.5, n: [16, 30], f: .24, r: .28, from: .14, lean: .35, pale: .4, far: {notch: .17, f: .29, n: 20}, size: 1.47, per: 1.7, pose: 'out', bare: 0.35, light: 1.35},
  'Golden Wattle': {...golden, head: 'spike', n: [8, 12], hairs: [0, 40], f: .13, r: .15, from: .16, taper: .2, shrink: .1, size: 1.35, per: 2.6, along: [.2, 1], pose: 'out', bare: .4, light: 1.15},
  'Silver Wattle': {...golden, head: 'cone', kind: 'fruit', colour: '#ffd92e', n: [17, 42], sides: [4, 5], f: 0.04, r: .2, shade: .9, stemWidth: .006, from: .1, far: {f: .054}, size: 1.2, per: 1.24, outer: .85, along: [.3, 1], pose: 'out', bare: .4, light: 1.15},
  'Vachellia caven': {...golden, kind: 'puff', hairs: [14, 150], f: .4, stem: .24, size: 0.68, per: 3.6, along: [.05, 1], pose: 'out', hair: 0.075, core: 0.84},
  'Vachellia macracantha': {...golden, kind: 'puff', hairs: [14, 150], f: .4, stem: .34, size: 0.52, per: 3.6, along: [.05, 1], pose: 'out', hair: 0.075, core: 0.84},
  'Strawberry Snowball Tree': {head: 'ball', kind: 'open', colour: '#ec5a64', tips: '#dd3643', petals: 5, style: 'round', wide: .5, cup: .62, n: [20, 34], f: .16, r: .26, stem: .3, cover: .95, boss: '#ffe0a8', bossSize: .14, size: 0.99, per: .8, pose: 'down', tilt: .3, bare: .3},
  // Cerrado, Caatinga and Atlantic Forest trees
  Brazilwood: {...panicle, head: 'spike', petals: 5, style: 'claw', wide: .4, marked: '#d23a22', n: [13, 24], f: .16, r: .13, lean: .35, leanTip: 1, stamens: [0, 7], stamen: .5, size: 1.66, per: .6},
  'Cenostigma pyramidale': {...panicle, petals: 5, style: 'claw', wide: .42, n: [12, 22], f: .16, r: .2, marked: '#f08a1c', stamens: [2, 6], stamen: .6, size: 1.35, per: .6},
  'Leopard Tree': {...panicle, petals: 5, style: 'claw', wide: .44, n: [10, 18], f: .085, r: .2, far: {f: .18}, size: 1.25, per: 1.35, along: [.6, 1], outer: .85},
  'Golden Wonder Tree': {...panicle, petals: 5, style: 'round', wide: .4, cup: .5, n: [15, 28], f: .13, r: .22, stamens: [0, 5], stamen: .4, anther: '#c98a1c', size: 1.6, per: .75},
  'Bowdichia virgilioides': {...panicle, kind: 'pea', colour: '#8a63dc', tips: '#9672da', eye: '#efe2ff', n: [16, 30], f: .17, r: .27, size: 1.75, per: 1.5, bare: .9},
  'Purple Glory Tree': {...panicle, petals: 5, style: 'round', wide: .46, cup: .22, eye: '#f3def6', clawAt: .22, n: [6, 11], f: .25, r: .24, stamens: [3, 8], stamen: .52, stamenSpread: .4, filament: '#e5a8dd', anther: '#6d3b80', size: 1.51, per: 1.05},
  'Andesanthus lepidotus': {...panicle, petals: 5, style: 'round', wide: .46, cup: .22, eye: '#f3def6', clawAt: .22, n: [6, 11], f: .25, r: .24, stamens: [3, 8], stamen: .52, stamenSpread: .4, filament: '#e5a8dd', anther: '#6d3b80', size: 1.51, per: 1.05},
  'Pleroma mutabile': {...cyme, wide: .49, cup: .2, n: [4, 6], f: .27, r: .26, colour: '#e587da', tips: '#e587da', shades: ['#fffafd', '#f2a9dd', '#c653b4'], stamens: [3, 8], stamen: .4, stamenSpread: .35, filament: '#d98bc8', anther: '#8c4a86', size: 1.47, per: .9, pose: 'out'},
  'Kielmeyera coriacea': {...cyme, wide: .46, cup: .28, n: [4, 5], f: .27, r: .24, stamens: [16, 44], stamen: .4, stamenSpread: .32, filament: '#f6cf5c', anther: '#f2ae2c', pale: .55, size: 1.28, per: .7, pose: 'out'},
  'Hancornia speciosa': {...cyme, petals: 5, style: 'strap', wide: .15, cup: .12, curl: -.3, tube: 1.1, bore: .08, stamens: 0, n: [4, 6], f: .2, r: .12, rise: .1, stem: .2, pale: .4, size: 1.35, per: .45, pose: 'out'},
  'Qualea parviflora': {head: 'spike', kind: 'open', colour: '#a878d6', tips: '#a565b5', petals: 1, style: 'notch', wide: .95, cup: .15, eye: '#fff0c0', clawAt: .5, n: [6, 10], f: .33, r: .14, from: .15, lean: .3, stamens: [1, 2], stamen: .6, stamenSpread: .1, stamenWidth: .06, filament: '#fff0d2', size: 1.93, per: 1.4, pose: 'up'},
  'Buttercup Tree': {...cyme, colour: '#ffd21a', tips: '#ffb913', wide: .5, cup: .45, n: [4, 5], f: .27, r: .24, stamens: [14, 40], stamen: .4, stamenSpread: .3, anther: '#ef9d18', size: 1.26, per: .8, pose: 'out', bare: .8},
  'Sea Hibiscus': {kind: 'open', style: 'round', wide: .56, cup: .72, curl: -.3, fold: .25, eye: '#5a1226', clawAt: .38, boss: '#8a2438', bossSize: .06, bossHeight: .32, bossAt: .3, stem: 0.2, colour: '#ffdc3a', tips: '#ffe280', size: 1.35, per: .42, along: [.5, 1], pose: 'out'},
  // Fruit that names or identifies the tree
  'Coconut Palm': {head: 'ball', kind: 'fruit', profile: 'nut', colour: '#c9a03a', shades: ['#8fa03a', '#a9a83c', '#c09a3c'], shade: .6, n: [6, 8], f: .15, girth: .84, r: .27, stem: 0.4, cover: .8, stalk: '#b0a05a', stemWidth: .03, sides: [8, 12], size: 3.6, per: 0, apex: 8, apexAt: [.865, .91], pose: 'hang', light: 1.3},
  'Hanging Pod Tree': {kind: 'puff', colour: '#661a17', core: .9, hairs: [30, 520], hair: .13, anther: '#a8392c', light: 1, f: .052, stem: 1, stemWidth: .0045, stalk: '#5d4a2c', size: 2.9, per: .6, pose: 'plumb', tilt: 0},
  'Strawberry Tree': {head: 'ball', kind: 'fruit', colour: '#e2331c', shades: ['#e2331c', '#f0801e', '#c92516'], n: [3, 4], f: .16, r: .26, stem: .24, cover: .6, sides: [6, 12], ribs: 6, rib: .05, size: 0.85, per: .75, along: [.4, 1], pose: 'down'},
  Starfruit: {head: 'ball', kind: 'fruit', profile: 'star', colour: '#e9b51f', ribs: 5, rib: 0.38, sides: [10, 20], n: [2, 2], f: .32, girth: .58, r: .4, stem: .22, cover: .3, size: 0.95, per: 0.6, along: [.2, .9], pose: 'plumb', tilt: .2},
  Jaboticaba: {kind: 'fruit', colour: '#2a1730', f: .48, stem: 0, sides: [8, 10], boss: '#5b4152', bossSize: .14, size: 0.42, per: 0, trunk: 260, wood: 30, pose: 'out'},
  ...coastFlowers,
  ...giantFlowers,
  ...forestFlowers,
}
for (const [name, spec] of Object.entries(flowers)) flowers[name] = { size: 1, per: 0.5, pose: 'out', ...spec }

// Trees that carry flowers as a separate organ on a plain leaf profile, with
// the density, size and colour that count as the species' own.
const plain = [0.074, 0.43],
  showy = [0.22, 0.87]
export const flowerOrgans = {
  'Star Magnolia': [...showy, '#fff5de'],
  'Kobushi Magnolia': [...showy, '#fff5de'],
  'Dove Tree': [...showy, '#fff5de'],
  'Weeping Boer-bean': [...plain, '#d74025'],
  'Empress Tree': [...plain, '#ad79ce'],
  'Northern Catalpa': [...showy, '#fff5de'],
  'African Tulip Tree': [...showy, '#f68927'],
  'Tree Fuchsia': [...plain, '#d74025'],
  'Lemon Pistil-bush': [0.05, 0.42, '#fbfaf0'],
  'Japanese Pagoda Tree': [...plain, '#fff5de'],
  'Bird Cherry': [...plain, '#fff5de'],
  'Mahaleb Cherry': [...plain, '#fff5de'],
  'European Crab Apple': [...plain, '#f5a3b8'],
  'Almond-leaved Pear': [...plain, '#fff5de'],
  'Cherry Plum': [...plain, '#f5a3b8'],
  'Manna Ash': [...plain, '#fff5de'],
  'Indian Laburnum': [...showy, '#f7c538'],
  'Black Locust': [...plain, '#fff5de'],
  Kōwhai: [...plain, '#f7c538'],
  'Japanese Snowbell': [...plain, '#fff5de'],
  'Japanese Stewartia': [...plain, '#fff5de'],
  'Golden Rain Tree': [...plain, '#f7c538'],
  'Judas Tree': [...showy, '#f5a3b8'],
  'Orchid Tree': [0.198, 0.92, '#dd84b3'],
  'Malay Apple': [...plain, '#f5a3b8'],
  'Silky Oak': [...plain, '#f68927'],
  'Silver Wattle': [0.151, 0.543, '#f9d252'],
  ...coastFlowerOrgans,
  ...giantFlowerOrgans,
}
export const flowerSpecies = Object.keys(flowers)

// The recipe still decides whether anything is borne: another organ, "none",
// a foreign leaf profile or a calendar date all fall back to the older path.
export function treeFlower(p) {
  if (!Object.hasOwn(flowers, p.species) || p.asset || p.season) return null
  if (p.branchCards === 'single' || p.branchCards === 'crossed') return null
  const spec = flowers[p.species]
  const own = flowerOrgans[p.species]
  if ((p.organ ?? 'native') !== (own ? 'flower' : 'native')) return null
  if (!own && (!spec.colour || spec.tips) && !floweringShape(p.shape)) return null
  return spec
}

// An edited colour replaces every shade the species was given.
export function flowerColour(p, spec) {
  const own = flowerOrgans[p.species]
  if (own) return p.organColour === own[2] ? spec.colour : p.organColour
  return spec.tips ? (p.tips === spec.tips ? spec.colour : p.tips) : (spec.colour ?? p.tips)
}

// Frequency and size sliders act relative to the species' own values.
export function flowerScale(p) {
  const own = flowerOrgans[p.species]
  return own ? [p.organDensity / own[0], p.organSize / own[1]] : [1, 1]
}
