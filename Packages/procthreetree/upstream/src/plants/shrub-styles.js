import { coastShrubStyles, coastShrubLeaves, coastShrubHabits } from './countries/new-zealand/coast-models.js'

// Flowers and fruit of the shrubs. `cm` is the size of one flower, head or
// raceme, and `count` the number on a full plant of the native height.
// Everything else describes the drawing or how the cards are arranged.
const open = (cm, count, petals, look = {}) => ({ form: 'face', cm, count, petals, ...look })
const head = (cm, count, shape, look = {}) => ({ form: 'patch', cm, count, head: shape, ...look })
const spike = (cm, count, kind, look = {}) => ({ form: 'spike', cm, count, kind, ...look })
const raceme = (cm, count, kind, look = {}) => ({ form: 'spike', cm, count, kind, hang: 1, lean: 0.5, taper: 'loose', ...look })
const puff = (cm, count, look = {}) => ({ form: 'puff', cm, count, ...look })
const brush = (cm, count, look = {}) => ({ form: 'brush', cm, count, planes: 3, lean: 0.75, round: 0.1, ...look })
const panicle = (cm, count, look = {}) => ({ form: 'panicle', cm, count, planes: 3, lean: 0.3, round: 0.2, petals: 5, ...look })
// Separate berries: `cm` is the width of one, `n` the usual number together.
const beads = (cm, count, n, look = {}) => ({ form: 'bead', cm, count, n, ...look })
const tube = (cm, count, look = {}) => ({ form: 'tube', cm, count, ...look })
const lobes = (look) => ({ form: 'face', petals: 5, width: 0.46, tip: 'round', ...look })
const berry = (cm, count, look = {}) => ({ form: 'berry', cm, count, ...look })
const bunch = (cm, count, n, look = {}) => ({ form: 'berry', place: 'head', head: 'dome', cm, count, n, cards: 7, ...look })

const rose = { width: 0.52, tip: 'heart', pale: 0.45, stamens: 34, stamenLength: 0.3, eye: '#e2b838', eyeSize: 0.1, cup: 0.24 }
const rockrose = { width: 0.56, tip: 'crumple', stamens: 40, stamenLength: 0.24, anther: '#f2b51e', eye: '#d9a420', eyeSize: 0.1, cup: 0.18 }
const mallow = { width: 0.56, tip: 'crumple', cup: 0.3, column: 0.75 }
const column = { form: 'spike', kind: 'hair', w: 0.16, n: 60, hook: 0.05, pin: 0.05, foot: 0.4, axis: 0.05 }
const daisy = (n, eye) => ({ petals: n, width: 0.17, tip: 'strap', eye, eyeSize: 0.24, cup: 0.08 })
const viburnum = { petals: 5, width: 0.44, n: 26, eye: '#eadf9c', eyeSize: 0.16 }
const heath = { kind: 'bell', n: 16, w: 0.2, floret: 0.2, nod: 1 }
const pea = { kind: 'pea', w: 0.17, floret: 0.24, n: 30 }
const umbel = { loose: true, floret: 0.78, petals: 5, width: 0.25, n: 9, stamens: 7, stamenLength: 1.15, antherSize: 0.07, thread: '#ffffff', anther: '#c9a25a' }

