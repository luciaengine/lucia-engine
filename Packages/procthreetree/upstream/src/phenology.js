import { Color } from 'three'
import michigan from '../docs/phenology/michigan-phenology.json' with { type: 'json' }
import { farmCalendar } from './plants/countries/uk.js'
import { czechCalendar } from './plants/countries/czechia.js'
import { supportsAutumn } from './autumn.js'
import { resolveSpecies } from './plants/names.js'

const planting = { ...farmCalendar, ...czechCalendar }
const calendar = { ...michigan, ...planting }
const ids = new Map(Object.entries(calendar).map(([id, row]) => [row.name, Number(id)]))
export const phenologyId = name => ids.get(resolveSpecies(name))
const ramp = (x, a, b) => Math.max(0, Math.min(1, (x - a) / Math.max(1, b - a)))
const mix = (a, b, t) => '#' + new Color(a).lerp(new Color(b), t).getHexString()

export function wholeDay(day) {
  if (!Number.isFinite(day) || day < 1 || day > 365) throw RangeError('Expected day of year 1–365')
  return Math.round(day)
}

// Keep the maintenance date synchronous across biological timing cohorts.
export function dateOptions({ day, cutback, siteDay }) {
  const date = { day: wholeDay(day) }
  if (cutback != null && cutback !== false) {
    date.cutback = cutback === true ? 79 : wholeDay(cutback)
    if (siteDay != null) date.siteDay = wholeDay(siteDay)
  }
  return date
}

export function phenology(id, day, seed) {
  const c = calendar[id]
  if (!c || day == null) return
  const offset = seed == null ? 0 : ((Math.imul(seed, 2654435761) >>> 0) % 13) - 6
  const d = (wholeDay(day) + offset + 364) % 365 + 1
  const winter = c.winter_habit
  const woody = winter.startsWith('woody')
  const retained = winter.endsWith('evergreen')
  const before = d < c.emerge
  const resting = before || (c.senesce != null && d >= c.senesce)
  const leafFrac = retained ? 1 : resting ? 0 : ramp(d, c.emerge, c.leafout_full) *
    (woody ? 1 - ramp(d, c.fall_colour_peak, c.senesce) ** 3 : 1)
  const fall = ramp(d, c.fall_colour_start, c.fall_colour_peak)
  const bud = c.bud_start != null && d >= c.bud_start && d < c.bloom_start
  const flowering = c.bloom_start != null && d >= c.bloom_start && d <= c.bloom_end
  const flowerOpen = id === 1448 && flowering ? Math.min(ramp(d, 189, 198), 1 - ramp(d, 226, 234)) : flowering ? Math.min(ramp(d, c.bloom_start - 2, c.bloom_peak),
    1 - ramp(d, c.bloom_peak, c.bloom_end + 2)) : 0
  // Independent crop clock: Jan/Feb are the tail of last year's display.
  // Witch hazel ripens last year's capsules before this year's flowers.
  const end = c.seed_persist_until
  const cropDay = d < c.seed_start && end < c.seed_start ? d + 365 : d
  const seedFrac = c.seed_start != null && cropDay <= end + (end < c.seed_start ? 365 : 0)
    ? ramp(cropDay, c.seed_start - 1, c.seed_start + 12) : 0
  const stage = bud ? 'bud' : flowering ? (d > c.bloom_peak ? 'fading' : 'bloom') :
    resting ? (before && d >= 60 ? 'dormant' : 'winter') :
    d >= c.fall_colour_start ? 'fall' : seedFrac ? 'seed' : d < c.leafout_full ? 'emerging' : 'vegetative'
  const h = c.height_progression
  const age = d - c.emerge
  const mature = Math.max(31, (c.bloom_start ?? c.leafout_full) - c.emerge)
  const heightFrac = woody || retained ? 1 : resting ? (winter === 'collapses' ? .015 : .86) :
    age < 14 ? .04 + (h.emerge_plus_14 - .04) * age / 14 :
    age < 30 ? h.emerge_plus_14 + (h.emerge_plus_30 - h.emerge_plus_14) * (age - 14) / 16 :
    h.emerge_plus_30 + ((h.bloom_start ?? 1) - h.emerge_plus_30) * ramp(age, 30, mature) +
      (1 - (h.bloom_start ?? 1)) * ramp(age, mature, mature + 14)
  return { day: d, stage, heightFrac, leafFrac, flowerOpen, seedFrac, winter, resting,
    foliageColour: { hex: c.fall_colour_hex, mix: retained ? .25 * fall : fall },
    flower: c.flower_colour_hex, dry: c.winter_colour_hex }
}

