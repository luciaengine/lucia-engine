import { polar, shift, shade, mix, colour, pi, tau, turn, up } from './brush.js'
import { sheet, hair, fan, flower, stamens, floret, speck } from './parts.js'
const { sin, cos, sqrt, abs, min, max, asin, round } = Math
const white = colour('#fffaf0')

// Build the fruit around its attachment point. dir is -1 when it hangs.
function fruit(b, at, r, f, dir = -1) {
  const { bead, accent, base, phase, rng } = b
  const ripe = rng() ** 5
  const c = mix(accent, f === 'blackberry' ? colour('#b52b38') : colour('#d3cf7a'), ripe * 0.75)
  const calyx = (n, size, width, bend) => {
    for (let j = 0; j < n; j++)
      sheet(b, at, (j * tau) / n + phase, size * r, width * r, base, {
        axis: up.clone().multiplyScalar(-dir),
        from: 1.5,
        to: 1.5 + bend,
        rows: 3,
        cols: 2,
        tip: 1,
        fine: j % 2 === 1,
      })
  }
  if (f === 'cloudberry') {
    // A few plump translucent drupelets, each lit towards its top.
    const centre = shift(at, up, 0.55 * r)
    bead(centre, 0.62 * r, 0.6 * r, shade(c, 0.85), { rows: 4, cols: 7, tile: 2 })
    for (let j = 0; j < 17; j++) {
      const y = 1 - (1.62 * (j + 0.4)) / 17,
        d = polar(j * turn, sqrt(1 - y * y), y)
      bead(shift(centre, d, 0.58 * r), 0.37 * r, 0.37 * r, b.varied(c, 0.3), {
        rows: 4,
        cols: 6,
        tile: 2,
        fine: j % 3 === 2,
        paint: (t, a, k) => mix(shade(k, 0.82 + 0.3 * t), colour('#ffe3a0'), 0.3 * t * t),
      })
    }
    calyx(5, 1.2, 0.26, 0.5)
    return
  }
  const strawberry = f === 'woodberry',
    compound = f === 'raspberry' || f === 'blackberry'
  const h = r * (strawberry ? 1.25 : f === 'blackberry' ? 1.2 : 1.04)
  const centre = shift(at, up, h * dir * 0.94)
  if (compound) {
    // Alternate samples rise and sink, so one closed surface reads as drupelets.
    const cols = 10,
      rows = 6
    const high = (t, a) => (round(t * rows) + round((a / tau) * cols)) % 2 === 0
    bead(centre, r, h, c, {
      rows,
      cols,
      tile: 2,
      minRows: 4,
      shape: (z, a) => (0.93 + 0.1 * z) * (high(asin(max(-1, min(1, z))) / pi + 0.5, a) ? 1.09 : 0.88),
      paint: (t, a, k) => shade(b.varied(k, 0.2), high(t, a) ? 1.12 : 0.62),
    })
    calyx(5, 1.25, 0.24, 0.3)
  } else if (strawberry) {
    bead(centre, r, h, c, {
      rows: 7,
      cols: 11,
      tile: 2,
      shape: (z) => 0.9 + 0.36 * z,
      paint: (t, a, k) => shade(k, 0.86 + 0.24 * t),
    })
    for (let j = 0; j < 26; j++) {
      const y = 1 - (2 * (j + 0.7)) / 27,
        d = polar(j * turn)
      bead(
        shift(centre, d, r * sqrt(1 - y * y) * (0.92 + 0.36 * y)).addScaledVector(up, h * y),
        0.055 * r,
        0.085 * r,
        colour('#f2c96c'),
        {
          rows: 2,
          cols: 4,
          fine: true,
        },
      )
    }
    calyx(8, 0.95, 0.22, 0.35)
  } else {
    const stripe = f === 'gooseberry'
    bead(centre, r, h, c, {
      rows: stripe ? 6 : 5,
      cols: stripe ? 16 : 7,
      tile: 2,
      // Meridian veins glow through the pale skin of a gooseberry.
      paint: (t, a, k) =>
        stripe
          ? mix(shade(k, 0.86 + 0.22 * t), white, cos(a * 8) > 0.5 ? 0.28 : 0)
          : shade(k, 0.75 + 0.4 * t),
    })
    bead(shift(centre, up, -h * 1.03), r * 0.2, r * 0.2, colour('#6b4a35'), {
      rows: 2,
      cols: 5,
      tile: 0,
      fine: true,
    })
  }
}

