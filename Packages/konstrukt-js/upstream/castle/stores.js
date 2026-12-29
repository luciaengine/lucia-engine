// Small turned parts use the same local coordinates as the gun carriages.
import { turn } from './battery.js'

export function wagon(s, m, x, d, y = 0) {
  function box(mat, l, r, a, b, near, far) {
    s.box(mat, m, x + l, x + r, y + a, y + b, d + near, d + far)
  }
  for (const u of [-1.23, 1.23]) {
    const radius = u < 0 ? .54 : .69
    box('iron', u - .08, u + .08, radius - .08, radius + .08, -1.27, 1.27)
    for (const side of [-1, 1]) {
      const axle = side * 1.09
      const wheel = (a, v, w) => m(x + u + v, y + radius + w, d + axle + a)
      turn(s, 'iron', wheel, [[-.075, radius - .08], [-.075, radius], [.075, radius], [.075, radius - .08], [-.075, radius - .08]], 16)
      turn(s, 'door', wheel, [[-.16, 0], [-.16, .138], [.16, .138], [.16, 0]], 10)
      for (let i = 0; i < 6; i++) {
        const a = i * Math.PI / 6, v = Math.cos(a) * (radius - .04), w = Math.sin(a) * (radius - .04)
        s.bar('timber', m, [x + u - v, y + radius - w], [x + u + v, y + radius + w], .063, d + axle - .04, d + axle + .04)
      }
    }
  }
  box('timber', -1.95, 1.95, .76, .91, -.87, .87)
  for (const sign of [-1, 1]) {
    const z = sign * .82
    box('timber', -4.7, 1.87, .59, .8, z * .68 - .067, z * .68 + .067)
    for (const u of [-1.84, 0, 1.84]) box('iron', u - .045, u + .045, .78, 1.72, z - .057, z + .057)
    for (let k = 0; k < 4; k++) {
      const h = .91 + .2 * k
      box('door', -1.92, 1.92, h, h + .19, z - .035, z + .035)
    }
  }
  for (const u of [-1.91, 1.91]) box('timber', u - .045, u + .045, .9, 1.67, -.82, .82)
}

export function woodpile(s, m, x, d, y = 0) {
  for (let k = 0; k < 5; k++) for (let i = 0; i < 8 - k; i++) {
    const u = x + (i + k * .5) * .32, length = 1.4 + .19 * Math.cos(i * 5 + k)
    const log = (a, v, w) => m(u + v, y + .16 + k * .277 + w, d + a)
    turn(s, 'timber', log, [[-length, 0], [-length, .16], [length, .16], [length, 0]], 8)
  }
}
