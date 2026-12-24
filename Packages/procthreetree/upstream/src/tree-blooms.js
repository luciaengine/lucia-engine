const fruitProfiles = {
  'Indian Gooseberry': ['gooseberry', 0.19, 0.178],
  'Surinam Cherry': ['ribbed', 0.425, 0.343],
  'American Persimmon': ['persimmon', 0.389, 0.371],
  'Pear Tree': ['pear', 0.303, 0.423],
  'Avocado Tree': ['avocado', 0.318, 0.448],
  'Lemon Tree': ['lemon', 0.326, 0.446],
  'Peach Tree': ['peach', 0.37, 0.38],
  'Almond Tree': ['almond', 0.218, 0.303],
  'Apricot Tree': ['apricot', 0.29, 0.302],
  'Sweet Cherry Tree': ['cherry', 0.218, 0.229],
  'Annona crassiflora': ['scaled', 0.43, 0.42],
}
import { Color } from 'three'
import { frame } from './plants/surfaces.js'
import { fruitShape } from './plants/catalog.js'
import { gumBlossom } from './plants/australian-trees.js'

const { PI, sin, cos } = Math
// Small fruit in groups on slender stalks: [per group, compact, radius, half
// height, spread, drop of the lowest, unripe tint].
const fruitGroups = {
  'Brazilian Pepper Tree': [30, 13, 0.07, 0.07, 0.33, 1.05, '#dd4a38'],
  'Rio Grande Cherry': [4, 2, 0.12, 0.148, 0.24, 0.9, '#e5471f'],
  'Sweet Cherry Tree': [5, 3, 0.155, 0.15, 0.36, 0.95, '#e0321f'],
}
const shift = (a, b, l) => a.clone().addScaledVector(b, l)
const pollen = new Color('#ffbf4d')
const turn = PI * (3 - Math.sqrt(5))

