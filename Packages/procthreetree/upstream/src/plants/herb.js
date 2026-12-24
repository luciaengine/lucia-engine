import { nativeLeaf, folded } from './native-leaves.js'
import { Color, Vector3 } from 'three'
import { frame, surfaces } from './surfaces.js'

const up = new Vector3(0, 1, 0)
const turn = Math.PI * (3 - Math.sqrt(5))
const ray = (a) => new Vector3(Math.cos(a), 0, Math.sin(a))
const off = (p, d, l) => p.clone().addScaledVector(d, l)
const shade = (c, v) => c.clone().multiplyScalar(v)

// Measurements in metres at mature size. Scale the entire plant, not just its internodes.
export function herb(p, s, batch, rng) {
  const season = p.season
  const cup = season && p.species === 'Cup Plant'
  if (cup) s = { ...s, stems: 2, nodes: 7, radius: .064, habit: { ...s.habit, taper: .08, splay: .39 } }
  const milkweed = season && p.species === 'Common Milkweed'
  if (milkweed) {
    // Blades expand ahead of stem elongation; don't shrink them twice in June.
    const expansion = Math.min(3, (s.height / p.height) ** .72)
    s = { ...s, width: .18 * expansion, length: .27 * expansion,
      nodes: p.height < .26 ? 3 : p.height < .7 ? 5 : 9, radius: .078 }
  }
  if (season?.rosette && p.species === 'Lanceleaf Coreopsis') {
    const crown = surfaces(batch, { height: Math.min(1, p.height / .28) })
    for (let i = 0; i < 18; i++) {
      crown.blade(new Vector3(), up, ray(i * turn + p.seed), .08 + i * .003, .016,
        .075 - i * .003, .024, new Color(p.leaf), { shape: .58 })
    }
    return { count: 18 }
  }
  if (season?.meadow === 'capsule') {
    const burgundy = season.resting && p.species === 'Foxglove Beardtongue'
    const basal = surfaces(batch, { ...p, height: burgundy ? 1.6 : 1 })
    const colour = new Color(burgundy ? '#932745' : season.resting ? '#783946' : '#507b38')
    for (let i = 0; i < 16; i++) basal.blade(new Vector3(), up, ray(i * turn + p.seed),
      .105 + .035 * Math.sin(i), burgundy ? .036 : .024, burgundy ? .05 : .025, .014, shade(colour, .85 + .025 * i))
    if (season.resting && season.stubble) return { count: 16 }
  }
  if ((season?.meadow || season?.woodland) && season.resting && season.winter === 'collapses') {
    const { blade } = surfaces(batch, { ...p, height: 1 })
    if (s.wetland === 'pad') {
      // Dormant rhizome below the water plane, no emergent litter.
      blade(new Vector3(0, -.08, 0), up, ray(rng() * 6.28), .012, .004, .002, 0, new Color('#463626'))
      return { count: 1 }
    }
    if (season.woodland && ["Dutchman’s Breeches", "Dutchman's Breeches", 'Spring Beauty', 'Trout Lily'].includes(p.species)) {
      blade(new Vector3(0, -.05, 0), up, ray(0), .012, .004, .002, 0, new Color(season.dry))
      return { count: 1 }
    }
    for (let i = 0; i < 9; i++) blade(new Vector3(), up, ray(i * turn), .045 + .04 * rng(), .009, .024, .018, new Color(season.dry))
    return { count: 9 }
  }
  if (season && p.species === 'Tall Coreopsis') s = { ...s, width: .022, radius: .032, nodes: 15 }
  const wand = season && ['Marsh Blazing Star', 'Rough Blazing Star', 'Cylindrical Blazing Star'].includes(p.species)
  if (wand) s = { ...s, stems: Math.min(3, s.stems), radius: .009, floretRadius: s.floretRadius * .64,
    nodes: 44, length: .164, width: .006, shape: 'linear' }
  const butterfly = season && p.species === 'Butterfly Milkweed'
  const dock = season && p.species === 'Prairie Dock'
  const mint = season && p.species === 'Virginia Mountain Mint'
  if (dock) s = { ...s, stems: 2, branches: 3, radius: .041, girth: .006, reach: .34 }
  if (season && p.species === 'Spotted Joe Pye Weed') s = { ...s, stems: 5, radius: s.radius * 1.58 }
  if (mint) s = { ...s, stems: 10, girth: .0026, width: .011, radius: .019, branches: 5 }
  if (butterfly) s = { ...s, stems: 6, branches: 2, reach: .137, nodes: 27, radius: .029, florets: 20,
    width: .019, length: .104, habit: { ...s.habit, variation: .23, root: .16, splay: .68 } }
  const culver = season && p.species === "Culver's Root"
  if (culver) s = { ...s, stems: 3, radius: .008, length: .14, width: .031, spike: .24 }
  if (season && s.head === 'onion') s = { ...s, length: s.length * .72 }
  if (season && p.species === 'Gray-headed Coneflower') s = { ...s, length: .185, width: .115, divided: 3 }
  // Draw the old crown in metres, independent of the new shoot scale and RNG.
  if (season?.stubble || (season?.thatch && !season.resting && s.tuft !== 'june')) {
    const old = surfaces(batch, { ...p, height: 1 })
    const dry = new Color(season.stubble ? '#c5a575' : season.dry)
    const cut = season.stubble > 0
    const left = cut ? season.stubble : season.thatch
    const count = Math.ceil((s.tuft ? (cut ? 176 : 164) : (cut ? 14 : 7)) * left)
    for (let i = 0; i < count; i++) {
      const d = ray(i * turn + p.seed)
      const f = Math.sqrt((i * .618 % 1))
      const base = d.clone().multiplyScalar(f * (s.tuft ? Math.min(.115, s.height * .12) : .046))
      const rise = cut ? .043 + .039 * (1 - f) + .018 * Math.sin(i * 13 + p.seed) : s.height * left * (.8 - .5 * f)
      const tip = off(base, d, cut ? .024 : s.height * (.05 + .18 * f) * Math.sqrt(left)).addScaledVector(up, rise)
      if (s.tuft) old.blade(base, up, d, base.distanceTo(tip) * (cut ? .2 + .36 * f : .25 + .38 * f), .0024, rise, cut ? 0 : rise * .44, dry, { rows: 5, cols: 1 })
      else old.tube(base, tip, .003, .002, dry, 4)
    }
    if (cut && season.resting) {
      // Overlapping bud scales at the centre survive the March cleanup.
      for (let i = 0; i < 17; i++) {
        const d = ray(i * turn + p.seed), f = Math.sqrt(i / 17)
        const base = d.clone().multiplyScalar(f * (s.tuft ? .068 : .032))
        old.blade(base, up, d, .03, .009, .052 - .022 * f, .012,
          new Color(i % 3 ? '#755533' : '#938544'), { rows: 4, cols: 2 })
      }
      return { count }
    }
  }
  const showing = !season || season.stage === 'bud' || season.flowerOpen || season.seedFrac
  const spent = season && !season.flowerOpen && season.seedFrac > 0
  const { tube, blade, bead, strip, compassLeaf, fanLeaf } = surfaces(batch, { ...p, height: p.height / s.height })
  const H = s.height,
    phase = rng() * 6.28
  const leaf = new Color(p.leaf),
    tips = new Color(p.tips),
    core = new Color(s.core ?? p.tips)
  if (season) {
    if (season.stage === 'bud') tips.copy(leaf)
    if (season.flowerOpen && p.species === 'Foxglove Beardtongue') tips.setRGB(3, 3, 3)
    if (milkweed && season.flowerOpen) tips.set('#ff80b3')
    if (season.flowerOpen && s.head === 'globe') tips.set(season.flower)
    if (spent) {
      core.set(season.dry)
      tips.set(s.head === 'brush' ? '#d8be94' : season.dry)
    }
    if (spent && season.meadow === 'spray' && !season.resting) tips.set('#d6be98')
    if (s.tuft === 'panicle' && showing) tips.set('#cf913e')
    if (s.tuft === 'fountain' && showing) tips.set('#dbbc83')
    if (s.tuft && season.lodging) tips.lerp(new Color('#ddcba8'), season.lodging)
    if (p.species === 'Spotted Joe Pye Weed' && season.flowerOpen) tips.set('#c27da8')
    if (season.flowerOpen && s.head === 'daisy') core.copy(dock ? tips : new Color('#a8a58c'))
    if (butterfly && season.flowerOpen) tips.lerp(core, .34)
    if (s.head === 'onion' && season.flowerOpen) tips.lerp(new Color('#fff4ea'), .68)
    if (season.flowerOpen && p.species === 'Gray-headed Coneflower') core.lerp(leaf, .32).lerp(new Color(s.core), season.seedFrac)
    if (dock) tips.set(spent ? '#45372b' : '#ffce16')
    if (season.meadow === 'composite') {
      if (season.flowerOpen) core.set(s.core ?? '#b57614')
      if (spent) core.set('#563d29')
      if (spent && s.head === 'ray' && !season.resting) tips.set('#eadcbe')
    }
  }
  if (['dry', 'faded'].includes(p.variant)) {
    leaf.lerp(new Color('#b99452'), 0.75)
    tips.lerp(new Color('#dec194'), 0.6)
  }
  // A pointed spikelet as a flat scale turned at random about its stem.
  const thread = batch.geometry ? 0 : 1.1 * H * p.spread / p.resolution
  const glumeScale = (from, dir, length, width, colour) => {
    const half = Math.max(width, thread)
    strip([from, off(from, dir, length * .42), off(from, dir, length)], [half * .3, half, half * .12],
      ray(rng() * 6.28).cross(dir).normalize(), colour)
  }
  const number = Math.round(
    (s.stems ?? s.count) * p.density * (p.variant === 'sparse' ? 0.55 : p.variant === 'peak' ? 1.3 : 1),
  )
  const twig = (a, b, r, c = leaf) => tube(a, b, r, r * 0.74, c, 4)
  // Only the three Michigan Liatris recipes supply a floret spread.
  // Fan individual corollas out from inside the involucre. Their tapered
  // styles extend past the rim; there is no shared cap seen from above.
  function tuft(hub, angle, count) {
    const radius = s.floretRadius
    for (let i = 0; i < count; i++) {
      const d = ray(angle + i * turn + .35 * rng())
      const r = Math.sqrt((i + .5) / count)
      const root = off(hub, d, .22 * radius * r)
      const mouth = off(root, d, .62 * radius * r)
        .addScaledVector(up, radius * (.85 - .52 * r * r + .26 * rng()))
      const tip = off(mouth, d, radius * (.12 + .36 * rng()) * r)
        .addScaledVector(up, radius * (.24 + .55 * rng()))
      tube(root, mouth, .13 * radius, .075 * radius, shade(tips, .68 + .54 * rng()), 3)
      tube(mouth, tip, .037 * radius, .009 * radius, shade(tips, 1.2 + .6 * rng()), 3)
    }
  }
  let focus,
    best = -Infinity
  if (s.tuft === 'mound') {
    // Old sheaths support a raised crown. Outer leaves bend back to the ground.
    const straw = new Color('#88643c')
    for (let i = 0; i < number; i++) {
      const a = phase + i * turn, d = ray(a), layer = Math.sqrt(rng())
      const foot = off(new Vector3(), d, (.095 + .06 * rng()) * layer)
      const crown = off(foot, up, .22 - .09 * layer + .07 * rng()).addScaledVector(d, .03 * layer)
      if (layer > .78) blade(crown, up, d, .06 + .12 * rng(), .005, -crown.y, .04, shade(straw, .6 + rng()), {rows: 6, cols: 2})
      tube(foot, crown, .013, .008, shade(straw, .45 + .65 * rng()), 4)
      const reach = .055 + layer * (.19 + .17 * rng())
      blade(crown, up, ray(a + .42 * rng()), reach, .003,
        .49 - .59 * layer ** 2 + .12 * (rng() - .5), .12 + .21 * layer,
        shade(leaf, .68 + rng() * .75), {rows: 14, cols: 2, flare: -.6})
      if (showing && i % (season?.spentSedge ? 87 : 29) === 0) {
        const tip = off(crown, d, .19 * rng()).setY(H - .115 * rng())
        twig(crown, tip, .0016)
        for (const dy of [0, -.056, -.092]) {
          const q = season ? tip.clone().lerp(crown, -dy / (tip.y - crown.y)) : off(tip, up, dy)
          bead(q, up, season ? .004 : .0026, .019, shade(tips, .56), 6, 4)
        }
      }
    }
    return { count: number }
  }
  if (s.head === 'milkweed') {
    if (season?.flowerOpen) s = { ...s, radius: s.radius * 1.4 }
    for (let i = 0; i < number; i++) {
      const a = phase + turn * i, d = ray(a)
      const root = off(new Vector3(), d, s.spread * .36 * Math.sqrt(i / number))
      const top = off(root, d, .11 * rng()).setY(H * (i ? .56 + .48 * rng() : 1))
      twig(root, top, s.girth)
      for (let j = 0; !season?.resting && j < s.nodes; j++) {
        const t = (j + .5) / s.nodes, q = root.clone().lerp(top, t)
        for (let k = 0; k < s.whorl; k++) {
          const length = s.length * (.6 + .5 * rng()) * (1 - .46 * t ** 4)
          blade(q, up, ray(a + j * turn + k * 6.28 / s.whorl), length, s.width / 2,
            length * (t - .5 + .42 * rng()), .012, shade(leaf, .74 + .55 * rng()), {rows: 6, cols: 2})
        }
      }
      if (!showing) continue
      for (let j = 0; j < (i ? 2 : 3); j++) {
        const q = root.clone().lerp(top, 1 - .115 * j)
        const hub = off(q, ray(a + j * turn), j ? .043 : .006).addScaledVector(up, .018)
        twig(q, hub, .001)
        if (season && !season.flowerOpen) {
          head(hub, s.radius)
          continue
        }
        focus ??= [...hub.clone().multiplyScalar(p.height / H), .06 * p.height / H, .35, .5, .79]
        for (let k = 0; k < s.florets; k++) {
          const r = Math.sqrt(k / s.florets)
          const floret = off(hub, ray(turn * k), s.radius * r).addScaledVector(up, .019 - .011 * r * r)
          twig(hub, floret, .00036)
          bead(floret, up, season ? .007 : .0048, .0039, k % 4 ? tips : new Color(0xd8e4b2), 5, 3)
        }
      }
    }
    return { count: number, bloomFocus: focus }
  }
  function head(q, r) {
    if (!showing) return
    if (spent && season.snow && r > .012) {
      const cap = Math.min(.038, r * .8) * Math.sqrt(season.snow)
      bead(off(q, up, r * .51), up, cap, cap * .46, new Color('#eff6fc'), 6, 3)
    }
    if (season?.stage === 'bud') {
      const aster = p.species === 'New England Aster'
      bead(q, up, r * (aster ? .68 : .29), r * .43, aster ? new Color('#9c9d69') : leaf)
      return
    }
    if (s.head === 'bergamot') {
      bead(q, up, .61 * r, .5 * r, core)
      if (!spent) for (let k = 0; k < 44; k++) {
        const d = ray(k * turn)
        const root = off(q, d, r * .43).addScaledVector(up, r * .18)
        const tip = off(root, d, .021 * k / 44).addScaledVector(up, .029 - .017 * k / 44)
        tube(root, tip, .001, .0021, tips, 5)
        blade(tip, up, d, .009, .002, .006, 0, tips)
      }
      return
    }
    if (spent && (p.species === 'Butterfly Milkweed' || season.meadow === 'milkweed')) {
      // Two valves gape in autumn; the silks disperse before winter.
      const split = season.day >= 270 || season.day < 80 || (season.meadow && season.resting)
      const husk = new Color('#996d42')
      if (!split && milkweed) {
        const centre = off(q, up, .095)
        bead(centre, up, .047, .105, new Color('#adba60'), 12, 9)
        // Scatter raised tubercles along the ellipsoid rather than painting the atlas.
        for (let i = 0; i < 48; i++) {
          const t = (i + .5) / 24 - 1
          const axis = ray(i * turn)
          const bump = off(centre, axis, .046 * Math.sqrt(1 - t * t)).addScaledVector(up, .105 * t)
          bead(bump, axis, .006, .009, new Color('#829345'), 5, 3)
        }
      } else if (!split) bead(q, up, .012, .048, tips)
      else for (const sign of [-1, 1]) {
        const size = milkweed ? 2 : 1
        blade(q, up, ray(phase + sign * 1.57), .023 * size, .009 * size, .075 * size, .018 * size, husk, { fold: .8 })
        if (season.day >= 270 && season.day < 315) for (let i = 0; i < 17; i++) {
          const foot = off(q, up, milkweed ? .108 : .026 * size)
          const silk = new Color('#fcf6dc')
          if (milkweed) {
            silk.multiplyScalar(2)
            foot.x += sign * .016
            blade(foot, up, ray(phase + i * turn), .032 + i * .003, .007, .095 + .025 * Math.sin(i), .014, silk)
          } else blade(foot, up, ray(phase + i * turn), .014 + i * .001, .001, .055 + .017 * Math.sin(i), .012, silk)
        }
      }
      return
    }
    if (spent && s.head === 'fuzz') {
      bead(q, up, r * .83, r * .38, new Color('#bd9b74'))
      return
    }
    if (spent && ['ray', 'frost', 'flat'].includes(s.head)) {
      bead(q, up, r * .58, r * .49, tips)
      return
    }
    const score = q.y + q.z * 0.65
    if (score > best) {
      best = score
      focus = [...q.clone().multiplyScalar(p.height / H), (r * 2 * p.height) / H, 0.35, 0.5, 0.79]
    }
    const color = shade(tips, 0.82 + 0.36 * rng())
    if (p.variant === 'buds') {
      bead(q, up, r * 0.25, r * 0.36, leaf)
      return
    }
    if (s.head === 'smoke') {
      if (spent || (season?.seedFrac && q.z > 0)) {
        for (let i = 0; i < 56; i++) blade(q, up, ray(i * turn), .032 * rng(), .0008,
          .035 + .025 * rng(), .012, new Color(i % 3 ? '#ce8991' : '#f1d7c7'))
        return
      }
      color.lerp(new Color('#a56b79'), .65)
      // Spring: three recurved pedicels, with the cream petals barely exposed.
      const phase = rng() * 6.28
      for (let j = 0; j < 3; j++) {
        const d = ray(phase + j * 2.0944), reach = .034 + rng() * .021
        let prev = q
        for (let k = 1; k <= 8; k++) {
          const t = k / 8
          const next = off(q, d, reach * Math.sin(t * 1.57)).addScaledVector(up, reach * t * (2 - 1.7 * t))
          twig(prev, next, .00095, color)
          prev = next
        }
        const axis = d.clone().multiplyScalar(.34).sub(up).normalize()
        bead(off(prev, axis, r), axis, .72 * r, r, color, 8, 5)
        bead(off(prev, axis, 1.95 * r), axis, .37 * r, .24 * r, core)
        for (let k = 0; k < 5; k++)
          blade(prev, axis, frame(axis)(k * 1.257), .56 * r, .22 * r, 2 * r, .21 * r, color)
      }
      return
    }
    if (s.head === 'globe') {
      bead(q, up, r * .72, r * .78, color)
      for (let i = 0; i < 64; i++) {
        const y = 1 - i / 32, d = ray(i * turn)
        const axis = d.multiplyScalar(Math.sqrt(1 - y * y)).addScaledVector(up, y)
        bead(off(q, axis, .76 * r), axis, r * .15, r * .28, shade(color, .8 + rng() * .45), 4, 2)
      }
      return
    }
    if (s.head === 'daisy') {
      const axis = ray(rng() * 6.28).addScaledVector(up, dock ? 1.65 : season && p.species === 'Gray-headed Coneflower' ? 12 : s.drop ? 4 : s.rays === 24 ? .35 + rng() * .32 : .5 + rng()).normalize()
      const radial = frame(axis)
      const ratibida = season && p.species === 'Gray-headed Coneflower'
      const cone = p.species === 'Gray-headed Coneflower'
      bead(cone ? off(q, axis, (ratibida ? .72 : .39) * r) : q, axis, r * (ratibida ? .29 : cone ? .28 : .32),
        r * (ratibida ? .82 : cone ? .54 : s.drop ? .56 : .2), core, 12, 5)
      const rays = season ? Math.ceil((ratibida ? 7 : s.rays) * Math.min(1, season.flowerOpen * 1.7)) : s.rays
      const divisions = ratibida || season?.meadow ? rays : s.rays
      for (let k = 0; k < rays; k++) {
        const dir = radial(k * Math.PI * 2 / divisions)
        blade(off(q, dir, .2 * r), axis, dir, r * (cone ? .29 : s.drop ? .5 : .8), r * (ratibida ? .105 : s.rays > 15 ? .1 : .2),
          r * (s.drop ?? (rng() - .7) * .32), .11 * r, color, { panel: 1, flare: .75, notch: p.species === 'Lanceleaf Coreopsis' ? .29 : .15 })
      }
      return
    }
    if (s.head === 'flat') {
      const axis = ray(rng() * 6.28)
          .multiplyScalar(habit ? .38 + rng() : 0.45)
          .add(up)
          .normalize(),
        radial = frame(axis)
      for (let k = 0; k < (s.petals ?? 5); k++)
        blade(q, axis, radial(k * (s.petals ? 2.094 : 1.257)), r, r * (s.petals ? .62 : .43), r * 0.1, r * 0.04, color, {
          panel: 1,
          flare: 1,
          notch: 0.09,
        })
      bead(q, axis, r * 0.17, r * 0.1, core)
      return
    }
    if (s.head === 'ray') {
      const axis = ray(rng() * 6.28)
          .addScaledVector(up, 0.55 + rng())
          .normalize(),
        radial = frame(axis)
      // Raise the disc above the overlapping bases of the ray florets.
      if (p.species === 'New England Aster')
        bead(off(q, axis, r * .15), axis, r * .45, r * .22, core, 10, 4)
      else bead(q, axis, r * (p.species === 'Smooth Aster' ? .41 : .32), r * 0.17, core)
      for (let i = 0; i < (p.species === 'Smooth Aster' ? 27 : 54); i++)
        blade(
          q,
          axis,
          radial(i * turn),
          r * (0.83 + 0.21 * rng()),
          r * (s.rayWidth ?? (p.species === 'Smooth Aster' ? .126 : s.cluster ? .075 : .038)),
          r * (rng() - 0.5) * 0.45,
          r * 0.13,
          color,
          { panel: 1, rows: 3, cols: 1, flare: 0.8 },
        )
      return
    }
    const pendant = s.head === 'axillary',
      down = pendant ? new Vector3(0.25, -1, 0.2).normalize() : up
    const radial = frame(down)
    if (s.head === 'frost') bead(q, up, r * 0.95, r * 0.57, new Color('#abbba1'), 9, 4)
    const florets = s.satellite && r === s.satellite ? 48 : s.florets
    for (let j = 0; j < florets; j++) {
      const t = (j + 0.5) / florets,
        d = radial(j * turn + 0.18 * rng()),
        z = pendant
          ? 1 - 1.64 * t
          : s.head === 'frost'
            ? 0.55 - 0.3 * t
            : (s.spots ? 0.44 : p.species === 'Butterfly Milkweed' ? .14 : s.head === 'cyme' ? 0.51 : habit ? .39 : 0.16) * (1 - t)
      const end = off(q, d, r * (pendant ? Math.sqrt(1 - z * z) : Math.sqrt(t))).addScaledVector(
        down,
        r * (z + 0.1 * rng()),
      )
      const w = (r * (s.head === 'frost' ? 0.84 : pendant ? 1.23 : 0.87)) / Math.sqrt(florets),
        c = shade(color, 0.75 + 0.52 * rng())
      const joint = q
        .clone()
        .lerp(end, 0.55)
        .addScaledVector(up, s.head === 'corymb' || s.head === 'fuzz' ? -0.25 * r : 0)
      twig(q, joint, w * 0.11, pendant ? c : leaf)
      twig(joint, end, w * 0.09, pendant ? c : leaf)
      const axis = pendant ? end.clone().sub(q).normalize() : up
      if (spent && season.meadow) {
        bead(end, axis, w * .8, w * 1.1, c, 5, 3)
        continue
      }
      if (s.head !== 'compound') bead(end, axis, w, w * 0.77, c, 5, 2)
      if (s.head === 'corymb')
        for (let k = 0; k < 7; k++)
          blade(end, up, ray(k * turn), w * 1.18, w * 0.32, w * 0.88, w * 0.22, c, {
            panel: 1,
            rows: 2,
            cols: 1,
          })
      if (s.head === 'compound')
        for (let k = 0; k < 15; k++) {
          const bud = off(end, ray(k * turn), .008 * Math.sqrt(k / 15)).addScaledVector(up, .007 - .00033 * k + .002 * rng())
          twig(end, bud, 0.00045)
          bead(bud, up, .0038, .0036, c, 5, 2)
        }
      if (butterfly) {
        // Five raised hoods, each with a fine inward-curving horn.
        const radial = frame(axis)
        for (let k = 0; k < 5; k++) {
          const d = radial(k * turn * .523)
          const hood = off(end, d, w * .42).addScaledVector(axis, w * .65)
          bead(hood, axis, .21 * w, .39 * w, core, 5, 3)
          tube(hood, off(hood, axis, w * .59).addScaledVector(d, -.25 * w), w * .105, .00006, core, 3)
        }
      } else if (s.head === 'cyme' && j % 6)
        bead(off(end, axis, w * 0.7), axis, w * 0.53, w * 0.53, core, 5, 2)
      if (pendant || s.head === 'cyme')
        for (let k = 0; k < 5; k++) {
          const side = frame(axis)(k * 1.257)
          blade(end, axis, side, w * 1.21, w * 0.42, -w * 0.85, w * 0.46, c, {
            panel: 1,
            rows: 3,
            cols: 1,
          })
          bead(off(off(end, axis, w * 0.74), side, w * 0.42), axis, w * 0.25, w * 0.4, core, 4, 2)
        }
      if (pendant) bead(off(end, axis, w * 0.7), axis, w * 0.58, w * 0.53, core, 5, 2)
      if (s.head === 'fuzz' || s.head === 'frost')
        for (let k = 0; k < 5; k++) {
          const a = ray(k * turn + j),
            base = off(end, a, w * 0.4)
          blade(
            base,
            up,
            a,
            w * 0.7,
            w * (s.head === 'fuzz' ? 0.063 : 0.19),
            w * (0.52 + rng()),
            0,
            k === 0 && s.head === 'frost' ? core : c,
            { panel: 1, rows: 2, cols: 1 },
          )
        }
    }
  }
  // Habit dimensions are fractions of the mature diameter (horizontal)
  // and of the vegetative stem below the inflorescence (vertical).
  const habit = s.habit
  function petiole(q, d, length, basal) {
    if (!habit || !basal)
      return off(q, d, length * .96).addScaledVector(up, length * (2.6 + 1.7 * rng()))
    // Outer blades are lower; inner blades rise through the rosette.
    const tier = rng()
    if (p.species === 'Wild Geranium')
      return off(q, d, length * (2.7 - 1.7 * tier)).addScaledVector(up, H * (.1 + .66 * tier))
    return off(q, d, length * (2.4 - 1.65 * tier)).addScaledVector(up, H * (.06 + .62 * tier))
  }
  function foliage(point, nodes, angle, scale, basal = false) {
    if (season?.resting && !season.winter.endsWith('evergreen')) return
    const n = basal ? 1 : s.arrangement === 'opposite' ? 2 : (s.whorl ?? 1)
    for (let i = 0; i < nodes; i++) {
      const t = i / nodes,
        q = point(basal ? 0.02 : habit ? habit.low + (habit.high - habit.low) * t : 0.09 + 0.86 * t)
      for (let j = 0; j < n; j++) {
        const a = angle + i * (n === 2 ? Math.PI / 2 : turn) + (j * 2 * Math.PI) / n,
          d = ray(a)
        const factor =
          scale * (0.9 + 0.17 * rng()) * (basal ? 1 : 1 - (s.head === 'club' ? .75 : s.head === 'axillary' ? 0 : (habit?.taper ?? 0.18)) * t * t)
        const l = s.length * factor,
          w = s.width * factor * 0.5,
          c = shade(leaf, 0.76 + 0.53 * rng())
        if (p.species === 'Prairie Dock' || s.head === 'onion') {
          const dock = s.head !== 'onion'
          const foot = off(q, d, dock ? .08 : 0).addScaledVector(up, dock ? .18 : 0)
          if (dock) twig(q, foot, .005)
          blade(foot, up, d, l * (.27 + rng() * .58), w, l * (.52 + .45 * rng()),
            l * (dock ? .08 : season ? .37 : .25), c, { rows: 14, cols: 4, shape: dock ? .43 : .79, flare: dock ? -.94 : -.62, ripple: .13, serration: dock ? .09 : 0 })
          continue
        }
        if (s.head === 'thimble' || s.head === 'senna') {
          const senna = s.head === 'senna', pairs = senna ? 8 : 3
          const tip = off(q, d, l).addScaledVector(up, l * .29)
          twig(q, tip, senna ? .0014 : .0006)
          for (let k = 0; k < pairs; k++) for (const sign of [-1, 1])
            blade(q.clone().lerp(tip, (k + 1) / pairs), up, ray(a + sign * 1.06),
              l * .29, w, l * .08, l * .04, c, { rows: 5, cols: 2, shape: .4 })
          continue
        }
        if (p.species === 'Tall Coreopsis') {
          for (const sign of [-1, 1]) blade(q, up, ray(a + sign * .52), l * .69, w * .77, .025, .01, c)
        }
        if (p.species === 'Cup Plant') {
          if (!j) tube(q, off(q, up, .036), .014, .044, c, 10)
          blade(q, up, d, l, w, l * (.19 + .3 * rng()), l * .19, c,
            { shape: .51, flare: -.34, serration: .16, rows: 14, cols: 4 })
          continue
        }
        if (basal && p.species === 'Sky-blue Aster') {
          const foot = off(q, d, .065).addScaledVector(up, .04)
          twig(q, foot, .0014)
          blade(foot, up, d, l * .72, w * 1.36, .042, .019, c, { shape: .38, flare: -1.1 })
          continue
        }
        if (p.species === 'Compass Plant') {
          const expansion = season ? Math.min(2.9, H / p.height) : 1
          const size = basal ? (.44 + .16 * rng()) * expansion : l * (1 - .63 * t)
          compassLeaf(q, d, size, size * .23, basal ? .24 + .92 * rng() : 1.12, c)
          continue
        }
        if (s.head === 'smoke' && basal) {
          // Arch each rachis above the crown; offset opposite pinnae slightly.
          const lift = .25 + .58 * rng()
          const pos = u => off(q, d, l * u * (.98 - .34 * lift))
            .addScaledVector(up, l * u * (lift + .36 - .47 * u))
          let prev = q
          for (let k = 1; k <= s.divided; k++) {
            const u = k / s.divided, next = pos(u)
            twig(prev, next, .001)
            for (const sign of [-1, 1]) {
              const reach = w * (.43 + .61 * Math.sin(2.8 * u))
              blade(pos(u - (sign + 1) * .013), up, ray(a + sign * (1.34 - .51 * u)),
                reach, .27 * reach, reach * (.14 + .39 * rng()), .003, c,
                { serration: .32, rows: 7, cols: 2 })
            }
            prev = next
          }
          continue
        }
        if (typeof s.divided === 'number') {
          // Paired pinnae taper along an inclined rachis, leaving deep sinuses.
          const upright = basal && p.species === 'Compass Plant'
          const tip = off(q, d, l * (upright ? .51 : .79)).addScaledVector(
            up, l * (upright ? .71 + .18 * rng() : .33 + .45 * rng()),
          )
          twig(q, tip, .014 * l)
          for (let k = 1; k <= s.divided; k++) {
            const u = k / (s.divided + 1)
            for (const sign of [-1, 1])
              blade(q.clone().lerp(tip, u), up, ray(a + sign * 1.1), w * Math.sin(2.9 * u),
                l * (upright ? .49 : season && p.species === 'Gray-headed Coneflower' ? .21 : .7) / s.divided, w * .2, w * .14, c, { serration: .26, rows: 8, cols: 2 })
          }
          continue
        }
        if (s.trilobe && t < .55)
          for (const sign of [-1, 1])
            blade(off(q, d, l * .23), up, ray(a + sign * .8), .52 * l, .43 * w, .09 * l, .04 * l, c)
        if (s.perfoliate) {
          // Broad, joined bases wrap the stem before the opposite tips diverge.
          blade(q, up, d, l * .48, w, .002, .003, c, { flare: -.8, shape: .25 })
          if (!j) bead(q, up, w * .79, .002, c, 10, 2)
        }
        const spec = nativeLeaf(p)
        if (spec?.lobes) {
          const hub = petiole(q, d, l, basal)
          twig(q, hub, .0014)
          const axis = d.clone().addScaledVector(up, .14)
          folded(batch, spec, off(hub, axis, -.74*l), axis, ray(a+Math.PI/2), 2*l, 1.08*l, c, 0, p.height/H)
          continue
        }
        if (s.leaflets || s.shape === 'ternate') {
          const lobed = s.shape === 'lobed',
            n = s.leaflets ?? 3
          const hub = lobed && habit ? petiole(q, d, l, basal) : off(q, d, l * (n === 9 ? 2.12 : 0.96)).addScaledVector(
            up,
            l * (lobed ? 2.6 + 1.7 * rng() : s.head === 'pea' ? 1.04 : 0.56),
          )
          twig(q, hub, 0.0014)
          for (let k = 0; k < n; k++) {
            const dir = ray(a + (k - (n - 1) / 2) * (lobed ? 1.05 : n === 3 ? 1.07 : 6.283 / n))
            const stalk = n === 3 ? off(hub, dir, l * 0.52) : hub
            if (n === 3) twig(hub, stalk, 0.001)
            blade(stalk, up, dir, l, w, l * 0.13, l * 0.12, c, {
              shape: lobed ? 0.37 : 0.63,
              flare: 0.49,
              serration: lobed ? 0.41 : n === 3 ? 0.24 : 0,
              rows: 10,
              cols: 2,
            })
          }
          continue
        }
        const rise =
          l *
          ((s.clasp ? 0.46 : s.head === 'axillary' ? -0.22 : 0.08) + 0.28 * t + 0.26 * (rng() - 0.5))
        if (s.clasp) bead(q, up, w * 0.38, w * 0.5, c, 5, 2)
        if (spec) {
          const axis = d.clone().addScaledVector(up, rise/l)
          const side = ray(a+Math.PI/2).applyAxisAngle(axis.clone().normalize(), (rng()-.5)*.42)
          twig(q, off(q,axis,l*.103), .0027)
          folded(batch,spec,q,axis,side,l,w,c,0,p.height/H)
        } else if (s.arch || s.head === 'globe') {
          if (s.jointed) bead(q, up, .007 * scale, .008 * scale, c)
          const angle = s.jointed ? .15 + rng() * .64 : .16 + rng() * 1.17
          blade(q, up, d, l * Math.cos(angle), w, l * Math.sin(angle), l * (s.arch ? .34 : .13), c,
            { rows: 12, cols: 2, fold: s.jointed ? .58 : undefined, serration: s.arch ? 0 : .21, torsion: rng() })
        } else blade(q, up, d, l, w, rise, l * 0.11, c, {
          rows: s.spots ? 20 : s.shape === 'linear' ? 4 : 9,
          cols: 2,
          shape: s.shape === 'oval' ? 0.31 : s.shape === 'linear' ? 0.29 : 0.87,
          flare: s.clasp ? -0.65 : 0,
          ripple: 0.12,
          torsion: (rng() - 0.5) * 1.45,
          serration: s.spots ? 0.22 : p.species === 'Oxeye Sunflower' ? .15 : 0,
        })
        if (!spec && (s.shape === 'oval' || s.spots))
          blade(q, up, d, 0.96 * l, 0.00095, rise * 0.96 + 0.004, l * 0.107, shade(c, 1.75), {
            cols: 1,
          })
        if (showing && s.head === 'axillary' && j === 0 && i >= nodes - 3) {
          const end = off(q, d, milkweed ? .174 : .086).addScaledVector(up, milkweed ? .065 : .04)
          twig(q, end, 0.0025)
          head(end, s.radius)
        }
      }
    }
  }
  // Woodland shoots use the same surfaces and scale as the meadow herbs.
  function flower(q, axis, r, petals, color = tips) {
    const ring = frame(axis)
    for (let k = 0; k < petals; k++)
      blade(q, axis, ring(k * 2 * Math.PI / petals), r, r * (petals === 9 ? .25 : .43), r * .22, r * .08,
        color, { panel: 1, shape: .48, flare: .64, rows: 6, notch: s.head === 'phlox' ? .21 : 0 })
    bead(q, axis, r * .24, r * .26, core)
    if (!focus) focus = [...q.clone().multiplyScalar(p.height / H), r * 2 * p.height / H, .35, .5, .79]
  }
  // Woodland herbs: all joints use the same metre-space coordinates as their leaves.
  if (s.wetland) {
    const origin = new Vector3(), type = s.wetland
    const point = (q, a, r, h) => off(q, ray(a), r).addScaledVector(up, h)
    if (type === 'pad') {
      // Leave the water to the landscape; avoid a circular plinth per plant.
      const pads = 6 + Math.floor(rng() * 3)
      for (let j = 0; j < pads; j++) {
        const a = phase + j * turn + .14 * rng(), r = .087 + rng() * .036
        const q = point(origin, a, .155 + .024 * j, .004 + j * .001)
        const tone = shade(leaf, .74 + .48 * rng())
        for (let k = 0; k < 32; k++)
          blade(q, up, ray(a - 2.91 + k * .187), r, r * .119, .002, -.002, tone,
            {shape: .08, flare: 1.95, rows: 5, cols: 2})
      }
      const q = point(origin, phase, .025, .012)
      if (season && !season.flowerOpen) {
        if (season.stage === 'bud') bead(q, up, .023, .032, leaf)
        return { count: pads }
      }
      for (let i = 0; i < 30; i++)
        blade(q, up, ray(i * turn), .074 - .00175 * i, .018, .025 + i * .0017, -.012, tips)
      bead(q, up, .022, .038, core)
    } else if (type === 'iris' || type === 'arrow') {
      const iris = type === 'iris'
      const southern = season && p.species === 'Southern Blue Flag'
      for (let j = 0; j < (season && !iris ? 6 : 12); j++) {
        const a = phase + j * (iris ? 3.24 : turn), rise = .28 + .32 * rng()
        if (iris && season) {
          // Stagger the planes so the whole fan never presents edge-on.
          const fan = phase + (j % 2) * Math.PI + (j % 3 - 1) * .52
          blade(origin, up, ray(fan), (.04 + j * .024) * (southern ? 1.48 : 1), .026,
            H * (southern ? .85 : .82) * (1 - .0045 * j * j), southern ? .16 : .055, leaf, { shape: .29, flare: -.45 })
        } else if (iris) blade(origin, up, ray(a), .08 + rng() * .23, .019, rise, .073, leaf, {shape: .44, flare: -.7})
        else if (season) {
          const q = point(origin, a, .19 + .08 * rng(), rise * .74)
          twig(origin, q, .004)
          blade(q, up, ray(a), .085, .085, .214, 0, leaf, { shape: .54, flare: -1.65 })
          for (const sign of [-1, 1]) blade(off(q, up, .055), up, ray(a + sign * 1.83), .099, .039, -.178, 0, leaf, { flare: -1.2 })
        }
        else {
          const q = point(origin, a, .12 + .11 * rng(), rise * .77)
          twig(origin, q, .004)
          blade(q, up, ray(a), .095, .069, .19, .015, leaf, {flare: season ? -.82 : -1.35})
          for (const sign of [-1, 1]) blade(q, up, ray(a + sign * 1.36), season ? .107 : .074, .033, season ? -.146 : -.094, .006, leaf)
        }
      }
      for (let j = 0; showing && j < 2; j++) {
        const q = point(origin, phase + j * Math.PI, .086, H * (southern ? 1.09 : 1) - .06 - .12 * j)
        twig(origin, q, .005)
        if (iris && season && !season.flowerOpen) {
          const pod = new Color(p.tips)
          for (let k = 0; k < 3; k++) {
            const lobe = point(q, phase + k * 2.094, .014, .029)
            bead(lobe, up, .018, .034, shade(pod, .8 + .2 * k), 8, 8)
          }
          continue
        }
        for (let k = 0; k < 3; k++) {
          const a = phase + k * 2.094
          if (iris) {
            blade(q, up, ray(a), .063, .024, -.033, .033, tips, {flare: .91})
            blade(q, up, ray(a), .039, .007, .002, .016, core)
            blade(q, up, ray(a + 1), .026, .014, .052, .012, tips)
          } else for (let l = 0; l < 4; l++) {
            const base = season ? q.clone().multiplyScalar(1 - .042 * l / q.y) : off(q, up, -.042 * l)
            const tip = point(base, a + l, .04, .033)
            twig(base, tip, .0015)
            if (season && !season.flowerOpen) bead(tip, up, .011, .011, tips)
            else flower(tip, point(up, a + l, 1, 0).normalize(), season ? .03 : .017, 3, season ? new Color('#ffffff') : tips)
          }
        }
      }
    } else {
      const lily = type === 'lily'
      for (let i = 0; i < (lily ? 1 : 3); i++) {
        const tip = point(origin, phase + i * turn, lily ? .04 : .091, H - .05 - .064 * i)
        twig(origin, tip, .005)
        for (let j = 1; !season?.resting && j <= 10; j++) {
          const q = origin.clone().lerp(tip, .08 * j), n = lily ? 6 : 2
          for (let k = 0; k < n; k++)
            blade(q, up, ray(phase + j * 1.57 + k * 6.283 / n), .153 - j * .005, lily ? .011 : .019, .025, .032, leaf)
        }
        if (!showing) continue
        for (let j = 0; j < (lily ? 5 : 10); j++) {
          const a = phase + j * turn, drop = j * (lily ? .049 : .012)
          const base = season ? tip.clone().multiplyScalar(1 - drop / tip.y) : off(tip, up, -drop)
          const q = point(base, a, lily ? .142 : .018, lily ? .017 : .016)
          twig(base, q, .0027)
          if (season && !season.flowerOpen) {
            bead(q, up, lily ? .013 : .007, lily ? .026 : .011, tips)
            continue
          }
          if (lily) for (let k = 0; k < 6; k++) {
            const b = a + k * 1.047
            blade(q, up, ray(b), .049, .014, .039, -.042, tips)
            twig(q, point(q, b, .014, -.056), .0012, core)
            bead(point(q, b, .014, -.056), up, .003, .007, new Color('#70311a'))
          } else {
            bead(q, point(up, a, .86, 0).normalize(), .013, .023, tips)
            bead(point(q, a, .006, -.006), up, .011, .012, tips)
          }
        }
      }
    }
    return { count: 1, bloomFocus: focus ?? [0, p.height * .9, 0, .08, .35, .5, .79] }
  }
  if (s.understory) {
    const type = s.understory, L = s.length, W = s.width / 2
    const origin = new Vector3(), down = up.clone().negate()
    const point = (q, a, r, h) => off(q, ray(a), r).addScaledVector(up, h)
    function lamina(q, a, scale = 1, rise = 0, lobes = 1) {
      if (season?.resting && season.woodland && !season.winter.endsWith('evergreen')) return
      const length = L * scale, width = W * scale * (type === 'plume' || type === 'seal' ? 1.38 : 1)
      if (type === 'heart' || (season?.woodland && type === 'big')) {
        const joint = point(q, a, length * .73, rise + .033)
        twig(q, joint, .0014)
        for (const side of [-1, 1])
          blade(joint, up, ray(a + side * 1.66), width, width * .76, -.006, .006, leaf, {serration: .1, shape: .42})
        blade(joint, up, ray(a), length, width * 1.28, -rise, .016, leaf,
          {rows: 22, cols: 4, serration: .12, flare: -1.25, shape: .58})
        return
      }
      if (['big', 'gold'].includes(type)) {
        for (const sign of [-1, 1]) blade(q, up, ray(a + sign * 1.13), width, width * .66,
          rise * .5, length * .042, leaf, {shape: .46, rows: 8, cols: 4})
      }
      for (let l = 0; l < lobes; l++) {
        const u = l - (lobes - 1) / 2, angle = a + u * (lobes === 3 ? .93 : .51)
        const extent = length * (1 - .14 * Math.abs(u))
        blade(q, up, ray(angle), extent, width * (lobes > 1 ? .51 : 1), rise, extent * .17,
          shade(leaf, .84 + rng() * .32), { rows: 12, cols: 6, flare: -.38, shape: .65 })
        if (['trout', 'hepatic', 'water'].includes(type)) {
          const pigment = new Color(type === 'water' ? '#b0c68e' : '#784d32')
          for (let j = 0; j < (lobes === 1 ? 17 : 5); j++) {
            const t = .16 + rng() * .66
            const mark = point(q, angle, extent * t, rise * t + extent * .68 * t * (1 - t))
            mark.addScaledVector(ray(angle + 1.57), width * (rng() - .5) * (lobes > 1 ? .42 : 1))
            bead(mark, up, extent * (.024 + .047 * rng()), .001, pigment, 5, 2)
          }
        }
      }
    }
    const fruit = type === 'seal' ? new Color(season?.day > 213 ? '#162039' : '#839644')
      : type === 'plume' ? new Color(season?.day > 220 ? '#c72d19' : '#99a048') : tips
    function pendant(q, a, length, r, color = tips) {
      if (spent) return bead(q, up, .009, .011, fruit)
      const rim = point(q, a, length * .28, -length)
      tube(q, rim, r * .42, r, color, 7)
      for (let j = 0; j < 6; j++)
        blade(q, down, ray(a + j * 1.047), r * 1.28, r * .55, length * 1.1, -.003, color,
          {rows: 7, cols: 3, panel: 1, torsion: 1.45})
      focus ??= [...rim.clone().multiplyScalar(p.height / H), length * 1.5, .35, .5, .79]
    }
    function spray(q, n, reach, rise, size, petals) {
      if (!showing) return
      for (let k = 0; k < n; k++) {
        const a = phase + k * turn, t = (k + rng()) / n
        const tip = point(q, a, reach * Math.sqrt(t), rise * (1 - t * .34 + .25 * rng()))
        twig(q, tip, .00065)
        if (spent) bead(tip, up, .006, .007, fruit)
        else if (type === 'ladder' || type === 'water') {
          pendant(tip, a, size * 1.26, size * .72)
          if (type === 'water') twig(tip, point(tip, a, .004, -.018), .0004, tips)
        } else {
          flower(tip, point(up, a, .65, 0).normalize(), size, petals)
          if (type === 'beauty') for (let j = 0; j < 5; j++)
            twig(tip, point(tip, j * 1.257, .007, .002), .00039, new Color('#dc7092'))
        }
      }
    }
    function compound(q, a, fern) {
      const end = point(q, a, L, fern ? .07 * (rng() - .5) : .018)
      twig(q, end, .001)
      for (let j = 1; j <= 6; j++) {
        const joint = q.clone().lerp(end, j / 7)
        for (const side of [-1, 1]) {
          const b = a + side * (1 + .41 * rng()), len = W * (1.25 - .09 * j)
          if (!fern) blade(joint, up, ray(b), len, .007, .006, .005, leaf)
          else {
            const pinna = point(joint, b, len, .01)
            twig(joint, pinna, .0006)
            for (let k = 1; k <= 6; k++)
              blade(joint.clone().lerp(pinna, k / 6), up, ray(b + (k % 2 ? .86 : -.86)), .015, .004, .006, .003, leaf, {rows: 4, cols: 2})
          }
        }
      }
    }
    // Non-flowering ramets outnumber paired flowering shoots in a trout-lily patch.
    if (type === 'trout' || type === 'foam') {
      for (let i = 0; i < (type === 'trout' ? 5 : 2); i++) {
        const a = phase + turn * i, q = point(origin, a, s.spread * (.22 + .22 * rng()), .002)
        if (type === 'foam') twig(origin, q, .0012)
        lamina(q, a + rng(), .54 + .39 * rng(), .044, type === 'trout' ? 1 : 5)
      }
    }
    const basal = s.arrangement === 'basal', trout = type === 'trout'
    if (type === 'heart') for (let i = 0; i < 8; i++) lamina(origin, phase + i * turn, 1.16, .04 + .1 * rng())
    if (basal || type === 'ladder') {
      const leaves = trout ? 2 : type === 'big' ? 8 : 6
      for (let i = 0; i < leaves; i++) {
        const a = phase + i * (trout ? 2.95 : turn), scale = .72 + .36 * rng()
        const q = point(origin, a, trout ? .009 : s.spread * .19 * scale, trout ? .008 : Math.min(type === 'breeches' ? .07 : .14, H * .39) * (.5 + rng()))
        twig(origin, q, .0014)
        if (type === 'breeches' || type === 'ladder') compound(q, a, type === 'breeches')
        else lamina(q, a, scale, trout ? .091 : .009, type === 'hepatic' ? 3 : type === 'foam' ? 5 : 1)
      }
    }
    if (!showing && basal) return { count: number }
    const arch = ['seal', 'plume', 'bell', 'blue', 'breeches'].includes(type)
    const daisy = ['gold', 'heart', 'big'].includes(type)
    for (let i = 0; i < number; i++) {
      const a = phase + i * turn, h = H * (i ? (type === 'gold' ? .93 + .07 * rng() : .64 + .34 * rng()) : 1)
      const reach = s.spread * (type === 'plume' ? .62 : arch ? .81 : .13 + .19 * rng())
      const nodes = type === 'plume' ? 17 : s.nodes
      const stalk = type === 'blue' ? new Color('#604a6c') : leaf
      let prev = origin
      for (let j = 1; j <= nodes; j++) {
        const t = j / nodes, side = j % 2 ? 1 : -1, b = a + side * 1.29
        const q = point(origin, a, reach * t ** (arch ? 1.34 : 1.72), h * (arch ? 2.18 * t - 1.31 * t * t : t))
        if (type === 'zig' || type === 'plume') q.addScaledVector(ray(b), type === 'zig' ? .024 : .011)
        if (type === 'big' && j % 2 && t < .76) lamina(q, b, .48 * (1 - t), .013)
        if (type === 'hepatic') for (let k = 0; k < 9; k++) {
          const root = prev.clone().lerp(q, k / 9)
          twig(root, point(root, k * turn, .0018, .0009), .00011, tips)
        }
        twig(prev, q, type === 'plume' ? .0043 - .0017 * t : H > .4 ? .0022 : .0011, stalk)
        prev = q
        if (t > (type === 'heart' ? .08 : .22) && !basal && type !== 'beauty') {
          if (type === 'plume') {
            // Sessile, two-ranked blades with a short clasp around each node.
            const angle = a + side * (1.58 - .56 * t)
            const length = .15 - .028 * t ** 3
            const width = .052 - .016 * t ** 3
            const base = off(q, ray(angle), -.009)
            const tone = shade(leaf, .83 + .29 * rng())
            blade(base, up, ray(angle), length, width, .068, .021, tone,
              { rows: 16, cols: 8, flare: -.57, shape: .54 })
            for (const offset of [-.14, 0, .14])
              blade(base, up, ray(angle + offset), length * .91, .0011, .069, .021,
                shade(tone, 1.38), { rows: 16, cols: 2 })
          } else if (type === 'ladder') {
            if (j % 3 === 0) compound(q, b, false)
          } else if (!daisy || t < .68) {
            const base = type === 'bell' ? off(q, ray(b), -.014) : q
            lamina(base, b, 1.34 - .47 * t, type === 'bell' ? -.055 : .014, type === 'water' ? 5 : 1)
          }
        }
        if (!showing && type !== 'beauty') continue
        if (type === 'seal' && t > .32 && t < .89) {
          for (const sign of [-1, 1]) {
            const bud = point(q, b, .008 * sign, -.016)
            twig(q, bud, .0008)
            pendant(bud, b, .019, .004)
          }
        } else if (type === 'breeches' && t > .37) {
          const lip = point(q, b, .008, -.018)
          twig(q, lip, .0011)
          if (spent) { bead(lip, up, .004, .009, tips); continue }
          for (const sign of [-1, 1]) tube(lip, point(lip, a, .008 * sign, .016), .005, .002, tips, 7)
          bead(lip, up, .005, .005, core)
        } else if (type === 'foam' && t > .55) spray(q, 3, .028 * (1.4 - t), .012, .005, 5)
        else if ((type === 'blue' || type === 'zig') && t > .26) spray(q, 10, .022, .019, season?.woodland ? .009 : .005, 6)
        else if (type === 'beauty' && j === 3) {
          lamina(q, a, 1, .043)
          lamina(q, a + Math.PI, 1, .035)
        } else if (type === 'heart' && t > .54) {
          const branch = point(q, j * turn + a, .27 * (1.27 - t), .105)
          twig(q, branch, .0026)
          for (let k = 1; k <= 4; k++) {
            const base = q.clone().lerp(branch, k / 4)
            const tip = point(base, b + k * turn, .048, .052)
            twig(base, tip, .0013)
            lamina(base, b, .29, .006)
            core.set(rng() < .38 ? '#b34737' : '#ffc12e')
            spray(tip, 5, .043, .026, .012, 13)
          }
        } else if (type === 'water' && j === nodes - 2) spray(q, 17, .035, .052, .008, 5)
      }
      if (!showing) continue
      if (spent && ['trout', 'hepatic'].includes(type)) { bead(prev, up, .006, .009, tips); continue }
      if (trout) {
        const q = point(prev, a, .026, -.021)
        twig(prev, q, .0013)
        for (let j = 0; j < 6; j++) blade(q, up, ray(j * 1.047), .021, .006, .034, -.024, tips, {panel: 1})
        bead(off(q, down, .012), down, .004, .013, core)
      } else if (type === 'plume') {
        for (let j = 0; j < 9; j++) {
          const q = point(prev, a, .012, .011)
          twig(prev, q, .0015)
          for (let k = 0; k < 3; k++) {
            const branch = point(q, phase + (3 * j + k) * turn, .044 - .004 * j, .021)
            twig(q, branch, .0014, tips)
            spray(branch, 8, .021, .017, .007, 6)
            const bud = q.clone().lerp(branch, .55)
            bead(bud, up, .004, .005, tips, 5, 3)
          }
          prev = q
        }
      } else if (type === 'bell') pendant(prev, a, .062, .009)
      else if (type === 'hepatic') flower(prev, point(up, a, .56, 0).normalize(), .0105, 7)
      else if (type === 'beauty') spray(prev, 4, .024, .016, .009, 5)
      else if (type === 'gold' || type === 'big') spray(prev, 15, s.spread * .24, .044, .012, 11)
      else if (type === 'ladder') spray(prev, 5, .041, .032, .013, 5)
      focus ??= [...prev.clone().multiplyScalar(p.height / H), .06, .35, .5, .79]
    }
    return { count: number, bloomFocus: focus }
  }
  function woodland(base, end, a, i) {
    const kind = s.head, d = ray(kind === 'mayapple' || kind === 'jack' ? -.3 + .15 * Math.sin(a) : a)
    const axis = ray(a).multiplyScalar(.36).add(up).normalize()
    const point = t => base.clone().lerp(end, t)
    function lobes(q, angle, n, r, w, drop) {
      for (let k = 0; k < n; k++)
        blade(q, up, ray(angle + k * 6.283 / n), r * (.88 + .2 * rng()), w, drop,
          .24 * r, shade(leaf, .84 + rng() * .32), { serration: .12, shape: .48, ripple: .09, rows: 14 })
    }
    if (kind === 'mayapple' || kind === 'jack') {
      const jack = kind === 'jack', fork = point(jack ? .39 : .68)
      // Sterile shoots have a single umbrella and no flower-bearing fork.
      if (!jack && p.sterile) {
        twig(base, end, .005)
        lobes(end, a, 8, .175, .068, -.069)
        return true
      }
      twig(base, fork, .006)
      for (const side of [-1, 1]) {
        const q = off(point(side > 0 ? .99 : .89), d, side * (jack ? .102 : .125))
        twig(fork, q, .0038)
        if (jack) {
          for (const angle of [-1.1, 0, 1.1])
            blade(q, up, ray(-.3 + angle + (side < 0 ? Math.PI : 0)), .161, .051, -.076, .052, leaf)
        } else lobes(q, a, 8, .152, .059, -.063)
      }
      if (!showing) return true
      if (!jack) {
        const q = off(fork, up, -.022).addScaledVector(ray(1.2), .036)
        twig(fork, q, .002)
        if (spent) bead(q, up, .024, .03, new Color(season.day > 189 ? '#e4bf51' : '#82a14a'))
        else flower(q, new Vector3(.1, -.76, .64).normalize(), .033, 7)
      } else {
        const q = point(.56), rim = off(q, up, .085)
        twig(fork, q, .004)
        if (spent) {
          const fruit = new Color(season.day > 223 ? '#ce2716' : '#799440')
          for (let j = 0; j < 52; j++) bead(off(q, ray(j * turn), .014).addScaledVector(up, j * .0016), up, .008, .009, fruit)
          return true
        }
        const pale = new Color('#bed188')
        tube(q, rim, .012, .026, pale, 16)
        bead(rim, up, .006, .036, new Color('#756335'))
        for (let k = 0; k < 19; k++) {
          const radial = ray(k * .331), c = k % 2 ? tips : pale
          tube(off(q, radial, .012), off(rim, radial, .026), .001, .003, c, 4)
        }
        // One continuous spathe, springing from the back half of the rim.
        const cols = 20
        for (let j = 0; j <= 24; j++) {
          const t = j / 24, bend = Math.PI * .68 * t
          for (let k = 0; k <= cols; k++) {
            const x = 2 * k / cols - 1, arc = x * Math.PI / 2
            const pos = rim.clone()
            pos.x += Math.sin(arc) * (.026 + .012 * Math.sin(t * Math.PI)) * (1 - .91 * t ** 5)
            pos.y += .067 * Math.sin(bend) - .075 * t ** 4 - .012 * x * x * Math.sin(t * Math.PI)
            pos.z += -.026 * Math.cos(arc) * (1 - t) + .047 * (1 - Math.cos(bend))
            const c = tips.clone().lerp(pale, k % 4 ? .035 : .54)
            batch.vertex(pos.multiplyScalar(p.height / H), up, .52 + .2 * k / cols, .52 + .2 * t, c)
            const i = batch.count - 1
            if (k && j) batch.quad(i - cols - 2, i - cols - 1, i, i - 1)
          }
        }
        focus = [...rim.multiplyScalar(p.height / H), .108 * p.height / H, .35, .25, .91]
      }
      return true
    }
    if (kind === 'ginger' || kind === 'strawberry') {
      const berry = kind === 'strawberry'
      if (berry && i) {
        // Link the daughter crowns with low, reddish, jointed stolons.
        const runner = new Color('#994f37')
        const joint = off(base.clone().multiplyScalar(.5), ray(a + 1.57), .021)
        joint.y = .013
        twig(new Vector3(), joint, .0018, runner)
        twig(joint, base, .0017, runner)
      } else if (i) twig(new Vector3(), base, .0013)
      for (const sign of [-1, 1]) {
        const angle = a + sign * 1.39
        if (berry) {
          const q = off(point(.55 + .2 * rng()), ray(angle), .054)
          twig(base, q, .0017)
          for (const delta of [-1.12, 0, 1.12])
            blade(q, up, ray(angle + delta), .049, .016, .012, .007, leaf,
              { serration: .32, flare: .72, rows: 16 })
        } else {
          const v = ray(angle)
          const rise = .157 - .012 * i - .006 * rng()
          let last = base
          for (let k = 1; k <= 10; k++) {
            const t = k / 10
            const next = off(base, v, .047 * t * t).addScaledVector(up, rise * t * (1.58 - .58 * t))
            tube(last, next, .0018, .0018, leaf, 6)
            last = next
          }
          fanLeaf(last, v, shade(leaf, .82 + .26 * rng()), false)
        }
      }
      const q = point(berry ? (season ? .89 : .57) + .09 * rng() : .07)
      if (!showing || (spent && !berry)) return true
      twig(base, q, .0012)
      if (spent) bead(q, up, .011, .014, new Color('#d8261a'))
      else if (berry) flower(q, axis, season ? .016 : .011, 5)
      else {
        focus ??= [...q.clone().multiplyScalar(p.height / H), .025 * p.height / H, .35, .5, .79]
        bead(q, axis, .009, .01, tips)
        const lip = off(q, axis, .008)
        for (let k = 0; k < 3; k++) blade(lip, axis, frame(axis)(k * 2.094), .014, .006, .004, .004, tips)
      }
      return true
    }
    if (kind === 'bloodroot' || kind === 'anemone') {
      const blood = kind === 'bloodroot'
      if (!blood || showing) twig(base, end, .002)
      if (blood) {
        const q = off(point(.31), d, -.017)
        twig(base, q, .003)
        fanLeaf(q, d, leaf, true)
      } else {
        for (let j = 0; j < 3; j++) {
          const q = off(point(.35 + .18 * rng()), ray(a + j * turn), .094)
          twig(base, q, .002)
          lobes(q, a, 5, .074, .019, .026)
        }
        lobes(point(.69), a, 6, .069, .016, .021)
      }
      if (spent) bead(end, axis, .007, blood ? .021 : .009, tips)
      else if (showing) flower(end, axis, .023, blood ? 9 : 5)
      return true
    }
    return false
  }
  function inflorescence(point, end, a) {
    if (s.head === 'onion') {
      let hub = end
      const radius = .018 + .012 * rng()
      for (let j = 1; j <= 8; j++) {
        const t = Math.PI * j / 8
        const next = off(end, ray(a), radius * (1 - Math.cos(t))).addScaledVector(up, radius * Math.sin(t))
        twig(hub, next, .002)
        hub = next
      }
      const flowers = season ? 34 : 24
      for (let k = 0; k < flowers; k++) {
        const axis = ray(a + k * turn).addScaledVector(up, -.18 - k * .09).normalize()
        const neck = off(hub, axis, season ? .032 + .008 * rng() : .035 + .017 * rng())
        twig(hub, neck, .0006)
        const rim = off(neck, up, season ? -.005 : -.01)
        tube(neck, rim, .002, season ? .004 : .005, tips, 7)
        flower(rim, up.clone().negate(), season ? .005 : .006, 6)
      }
      return true
    }
    if (s.head === 'thimble' || s.head === 'buttons') {
      const cone = s.head === 'thimble'
      for (let k = 0; k < (cone ? 1 : 4); k++) {
        const q = point(1 - k * .092)
        const hub = off(q, ray(a + k * turn), k ? .014 : 0)
        if (k) twig(q, hub, .0016)
        if (!cone && season?.meadow && !season.flowerOpen) {
          bead(hub, up, .01, .013, tips)
          continue
        }
        if (spent && cone) {
          bead(hub, up, .009, .024, tips)
          continue
        }
        bead(hub, up, .009, cone ? .022 : .011, cone ? new Color('#73447d') : shade(leaf, .74))
        if (s.floretRadius) {
          tuft(off(hub, up, .006), a + k * turn, 48)
          continue
        }
        for (let j = 0; j < 38; j++) {
          const d = ray(j * turn), neck = off(hub, d, .007).addScaledVector(up, cone ? -.009 + j * .00024 : .006)
          blade(neck, up, d, .006 + .005 * rng(), .0027, cone ? .005 : .014 * rng(), .002, shade(tips, .74 + .56 * rng()))
        }
      }
      return true
    }
    if (s.head === 'beard' || s.head === 'senna') {
      const beard = s.head === 'beard'
      for (let k = 0; k < 17; k++) {
        const d = ray(a + turn * k), base = point(.69 + .019 * k)
        const neck = off(base, d, (beard ? .026 : .12) * (1 - k / 24)).addScaledVector(up, .015)
        twig(base, neck, .001)
        if (season?.meadow && !season.flowerOpen) {
          if (!beard && spent) blade(neck, up, d, .044, .008, -.133, .012, new Color('#593825'))
          else bead(neck, up, .005, .008, tips)
          continue
        }
        const axis = d.clone().addScaledVector(up, beard ? -.26 : .49).normalize()
        const rim = off(neck, axis, beard ? .024 : .006)
        tube(neck, rim, .002, .006, tips, 8)
        flower(rim, axis, beard ? .007 : .018, 5, beard ? new Color('#faf2fa') : tips)
      }
      return true
    }
    const blue = s.head === 'bells'
    if (blue || s.head === 'phlox') {
      if (!showing) return true
      for (let k = 0; k < 8; k++) {
        const d = ray(a + k * turn), base = point(.83 + .02 * k)
        const neck = off(end, d, (.023 + rng() * .045) * (blue ? .72 : .66)).addScaledVector(up, blue ? -.016 - .004 * k : -.002 * k)
        if (blue) {
          const bend = off(base.clone().lerp(neck, .6), up, .032)
          twig(base, bend, .0014)
          twig(bend, neck, .0011)
        } else twig(base, neck, .0011)
        if ((season?.meadow || season?.woodland) && !season.flowerOpen) {
          bead(neck, up, .004, .008, tips)
          continue
        }
        const axis = d.clone().addScaledVector(up, blue ? -1.8 : 1.6).normalize()
        const q = off(neck, axis, .022)
        if (blue && k < 3) bead(neck, axis, .007, .011, new Color('#ed86aa'))
        else {
          tube(neck, q, .002, blue ? .011 : .002, tips, 8)
          flower(q, axis, blue ? .012 : .013, 5)
        }
      }
      return true
    }
    const vervain = s.head === 'vervain'
    if (!vervain && s.head !== 'obedient') return false
    for (let j = 0; j < (vervain ? 10 : 1); j++) {
      const base = point(.61 + j * .025)
      const top = j ? off(end, ray(a + turn * j), .19 - j * .013).addScaledVector(up, -.235 + .023 * j) : end
      const foot = j ? off(top, up, -.105) : point(vervain ? .89 : .77)
      twig(base, foot, .0016)
      twig(foot, top, .002)
      for (let k = 0; k < 48; k++) {
        const t = k / 48, q = foot.clone().lerp(top, t)
        const d = ray(a + k * (vervain ? turn : Math.PI / 2)).addScaledVector(up, .36).normalize()
        const r = vervain ? .004 : .006
        bead(off(q, d, r), d, r, r * 1.3, t > .7 ? tips : leaf, 5, 3)
        if ((!season?.meadow || season.flowerOpen) && t > (vervain ? .38 : .1) && t < .72) {
          const lip = off(q, d, vervain ? .009 : .027)
          tube(q, lip, r * .48, r, tips, 6)
          if (vervain) flower(lip, d, .004, 5)
          else for (const sign of [-1, 1])
            blade(lip, up, ray(a + k * Math.PI / 2), .01, .006, sign * .007, sign * .002, tips, { panel: 1 })
        }
      }
    }
    return true
  }
  function shoot(start, end, a, side) {
    const point = (t) => start.clone().lerp(end, t),
      r = (s.girth ?? 0.003) * (side ? (p.species === 'Gray-headed Coneflower' ? .79 : .52) : 1)
    twig(start, end, r, s.stemColor ? new Color(s.stemColor) : s.spots ? new Color('#806051') : leaf)
    if (mint && showing) bead(end, up, .011, .009, leaf)
    if (s.spots)
      for (let k = 0; k < 90; k++)
        bead(
          off(point(k / 90), ray(k * turn), r * (1 - (0.26 * k) / 90)),
          up,
          r * 0.46,
          r * 0.85,
          new Color('#622447'),
          4,
          2,
        )
    if (cup && !side && !season.resting && season.day < 289) {
      for (let i = 1; i <= s.nodes; i++) {
        const base = point(i * .11)
        for (const sign of [-1, 1]) blade(base, up, ray(a + i * 1.571 + sign * 1.571), .34, .113, .085, -.034, leaf, { fold: .63, shape: .42 })
      }
    } else if (!cup && !dock && (!side || s.arrangement !== 'basal'))
      foliage(
        (t) => point(t * (1 - (s.spike ?? 0))),
        side ? (habit?.sideNodes ?? 8) : s.nodes,
        a,
        side ? (habit?.sideScale ?? 0.82) : 1,
        s.arrangement === 'basal',
      )
    if (!side && s.shape === 'lobed') foliage(t => point(0.38 + t * 0.22), 2, a, 0.58)
    if (!side && s.basal && (!s.spike || habit)) foliage(point, s.basal, a, season && p.species === 'Rattlesnake Master' && season.day < 180 ? 2.55 : s.basalScale ?? 1.7, true)
    if (!showing && !(season.resting && s.branches) && !mint) return
    if (habit && s.spike && !focus) {
      const center = point(1 - s.spike * .36).multiplyScalar(p.height / H)
      focus = [...center, p.height * s.spike * .4, .35, .5, .79]
    }
    if (!focus && ['onion', 'buttons', 'thimble', 'beard', 'senna'].includes(s.head))
      focus = [...point(.96).multiplyScalar(p.height / H), .06, .35, .5, .79]
    if (inflorescence(point, end, a)) return
    if (s.head === 'plume' || s.head === 'club') {
      const plume = s.head === 'plume'
      for (let j = 0; j < 24; j++) {
        const t = j / 24, base = point(1 - s.spike * (1 - t))
        const dir = ray(a + j * turn), reach = plume ? .235 * (1 - .86 * t) : (.044 + .019 * rng()) * (1 - .68 * t ** 5)
        let last = base
        for (let k = 1; k <= 10; k++) {
          const u = k / 10
          const q = off(base, dir, reach * u).addScaledVector(up, plume ? reach * u * (1.35 - 1.59 * u) : (.063 + .056 * t) * u)
          twig(last, q, .001)
          bead(off(q, up, .008), up, s.radius * (.42 + rng() * .32), .011, tips, 5, 3)
          last = q
        }
      }
      return
    }
    if (s.head === 'spire') {
      for (let j = 0; j < (culver ? 3 : 6); j++) {
        const base = point(1 - s.spike), dir = ray(a + j * turn)
        const tip = j ? off(base, dir, culver ? .049 : .071).addScaledVector(up, culver ? .19 + .065 * rng() : .31 + .12 * rng()) : end
        twig(base, tip, .0018)
        for (let k = 0; k < 80; k++) {
          const u = k / 80, w = s.radius * (1 - .76 * u)
          const floret = off(base.clone().lerp(tip, .32 + .68 * u), ray(k * turn), .55 * w)
          bead(floret, up, .64 * w, w, tips, 4, 2)
          if (culver && season.flowerOpen) twig(floret, off(floret, ray(k * turn), w).addScaledVector(up, .004), .00045, tips)
        }
      }
      return
    }
    if (season?.meadow && !season.flowerOpen && ['trumpet', 'pea', 'lip', 'button'].includes(s.head)) {
      for (let j = 0; j < 16; j++) {
        const base = point(1 - s.spike * j / 16), dir = ray(a + j * turn)
        const q = off(base, dir, s.head === 'button' ? .009 : .026).addScaledVector(up, .016)
        twig(base, q, .0013)
        if (spent && s.head === 'pea') blade(q, up, dir, .032, .006, .024, .004, tips)
        else bead(q, up, .006, .009, tips)
      }
      return
    }
    if (s.head === 'button' || s.head === 'trumpet') {
      const button = s.head === 'button'
      const heads = button ? 10 : 12
      for (let j = 0; j < heads; j++) {
        const base = point(1 - s.spike * j / heads), dir = ray(a + j * turn)
        const q = off(base, dir, button ? .009 : .037)
        if (button) {
          // Sessile heads with a dark involucre.
          bead(q, up, .009, .008, shade(leaf, .74))
          const cap = off(q, up, .006)
          if (s.floretRadius) {
            tuft(cap, a + j * turn, 48)
            continue
          }
          bead(cap, up, s.floretRadius ?? .012, .010, tips, 12, 7)
          for (let k = 0; k < 28; k++) {
            const v = ray(k * turn), r = (s.floretRadius ?? .011) * Math.sqrt(rng())
            blade(off(cap, v, r), up, v, .001, .001, .012 - .45 * r, .001,
              shade(tips, 1 + .55 * rng()), { panel: 1, rows: 3, cols: 1 })
          }
        } else {
          // Paired, outward-facing tubes on progressively longer lower pedicels.
          q.addScaledVector(dir, .064 * j / heads).addScaledVector(up, .021 + .034 * rng())
          twig(base, q, .0014)
          for (const sign of [-1, 1]) {
            const axis = ray(a + j * turn + sign * .49)
            const white = season && p.species === 'Foxglove Beardtongue'
            const mouth = off(q, axis, white ? .042 : .026).addScaledVector(up, .005)
            if (white) tube(q, mouth, .009, .016, tips, 10)
            else tube(q, mouth, season ? .006 : .003, season ? .012 : .007, tips, 8)
            for (const lip of [-1, 1])
              blade(mouth, up, axis, lip > 0 ? .006 : .011, .007, lip * .006, 0, tips,
                { panel: 1, notch: .22, rows: 4 })
          }
        }
      }
      return
    }
    if (s.spike) {
      const brush = s.head === 'brush',
        lip = s.head === 'lip',
        n = brush ? 76 : lip ? 20 : s.head === 'pea' ? 24 : 27
      const opening = wand ? season.flowerOpen * (.62 + .17 * rng()) : 0
      for (let k = 0; k < n; k++) {
        const t = k / n,
          base = point(1 - s.spike * (1 - t)),
          dir = ray(a + k * turn),
          w = s.radius * (1 - 0.28 * t),
          q = off(base, dir, w * 0.68)
        if (t > 0.38 && q.y + q.z * 0.65 > best) {
          best = q.y + q.z * 0.65
          focus = [...q.clone().multiplyScalar(p.height / H), (0.07 * p.height) / H, 0.35, 0.5, 0.79]
        }
        if (brush && spent && season.resting) {
          if (k % 3 === 0) bead(base, up, w * .47, w * .62, tips, 5, 3)
          continue
        }
        if (brush && season?.stage === 'fading' && t > season.flowerOpen) {
          tube(base, q, w * .29, w * .36, leaf, 5)
          bead(q, up, w * .56, w * .64, new Color('#bba080'), 5, 3)
          continue
        }
        const bud = brush && season ? !spent && (wand || season.stage !== 'fading') && t < 1 - (wand ? opening : season.flowerOpen) :
          p.variant === 'buds' || (brush ? t < 0.24 : t > 0.87)
        tube(base, q, w * 0.29, w * 0.36, bud ? leaf : tips, 5)
        if (bud) {
          bead(q, up, w * (wand ? .73 : .42), w * (wand ? .88 : .55), wand ? leaf : brush ? shade(tips, 0.46) : leaf, 5, 3)
          continue
        }
        if (lip) blade(base, up, dir, w * 1.41, w * 0.32, -0.008, 0.003, leaf, { serration: 0.12 })
        if (brush) {
          if (s.floretRadius) {
            tuft(q, a + k * turn, wand ? 14 : 22)
            continue
          }
          // A cushion of open florets below the styles keeps the spike legible end-on.
          bead(q, up, s.floretRadius ?? w * 0.32, w * 0.34, tips, 5, 3)
          for (let j = 0; j < 24; j++)
            blade(
              q,
              up,
              ray(j * turn),
              w * rng(),
              w * 0.075,
              w * (0.96 + t * rng()),
              0,
              j % 3 ? tips : core,
              { panel: 1, rows: 2, cols: 1 },
            )
        } else if (lip) {
          for (let j = -1; j <= 1; j++)
            blade(q, up, ray(a + k * turn + j * 0.63), w * 0.65, w * 0.22, -w * 0.25, w * 0.09, tips, {
              panel: 1,
            })
          for (const j of [-1, 1])
            blade(q, up, ray(a + k * turn + j * 0.28), w * 0.36, w * 0.16, w * 0.63, 0, tips, {
              panel: 1,
            })
          bead(q, dir, w * 0.22, w * 0.16, core)
        } else {
          for (let j of [-1, 1])
            blade(q, up, ray(a + k * turn + j * 0.6), w * 0.69, w * 0.28, -w * 0.25, 0.003, tips, {
              panel: 1,
            })
          bead(q, dir, w * 0.48, w * 0.48, tips)
          blade(q, up, dir, w * 0.28, w * 0.55, w * 0.79, 0, core, { panel: 1 })
        }
      }
      return
    }
    if (s.head === 'axillary') {
      if (spent && season.resting) for (let j = 0; j < 3; j++) {
        const base = point(.73 + .09 * j), q = off(base, ray(a + j * turn), .064)
        twig(base, q, .0025)
        head(q, s.radius)
      }
      return
    }
    const branches = side ? 0 : (s.branches ?? 0)
    for (let j = 0; j < branches; j++) {
      const t = j / branches,
        b = a + j * turn,
        base = point(
          (s.branching === 'bushy' ? 0.31 : 0.49) + t * (s.branching === 'bushy' ? 0.58 : 0.4),
        )
      const drop = butterfly ? .012 + .045 * rng() : s.perfoliate ? .012 + .025 * rng() : p.species === 'Compass Plant' ? .32 + .05 * rng() : .04 + .19 * rng()
      const tip = off(end, ray(b), s.reach * (1 - 0.52 * t)).addScaledVector(
        up,
        -H * (1 - t) * drop,
      )
      shoot(base, tip, b, true)
    }
    if (!showing) return
    head(end, s.radius)
    if (s.jointed) {
      for (let i = 0; i < 5; i++) {
        const tip = off(end, ray(a + i * turn), .025).addScaledVector(up, .012 * Math.sin(i * turn))
        twig(point(.94), tip, .0015)
        if (i === 0) head(tip, s.radius)
        else bead(tip, up, .005, .007, leaf)
      }
    }
    if (s.satellite) {
      // Short peduncles from the upper whorl fill the shoulders of the dome.
      for (let i = 0; i < 3; i++) {
        const tip = off(end, ray(a + i * turn), .137).addScaledVector(up, -.056 - .045 * rng())
        twig(point(.87), tip, .0035, new Color('#754557'))
        head(tip, s.satellite)
      }
    }
    if (s.head === 'ray')
      for (let i = 0; i < (s.cluster ?? 3); i++) {
        const q = off(end, ray(a + i * turn), s.cluster ? .032 + .005 * i : .044).addScaledVector(up, 0.044 * (rng() - 0.6))
        twig(point(0.82), q, 0.0009)
        head(q, s.radius)
      }
  }
  // Short branches hold shining scales in loose lobes that narrow to the tip.
  const juneHead = (base, end, from, colour) => {
    for (let j = 0; j < 130; j++) {
      const t = j / 130, dir = ray(j * turn)
      const lobe = (.0026 + .0062 * Math.sin(Math.PI * (.1 + .84 * t)) ** .8) * (.82 + .3 * Math.sin(t * 38 + j * turn))
      const q = base.clone().lerp(end, from + (.99 - from) * t)
      const out = off(up, dir, .62).normalize()
      glumeScale(off(q, dir, lobe * (.2 + .6 * rng())), out, .0088, .0017, shade(colour, 1 + .5 * rng()))
    }
  }
  for (let i = 0; i < number; i++) {
    const a = i * turn + phase + 0.24 * rng(),
      d = ray(a),
      f = Math.sqrt(i / number)
    const carpet = ['ginger', 'strawberry', 'anemone'].includes(s.head)
    const spread = H * p.spread * f,
      base = d.clone().multiplyScalar(spread * (s.head === 'strawberry' ? 1.39 : carpet ? .79 : habit?.root ?? (s.tuft === 'low' ? 0.5 : s.tuft ? 0.22 : 0.13)))
    const end = off(base, d, spread * (habit?.splay ?? (s.spots ? 0.34 : 0.22))).addScaledVector(
      up,
      H * (0.96 - f * (habit?.variation ?? 0.16) * rng()),
    )
    end.x += H * (p.lean + (p.variant === 'windswept' ? 0.18 : 0))
    if (s.head === 'phlox') {
      // Non-flowering runners root beneath the flowering shoots.
      const tip = off(base, d, .12 + .07 * rng()).addScaledVector(up, .026)
      twig(base, tip, .0016)
      foliage(t => base.clone().lerp(tip, t), 5, a, .89)
      if (season?.runnersOnly) continue
      end.addScaledVector(ray(a + 1.57), .11 * (rng() - .5))
    }
    if (!s.tuft) {
      if (season?.rosette) {
        foliage(() => base, 10, a, s.head === 'smoke' ? 1 : p.species === 'Lanceleaf Coreopsis' ? 1.35 : 4.2, true)
        continue
      }
      if (dock && !season.resting) {
        // The rosette reaches adult size before the tall scapes bolt.
        const size = Math.min(1.12, p.height / .59)
        const rosette = surfaces(batch, { ...p, height: size })
        if (!i) for (let j = 0; j < 11; j++) {
          const dir = ray(phase + turn * j), tier = j / 11
          const foot = off(new Vector3(), dir, .08 + .17 * tier).addScaledVector(up, .29 - .07 * tier)
          rosette.tube(new Vector3(), foot, .007, .004, leaf, 5)
          rosette.blade(foot, up, dir, .08 + .28 * tier, .162 + .019 * Math.sin(j), .56 - .09 * tier,
            .046, shade(leaf, .84 + .32 * tier), { rows: 24, cols: 8, shape: .58, flare: -1.28, ripple: .073, serration: .06 })
        }
        const bolt = Math.min(1, Math.max(0, (season.day - 157) / 52))
        if (!bolt) continue
        end.y *= bolt
      }
      if (season && s.head === 'onion' && !showing) {
        foliage(() => base, s.nodes, a, 1, true)
        continue
      }
      if (season && !showing && !season.resting && p.species === 'Gray-headed Coneflower' && season.day < 139) {
        foliage(() => base, 9, a, 3.4, true)
        continue
      }
      if (wand && !season.resting) foliage(() => base, 18, a, 1.25, true)
      if (culver) end.y *= 1.09
      if (!woodland(base, end, a, i)) shoot(base, end, a, false)
      continue
    }
    // Keep the same culms as autumn advances. Outer blades fold first;
    // vary the distal heights so tufts do not form one white rim.
    const lodge = season?.lodging ?? 0
    const load = season?.snow || 0
    const bend = Math.min(1.28, lodge * (1 + .36 * load)) * (.5 + .28 * Math.sin(i * 31 + phase) + .22 * Math.cos(a))
    end.y *= 1 - bend * (.17 + .39 * f)
    if (lodge) end.addScaledVector(d, H * bend * .13)
    if (season && s.tuft === 'june') {
      // Compressed panicle: overlapping spikelets taper towards both ends.
      const glaucous = shade(leaf, .85 + .28 * rng())
      if (!season.resting) glaucous.b += glaucous.g * .29
      blade(base, up, d, spread * .26, .0018, H * (.31 - .17 * f), H * .055, glaucous, { rows: 12, cols: 2 })
      if (!showing || i % 10) continue
      twig(base, end, .0012)
      juneHead(base, end, .827, tips.clone().lerp(glaucous, spent ? .13 : .24))
      continue
    }
    if (s.tuft === 'june') {
      const crown = off(base, up, 0)
      blade(crown, up, d, spread * (.21 + rng() * .29), s.width * .64,
        H * (.45 - .28 * f + .12 * rng()), H * .08, shade(leaf, .7 + rng() * .68), {rows: 13, cols: 2, flare: -.7})
      if (showing && i % 9 === 0) {
        twig(base, end, .001)
        juneHead(base, end, .77, tips)
      }
      continue
    }
    if (s.tuft === 'panicle') {
      const long = .5 + .5 * rng()
      blade(base, up, d, (.12 + .42 * f) * long, s.width * .36, .98 * long * (1 - .62 * f * f), .1 + .24 * f * long,
        shade(leaf, .76 + rng() * .56), { shape: .32, flare: -1, cols: 2, rows: 11, torsion: rng() - .5 })
      if (showing && i % (season ? 8 : 9) === 0) {
        twig(base, end, .003)
        for (let k = 1; k <= 3; k++)
          blade(base.clone().lerp(end, .18 * k), up, ray(a + k * turn), .24, .008, .31, .08, leaf)
        // A dense, narrow, bronze plume, open only while it is in flower.
        for (let j = 0; j < 44; j++) {
          const u = j / 44, q = base.clone().lerp(end, .82 + .18 * u)
          const dir = off(up, ray(j * turn), .34 + .2 * rng()).normalize()
          const reach = (.085 + .035 * rng()) * (1 - .72 * u)
          const v = off(q, dir, reach)
          strip([q, v], [Math.max(.0006, thread), Math.max(.0004, thread * .6)], ray(j * turn + 1.57), tips)
          for (let k = 0; k < 6; k++) {
            const out = off(dir, ray(k * turn + j), .3).normalize()
            glumeScale(q.clone().lerp(v, .2 + .16 * k), out, .0155, .0022, shade(tips, .8 + .5 * rng()))
          }
        }
      }
      continue
    }
    if (s.tuft === 'low') {
      if (season?.flowerOpen && i % 22 === 0) {
        twig(base, end, .0008)
        bead(end, up, .0034, .013, tips)
      }
      blade(
        base,
        up,
        d,
        H * p.spread * (0.12 + 0.4 * rng()),
        s.width / 2,
        H * (0.2 + 0.42 * rng() - 0.3 * f),
        H * (0.2 + 0.3 * rng()),
        shade(i % (season ? 5 : 19) ? leaf : tips, 0.62 + 0.89 * rng()),
        { rows: 10, cols: 1, flare: -1, shape: 0.31 },
      )
      continue
    }
    const l = H * (0.78 + 0.21 * rng())
    blade(
      base,
      up,
      d,
      spread * 0.47,
      s.width / 2,
      l * (1 - .76 * bend) * (0.5 - 0.45 * f * f + 0.09 * rng()),
      l * (1 - .74 * bend) * (0.22 + 0.21 * f),
      shade(i % 12 ? leaf : tips, 0.65 + 0.72 * rng()),
      { rows: 11, cols: 1, shape: 0.36, flare: -1.2, torsion: rng() * 2 },
    )
    if (s.tuft === 'fountain') {
      if (!showing || i % (season?.panicleStep ? Math.ceil(season.panicleStep * .56) : 47)) continue
      // Carry each open panicle along its own bending culm.
      const rise = H * (1 - bend * .65) * (.66 + .34 * rng()), reach = spread * (.24 + .36 * rng())
      const culm = t => off(base, d, reach * t * t).addScaledVector(up, rise * t * (1.28 - .28 * t))
      for (let k = 1; k <= 9; k++) twig(culm((k - 1) / 9), culm(k / 9), .0011, leaf)
      for (let j = 0; j < 14; j++) {
        const t = j / 14, q = culm(.72 + .27 * t)
        const tip = off(q, ray(a + j * turn), (.042 + .042 * rng()) * (1 - t))
          .addScaledVector(up, .013 + .053 * rng()).addScaledVector(d, .026)
        twig(q, tip, .00048, tips)
        bead(tip, up, .0016, .0031, tips, 4, 2)
      }
    } else if (i % 41 === 0) {
      twig(base, end, 0.00085)
      for (let j = 0; j < 19; j++) {
        const t = j / 19,
          q = base.clone().lerp(end, 0.79 + 0.21 * t),
          tip = off(q, ray(j * turn), 0.077 * (1 - t)).addScaledVector(up, 0.04 * rng())
        twig(q, tip, 0.00036, tips)
        bead(tip, up, 0.0014, 0.003, tips, 4, 2)
      }
    }
  }
  return { count: number, bloomFocus: focus }
}