export const shrubStyles = {
  // Classic shrubs
  'Blue Blossom': panicle(13.5, 560, { w: 0.36, branches: 11, forks: 3, floret: 0.082, width: 0.44, eye: '#e8e6a0', eyeSize: 0.18, stem: '#6a6f8c', tone: 1.6 }),
  'Hairpin Banksia': spike(12.5, 20, 'hair', { w: 0.21, n: 520, taper: 'blunt', hook: 0.03, hair: 0.0085, foot: 0.03, stem: '#a56a24', place: 'column', lean: 0.12, seat: 0.72, shade: 0.86, apart: 1.1, second: { form: 'puff', hairs: 90, hair: 0.022, coreSize: 0.8, beaded: true, pin: 0.03, anther: '#c96a1c' } }),
  'Common Heather': spike(5.4, 560, 'bell', { w: 0.15, n: 22, floret: 0.1, nod: -0.7, splay: 0.2, sided: true, lean: 0.55, young: 0.4, gapEvery: 7 }),
  'Satsuki Azalea': open(6.5, 165, 5, { width: 0.5, tip: 'round', throat: '#e23a72', pale: 0.1, stamens: 6, stamenLength: 0.62, thread: '#ffc4d5', anther: '#7a3148', cup: 0.3 }),
  'Bigleaf Hydrangea': head(19, 62, 'globe', { n: 13, gap: '#39549a', petals: 4, width: 0.56, pale: 0.35, eye: '#e9efff', eyeSize: 0.1, cards: 12, rise: 0.8, lift: 0.1, apart: 0.8 }),
  Rosemary: { along: 4, ...open(2.5, 1100, 4, { width: 0.4, tip: 'notch', eye: '#eef0ff', eyeSize: 0.14, cup: 0.2 }) },
  Mānuka: { along: 3, ...open(3.4, 640, 5, { width: 0.47, throat: '#a51d4b', eye: '#5b1c2b', eyeSize: 0.24, stamens: 18, stamenLength: 0.42, thread: '#ffd7e6', cup: 0.1 }) },
  Oleander: { ...open(6, 52, 5, { width: 0.5, throat: '#c93460', stamens: 0, eye: '#ffd6dd', eyeSize: 0.12, cup: 0.22 }), n1: 5 },
  'Japanese Spirea': head(8, 92, 'flat', { n: 42, petals: 5, width: 0.42, stamens: 5, stamenLength: 1.2, antherSize: 0.13, thread: '#ffd9ea', anther: '#ffe9f2', cards: 6, depth: 0.34 }),
  'King Protea': { form: 'bracts', place: 'goblet', cm: 27, count: 26, n: 3, width: 0.24, w: 0.3, pale: 0.12, rows: 3, cards: 9, open: 1.5, lift: 0.05, apart: 0.8, dome: 0.5,
    second: { form: 'silk', colour: '#fffaf6', base: '#e9cfd6', w: 0.42 } },
  'Labrador Tea': head(4.1, 110, 'dome', { ...umbel, cards: 5 }),
  Buttonbush: puff(7.4, 320, { hairs: 40, hair: 0.026, coreSize: 0.5, core: '#f4f0dc', beaded: true, ring: true, pin: 0.045, anther: '#e8c94a', lift: 0.75, tone: 1.6 }),
  'Princess Flower': open(8.5, 160, 5, { width: 0.56, tip: 'round', pale: 0.12, stamens: 9, stamenLength: 0.44, thread: '#c79af2', anther: '#5b1f8a', cup: 0.14 }),
  'Jungle Geranium': head(10, 54, 'dome', { n: 17, petals: 4, width: 0.32, tip: 'point', eye: '#ffb04a', eyeSize: 0.12, cards: 9, apart: 1 }),
  'Creosote Bush': open(2.6, 120, 5, { width: 0.34, eye: '#d9d49a', eyeSize: 0.18, stamens: 10, stamenLength: 0.36, cup: 0.12 }),
  'Sage-leaved Rockrose': open(5, 130, 5, rockrose),
  Brittlebush: { ...open(5, 100, 15, daisy(15, '#c98516')), lift: 3.4, rise: 1.3 },
  'Japanese Pieris': raceme(13, 105, 'bell', { ...heath, n1: 3, n: 20, floret: 0.105, w: 0.16, fan: 0.75 }),
  'Cape Honeysuckle': { ...tube(7, 120, { neck: 0.4, flare: 5, stamens: 4, lip: 0.2, w: 0.27, tone: 1.65 }), n1: 6, rise: 0.8, fan: 0.9, second: lobes({ width: 0.36, throat: '#c93a08', eye: '#8f2406', eyeSize: 0.14 }) },
  Leadplant: { ...spike(11, 62, 'fluff', { w: 0.105, n: 96, floret: 0.036, taper: 'cone', stem: '#6d5a72' }), n1: 5, leader: true, fan: 0.6, vary: 0.6, fresh: '#7a55b0' },
  'Western Gorse': { ...spike(2.3, 330, 'pea', { w: 0.42, n: 4, floret: 0.62, foot: 0.2, young: 0.1 }), along: 2 },
  'Coastal Rosemary': open(2.7, 200, 5, { width: 0.4, tip: 'notch', eye: '#c79ac8', eyeSize: 0.1, blotch: '#d8b7de', cup: 0.1 }),
  'Japanese Kerria': { ...open(5.6, 240, 5, { width: 0.52, tip: 'round', stamens: 26, stamenLength: 0.36, thread: '#ffd84a', anther: '#ffe88a', eye: '#e2a50a', cup: 0.16 }), along: 2 },
  'Red Sesbania': raceme(17, 82, 'pea', { w: 0.26, n: 15, floret: 0.2, young: 0.2 }),
  Salal: raceme(6, 120, 'bell', { ...heath, n: 7, floret: 0.2, w: 0.24, stem: '#c0564f', fresh: '#f6c3c0', lean: 1 }),
  'Mountain Laurel': head(12, 58, 'dome', { n: 10, petals: 5, width: 0.6, tip: 'round', pale: 0.5, eye: '#d5688a', eyeSize: 0.13, stamens: 10, stamenLength: 0.62, thread: '#f7e3e8', anther: '#a3365a', antherSize: 0.07, cards: 8 }),
  'Alpine Rose': { ...tube(3.4, 74, { neck: 0.5, flare: 2.6, lip: 0.14 }), n1: 6, fan: 0.9, rise: 0.8, second: lobes({ throat: '#b81f52', eye: '#8c1440', eyeSize: 0.12 }) },
  'Gum Rockrose': open(8.5, 72, 5, { ...rockrose, blotch: '#7b1535' }),
  'Panicle Hydrangea': head(17, 46, 'cone', { depth: 1.55, cards: 14, n: 13, petals: 4, width: 0.55, eye: '#dfe4b0', eyeSize: 0.09 }),
  'Sweet Bursaria': head(11, 150, 'cone', { depth: 1.25, cards: 7, n: 11, loose: true, floret: 0.8, petals: 5, width: 0.2, eye: '#cfc98a', eyeSize: 0.16 }),
  'Cerrado Powder Puff': brush(4.4, 60, { hairs: 42, inner: '#ffd9cf', pin: 0.045, anther: '#ffb48c', lift: 0.5 }),
  Chamise: spike(9, 260, '', { w: 0.18, n: 78, floret: 0.075, petals: 5, width: 0.44, taper: 'cone', eye: '#d9c88a', eyeSize: 0.3, lean: 0.5, gapEvery: 9, tone: 1.65 }),
  'Oakleaf Hydrangea': head(14, 34, 'cone', { depth: 1.9, cards: 14, n: 13, petals: 4, width: 0.56, eye: '#d9e3a8', eyeSize: 0.09, rise: 0.75 }),
  'Antelope Bitterbrush': { ...open(2.4, 380, 5, { width: 0.44, tip: 'round', eye: '#e8b832', eyeSize: 0.17, stamens: 18, stamenLength: 0.4, cup: 0.14 }), along: 2 },
  'Dog Rose': open(5.6, 105, 5, rose),
  'Spanish Broom': spike(17, 120, 'pea', { ...pea, n: 10, w: 0.21, floret: 0.25, foot: 0.22, lean: 0.12, rise: 1.6, stem: '#6f8f45' }),
  Myrtle: open(3.2, 330, 5, { width: 0.48, stamens: 60, stamenLength: 0.86, thread: '#fffdf2', anther: '#f0dc92', antherSize: 0.035, cup: 0.1 }),
  'Japanese Quince': { ...open(4.8, 230, 5, { width: 0.58, tip: 'round', pale: 0.12, stamens: 30, stamenLength: 0.36, thread: '#ffe6b0', anther: '#f4c33c', cup: 0.3 }), along: 2 },
  'Himalayan Honeysuckle': raceme(10, 82, 'bract', { w: 0.24, n: 26, floret: 0.2, tip: 'point', foot: 0.16, young: 0.35 }),
  'Coastal Wattle': { ...spike(9.5, 1500, 'fluff', { w: 0.14, n: 80, floret: 0.09, taper: 'cyl', foot: 0.05, lean: 1.1, tone: 1.7, shade: 0.9 }), along: 5 },
  'Golden Conebush': { form: 'bracts', place: 'goblet', cm: 10, count: 54, n: 1, width: 0.42, w: 0.21, tip: 'point', rows: 2, cards: 6, open: 0.66,
    second: { form: 'spike', kind: 'bract', colour: '#c9b43c', w: 0.5, n: 60, floret: 0.18, taper: 'round', scale: 0.34 } },
  'Wild Dagga': { form: 'puff', place: 'whorls', cm: 7.4, count: 46, n1: 3, hairs: 56, hair: 0.05, coreSize: 0.36, core: '#6d7a35', inner: '#d95d0c' },
  'Darwin’s Barberry': raceme(6, 230, 'bell', { ...heath, n: 14, floret: 0.16, w: 0.24, stem: '#b0552c' }),

  // Australian scrub, garden and dry country
  'Silky Emu Bush': { ...tube(4.8, 420, { neck: 0.5, flare: 3, lip: 0.16, w: 0.3, tone: 1.6 }), along: 2, rise: 0.25, lean: 1, second: lobes({ throat: '#6d4aa0', eye: '#4a2d78', eyeSize: 0.16 }) },
  'Native Fuchsia': { ...tube(5.8, 104, { neck: 0.62, flare: 5, w: 0.16, mouth: '#bcc65a', band: 0.72, stamens: 6, thread: '#e8e4b0', calyx: '#7d8a55', calyxLength: 0.22 }), hang: 1, lean: 0.25 },
  'White Correa': open(3.6, 210, 4, { width: 0.34, tip: 'point', stamens: 8, stamenLength: 0.52, thread: '#f4f2da', anther: '#d9a441', cup: 0.24 }),
  'Grey Spider Flower': { ...puff(6.5, 92, { hairs: 64, hair: 0.03, coreSize: 0.4, core: '#8c7b70', inner: '#a08d82', pin: 0.05, anther: '#5b433c', flat: false }), lift: 0.15, tone: 1.32 },
  'Sweet Mock Orange': { ...open(5.2, 130, 4, { width: 0.6, tip: 'round', stamens: 28, stamenLength: 0.34, thread: '#fff3bf', anther: '#f0c33a', eye: '#e8d98a', cup: 0.2 }), n1: 3 },
  'Cape Jasmine': open(8, 44, 6, { width: 0.46, layers: 3, tip: 'round', eye: '#efd98c', eyeSize: 0.07, cup: 0.2 }),
  'Glossy Abelia': { ...tube(5, 210, { neck: 0.34, flare: 4, lip: 0.16, calyx: '#b0655a', calyxLength: 0.5 }), n1: 3, rise: 0.5, lean: 0.8, second: lobes({ throat: '#e2a5b5', eye: '#c98a96', eyeSize: 0.12 }) },
  'Common Lilac': { ...head(17, 74, 'cone', { depth: 1.85, cards: 10, n: 24, petals: 4, width: 0.44, pale: 0.24, eye: '#8a5bb0', eyeSize: 0.1 }), rise: 1.8 },
  'Japanese Camellia': open(10.5, 105, 7, { width: 0.52, layers: 2, tip: 'notch', pale: 0.06, stamens: 44, stamenLength: 0.26, thread: '#ffe9a8', anther: '#f5c22c', antherSize: 0.05, eye: '#eab22a', eyeSize: 0.12, cup: 0.28 }),
  'Arrowwood Viburnum': head(15, 100, 'flat', { ...viburnum, n: 58, stamens: 5, stamenLength: 1.1, anther: '#efe3a5', cards: 4, depth: 0.16, rise: 0.75 }),
  'Red Flowering Currant': raceme(11, 170, 'tube', { w: 0.24, n: 27, floret: 0.19, mouth: '#ffd9e2', stem: '#8d3b4b', young: 0.35, lean: 0.7 }),
  'New Jersey Tea': panicle(7, 170, { w: 0.36, taper: 'round', foot: 0.34, branches: 11, forks: 3, floret: 0.075, width: 0.34, eye: '#efe7bd', eyeSize: 0.2, lift: 0.4, rise: 1.4, tone: 1.65 }),
  'Arizona Rosewood': head(13, 105, 'flat', { ...viburnum, n: 24, stamens: 6, stamenLength: 0.9, anther: '#e3cd82', cards: 6, depth: 0.5 }),
  'California Buckwheat': { ...head(3, 120, 'dome', { fresh: '#fff0f1', loose: true, floret: 0.95, n: 13, petals: 6, width: 0.34, eye: '#d2686a', eyeSize: 0.2, pale: 0.55, stamens: 5, stamenLength: 1.1, thread: '#ffffff', anther: '#c9606a', antherSize: 0.08, cards: 6, lift: 1.9 }), rise: 1.9 },
  'Texas Sage': { ...open(3.6, 260, 5, { width: 0.52, tip: 'round', throat: '#f0c5f0', eye: '#8e3f94', eyeSize: 0.1, cup: 0.34 }), along: 2 },
  'Rubber Rabbitbrush': head(6.5, 210, 'flat', { fresh: '#ffd92e', loose: true, floret: 0.95, n: 22, petals: 7, width: 0.2, tip: 'strap', stamens: 6, stamenLength: 1.05, thread: '#ffd83c', anther: '#fff0a0', antherSize: 0.09, cards: 6, depth: 0.7, tone: 1.75 }),
  'Black Sage': { form: 'patch', place: 'whorls', cm: 5, count: 88, n1: 3, pitch: 1.3, n: 22, petals: 3, width: 0.5, gap: '#6d5a78', eye: '#8b76a8', eyeSize: 0.2 },
  'California Flannelbush': open(8.5, 130, 5, { width: 0.55, tip: 'round', throat: '#d98208', stamens: 5, stamenLength: 0.34, thread: '#ffd23a', antherSize: 0.08, anther: '#d9780a', cup: 0.2 }),
  'Apache Plume': { ...open(3.4, 130, 5, { colour: '#fffdf8', width: 0.5, stamens: 22, stamenLength: 0.3, anther: '#e6c24a', cup: 0.2, lift: 0.4 }),
    fruit: brush(4.2, 280, { show: true, both: true, hairs: 26, hair: 0.035, feather: true, fan: 1.25, w: 0.7, inner: '#c9707e' }) },
  'Winter Heath': spike(2.2, 820, 'bell', { ...heath, w: 0.3, n: 11, floret: 0.2, nod: -0.8, splay: 0.2, lean: 0.6, fresh: '#e07ab0', sided: true, mouth: '#8f2454', young: 0.35, foot: 0.12 }),
  'Bog Rosemary': { ...tube(1.05, 90, { urn: true, w: 0.36, lip: 0.12, band: 0.86, mouth: '#fff3f7', stem: '#e08aa8' }), n1: 5, hang: 1, fan: 0.12, lean: 0.06, pedicel: 0.95, fresh: '#f7a5c2' },
  'Showy Honey Myrtle': puff(5.4, 480, { hairs: 44, hair: 0.028, coreSize: 0.5, core: '#c76bb4', fresh: '#e08ad0', pin: 0.034, anther: '#fff0c4', lift: 0.45 }),

  'Crimson Bottlebrush': spike(13, 78, 'hair', { w: 0.27, n: 260, taper: 'cyl', hook: 0.03, hair: 0.011, pin: 0.01, anther: '#ef9a5a', foot: 0.06, planes: 3, lean: 0.6, tone: 1.6 }),
  'Heath Banksia': spike(17, 50, 'hair', { w: 0.15, n: 520, taper: 'blunt', hook: 0.02, hair: 0.0085, foot: 0.03, stem: '#a5521c', place: 'column', lean: 0.2, seat: 0.85, shade: 0.86, apart: 1.1, second: { form: 'puff', hairs: 90, hair: 0.022, coreSize: 0.8, beaded: true, pin: 0.03, anther: '#a5421a' } }),
  'Scarlet Honey Myrtle': spike(8, 130, 'hair', { w: 0.3, n: 190, taper: 'cyl', hook: 0.04, hair: 0.013, pin: 0.012, anther: '#f6d26a', foot: 0.1, lean: 0.8, tone: 1.6 }),

  // Country collections
  Salmonberry: { ...open(5.5, 120, 5, { width: 0.4, tip: 'point', stamens: 24, stamenLength: 0.26, thread: '#f8d7c0', anther: '#e8cf9a', eye: '#d9a07a', cup: 0.3 }), rise: -0.1, fruit: berry(3.6, 60, { n: 16, show: true, both: true, colour: '#f5772e', w: 0.42 }) },
  'Fairy Duster': brush(3.5, 120, { hairs: 32, hair: 0.026, inner: '#fff2f2', pin: 0.05, anther: '#c7365e', lift: 0.4, tone: 1.6 }),
  'Hawaiian Hibiscus': open(11, 40, 5, { ...mallow, throat: '#ffd21a', blotch: '#8c1f2c', second: { ...column, colour: '#f7d24a' } }),
  'Saskatoon Serviceberry': spike(15, 420, '', { w: 0.42, n: 9, floret: 0.4, petals: 5, width: 0.22, tip: 'strap', stamens: 6, stamenLength: 0.24, eye: '#b9bd6a', eyeSize: 0.15, foot: 0.2, young: 0.1, rise: 0.7, lean: 0.7, stand: 1.2, planes: 3, tone: 1.8 }),
  'Dwarf Labrador Tea': head(3.5, 115, 'dome', { ...umbel, cards: 5 }),
  'White Arctic Heather': { ...tube(0.9, 130, { neck: 0.62, flare: 3, w: 0.44, lip: 0.3, stem: '#c0503c', calyx: '#c9b24a', calyxLength: 0.36 }), n1: 2, hang: 1, fan: 0.12, lean: 0.06, pedicel: 0.7 },
  'Mexican Bush Sage': spike(24, 60, 'fluff', { w: 0.085, n: 90, floret: 0.055, gapEvery: 10, lean: 0.6, young: 0.35 }),
  Poinsettia: { form: 'face', cm: 27, count: 38, petals: 7, layers: 3, width: 0.27, tip: 'point', eye: '#c9b83a', eyeSize: 0.09, florets: 14, cup: 0.12, rise: 0.75 },
  'Common Heath': { ...spike(17, 84, 'tube', { w: 0.12, n: 40, floret: 0.075, nod: 0, mouth: '#ffe1ea', taper: 'cyl', lean: 0.1, young: 0.2 }) },
  'Sunshine Wattle': { form: 'spike', kind: 'fluff', cm: 11, count: 170, w: 0.34, n: 16, floret: 0.14, taper: 'cone', foot: 0.25, lean: 0.7, planes: 2, stem: '#8a8f4a', young: 0.15 },
  'Japanese Rose': open(8.5, 66, 5, { ...rose, tip: 'crumple', width: 0.58, pale: 0.12 }),
  'Chinese Snowball': head(21, 46, 'globe', { n: 16, petals: 5, width: 0.5, eye: '#e6ecb8', eyeSize: 0.08, cards: 13, lift: 0.05 }),
  'Golden Bell': { ...open(4.6, 4200, 4, { width: 0.3, tip: 'strap', fresh: '#ffe21f', throat: '#f0a30a', eye: '#e08a08', eyeSize: 0.08, cup: 0.3, tone: 1.8 }), along: 9, rise: -0.15, hug: true, even: true },
  'Malabar Nut': spike(15, 80, 'bract', { w: 0.22, n: 40, floret: 0.17, taper: 'round', top: '#7d9a4a', tip: 'point', stem: '#5f7d3a' }),
  'Indian Barberry': raceme(8, 150, '', { w: 0.24, n: 17, floret: 0.14, petals: 6, width: 0.5, eye: '#e39a12', eyeSize: 0.26, stem: '#a8432e' }),
  'Indian Indigo': { ...spike(7.5, 330, 'pea', { w: 0.17, n: 16, floret: 0.15, taper: 'cone', lean: 0.8, rise: 1, fresh: '#f0608a', tone: 1.7 }), along: 2 },
  'Guelder Rose': { form: 'patch', head: 'flat', cm: 11, count: 84, rise: 0.5, n: 60, petals: 5, width: 0.4, bud: true, cards: 3, depth: 0.3, rays: 8,
    second: { form: 'face', petals: 5, width: 0.5, tip: 'round', eye: '#e9eec4', eyeSize: 0.08, colour: '#fffef8' } },
  'Bell Heather': { ...spike(3.8, 330, 'bell', { ...heath, w: 0.22, n: 22, floret: 0.13, nod: -0.75, splay: 0.4, gapEvery: 4, lean: 0.3, young: 0.2 }) },
  'Common Rock Rose': open(1.6, 105, 5, { ...rockrose, width: 0.54 }),
  'Brunfelsia uniflora': open(3.8, 170, 5, { width: 0.52, tip: 'round', eye: '#fff7e2', eyeSize: 0.11, cup: 0.06 }),
  'Brazilian Plume': { form: 'spike', kind: 'tube', cm: 17, count: 40, w: 0.33, n: 90, floret: 0.15, taper: 'round', nod: -0.72, splay: 0.75, mouth: '#ffc3d8', stem: '#6f8a45', foot: 0.05, planes: 3, lean: 0.12, young: 0.1 },
  'Wolf Apple': { ...open(9, 100, 5, { width: 0.52, tip: 'point', cup: 0.08, stamens: 0, eye: '#f7c81e', eyeSize: 0.17 }), fruit: berry(12, 30, { show: true, both: true, colour: '#a5bd58', gloss: 0.15 }) },
  'Cochlospermum regium': open(11, 34, 5, { width: 0.6, tip: 'heart', throat: '#f0a000', stamens: 46, stamenLength: 0.32, thread: '#f2a00c', anther: '#d2700a', cup: 0.26 }),
  'Baccharis dracunculifolia': head(5, 150, 'cone', { depth: 1.8, cards: 7, n: 26, petals: 7, width: 0.2, tip: 'strap' }),
  'Mimosa tenuiflora': spike(10, 260, 'fluff', { w: 0.1, n: 110, floret: 0.07, taper: 'cyl', foot: 0.06, lean: 0.35 }),
  'Croton blanchetianus': spike(12, 90, '', { w: 0.12, n: 60, floret: 0.06, petals: 5, width: 0.4, taper: 'cone' }),
  'Jatropha mollissima': head(7, 40, 'flat', { n: 14, petals: 5, width: 0.46, eye: '#c9b04a', eyeSize: 0.16, cards: 5 }),
  'Ruellia asperula': { ...tube(5, 60, { neck: 0.4, flare: 5, stamens: 3, lip: 0.18 }), n1: 3, rise: 0.8, second: lobes({ throat: '#a81a12', eye: '#6d0f0a', eyeSize: 0.14 }) },
  'Combretum lanceolatum': { ...spike(12, 84, 'hair', { w: 0.24, n: 200, hook: 0.1, hair: 0.012, pin: 0.02, taper: 'cyl', foot: 0.05, lean: 1.4, rise: 0.4, tone: 1.49 }) },
  'Candle Bush': { form: 'spike', kind: 'bract', cm: 34, count: 30, w: 0.11, n: 120, floret: 0.07, taper: 'cone', lean: 0.04, planes: 3, foot: 0.08, stem: '#a8842a', top: '#e08a12', young: 0.25, rise: 1.6 },
  Whitebrush: { ...spike(9, 330, '', { w: 0.17, n: 34, floret: 0.12, petals: 4, width: 0.5, lean: 0.25 }) },
  'Trailing Lantana': head(3.2, 120, 'dome', { n: 15, petals: 5, width: 0.54, eye: '#fff6c8', eyeSize: 0.16, cards: 5, lift: 0.3 }),
  'Brazilian Ragwort': { ...open(2.8, 125, 10, { ...daisy(10, '#d98a10'), width: 0.13 }), n1: 6, rise: 0.4, gather: 0.95 },
  'Dwarf Delonix': { ...open(8, 58, 5, { width: 0.4, tip: 'crumple', stamens: 10, stamenLength: 0.95, thread: '#e8534a', anther: '#8b3a2a', antherSize: 0.035, blotch: '#f5d25a', cup: 0.16 }) },
  'Pink Ball Tree': { ...head(19, 95, 'globe', { n: 19, petals: 5, width: 0.52, tip: 'round', pale: 0.3, eye: '#ffe9c9', eyeSize: 0.12, cards: 12, lift: 1.1 }), hang: 1 },
  'Dombeya spectabilis': head(9, 90, 'dome', { n: 18, petals: 5, width: 0.5, eye: '#eadb9a', eyeSize: 0.14, cards: 7 }),
  'Uncarina grandidieri': open(12, 64, 5, { width: 0.6, tip: 'round', blotch: '#4d1238', eye: '#3b0c2c', eyeSize: 0.17, cup: 0.3, florets: 0, clear: 0.45 }),
  'Uncarina roeoesliana': open(6, 34, 5, { width: 0.6, tip: 'round', throat: '#d99a10', eye: '#a86a10', eyeSize: 0.12, cup: 0.3, florets: 0, clear: 0.3 }),
  'Miconia theaezans': panicle(23, 130, { w: 0.4, branches: 11, forks: 4, floret: 0.066, width: 0.32, eye: '#e6d79a', eyeSize: 0.22, stem: '#9a9a62', tone: 1.65 }),
  'Brachyotum ledifolium': { ...tube(4.6, 230, { neck: 0.8, flare: 2, w: 0.33, fresh: '#d3261f', mouth: '#efe58a', band: 0.6, lip: 0.16 }), hang: 1, lean: 0.4 },
  'Gynoxys buxifolia': { ...open(2.8, 80, 9, daisy(9, '#c98a10')), n1: 5, rise: 1.2 },
  'Vallea stipularis': { ...open(5.2, 150, 5, { width: 0.52, tip: 'notch', throat: '#8a1a3e', pale: 0.1, stamens: 12, stamenLength: 0.26, cup: 0.42 }), n1: 3, rise: -0.25 },
  'Chuquiraga jussieui': { form: 'bracts', place: 'goblet', cm: 7.5, count: 62, n: 5, width: 0.09, w: 0.26, rows: 2, cards: 6, open: 0.36,
    second: { form: 'puff', colour: '#ffb03a', hairs: 90, hair: 0.024, coreSize: 0.3, core: '#d9741a', scale: 0.66, stretch: 0.8 } },
  'Yellow Cordia': { ...open(6.4, 140, 6, { width: 0.66, tip: 'crumple', throat: '#d9a50a', eye: '#c98f08', eyeSize: 0.12, florets: 0, cup: 0.34 }), n1: 2 },
  'Scalesia affinis': open(6, 90, 11, { ...daisy(11, '#e8d79a'), width: 0.2, eyeSize: 0.4, tip: 'notch', rise: 0.9, florets: 40 }),
  'Scalesia helleri': open(8, 90, 9, { ...daisy(9, '#e8dca6'), width: 0.22, eyeSize: 0.36, tip: 'notch', rise: 0.9, florets: 40 }),
  'Miconia robinsoniana': panicle(19, 58, { w: 0.4, branches: 9, floret: 0.075, width: 0.3, eye: '#f3d7e2', eyeSize: 0.2, stem: '#c98a86', fresh: '#c0508f', tone: 1.6 }),
  'Darwin’s Cotton': open(8, 46, 5, { ...mallow, throat: '#f7cf4a', blotch: '#8a2346', second: { ...column, colour: '#f5de9a' } }),
  'Lecocarpus pinnatifidus': open(5.5, 58, 8, { ...daisy(8, '#c98a12'), width: 0.3, tip: 'notch', eyeSize: 0.26, rise: 0.8 }),

  // Michigan and Czech collections
  'American Witch-hazel': { ...open(8.5, 560, 4, { width: 0.13, tip: 'strap', eye: '#8c4a22', eyeSize: 0.12, cup: 0.3 }), along: 3, tone: 1.8, fresh: '#fff24d' },
  'American Cranberrybush': { form: 'patch', head: 'flat', cm: 11, count: 84, rise: 0.5, n: 60, petals: 5, width: 0.4, bud: true, cards: 3, depth: 0.3, rays: 8,
    second: { form: 'face', petals: 5, width: 0.5, tip: 'round', eye: '#e9eec4', eyeSize: 0.08, colour: '#fffef8' } },
  'Pussy Willow': { form: 'spike', kind: 'fluff', cm: 4.8, count: 1500, along: 5, w: 0.33, n: 70, floret: 0.14, taper: 'round', foot: 0.12, lean: 0.8, tone: 1.6, fresh: '#e2e3e0', stem: '#5a2f20', hug: true },
  Chokecherry: { ...raceme(17, 165, 'berry', { w: 0.2, n: 26, floret: 0.115, young: 0.1, gloss: 0.4 }), fruit: { ...raceme(17, 165, 'berry', { w: 0.2, n: 26, floret: 0.115, young: 0.1, gloss: 0.4 }) } },
  'Northern Bush-honeysuckle': { ...tube(2, 90, { neck: 0.34, flare: 4, lip: 0.24, stamens: 4 }), n1: 3, rise: 0.6, second: lobes({ width: 0.3, tip: 'strap', eye: '#d98a12', eyeSize: 0.14 }) },
  Spindle: { ...head(3, 260, 'dome', { n: 9, petals: 4, width: 0.32, cards: 3 }), fruit: { form: 'capsule', cm: 4.8, count: 330, n1: 2, show: true, colour: '#ee4a8c', planes: 2 } },
  Goji: { ...open(1.8, 230, 5, { width: 0.42, tip: 'round', stamens: 5, stamenLength: 0.6, throat: '#5a2f73', cup: 0.2 }), along: 2,
    fruit: berry(3.3, 330, { show: true, colour: '#f0391c', w: 0.28, along: 2 }) },
  Goumi: { ...tube(1.9, 170, { neck: 0.6, flare: 3, w: 0.3 }), hang: 1, along: 2, fruit: berry(4.4, 280, { show: true, colour: '#d92a1c', w: 0.33, speckle: true, along: 2, hang: 1.4 }) },
  'Common Cotoneaster': { ...tube(1.2, 120, { urn: true, w: 0.42 }), n1: 2, hang: 0.4, fruit: beads(0.95, 240, 2.6, { show: true, colour: '#c5252b', hang: 0.6, gloss: 0.45, clear: 0.08 }) },
  'Sweet Briar': { ...open(4.8, 110, 5, rose), fruit: berry(2.4, 130, { w: 0.34 }) },
  'Common Alpine Rose': { ...open(5, 62, 5, { ...rose, pale: 0.3 }), fruit: berry(2.8, 70, { w: 0.3 }) },
  'French Rose': { ...open(5.8, 26, 5, { ...rose, pale: 0.35, layers: 2 }), rise: 0.8, fruit: berry(2.2, 36, { w: 0.4 }) },
  'Burnet Rose': { ...open(4.2, 84, 5, { ...rose, pale: 0.1, throat: '#fff3b8' }), rise: 0.6, fruit: berry(1.9, 90) },
  'European Dewberry': { ...open(3, 74, 5, { width: 0.44, tip: 'round', stamens: 22, stamenLength: 0.3, eye: '#cfd48e' }), rise: 0.8, fruit: { ...berry(2.4, 80), n: 14 } },
  Mezereon: { ...open(2.7, 9000, 4, { width: 0.34, tip: 'point', pale: 0.3, eye: '#f7c64a', eyeSize: 0.12, cup: 0.14, lift: 0.15 }), along: 13, fresh: '#f08cc4', rise: 0.12, around: true, leafless: true, even: true, tone: 1.7, fruit: berry(1.1, 260, { along: 4 }), hug: true },
  'Black Broom': { ...spike(15, 80, 'pea', { ...pea, n: 24, w: 0.15, floret: 0.14, taper: 'cone', lean: 0.1, rise: 1.5 }), fruit: { form: 'spike', kind: 'pea', cm: 12, count: 50, n: 12, w: 0.2, floret: 0.2 } },
  'German Broom': { ...spike(3.3, 150, 'pea', { ...pea, n: 9, w: 0.34, floret: 0.29, lean: 0.35 }), fruit: { form: 'spike', kind: 'pea', cm: 3.4, count: 60, n: 8, w: 0.24, floret: 0.24 } },
  'Common Broom': { ...spike(2.6, 470, 'pea', { w: 0.42, n: 3, floret: 0.68, foot: 0.25, young: 0.1 }), along: 3, fruit: { form: 'spike', kind: 'pea', cm: 3, count: 220, n: 2, w: 0.3, floret: 0.5 } },

  Lingonberry: { ...raceme(2.2, 60, 'bell', { ...heath, n: 7, floret: 0.24, w: 0.34 }), fruit: beads(0.68, 48, 3.4, { show: true, colour: '#d81f2c', gloss: 0.5, hang: 0.8, seat: 0.85, clear: 0.17, stand: 0.35 }) },
  Annatto: { ...open(8, 90, 5, { width: 0.52, tip: 'round', pale: 0.3, stamens: 44, stamenLength: 0.34, thread: '#e9a7bd', anther: '#a8487a', cup: 0.2 }),
    fruit: { ...puff(6, 74, { hairs: 80, hair: 0.05, coreSize: 0.62, core: '#8e2a20', show: true, both: true, colour: '#b83a2a' }), n1: 3, lift: 0.3 } },
  Aak: head(9, 34, 'dome', { n: 9, petals: 5, width: 0.4, tip: 'point', pale: 0.75, eye: '#efe6ea', eyeSize: 0.24, florets: 8, cards: 7 }),

  "Dyer's Greenweed": { ...spike(4.5, 300, 'pea', { ...pea, n: 9, w: 0.27, floret: 0.24, taper: 'cone', lean: 0.2 }), fruit: { form: 'spike', kind: 'pea', cm: 6, count: 110, n: 10, w: 0.2, floret: 0.2 } },
  'Wild Privet': { ...panicle(15, 330, { w: 0.36, branches: 11, forks: 3, floret: 0.125, petals: 4, width: 0.46, tip: 'point', eye: '#ddd694', eyeSize: 0.13, stand: 1, rise: 0.8, lean: 0.6, tone: 1.8 }), fruit: bunch(6.5, 120, 11, { head: 'cone', depth: 1.2 }) },
  'Common Dogwood': { ...head(9, 105, 'flat', { n: 24, petals: 4, width: 0.32, tip: 'point', eye: '#e6e2a4', eyeSize: 0.16, stamens: 4, stamenLength: 0.9, cards: 6, depth: 0.4 }), fruit: bunch(7, 90, 12, { head: 'flat', cards: 5 }) },
  'Wayfaring Tree': { ...head(11, 74, 'flat', { ...viburnum, n: 30, stamens: 5, stamenLength: 1.1, anther: '#efe3a5', cards: 7, depth: 0.5 }), fruit: bunch(8, 70, 16, { head: 'flat', cards: 6 }) },
  Bridewort: { ...panicle(14, 120, { w: 0.23, branches: 15, forks: 2, floret: 0.075, width: 0.46, eye: '#f7d3e4', eyeSize: 0.24, lean: 0.1, rise: 1.4, climb: 0.7 }), fruit: { form: 'spike', kind: 'berry', cm: 9, count: 60, n: 80, w: 0.18, floret: 0.06 } },
  'Common Barberry': { ...raceme(6, 170, '', { w: 0.26, n: 15, floret: 0.15, petals: 6, width: 0.5, eye: '#e39a12', eyeSize: 0.26 }), fruit: raceme(5.5, 170, 'berry', { w: 0.24, n: 11, floret: 0.16, young: 0.1 }) },

  // Fruit shown through the year unless a calendar says otherwise
  'American Beautyberry': { fruit: bunch(4.6, 520, 15, { head: 'globe', cards: 4, along: 4, hug: true, tone: 2.3 }) },
  'Japanese Beautyberry': { fruit: bunch(3, 560, 12, { head: 'globe', cards: 3, along: 4, hug: true, tone: 2.3 }) },
  'Red Osier Dogwood': { fruit: bunch(8, 125, 14, { head: 'flat', cards: 5, stem: '#a8483a' }) },
  'Common Snowberry': { fruit: beads(1.5, 150, 5, { tone: 1.75, gloss: 0.1, dome: 0.25, hang: 0.6 }) },
  'Mountain Snowberry': { fruit: beads(1.35, 190, 2.4, { tone: 1.75, gloss: 0.1, dome: 0.25, hang: 0.6 }) },
  'Red Elderberry': { fruit: bunch(10, 62, 34, { head: 'cone', depth: 1.3, cards: 9, stem: '#7a3324' }) },
  'Japanese Barberry': { fruit: berry(1.9, 330, { w: 0.34, along: 3 }) },
  'Camu Camu': { fruit: berry(3.2, 480, { w: 0.42, along: 3, tone: 2 }) },
  'Japanese Skimmia': { fruit: beads(1.15, 62, 13, { rise: 1.2, gloss: 0.55, lift: 1 }) },
  ...coastShrubStyles,
}