// The axes and lengths come from the seeded flowering shoots, including
// each separate floret on the hanging laburnum strings.
export function treeBloom(
  { blade, bead, tube },
  p,
  { base, dir, len, green, tint, phase },
  compact = false,
) {
  const colour = new Color(p.tips).multiply(tint)
  const around = frame(dir)
  const form = p.shape
  if (form === 'longstalk') {
    const center = shift(base, dir, len * 0.86)
    tube(base, center, len * 0.012, len * 0.009, green, compact ? 3 : 6)
    bead(center, dir, len * 0.093, len * 0.097, colour, compact ? 6 : 14, compact ? 4 : 9)
    return
  }
  const start = shift(base, dir, len * 0.2)
  tube(base, start, 0.018 * len, 0.012 * len, green)
  if (form === 'ulmo') {
    // Four separate, broad white petals. Distant flowers keep the same
    // outline and gold disc without tessellating each filament.
    for (let i = 0; i < 4; i++) {
      blade(
        start,
        dir,
        around(phase + (i * PI) / 2),
        len * 0.49,
        len * 0.192,
        len * (0.143 + 0.034 * sin(phase + i * 7)),
        -len * 0.037,
        colour,
        {
          panel: 1,
          fold: 0.19,
          shape: 0.453,
          flare: 0.74,
          ripple: 0.043,
          phase: phase + i,
          rows: compact ? 3 : 10,
          cols: compact ? 2 : 6,
        },
      )
    }
    bead(
      start,
      dir,
      len * (compact ? 0.149 : 0.073),
      len * 0.117,
      pollen,
      compact ? 5 : 10,
      compact ? 2 : 4,
    )
    if (compact) return
    const anther = new Color('#b2612d')
    for (let i = 0; i < 64; i++) {
      const r = Math.sqrt((i + 0.5) / 64)
      const tip = shift(start, dir, len * (0.203 - 0.073 * r + 0.024 * sin(i * 17))).addScaledVector(
        around(phase + i * turn),
        len * (0.041 + 0.171 * r),
      )
      tube(start, tip, len * 0.005, len * 0.003, colour, 3)
      bead(tip, dir, len * 0.009, len * 0.017, r > 0.6 ? anther : pollen, 4, 3)
    }
    return
  }
  if (p.species === 'Serviceberry' && p.season?.seedFrac) {
    for (let i = 0; i < 6; i++) {
      const end = shift(shift(start, dir, len * (.12 + i * .1)), around(i * 2.4), len * .15)
      tube(start, end, .012 * len, .008 * len, green)
      bead(end, dir, len * .11, len * .12, colour, 6, 4)
    }
    return
  }
  // Cane templates are built at unit length, then scaled to the actual shoot.
  const elder = p.species === 'American Elderberry'
  const choke = p.species === 'Black Chokeberry'
  if (form === 'bloom' && p.species === 'Staghorn Sumac') {
    // A tapered spike with overlapping tufts of drupes, not a flat flower.
    const tip = shift(base, dir, len * 0.96)
    tube(start, tip, len * 0.18, len * 0.036, colour, 8)
    const count = compact ? 22 : 42
    for (let i = 0; i < count; i++) {
      const t = (i + 0.5) / count
      const axis = shift(start, dir, len * 0.74 * t)
      const q = shift(axis, around(turn * i), len * (0.155 - 0.12 * t))
      const size = len * (0.087 - 0.045 * t)
      bead(q, dir, size, size * 1.55, colour.clone().multiplyScalar(1.2 + 0.35 * sin(i)), 5, 3)
    }
    return
  }
  if (form === 'bloom' && (elder || choke || p.species === 'Common Ninebark')) {
    // Lift the dome clear of the last leaves; hang fruit on a longer stalk.
    const count = choke ? 12 : elder ? 43 : 24
    const radius = len * (elder ? 0.42 : choke ? 0.21 : 0.164)
    const size = len * (elder ? 0.066 : choke ? 0.062 : 0.045)
    const fork = shift(start, dir, len * (elder ? 0.36 : choke ? 0.65 : 0.49))
    if (!elder) colour.multiplyScalar(choke ? 0.3 : 1.65)
    tube(start, fork, 0.012 * len, 0.009 * len, green, 4)
    for (let i = 0; i < count; i++) {
      const t = (i + 0.5) / count
      const rise = elder ? 0.24 - 0.05 * t : choke ? 0.33 - 0.19 * t : 0.22 - 0.13 * t
      const q = shift(shift(fork, dir, len * rise), around(i * turn), radius * Math.sqrt(t))
      tube(fork, q, len * 0.005, len * 0.003, green, 3)
      // Small adjoining floret groups read as one broad, nearly level cyme.
      bead(q, dir, size, size * (choke ? 1 : elder ? 0.62 : 0.85), colour, compact ? (choke ? 6 : 4) : 7, compact ? (choke ? 3 : 2) : 4)
    }
    return
  }
  if (gumBlossom(p)) {
    const cup = shift(start, dir, len * 0.064)
    bead(cup, dir, len * 0.136, len * 0.14, colour, compact ? 5 : 9, 4)
    const count = compact ? 12 : 52
    for (let i = 0; i < count; i++) {
      const t = Math.sqrt((i + 0.5) / count)
      const radial = around(phase + i * turn)
      const foot = shift(cup, radial, len * 0.096 * t)
      const tip = shift(cup, radial, len * 0.47 * t).addScaledVector(
        dir,
        len * (0.63 - 0.42 * t ** 2 + 0.052 * sin(5 * i)),
      )
      tube(foot, tip, len * (compact ? 0.023 : 0.011), len * 0.008, colour, 3)
      bead(tip, dir, len * 0.019, len * 0.026, pollen, compact ? 3 : 5, 3)
    }
    return
  }
  if (form === 'bloom' && p.species === 'Flame of the Forest') {
    const keel = around(phase)
    const calyx = shift(start, dir, len * 0.098)
    bead(calyx, dir, len * 0.132, len * 0.16, new Color('#532c24'), 6, 3)
    // The strongly curved keel stands above the two shorter wing petals.
    for (const sign of [-1, 1]) {
      const wing = around(phase + sign * 1.26)
      blade(calyx, dir, wing, len * 0.273, len * 0.183, len * 0.449, len * 0.143, colour, {
        rows: compact ? 3 : 7,
        cols: compact ? 2 : 4,
        fold: 0.62,
      })
    }
    blade(calyx, dir, keel, len * 0.443, len * 0.156, len * 0.692, len * 0.243, colour, {
      rows: compact ? 5 : 11,
      cols: compact ? 3 : 6,
      fold: 0.94,
      flare: -0.45,
    })
    return
  }
  if (form === 'cone') {
    const core = shift(base, dir, len * 0.54)
    bead(core, dir, len * 0.177, len * 0.398, colour, compact ? 8 : 16, compact ? 5 : 10, 'cone')
    const n = compact ? 13 : 39
    for (let i = 0; i < n; i++) {
      const u = (i + 0.5) / n,
        ray = around(i * turn)
      const root = shift(shift(start, dir, len * 0.65 * u), ray, len * 0.116 * sin(PI * u))
      const axis = ray
        .clone()
        .multiplyScalar(0.84 - 0.52 * u)
        .addScaledVector(dir, 0.71)
        .normalize()
      blade(
        root,
        ray.clone().cross(dir).normalize(),
        axis,
        len * (0.22 - 0.09 * u),
        0.085 * len,
        0.035 * len,
        0.026 * len,
        colour.clone().multiplyScalar(0.75 + 0.45 * u),
        { rows: compact ? 2 : 4, cols: 2, shape: 0.42, fold: 0.67 },
      )
    }
    return
  }
  if (fruitShape(form) && Object.hasOwn(fruitGroups, p.species)) {
    const [full, few, radius, half, spread, drop, unripe] = fruitGroups[p.species]
    const pepper = full > 9
    // Dense heads need fewer, slightly fatter berries on the distant shoots.
    const count = compact ? few : full
    const size = len * (compact && pepper ? 1.24 : 1)
    const early = new Color(unripe).multiply(tint)
    if (pepper) tube(start, shift(base, dir, len * drop), 0.012 * len, 0.006 * len, green, 3)
    for (let i = 0; i < count; i++) {
      const t = (i + 0.5) / count
      const ray = around(phase + i * turn)
      const reach = len * spread * (pepper ? 1.12 - 0.8 * t : 0.62 + 0.38 * sin(i * 5 + phase))
      const fall = len * (pepper ? 0.24 + (drop - 0.24) * t : drop * (0.72 + 0.28 * cos(i * 3 + phase)))
      const q = shift(shift(base, dir, fall), ray, reach)
      const root = pepper ? shift(base, dir, fall * 0.82) : shift(base, dir, len * 0.06)
      if (!compact || !pepper) tube(root, q, len * 0.011, len * 0.008, green, 3)
      const ripe = colour.clone().lerp(early, (i * 0.618 + phase) % 1 > 0.72 ? 0.8 : 0.1)
      bead(q, dir, size * radius, size * half, ripe, compact ? (pepper ? 4 : 8) : 12, compact ? (pepper ? 3 : 5) : 8)
      if (p.species === 'Rio Grande Cherry')
        for (let k = 0; k < 3; k++)
          blade(shift(q, dir, size * half * 0.9), dir, around(k * 2.1), len * 0.07, len * 0.025, len * 0.03, 0, green, { rows: 2, cols: 2 })
    }
    return
  }
  if (fruitShape(form)) {
    const apple = form === 'apple'
    const [profile, radius, half] = fruitProfiles[p.species] ?? [form, apple ? 0.41 : 0.39, 0.39]
    const core = shift(base, dir, 0.56 * len)
    if (profile !== form) tube(start, core, 0.012 * len, 0.008 * len, green)
    bead(core, dir, len * radius, len * half, colour, compact ? 14 : 28, compact ? 9 : 18, profile)
    bead(
      shift(core, dir, len * (profile === 'apple' ? 0.311 : half * 0.99)),
      dir,
      len * 0.061,
      len * 0.021,
      new Color('#74462e'),
      compact ? 4 : 7,
      compact ? 2 : 4,
    )
    if (apple) tube(start, core, 0.016 * len, 0.01 * len, green)
    for (let i = 0; i < 5; i++)
      blade(
        apple ? shift(start, dir, 0.063 * len) : start,
        dir,
        around((i * 2 * PI) / 5),
        len * 0.16,
        len * 0.029,
        len * 0.018,
        -len * 0.017,
        green,
        compact ? { rows: 2, cols: 2 } : undefined,
      )
    return
  }
  if (form === 'brush' && (p.species === 'Coast Banksia' || p.species === 'Firewood Banksia')) {
    const firewood = p.species === 'Firewood Banksia'
    const style = firewood ? colour.clone().lerp(new Color('#ffe1cf'), 0.77) : colour
    const end = shift(base, dir, len * 0.96)
    tube(start, end, len * 0.109, len * 0.094, colour, 9)
    for (let i = 0; i < 66; i++) {
      const t = (i + 0.5) / 66
      const foot = shift(start, dir, len * 0.74 * t)
      const ray = around(phase + i * turn)
      const tip = shift(
        foot,
        ray,
        len * ((firewood ? 0.25 - 0.102 * t * t : 0.22) + 0.024 * sin(i * 19)),
      ).addScaledVector(dir, len * 0.057)
      tube(foot, tip, len * 0.037, len * 0.019, colour, 4)
      bead(tip, ray, len * 0.024, len * 0.033, style, 4, 2)
    }
    return
  }
  if (form === 'brush' && p.species === 'Chinese Fringetree') {
    for (let j = 0; j < 5; j++) {
      const root = shift(start, around(phase + j * turn), len * 0.235).addScaledVector(
        dir,
        len * (0.25 + j * 0.055),
      )
      tube(start, root, len * 0.014, len * 0.009, green, 4)
      for (let k = 0; k < 4; k++)
        blade(
          root,
          dir,
          around(phase + j * turn + (k * PI) / 2),
          len * 0.364,
          len * 0.041,
          len * 0.215,
          len * 0.094,
          colour,
          { rows: 5, cols: 2 },
        )
    }
    return
  }
  if (form === 'raceme' && p.species === 'Chinese Wingnut') {
    const seed = shift(start, dir, len * 0.24)
    tube(start, seed, len * 0.021, len * 0.017, green, 4)
    bead(seed, dir, len * 0.167, len * 0.171, colour, 6, 3)
    for (let k = 0; k < 2; k++)
      blade(
        seed,
        dir,
        around(phase + k * PI),
        len * 0.491,
        len * 0.199,
        len * 0.183,
        -len * 0.095,
        colour,
        { rows: 4, cols: 3 },
      )
    return
  }
  if (form === 'brush' || form === 'silk') {
    const silk = form === 'silk'
    for (let i = 0; i < 52; i++) {
      const t = (i + 0.5) / 52,
        ray = around(i * turn + phase)
      const foot = shift(start, ray, len * 0.095 * t)
      const mid = shift(foot, dir, len * 0.31).addScaledVector(ray, t * len * 0.16)
      const tip = shift(foot, dir, len * (0.77 - 0.37 * t * t + 0.044 * cos(i * 47))).addScaledVector(
        ray,
        len * t * 0.51,
      )
      tube(foot, mid, len * 0.009, len * 0.0075, silk ? new Color('#ffede5') : colour, 4)
      tube(mid, tip, len * 0.0075, len * 0.005, colour, 4)
      bead(tip, dir, len * 0.012, len * 0.019, silk ? colour : pollen, 4, 3)
    }
    bead(start, dir, len * 0.108, len * 0.093, green)
    return
  }
  if (form === 'wattle') {
    if (p.species === 'Babul') {
      const ball = shift(base, dir, len * 0.64)
      tube(start, ball, len * 0.022, len * 0.014, green)
      bead(ball, dir, len * 0.25, len * 0.25, colour, 12, 8)
      for (let j = 0; j < 78; j++) {
        const z = (j + 0.5) / 39 - 1
        const ray = around(j * turn)
          .multiplyScalar(Math.sqrt(1 - z * z))
          .addScaledVector(dir, z)
        tube(
          shift(ball, ray, len * 0.24),
          shift(ball, ray, len * (0.31 + 0.023 * cos(j))),
          len * 0.017,
          len * 0.009,
          colour,
          3,
        )
      }
      return
    }
    const end = shift(base, dir, len * 0.87)
    tube(start, end, len * 0.014, len * 0.007, green)
    for (let i = 0; i < 10; i++) {
      const joint = shift(start, dir, i * len * 0.067)
      const ball = shift(joint, around(phase + i * turn), len * 0.22)
      tube(joint, ball, len * 0.007, len * 0.004, green, 4)
      bead(ball, dir, len * 0.14, len * 0.14, colour, 10, 7)
      for (let j = 0; j < 54; j++) {
        const z = (j + 0.5) / 27 - 1
        const ray = around(j * turn)
          .multiplyScalar(Math.sqrt(1 - z * z))
          .addScaledVector(dir, z)
        tube(
          shift(ball, ray, len * 0.115),
          shift(ball, ray, len * (0.174 + 0.014 * cos(13 * j))),
          len * 0.012,
          len * 0.006,
          colour,
          3,
        )
      }
    }
    return
  }
  if (form === 'bloom' && (p.species === 'Flowering Dogwood' || p.species === 'Kousa Dogwood')) {
    const pointed = p.species === 'Kousa Dogwood'
    for (let i = 0; i < 4; i++) {
      const ray = around(phase + (i * PI) / 2)
      blade(
        start,
        dir,
        ray,
        len * (pointed ? 0.55 : 0.48),
        len * (pointed ? 0.14 : 0.183),
        len * (i % 2 ? 0.098 : 0.041),
        -len * 0.062,
        colour,
        {
          panel: 1,
          shape: pointed ? 1.07 : 0.51,
          flare: pointed ? -0.37 : 0.63,
          fold: 0.24,
          notch: pointed ? 0 : 0.102,
        },
      )
    }
    for (let i = 0; i < 15; i++) {
      const pt = shift(start, around(i * turn), len * 0.096 * Math.sqrt(i / 15)).addScaledVector(
        dir,
        len * (0.083 - i * 0.002),
      )
      bead(pt, dir, 0.025 * len, 0.067 * len, new Color(pointed ? '#adbf56' : '#dfc353'), 5, 3)
    }
    return
  }
  const magnolia = form === 'magnolia',
    pea = form === 'raceme' || form === 'redbud' || p.species === 'Desert Ironwood'
  const trumpet =
    [
      'Golden Trumpet Tree',
      'Handroanthus chrysanthus',
      'Pink Trumpet Tree',
      'Jacaranda',
      'Illawarra Flame Tree',
    ].includes(p.species) || form === 'rhododendron'
  const fire = form === 'firebush'
  const throat = fire ? 0.5 : trumpet ? 0.36 : 0
  const hub = shift(start, dir, len * throat)
  if (throat) tube(start, hub, len * 0.044, len * (fire ? 0.075 : 0.172), colour, 14)
  const cherry = p.species === 'Cherry Bloom'
  const count = magnolia ? 9 : cherry ? 15 : fire ? 4 : 5
  for (let i = 0; i < count; i++) {
    const ray = around(phase + i * (magnolia || cherry ? turn : (2 * PI) / count))
    const whorl = magnolia ? Math.floor(i / 3) : cherry ? Math.floor(i / 5) : 0
    const wide = pea && i === 0
    const spread = fire ? 0.19 : trumpet ? 0.36 : pea && !wide ? 0.26 : 0.49 - 0.089 * whorl
    const width = fire ? 0.05 : wide ? 0.34 : pea ? 0.138 : form === 'floss' ? 0.172 : 0.224
    const rise = fire ? 0.125 : trumpet ? 0.242 : magnolia ? 0.41 + 0.16 * whorl : pea ? 0.46 : 0.215
    const marked = i === 0 && ['Royal Poinciana', 'Blue Palo Verde'].includes(p.species)
    const col = marked
      ? colour.clone().lerp(new Color(p.species === 'Blue Palo Verde' ? '#ee530e' : '#fff1cb'), 0.72)
      : colour
    blade(
      shift(hub, ray, len * (fire ? 0.06 : throat * 0.26)),
      dir,
      ray,
      len * spread,
      len * width * (cherry ? 1 - 0.13 * whorl : 1),
      len * (rise + (cherry ? 0.084 * whorl : 0) + 0.055 * sin(phase + i * 23)),
      len * (fire ? 0.081 : trumpet ? 0.02 : -0.089),
      cherry ? col.clone().lerp(new Color(0xffffff), 0.12 * whorl) : col,
      {
        panel: 1,
        fold: 0.28,
        shape: magnolia ? 0.59 : 0.77,
        notch: p.species === 'Fuji Cherry' ? 0.073 : 0,
        flare: 1.15,
        ripple: magnolia ? 0.039 : 0.103,
        phase: phase + i,
        rows: 10,
        cols: 6,
      },
    )
  }
  bead(
    hub,
    dir,
    len * (trumpet ? 0.165 : 0.088),
    len * (magnolia ? 0.28 : 0.121),
    magnolia ? new Color('#d8bf92') : colour,
  )
  if (form === 'floss') {
    const ivory = new Color('#ffedc4')
    const end = shift(hub, dir, 0.42 * len)
    tube(hub, end, 0.061 * len, 0.037 * len, ivory, 10)
    bead(end, dir, 0.04 * len, 0.047 * len, pollen)
    return
  }
  const stamens = fire ? 1 : pea ? 4 : magnolia ? 30 : 13
  for (let i = 0; i < stamens; i++) {
    const ray = around(phase + i * turn)
    const tip = shift(hub, dir, len * (fire ? 0.4 : 0.24 + 0.085 * cos(i * 33))).addScaledVector(
      ray,
      len * (fire ? 0.035 : 0.115 + 0.048 * sin(i * 17)),
    )
    tube(hub, tip, 0.007 * len, 0.005 * len, pollen, 4)
    bead(tip, dir, len * 0.014, len * 0.026, pollen, 5, 3)
  }
}