// The calendar tracks viable seed, not the empty receptacles left standing.
const meadow = {
  tussock: [188, 307, 1501],
  aquatic: [1476, 1532, 1534, 1535],
  spike: [1466, 1497, 1454, 1477, 1479],
  emergent: [1531, 1533, 1470],
  milkweed: [1444, 1446, 1498],
  legume: [1451, 1505],
  capsule: [1472, 1499],
  plume: [1008],
  spray: [1447, 1463, 1464, 1503, 1468, 1469],
  spring: [1450, 1504],
  composite: [1465, 1006, 1474, 1475, 1491, 1493, 1496, 1500],
}

function meadowRecipe(p, q, id, habit) {
  const s = q.season, c = calendar[id]
  s.meadow = habit
  if (id === 1006) {
    s.snow = 0
    // Keep the crown at ground level until flowering shoots bolt.
    if (!s.resting && s.day < c.bud_start) s.rosette = true
  }
  if (id === 1444 && !s.resting) {
    // A short spring shoot, then rapid elongation between June and bloom.
    q.height = .06 + .44 * ramp(s.day, c.emerge, 152) + (p.height - .5) * ramp(s.day, 152, 177)
  }
  if (id === 1499 || id === 1006 || id === 1491) {
    const dry = id === 1499 ? 184 : id === 1006 ? 250 : 276
    q.leaf = mix(q.leaf, id === 1491 ? '#432e21' : '#90643e', ramp(s.day, dry, dry + 16))
  }
  if (habit === 'tussock' && id !== 1501) q.prairieMesh = true
  if (habit === 'tussock' && !s.resting) {
    // New blades grow through last year's crown, especially on raised sedge tussocks.
    q.height = Math.max(q.height, p.height * (id === 1501 ? .69 : .17))
  }
  if (id === 1501) s.spentSedge = s.resting || s.day > c.seed_persist_until
  if (habit === 'plume') {
    if (s.day < 99 || s.day > 310) {
      q.height = p.height * .61
      q.leaf = '#915539'
    }
    s.rosette = !s.flowerOpen && !s.seedFrac && s.stage !== 'bud'
    q.leaf = mix(q.leaf, c.fall_colour_hex, .87 * ramp(s.day, c.fall_colour_start, c.fall_colour_peak))
  }
  if (s.winter.startsWith('standing') && !s.stubble && (s.resting || s.day > c.bloom_end)) s.seedFrac = 1
  if (!s.resting) {
    const flush = ramp(s.day, c.emerge, c.emerge + 10) * (1 - ramp(s.day, c.emerge + 20, c.leafout_full))
    q.leaf = mix(q.leaf, '#91b855', flush * .45)
    q.spread *= 1 + flush * .65
    s.rosette ||= s.day < Math.min(c.bud_start, c.emerge + (habit === 'spray' ? 22 : 34))
    if (habit === 'milkweed' || habit === 'legume') {
      s.rosette = false
      if (id === 1451) q.height *= 1 - .72 * ramp(s.day, c.seed_start, c.seed_persist_until + 14)
    }
    if (habit === 'emergent') {
      s.rosette = false
      if (id === 1533) q.height = Math.max(q.height, p.height * .81 * ramp(s.day, c.emerge, c.bud_start))
    }
    if (habit === 'spike' && s.rosette) {
      q.height = Math.max(q.height, p.height * .18 * ramp(s.day, c.emerge - 1, c.emerge + 4))
      s.rosette = s.day < c.emerge + 20
    }
    if (habit === 'spring' && s.day > c.bloom_end) {
      // Empty capsules linger above the runners as flowering stems lodge.
      s.seedFrac = 1
      q.height *= 1 - .55 * ramp(s.day, c.seed_persist_until, c.senesce)
    }
    if (s.flowerOpen) q.tips = s.flower
    if (habit === 'aquatic' && s.seedFrac && !s.flowerOpen) {
      q.tips = mix(q.leaf, s.dry, ramp(s.day, c.seed_start + 28, c.fall_colour_start))
    }
  }
  // Stable individual stature across dates, independent of the organ RNG.
  if (!s.stubble) q.height *= .91 + .18 * ((Math.imul(p.seed, 2654435761) >>> 0) / 4294967296)
}