// Compound leaves share one toothed leaflet. Side leaflets sit lower down the
// stalk and the end leaflet is the largest.
export function compound(b, from, d, size, pairs, c, opts = {}) {
  const { rise = 0.5, apart = 0, palmate = false, wide = 0.31, droop = 0.75, pale } = opts
  const stalk = size * (palmate ? 0.72 : 0.6 + 0.42 * pairs),
    lift = polar(d, cos(rise), sin(rise))
  const path = (t) => shift(from, lift, stalk * t).addScaledVector(up, -0.16 * stalk * t * t)
  hair(b, path, size * 0.06, c, { rows: 2, taper: 0.4, tile: 0 })
  const leaflet = (at, dir, k, fine) =>
    sheet(b, at, dir, size * k, size * k * wide, c, {
      from: 1.1 + 0.25 * b.random(),
      to: 1.1 + droop + 0.2 * b.random(),
      narrow: 0.5,
      widest: 0.45,
      tip: opts.tip ?? 0.85,
      tooth: opts.tooth ?? 0.2,
      cup: 0.08,
      fold: 0.16,
      rows: b.close ? 12 : (opts.rows ?? 8),
      cols: b.close ? 4 : (opts.cols ?? 4),
      minRows: opts.rows < 6 ? 2 : 4,
      rib: 0.26,
      fine,
      paint: pale && ((t, x, k) => mix(k, pale, 0.16 * max(0, cos(24 * t - 7 * abs(x))))),
    })
  // Short stalks of their own hold the leaflets of a hand apart.
  const seat = (dir, reach) => {
    if (!apart) return path(1)
    const at = shift(path(1), polar(dir), apart * size * reach)
    hair(b, (t) => mix(path(0.98), at, t), size * 0.045, c, { rows: 1, taper: 0.2, tile: 0 })
    return at
  }
  leaflet(seat(d, 1), d, 1)
  for (let j = 0; j < pairs; j++)
    for (const s of [-1, 1])
      leaflet(
        palmate ? seat(d + s * (1.05 + 0.85 * j), 0.3) : path(0.96 - (0.44 * (j + 1)) / pairs),
        d + s * (palmate ? 1.05 + 0.85 * j : 1.05),
        0.86 - 0.17 * j,
        j > 0 && s > 0,
      )
}