// Stems that depart from the usual thicket of slender, leafy canes.
export const shrubHabits = {
  'Lychnophora ericoides': { stout: 2.3, leggy: true },
  'Cochlospermum regium': { stout: 1.3, leggy: true },
  'Wolf Apple': { stout: 1.7 },
  'Dwarf Delonix': { stout: 2.4, leggy: true },
  'Golden Bell': { stout: 0.8 },
  'King Protea': { light: 1.3 },
  'Silky Emu Bush': { light: 1.4 },
  Goji: { stout: 0.62 },
  // Trailing canes rest on the soil and root at their tips.
  'European Dewberry': { trailing: 0.45, stout: 0.8 },
  ...coastShrubHabits,
}

// Leaf blades that need another form or size than their first profile. A
// `needled` card is a whole twig of needles, and `equalPairs` one of tiny
// round leaves. `dense` keeps a crown closed when the blades get smaller.
const twig = (width, pairs, rise, look = {}) => ({ width, pairs, rise, tuft: 1, needled: true, thin: 0.6, form: undefined, ...look })
const leaflets = (look) => ({ compound: true, slender: 0.36, petiolule: 0.03, ...look })
export const shrubLeaves = {
  Rosemary: twig(0.2, 10, 0.42, { lengthScale: 1.2, thin: 0.46, dense: 0.95 }),
  'Winter Heath': twig(0.17, 9, 0.2, { lengthScale: 1.45, thin: 0.5, dense: 1.05 }),
  'Bell Heather': twig(0.16, 9, 0.2, { lengthScale: 1.5, thin: 0.5, dense: 1.05 }),
  'White Arctic Heather': { width: 0.05, scales: true, rows: 17, rise: 0.06, form: undefined, lengthScale: 1.7, upright: 2.4, dense: 1.38 },
  'Silky Emu Bush': { width: 0.13, dense: 1.18 },
  'Common Heath': twig(0.18, 8, 0.36, { lengthScale: 1.75, dense: 1 }),
  'Western Gorse': { width: 0.05, form: 'lance', lengthScale: 0.95, dense: 1.18 },
  'Chuquiraga jussieui': twig(0.2, 8, 0.42, { lengthScale: 1.7, thin: 0.75, dense: 0.95 }),
  'Lychnophora ericoides': { width: 0.055, lengthScale: 0.95, dense: 1.05, tipSpray: true },
  'Dwarf Birch': { lengthScale: 0.62, dense: 1.08 },
  'Cochlospermum regium': { dense: 0.6 },
  'Guelder Rose': { tooth: 0.028, dense: 0.95 },
  'American Cranberrybush': { tooth: 0.024 },
  'Princess Flower': { width: 0.23, dense: 1.15 },
  Lingonberry: { width: 0.3, lengthScale: 1.05 },
  'Common Cotoneaster': { form: 'ellipse', width: 0.36, lengthScale: 0.76, dense: 1 },
  Mezereon: { dense: 0.4 },
  Chokecherry: { dense: 1.35 },
  'Common Hazel': { form: 'elm', width: 0.41, ribs: 9, teeth: 21, lengthScale: 0.72, dense: 1.08 },
  'American Witch-hazel': { form: 'elm', width: 0.4, teeth: 12, lengthScale: 0.72, dense: 0.62 },
  'Japanese Spicebush': { palm: 'rounded', depth: 0.34, tooth: 0, lengthScale: 0.8 },
  'Native Fuchsia': { width: 0.27, form: 'oblong', lengthScale: 0.72, dense: 1.1 },
  'Glossy Abelia': { lengthScale: 0.84, dense: 1 },
  'Japanese Barberry': { lengthScale: 0.8, dense: 1 },
  'Common Snowberry': { lengthScale: 0.88, dense: 1.1 },
  'German Broom': { width: 0.17, form: 'lance', lengthScale: 0.82, dense: 1.25 },
  'Coastal Rosemary': { lengthScale: 0.8, dense: 1.15 },
  'Red Elderberry': leaflets({ tooth: 0.12, slender: 0.4, lengthScale: 1.15 }),
  'Dog Rose': leaflets({ tooth: 0.14, slender: 0.44, lengthScale: 1.1 }),
  Leadplant: leaflets({ slender: 0.33, petiolule: 0.02, pairs: 9, lengthScale: 1.35, dense: 0.9 }),
  'Red Sesbania': leaflets({ slender: 0.3, petiolule: 0.02, pairs: 9, lengthScale: 1.25, dense: 0.8 }),
  'Candle Bush': leaflets({ slender: 0.36, pairs: 8, lengthScale: 1.75, dense: 0.62 }),
  'Indian Indigo': leaflets({ slender: 0.38, lengthScale: 1.05 }),
  'Cape Honeysuckle': leaflets({ tooth: 0.12, slender: 0.42 }),
  'Brazilian Ragwort': leaflets({ tooth: 0.2, slender: 0.26 }),
  'Sickle Bush': { divided: true, finePinnules: true, pairs: 6, pinnae: 10 },
  'Fairy Duster': { divided: true, finePinnules: true, pairs: 3, pinnae: 9, dense: 0.62 },
  'Cerrado Powder Puff': { divided: true, finePinnules: true, pairs: 4, pinnae: 12 },
  'Mimosa tenuiflora': { divided: true, finePinnules: true, pairs: 5, pinnae: 10, dense: 0.8 },
  'Sunshine Wattle': { divided: true, finePinnules: true, pairs: 5, pinnae: 8 },
  'Dwarf Delonix': { divided: true, finePinnules: true, pairs: 6, pinnae: 8, lengthScale: 1.3 },
  'Scalesia helleri': { divided: true, lobedPinnae: true, pairs: 4, pinnae: 4 },
  'Lecocarpus pinnatifidus': leaflets({ width: 0.3, pairs: 5, slender: 0.4, tooth: 0.1, petiolule: 0, lengthScale: 1.7 }),
  ...coastShrubLeaves,
}