// Never bake the overrides back into the saved adult recipe.
export function seasonalRecipe(p) {
  if (!p.phenology) return p
  const calendarId = ids.get(p.species)
  const s = phenology(calendarId, p.phenology.day)
  if (!s) return p
  const q = { ...p, season: s, height: p.height * s.heightFrac }
  const { hex, mix: amount } = s.foliageColour
  const farm = planting[calendarId]
  if (farm) {
    if (farm.type === 'Tree') {
      if (s.winter !== 'woody-evergreen' && p.density) s.woodyId = calendarId
      if (farm.fruitColour)
        s.fruit = mix('#8eab44', farm.fruitColour, ramp(s.day, farm.seed_start, farm.seed_start + 25))
      q.density *= s.leafFrac
      q.leafSize *= .26 + .74 * s.leafFrac
      q.leaf = mix(p.leaf, hex, amount)
    } else if (farm.type === 'Shrub') {
      q.leaf = mix(p.leaf, hex, amount)
      q.density *= Math.max(s.leafFrac, s.seedFrac, s.flowerOpen)
      q.farmFruit = s.seedFrac ? farm.fruit : false
      if (s.seedFrac) q.tips = farm.fruitColour
      else if (s.flowerOpen) q.tips = s.flower
    } else {
      q.farmStage = s.winter === 'evergreen' && !s.flowerOpen ? 'buds' :
        s.resting || s.day > farm.bloom_end ? 'dry' : !s.flowerOpen ? 'buds' :
        s.stage === 'fading' && s.flowerOpen < .35 ? 'faded' : p.variant
      if (q.farmStage === 'buds') q.tips = q.leaf
    }
    return q
  }
  if (s.winter.endsWith('evergreen')) {
    const cold = s.day < 175 ? 1 - ramp(s.day, 86, 145) : ramp(s.day, 266, 322)
    q.leaf = mix(p.leaf, s.dry, cold * .48)
    q.height *= 1 - .28 * cold
    if (p.species === 'Christmas Fern') {
      q.height *= 1 - .5 * cold
      q.leaf = mix(q.leaf, '#826937', cold * .8)
    }
    q.tips = s.flowerOpen ? s.flower : q.leaf
    if (p.species === 'Pennsylvania Sedge') {
      const flush = ramp(s.day, 78, 102) * (1 - ramp(s.day, 120, 157))
      q.leaf = mix(q.leaf, '#92ba43', flush)
      q.tips = mix(q.leaf, '#c89552', cold * (1 - flush))
      q.height *= 1 + .35 * flush
    }
  } else if (s.winter.startsWith('woody')) {
    const gardenTree = ['Serviceberry', 'Pagoda Dogwood', 'Common Ninebark'].includes(p.species)
    const flush = gardenTree ? ramp(s.day, 119, 145) : ramp(s.day, 111, 147)
    if (gardenTree) s.leafFrac *= ramp(s.day, 113, 137)
    q.leafSize *= .18 + .82 * flush
    q.leaf = mix(p.leaf, '#a6bf60', 1 - flush)
    if (supportsAutumn(p)) Object.assign(q, { autumn: amount, autumnColour: hex })
    else q.leaf = mix(p.leaf, hex, amount)
    if (s.resting && !s.flowerOpen && !s.seedFrac) q.habit = 'winter'
    q.density *= Math.max(s.leafFrac, s.flowerOpen, s.seedFrac)
    if (p.species === 'Common Ninebark') {
      q.tips = s.flowerOpen ? '#fff5ec' : mix('#bd4140', s.dry, s.day < 80 ? 1 : ramp(s.day, 256, 295))
      q.barkType = 'paper'
    }
    if (p.species === 'Pagoda Dogwood') {
      q.organ = 'native'
      q.density *= ramp(s.day, 119, 137)
      q.leaf = mix('#adcb72', '#69964e', flush)
      q.tips = '#fff6da'
      q.autumnColour = '#772d47'
    }
    if (p.species === 'Serviceberry') {
      q.organ = 'native'
      q.tips = s.seedFrac ? mix(mix('#97ad49', '#c94238', ramp(s.day, 154, 166)), '#3c203f', ramp(s.day, 166, 179)) : s.flower
      q.leaf = mix('#9cb952', '#527e38', flush)
      q.autumnColour = '#dc5524'
      q.leafSize *= .55 + .95 * s.leafFrac
    }
  } else {
    q.leaf = s.resting ? s.dry : mix(p.leaf, hex, amount)
    if (!s.resting && ['Wild Geranium', 'June Grass', 'Gray-headed Coneflower', 'Prairie Dock'].includes(p.species)) {
      const growth = ramp(s.day, calendar[ids.get(p.species)].emerge, calendar[ids.get(p.species)].emerge + 12)
      s.flush = growth * (1 - ramp(s.day, 117, 151))
      q.leaf = mix(q.leaf, '#88b844', s.flush)
      q.height += .11 * s.flush
    }
    if (s.winter.startsWith('standing')) {
      const id = ids.get(p.species)
      // Dry receptacles outlast the viable seed crop. Phase down old
      // stems over the final week of maintenance, complete on cut day.
      if (s.resting && s.day < 100 && [299, 1467, 1471, 1473, 1492].includes(id)) s.seedFrac = 1
      if (s.seedFrac && [299, 1448, 1471].includes(id) && s.day >= 221) s.flowerOpen = 0
      if (id === 1449 && s.flowerOpen) s.flowerOpen = Math.min(1, s.flowerOpen * 1.65)
      const grass = calendar[id].guild === 'grasses/sedges'
      s.snow = seasonWeather(p.phenology.siteDay ?? s.day).snow
      // Spent tussocks draw in as the outer blades lodge under snow.
      const lodging = s.day < 180 ? 1 - ramp(s.day, 72, 115) : ramp(s.day, 288, 342)
      if (grass) s.lodging = lodging
      q.spread *= 1 - lodging * (grass ? .21 : .34)
      const { cutback, siteDay = s.day } = p.phenology
      const cut = cutback && siteDay >= cutback && siteDay < 190
      if (s.day < 160) {
        s.thatch = cut ? 0 : 1 - ramp(s.day, 83, 154)
        s.stubble = cut ? 1 - ramp(s.day, 134, 160) : 0
        // New blades emerge through a short overwintered crown, not a
        // second full-height fan. Keep cut plots on the site clock.
        if (!cut && !s.resting && grass) {
          s.stubble = 1 - ramp(s.day, calendar[id].emerge, calendar[id].emerge + 35)
          s.thatch = 0
        }
        if (s.resting) {
          s.seedFrac = cut ? 0 : s.seedFrac
          const progress = cutback && p.phenology.siteDay ? ramp(siteDay, cutback - 7, cutback) : 0
          q.height = cut ? .08 : p.height * (.28 + .58 * s.thatch) * (1 - .86 * progress ** 2)
        }
      }
      if (!s.resting) {
        const start = ramp(s.day, calendar[id].emerge - 1, calendar[id].emerge + 10)
        q.height = p.height * (grass ? .23 * start + .77 * s.heightFrac : Math.max(.24 * start, s.heightFrac))
      }
      if (!s.resting && id === 1453) q.height *= 1 + .35 * (1 - ramp(s.day, 152, 185))
      if (id === 1445) {
        q.spread *= .66
        if (s.resting && s.day < 75 && !s.stubble) s.seedFrac = 1
      }
      if (id === 1492 && s.resting) q.leaf = '#574539'
      if (id === 1007 && !s.resting) {
        const gene = (Math.imul(p.seed, 2654435761) >>> 0) / 4294967296
        const wax = mix(p.leaf, '#94a599', .26 + .34 * gene)
        q.leaf = mix(mix(wax, '#943f54', ramp(s.day, 262, 282)), hex, ramp(s.day, 267, 291))
      }
      if (id === 1455) {
        const gene = (Math.imul(p.seed, 2654435761) >>> 0) / 4294967296
        q.height *= .82 + .36 * gene
        s.panicleStep = Math.round(32 + 31 * gene)
        if (!s.resting) q.leaf = mix(p.leaf, mix('#be7036', '#e9bb54', gene), amount)
      }
      if (id === 1007 && !s.resting) q.leaf = mix(q.leaf, '#a44e3c', .54 * ramp(s.day, 213, 242) * (1 - ramp(s.day, 254, 276)))
      if (grass) q.leaf = mix(q.leaf, '#cfbb93', lodging)
      if (s.flush) q.height = Math.max(q.height, .24 * s.flush)
      if (id === 1492 || id === 1449) q.height *= 1 + .17 * ramp(s.day, 194, 216) * (1 - ramp(s.day, 260, 298))
      if (!grass && amount && !s.resting) q.leaf = mix(q.leaf, s.dry, .68 * ramp(s.day, 282, 295))
    }
    q.tips = s.flowerOpen ? p.tips : s.seedFrac ? mix(p.tips, s.dry, s.seedFrac) : q.leaf
  }
  const id = calendarId
  const fruits = {
    1458: '#27142e', 954: '#c82315', 1459: '#23152b', 1460: '#ef2414', 1461: '#a31620',
    1522: '#6b442b', 1524: '#d62916', 1525: '#242036', 1526: '#966439',
    1527: '#ece2ca', 1528: '#50152f', 1529: '#fffaf0', 1530: '#815539',
    653: '#95603a', 1462: '#221728', 654: '#212e60',
  }
  if (id === 1521) {
    q.height = p.height
    q.leaf = mix(p.leaf, '#846438', s.day < 175 ? .36 * (1 - ramp(s.day, 69, 132)) : .36 * ramp(s.day, 271, 335))
    q.tips = mix(q.leaf, '#b5ce6c', ramp(s.day, 104, 148) * (1 - ramp(s.day, 157, 191)))
  }
  if (fruits[id]) {
    const c = calendar[id]
    s.woodyId = id
    if (id === 1527) s.leafFrac *= ramp(s.day, 104, 138)
    if ((id === 1461 && s.day <= 151) || (id === 1524 && s.day <= 95)) s.seedFrac = 1
    if (id === 1522) s.leafFrac *= 1 - ramp(s.day, 289, c.senesce)
    if (id === 954 || id === 1526) s.leafFrac *= ramp(s.day, 106, 141)
    s.fruit = mix('#8eab44', fruits[id], s.day < c.seed_start ? 1 : ramp(s.day, c.seed_start, c.seed_start + 34))
    q.density = p.density * s.leafFrac
    q.leafSize = p.leafSize * (.26 + .74 * s.leafFrac)
    q.leaf = mix('#a3be61', [954, 1460, 1522, 1526, 1527].includes(id) ? '#497135' : p.leaf, s.leafFrac)
    if (id === 1522) {
      q.leaf = mix(q.leaf, '#ffce29', amount)
      q.autumnColour = '#ffce29'
    } else if (!supportsAutumn(p)) q.leaf = mix(q.leaf, hex, amount)
  }
  if (id === 1478 || (id >= 1481 && id <= 1487) || (id >= 1506 && id <= 1520)) {
    const c = calendar[id]
    s.woodland = true
    if (id === 1478 && (s.day > c.bloom_end || s.day < c.bud_start)) {
      s.runnersOnly = true
      s.seedFrac = 0
      q.height = p.height
      q.leaf = mix(p.leaf, '#714139', s.resting ? .42 : .12)
    }
    if (s.winter.startsWith('standing') && !s.stubble && (s.resting || s.day > c.bloom_end)) s.seedFrac = 1
    if (id === 1486 && s.day > 248) q.leaf = mix(q.leaf, c.fall_colour_hex, amount)
    if (id === 1482 && !s.resting) q.height *= 1.18
    if (s.resting && s.winter === 'collapses') s.seedFrac = 0
    if (!s.runnersOnly && s.winter === 'semi-evergreen' && !s.flowerOpen && !s.seedFrac) {
      q.height *= .55 + .37 * s.leafFrac
      if (s.resting) q.leaf = mix(p.leaf, '#773d37', .64)
    }
    if (!s.resting && c.senesce) {
      const fade = ramp(s.day, c.senesce - (id === 1508 ? 46 : id === 1512 ? 24 : 15), c.senesce)
      q.height *= 1 - fade * .67
      q.leaf = mix(q.leaf, '#ba944c', fade)
    }
    q.tips = s.flowerOpen ? p.tips : s.seedFrac ? '#978044' : q.leaf
  }
  if (id === 1488 || id === 1489) {
    const c = calendar[id]
    s.fern = true
    if (id === 1488 && !s.resting) q.density *= 1.3
    if (id === 1489 && s.day >= c.senesce) q.height = p.height * (.015 + .47 * (1 - ramp(s.day, c.senesce, 324)))
    q.unfurl = s.resting ? 1 : ramp(s.day, c.emerge + 8, c.leafout_full)
    if (!s.resting) q.height = p.height * (.16 + .84 * ramp(s.day, c.emerge, c.leafout_full))
    if (s.resting && id === 1488) q.density *= .17
    q.tips = s.resting ? s.dry : id === 1489 ? '#ba6329' : '#684827'
  }
  for (const [habit, members] of Object.entries(meadow)) {
    if (members.includes(id)) meadowRecipe(p, q, id, habit)
  }
  // C4 shoots are still shorter than last year's cut stems at first.
  if ([188, 1007, 1455, 1480].includes(id) && !s.resting && s.day < 155) {
    const green = ramp(s.day, 133, 155)
    q.height *= .12 + .88 * green
    q.leaf = mix('#958651', q.leaf, green)
    s.stubble = Math.max(s.stubble || 0, 1 - green)
  }
  return q
}

export function seasonWeather(day) {
  const d = wholeDay(day)
  const frost = d > 288 ? ramp(d, 288, 330) : 1 - ramp(d, 60, 104)
  // Accumulation crosses the New Year without resetting the snowpack.
  const winter = d > 180 ? d - 365 : d
  const cover = ramp(winter, -31, 16) * (1 - ramp(winter, 49, 85))
  const snow = cover * cover * (3 - 2 * cover)
  return { snow, frost, litter: ramp(d, 260, 305) * (1 - ramp(d, 330, 365)) }
}