export function berries(b) {
  const {
    sweep,
    stem,
    base,
    accent,
    phase,
    rng,
    random,
    close,
    m: { form: f, count },
  } = b
  const low = f === 'woodberry' || f === 'cloudberry'
  if (low) {
    const berry = f === 'cloudberry',
      green = mix(base, colour('#9a7a4a'), 0.25)
    for (let i = 0; i < count * (berry ? 1 : 2); i++) {
      const a = phase + i * turn,
        q = sqrt((i + 0.3) / count / (berry ? 1 : 2)),
        reach = berry ? 0.72 * q : 0.55 * q,
        foot = polar(a, reach * 0.5)
      const h = (berry ? 0.52 : 0.58) * (1 - 0.35 * q) * (0.82 + 0.3 * rng())
      const path = (t) => shift(foot, up, h * t).addScaledVector(polar(a), reach * 0.6 * t * t)
      sweep(path, (t) => (berry ? 0.014 : 0.011) * (1 - 0.35 * t), green, { rows: 4, cols: 5 })
      if (!berry) {
        compound(b, path(1), a + 0.5 * random(), 0.225, 1, base, {
          palmate: true,
          wide: 0.31,
          tip: 0.6,
          tooth: 0.24,
          rise: 1.25,
          droop: 0.75,
        })
        continue
      }
      for (let k = 0; k < 2; k++) {
        const root = path(k ? 1 : 0.55),
          d = a + (k ? 0 : 2.3)
        const end = shift(root, polar(d, 0.12, 0.08), 1)
        stem(root, end, 0.011, 0.009, green)
        fan(b, end, d, 0.25 * (k ? 1 : 0.85), base, {
          lobes: 5,
          depth: 0.2,
          teeth: 3,
          tooth: 0.07,
          basal: 0.8,
          pleat: 0.09,
          tilt: 1.3 + 0.2 * random(),
          droop: 0.22,
          round: 0.8,
          seg: 6,
          rows: 4,
        })
      }
    }
    // Every flowering stalk stands on its own, fruit nodding or held up.
    for (let i = 0; i < count; i++) {
      const a = phase + 1.1 + i * turn,
        r = (berry ? 0.5 : 0.62) * sqrt((i + 0.4) / count)
      const top = polar(a, r + 0.06, berry ? 0.8 + 0.14 * rng() : 0.42 + 0.34 * rng()),
        foot = polar(a, r * 0.7)
      sweep((t) => mix(foot, top, t).addScaledVector(polar(a), 0.05 * sin(pi * t)), 0.0095, green, {
        rows: 5,
        cols: 5,
      })
      if (i % 4 === 1) {
        flower(b, top, 0.105, white, [[5, 1.05, 1.4, 1, 0.42]], {
          axis: polar(a, 0.3, 1).normalize(),
          tip: 0.5,
          sepals: 5,
          stalk: 0.2,
        })
        stamens(b, top, up, 18, 0.034, 0.03, colour('#efc33c'), { width: 0.004 })
        continue
      }
      if (berry) fruit(b, top, 0.105, f, 1)
      else
        for (let k = 0; k < 2; k++) {
          const tip = shift(top, polar(a + k * 2.6, 0.09, -0.03 - 0.08 * k), 1)
          hair(b, (t) => mix(top, tip, t).addScaledVector(up, 0.05 * sin(pi * t)), 0.009, green, {
            taper: 0.2,
          })
          fruit(b, tip, 0.056 * (k ? 0.8 : 1), f)
        }
    }
    return
  }
  if (f === 'cranberry') {
    for (let i = 0; i < count * 2; i++) {
      const a = phase + i * turn,
        reach = 1.3 + 0.55 * rng()
      const path = (t) =>
        polar(a + 0.45 * sin(3 * t + i), 0.05 + reach * t, 0.04 + 0.05 * sin(6 * t + i) ** 2)
      sweep(path, 0.012, colour('#8a5138'), { rows: 7, cols: 4 })
      // Short leafy uprights rise from the runners and make the mat.
      for (let k = 0; k < 6; k++) {
        const root = path(0.12 + 0.15 * k),
          lean = polar(a + k * turn, 0.15),
          h = 0.2 + 0.17 * rng()
        const up1 = (t) => shift(root, up, h * t).addScaledVector(lean, t * t)
        hair(b, up1, 0.012, mix(base, colour('#8a5138'), 0.4), { taper: 0.3 })
        for (let j = 0; j < 10; j++) {
          const t = 0.12 + (0.88 * j) / 9
          sheet(b, up1(t), i + j * turn, 0.115, 0.027, mix(base, accent, j > 7 ? 0.12 : 0), {
            from: 1.05 - 0.5 * t ** 6,
            to: 1.5,
            narrow: 0.5,
            widest: 0.5,
            tip: 0.55,
            rows: 3,
            cols: 2,
            fine: j % 3 === 1,
          })
        }
        if ((i + k) % 5 > 2) continue
        // Fruit hangs clear of the mat on a thin arching stalk.
        const at = shift(up1(0.9), polar(a + k * turn, 0.1 + 0.04 * rng(), 0.02 - 0.05 * rng()), 1)
        hair(
          b,
          (t) => mix(up1(0.6), at, t).addScaledVector(up, 0.05 * sin(pi * t)),
          0.007,
          colour('#a4543f'),
        )
        fruit(b, at, 0.052, f)
      }
    }
    return
  }
  const cane = f === 'blackberry' || f === 'raspberry',
    bramble = f === 'blackberry',
    goose = f === 'gooseberry'
  const wood = cane
    ? mix(base, colour(bramble ? '#7b3a3f' : '#a5784f'), 0.65)
    : colour(goose ? '#8a7560' : '#7a6350')
  const truss = (from, d, hang) => {
    // Fruit ripens in a loose terminal group on short prickly stalks.
    const end = shift(from, polar(d, 0.11, hang ? -0.01 : 0.05), 1)
    hair(b, (t) => mix(from, end, t).addScaledVector(up, 0.03 * sin(pi * t)), 0.0045, base, {
      rows: 3,
      taper: 0.3,
    })
    for (let k = 0; k < (bramble ? 5 : 4); k++) {
      const node = shift(end, polar(d + k * turn, k ? 0.032 : 0.008, -0.012 - 0.014 * k), 1)
      hair(b, (t) => mix(end, node, t).addScaledVector(up, 0.014 * sin(pi * t)), 0.003, base, {
        taper: 0.1,
      })
      if (k === 3 && rng() < 0.6) {
        flower(b, node, 0.024, white, [[5, 1.1, 1.5, 1, 0.34]], {
          axis: polar(d, 0.7, 0.7),
          tip: 0.55,
          petal: { rows: 4, cols: 2 },
        })
        stamens(b, node, polar(d, 0.7, 0.7), 10, 0.009, 0.009, colour('#c9b765'), { width: 0.0012 })
      } else fruit(b, node, bramble ? 0.0165 : 0.0145, f)
    }
  }
  const shoot = bramble ? count + 4 : count
  for (let i = 0; i < shoot; i++) {
    const a = phase + i * turn,
      q = sqrt((i + 0.2) / shoot),
      h = (cane ? 0.84 : 0.8) * (1 - 0.22 * q) + 0.14 * rng()
    const path = bramble
      ? // Long canes rise, arch over and run back down towards the ground.
        (t) =>
          polar(
            a + 0.35 * sin(2 * t + i),
            0.05 + (0.55 + 0.5 * q) * t,
            0.02 + h * 1.12 * sin(min(pi, 0.12 + t * (1.75 + 0.6 * q))) - 0.1,
          )
      : f === 'raspberry'
        ? (t) => polar(a, 0.13 * q + 0.27 * q * t ** 2, h * t - 0.1 * q * t ** 4)
        : (t) => polar(a + 0.12 * sin(4 * t + i), 0.04 + 0.5 * q * t ** 1.25, h * t * (1 - 0.13 * q * t))
    sweep(
      path,
      (t) => (bramble ? 0.0092 : cane ? 0.0088 : goose ? 0.0072 : 0.0082) * (1 - 0.66 * t),
      wood,
      {
        rows: close ? 17 : 11,
        cols: 6,
        minRows: 5,
      },
    )
    if (cane) {
      const nodes = bramble ? 15 : 11
      for (let j = 0; j < nodes; j++) {
        const t = (bramble ? 0.07 : 0.2) + ((bramble ? 0.95 : 0.79) * (j + 0.5)) / nodes,
          d = a + j * turn
        compound(
          b,
          path(t),
          d,
          (bramble ? 0.135 : 0.098) * (0.8 + 0.35 * rng()) * (1 - 0.25 * t ** 4),
          bramble ? (j % 5 === 1 ? 2 : 1) : j % 3 === 0 ? 2 : 1,
          b.varied(base, 0.35),
          {
            palmate: bramble,
            apart: bramble ? 0.34 : 0,
            rows: bramble ? 7 : 8,
            cols: bramble ? 2 : 4,
            wide: bramble ? 0.31 : 0.33,
            rise: 0.65,
            pale: mix(base, white, 0.45),
          },
        )
        if (bramble ? t > 0.5 && j % 3 === i % 3 : t > 0.45 && j % 2) truss(path(t), d + 1.9, !bramble)
      }
      const thorns = bramble ? 26 : 12
      for (let j = 0; j < thorns; j++) {
        const at = path((j + 0.6) / thorns),
          d = polar(j * turn, 1, -0.45)
        hair(
          b,
          (t) => shift(at, d, (bramble ? 0.022 : 0.013) * t),
          0.0075,
          mix(wood, colour('#c98a6a'), 0.5),
          { rows: 1, taper: 0.95 },
        )
      }
      continue
    }
    const shoots = goose ? 4 : 3
    const leafy = (at, d, k) => {
      const r = (goose ? 0.06 : 0.086) * (0.75 + 0.4 * rng()),
        end = shift(at, polar(d, 0.62, 0.4), r)
      hair(b, (t) => mix(at, end, t), 0.0036, base, { rows: 1, taper: 0.1 })
      fan(b, end, d, r, base, {
        lobes: goose ? 3 : 5,
        depth: goose ? 0.4 : 0.3,
        teeth: 1,
        tooth: 0.05,
        basal: 0.68,
        tilt: 1.72 + 0.34 * random(),
        droop: 0.16,
        pleat: 0.06,
        round: goose ? 0.6 : 0.95,
        rows: 3,
        seg: goose ? 4 : 6,
      })
    }
    for (let j = 0; j < shoots; j++) {
      const t = 0.3 + (0.62 * j) / shoots,
        root = path(t),
        d = a + j * turn + 0.5
      const tip = shift(root, polar(d, 0.15, 0.14 + 0.05 * rng()), 1)
      stem(root, tip, 0.0055, 0.003, wood)
      for (let k = 0; k < 3; k++) leafy(mix(root, tip, 0.35 + 0.32 * k), d + k * turn, k)
      if (goose) {
        for (let k = 0; k < 3; k++)
          hair(
            b,
            (s) => shift(mix(root, tip, 0.2 + 0.3 * k), polar(d + 2 + k, 0.8, 0.5), 0.028 * s),
            0.0055,
            colour('#c9b28d'),
            { rows: 1, taper: 0.95 },
          )
        if ((i + j) % 2) continue
        for (let k = 0; k < 1 + (j % 2); k++) {
          const from = mix(root, tip, 0.45 + 0.3 * k),
            at = shift(from, polar(d + 1.2, 0.012, -0.026), 1)
          hair(b, (s) => mix(from, at, s), 0.003, base, { rows: 1, taper: 0 })
          fruit(b, at, 0.0195, f)
        }
        continue
      }
      if ((i + j) % (f === 'redcurrant' ? 1 : 2) || (f === 'redcurrant' && j === 2 && i % 2)) continue
      // A strig hangs below the leaves, largest berries nearest the twig.
      const many = f === 'redcurrant' ? 8 : 6,
        from = mix(root, tip, 0.3),
        out = polar(d + 1.5, 0.05)
      const string = (s) =>
        shift(from, out, sin(1.5 * s)).addScaledVector(up, 0.012 * sin(pi * s) - 0.15 * s * s)
      hair(b, string, 0.003, mix(base, accent, 0.2), { rows: 4, taper: 0.3 })
      for (let k = 0; k < many; k++) {
        const node = string(0.3 + (0.7 * k) / (many - 1)),
          at = shift(node, polar(k * turn, 0.0135, -0.002), 1)
        fruit(b, at, (f === 'redcurrant' ? 0.0125 : 0.0145) * (1 - 0.045 * k), f)
      }
    }
    leafy(path(1), a, 0)
    leafy(path(0.97), a + 2.4, 0)
    leafy(path(0.93), a + 4.4, 0)
  }
}

// Spokes with small open flowers. The outer rays curve up to one level dome.
function umbel(b, at, r, rays, each, c, heart, size = 0.05, head = 0.15) {
  for (let k = 0; k < rays; k++) {
    const q = sqrt((k + 0.4) / rays),
      out = polar(k * turn, q)
    const tip = shift(at, out, r).addScaledVector(up, r * (0.72 - 0.24 * q * q))
    hair(b, (t) => mix(at, tip, t).addScaledVector(out, r * 0.12 * sin(pi * t)), r * 0.017, b.base, {
      rows: 2,
      taper: 0.3,
      tilt: k,
    })
    for (let j = 0; j < each; j++) {
      const s = r * head * sqrt((j + 0.2) / each)
      speck(
        b,
        shift(tip, polar(j * turn, s, r * 0.05 - s * 0.16), 1),
        polar(j * turn, 0.4 * sqrt(j / each), 1).normalize(),
        r * size * (size > 0.05 ? 0.75 + 0.45 * sqrt(j / each) : 1),
        b.varied(c, 0.3),
        { heart, angle: j },
      )
    }
  }
}
export function kitchen(b) {
  const {
    sweep,
    bead,
    base,
    accent,
    rng,
    random,
    phase,
    close,
    m: { form: f, width: w, count },
  } = b
  const dill = f === 'dill',
    thyme = f === 'thyme',
    chives = f === 'chives',
    parsley = f === 'parsley',
    cori = f === 'coriander'
  for (let i = 0; i < count; i++) {
    const a = phase + i * turn,
      q = sqrt((i + 0.1) / count)
    // Coriander keeps low leafy shoots between its tall flowering stems.
    // Sage shoots without flowers stay down among the leaves.
    const h = (1 - q * (thyme ? 0.5 : 0.34)) * (0.79 + 0.36 * rng()) * (cori && i % 2 ? 0.5 : f === 'sage' && i % 3 === 2 ? 0.62 : 1)
    const reach = q * (thyme ? 0.92 : chives ? 0.52 : parsley ? 0.56 : dill ? 0.26 : cori ? 0.42 : 0.46)
    const path = (t) =>
      polar(
        a + 0.16 * sin(t * 5 + i),
        reach * (0.19 + 0.81 * t ** 1.56),
        h * t * (chives ? 1 - 0.42 * q * t : 1),
      )
    const girth = chives
      ? w
      : parsley || cori
        ? 0.0075
        : dill
          ? 0.0062
          : thyme
            ? 0.006
            : f === 'basil'
              ? 0.0125
              : 0.0095
    sweep(
      path,
      (t) => girth * (1 - (chives ? 0.995 * t ** 7 : 0.62 * t)),
      thyme ? colour('#8b663f') : mix(b.varied(base), colour('#8a5a55'), f === 'mint' ? 0.35 : 0),
      {
        rows: close ? 12 : 8,
        cols: chives ? 6 : 4,
        minRows: 3,
      },
    )
    const tip = path(1)
    if (chives) {
      if (i % 9) continue
      // Papery pointed florets pack a dome and hide its centre.
      bead(shift(tip, up, 0.03), 0.028, 0.026, shade(accent, 0.8), { rows: 3, cols: 7, tile: 2 })
      for (let k = 0; k < 76; k++) {
        const y = 1 - (1.7 * (k + 0.5)) / 76,
          d = polar(k * turn, sqrt(1 - y * y), y)
        sheet(
          b,
          shift(shift(tip, up, 0.03), d, 0.017),
          polar(k * turn),
          0.048,
          0.0115,
          mix(accent, white, 0.35 * rng()),
          {
            from: Math.acos(y),
            to: Math.acos(y) + 0.25 * random(),
            narrow: 0.35,
            widest: 0.5,
            tip: 1,
            cup: 0.7,
            tile: 2,
            rows: 3,
            cols: 2,
            light: [0.72, 1.08],
            fine: k % 3 === 1,
          },
        )
      }
      continue
    }
    if (dill || (cori && i % 2 === 0))
      umbel(
        b,
        tip,
        dill ? 0.15 : 0.1,
        dill ? 19 : 8,
        dill ? 9 : 10,
        dill ? accent : mix(accent, white, 0.6),
        dill ? shade(accent, 0.75) : mix(accent, colour('#e6b8cf'), 0.25),
        dill ? 0.05 : 0.12,
        dill ? 0.15 : 0.27,
      )
    if (cori && i % 2 === 0)
      // Side branches end in smaller umbels just below the first.
      for (let j = 0; j < 2; j++) {
        const node = path(0.62 + 0.16 * j),
          end = shift(node, polar(a + 2 + j * 2.6, 0.11, 0.2 - 0.04 * j), 1)
        hair(b, (t) => mix(node, end, t), 0.006, base, { rows: 1, taper: 0.4 })
        umbel(b, end, 0.075, 7, 8, mix(accent, white, 0.6), mix(accent, colour('#e6b8cf'), 0.25), 0.14, 0.27)
      }
    // Hair-fine leaves divide twice along a soft arching axis.
    const plume = (from, dir, len, tint) => {
      const axis = (t) =>
        shift(from, polar(dir), len * (0.92 * t - 0.12 * t * t)).addScaledVector(
          up,
          len * (0.72 * t - 0.6 * t * t),
        )
      hair(b, axis, 0.0042, tint, { rows: 3, taper: 0.6 })
      for (let k = 0; k < 8; k++)
        for (const side of [-1, 1]) {
          const t = 0.24 + 0.095 * k,
            node = axis(t),
            d = dir + side * (1.15 - 0.5 * t),
            l = len * 0.46 * sin(pi * (0.12 + 0.8 * t))
          const end = shift(node, polar(d, 1, 0.22 + 0.25 * random()), l)
          hair(b, (s) => mix(node, end, s), 0.0028, tint, { rows: 1, taper: 0.4, tile: 1 })
          for (let j = 0; j < 6; j++) {
            const s = 0.3 + 0.13 * j,
              root = mix(node, end, s),
              e = polar(d + (j % 2 ? 1 : -1) * 0.75, 1, 0.5 * random())
            hair(b, (v) => shift(root, e, l * 0.42 * (1.15 - s) * v), 0.0027, shade(tint, 1.1), {
              rows: 1,
              taper: 0.5,
              tile: 1,
              tilt: rng(),
            })
          }
        }
    }
    if (dill) {
      for (let j = 0; j < 5; j++)
        plume(
          path(0.12 + 0.165 * j),
          a + turn * j,
          0.29 - 0.03 * j,
          mix(base, colour('#7fa35c'), 0.3 * rng()),
        )
      continue
    }
    if (parsley || cori) {
      // Wedge leaflets with three notched lobes, set in threes on branched stalks.
      const spray = (from, d, size) => {
        for (let k = -1; k <= 1; k++) {
          const e = d + k * 1.05,
            node = shift(from, polar(e, k ? 0.62 : 1.05, 0.28), size)
          hair(b, (t) => mix(from, node, t), 0.0045, base, { rows: 1, taper: 0.3 })
          for (let j = -1; j <= 1; j++)
            fan(
              b,
              shift(node, polar(e + j * 1.1, j ? 0.12 * size : 0.24 * size), 1),
              e + j * 0.95,
              size * (j ? 0.72 : 0.92),
              b.varied(base, 0.3),
              {
                lobes: 3,
                span: cori ? 1.15 : 0.92,
                depth: cori ? 0.26 : 0.3,
                teeth: 1,
                tooth: cori ? 0.1 : 0.06,
                basal: 0.8,
                round: cori ? 0.45 : 0.8,
                tilt: 1.45 + 0.45 * random(),
                droop: 0.18,
                pleat: 0.07,
                rows: cori ? 2 : 3,
                seg: 4,
                fine: j > 0 && k > 0,
              },
            )
        }
      }
      const size = w * (parsley ? 1.18 : 1.1) * (0.85 + 0.3 * rng())
      if (parsley) {
        spray(tip, a, size)
        const node = path(0.6),
          d = a + 1.9,
          end = shift(node, polar(d, 0.13, 0.12), 1)
        hair(b, (t) => mix(node, end, t), 0.006, base, { taper: 0.3 })
        spray(end, d, size * 0.85)
        continue
      }
      if (i % 2) spray(tip, a, size)
      for (let j = 0; j < 2; j++) {
        const from = path(0.08 + 0.05 * j),
          d = a + j * turn,
          end = shift(from, polar(d, 0.15 + 0.05 * rng(), 0.2 + 0.09 * j), 1)
        hair(b, (t) => mix(from, end, t).addScaledVector(up, 0.03 * sin(pi * t)), 0.006, base, {
          taper: 0.3,
        })
        spray(end, d, size)
      }
      for (let j = 0; j < (i % 2 ? 0 : 3); j++) plume(path(0.46 + 0.17 * j), a + 1 + j * 2.4, 0.16, base)
      continue
    }
    const mint = f === 'mint',
      sage = f === 'sage',
      basil = f === 'basil',
      spikes = (mint || sage || thyme) && i % 3 !== 2
    const top = spikes ? (sage ? 0.62 : thyme ? 0.86 : 0.76) : 1
    const pairs = thyme ? 11 : mint ? 8 : sage ? 6 : 6
    for (let j = 0; j < pairs; j++) {
      const t = top * (thyme ? 0.12 + (0.88 * j) / (pairs - 1) : 0.16 + (0.84 * j) / (pairs - 1)),
        grow = sin(pi * min(1, 0.22 + 0.72 * (t / top))) * 0.65 + 0.38
      for (const side of [0, pi]) {
        const d = a + side + (pi * j) / 2 + 0.2 * random()
        const at = path(t),
          open = (j === pairs - 1 && !(sage && !spikes) ? 0.55 : 0.95) + 0.2 * random()
        if (thyme) {
          sheet(b, at, d, 0.058, 0.0145, mix(base, colour('#9aa585'), 0.35), {
            from: open,
            to: open + 0.3,
            narrow: 0.4,
            widest: 0.5,
            tip: 0.6,
            cup: -0.3,
            rows: 3,
            cols: 2,
            fine: j % 3 === 1 && side > 0,
          })
          continue
        }
        const len = grow * (basil ? 0.215 : mint ? 0.17 : 0.21),
          stalk = shift(at, polar(d, 0.8, 0.45), len * (sage ? 0.34 : basil ? 0.2 : 0.08))
        hair(b, (s) => mix(at, stalk, s), 0.0062, base, { rows: 1, taper: 0.2 })
        sheet(
          b,
          stalk,
          d,
          len,
          len * (basil ? 0.31 : mint ? 0.2 : 0.165),
          basil ? mix(base, accent, 0.35 * (t / top) ** 3) : base,
          {
            from: open,
            to: open + (basil ? 1.05 : 0.65),
            narrow: basil ? 0.42 : 0.55,
            widest: basil ? 0.46 : mint ? 0.36 : 0.5,
            tip: basil ? 0.72 : mint ? 1 : 0.6,
            // Basil blades dome between the veins; mint and sage stay flatter.
            cup: basil ? -0.42 : 0.06,
            fold: basil ? 0.24 : 0.14,
            tooth: mint ? 0.2 : 0,
            wave: basil ? 0.03 : 0,
            rows: mint ? 11 : 8,
            cols: basil ? 6 : 4,
            minRows: 4,
            rib: basil ? 0.12 : 0.22,
            paint: basil
              ? (s, x, c) => shade(c, 1 + 0.07 * cos(22 * s - 8 * abs(x)))
              : sage
                ? (s, x, c) => mix(c, white, 0.1 * (0.5 + 0.5 * cos(40 * s) * cos(17 * x)))
                : undefined,
          },
        )
      }
    }
    if (basil)
      // Side shoots fill the axils with young leaves.
      for (let j = 1; j < 5; j++)
        for (const side of [0, pi])
          for (const s of [-0.7, 0.7])
            sheet(
              b,
              shift(path(0.16 + 0.168 * j), polar(a + side + (pi * j) / 2, 0.02, 0.03), 1),
              a + side + (pi * j) / 2 + s,
              0.095,
              0.03,
              mix(base, accent, 0.4),
              {
                from: 0.4,
                to: 1.3,
                narrow: 0.4,
                widest: 0.45,
                tip: 0.75,
                cup: -0.35,
                rows: 5,
                cols: 4,
                fine: s > 0,
              },
            )
    if (sage && !spikes)
      // A spreading tuft of young leaves closes the shoot.
      for (let j = 0; j < 6; j++)
        sheet(b, path(1), a + j * turn, 0.1 - 0.008 * j, 0.0165, mix(base, white, 0.12), { from: 0.85 - 0.11 * j, to: 1.45 - 0.14 * j, narrow: 0.5, tip: 0.7, cup: 0.06, fold: 0.16, rows: 6, cols: 2 })
    if (!spikes) continue
    if (sage) {
      // Two-lipped flowers sit in spaced whorls around a square stalk.
      for (let j = 0; j < 7; j++) {
        const at = path(0.68 + 0.052 * j),
          size = 0.036 * (1 - 0.07 * j)
        for (let k = 0; k < 5; k++) {
          const d = a + j * 0.6 + (k * tau) / 5
          hair(b, (t) => shift(at, polar(d, 0.7, 0.75), 0.017 * t), 0.0105, mix(base, accent, 0.35), {
            rows: 1,
            taper: -0.3,
          })
          const mouth = shift(at, polar(d, 0.014, 0.011), 1)
          sheet(b, mouth, d, size, size * 0.24, accent, {
            from: 0.55,
            to: 1.9,
            narrow: 0.6,
            widest: 0.6,
            tip: 0.55,
            cup: 0.8,
            tile: 2,
            rows: 3,
            cols: 2,
          })
          sheet(b, mouth, d, size * 0.85, size * 0.36, mix(accent, white, 0.22), {
            from: 1.35,
            to: 2.7,
            narrow: 0.35,
            widest: 0.75,
            tip: 0.4,
            cup: -0.3,
            tile: 2,
            rows: 3,
            cols: 2,
            fine: k % 2 === 1,
          })
        }
      }
      continue
    }
    const whorls = thyme ? 5 : 13
    for (let j = 0; j < whorls; j++) {
      const s = j / whorls,
        at = path(thyme ? 0.86 + 0.035 * j : 0.78 + 0.225 * s ** 0.9),
        ring = (thyme ? 0.015 : 0.0135) * (1 - 0.72 * s ** 1.5)
      if (!thyme) bead(at, ring * 0.85, 0.009, mix(base, accent, 0.4), { rows: 2, cols: 5 })
      for (let k = 0; k < 6; k++) {
        const d = polar(a + j * 0.7 + (k * tau) / 6, 0.95, 0.35)
        floret(
          b,
          shift(at, d, ring),
          d,
          (thyme ? 0.015 : 0.0115) * (1 - 0.45 * s),
          b.varied(accent, 0.5),
          { points: 4, cup: 0.75, depth: 0.35, heart: shade(accent, 0.75), fine: k % 2 === 1, angle: k },
        )
      }
    }
  }
}
