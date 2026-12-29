import { MeshStandardMaterial } from 'three'
import { boards, masonry, plaster } from '../castle/textures.js'

/** One material for every name the parts use, tinted per piece. Needs a browser canvas. */
export function createSiteMaterials() {
  const make = (t, color, repeat = 1 / t.metres, bump = 1) => { for (const k of ['map', 'normalMap']) { t[k] = t[k].clone(); t[k].repeat.setScalar(repeat) } const m = new MeshStandardMaterial({ map: t.map, normalMap: t.normalMap, color, roughness: 0.93, vertexColors: true }); m.normalScale.setScalar(bump); return m }
  const bark = boards({ width: 1.6, tone: [206, 184, 150], seed: 3 }), sawn = boards({ width: 1.6, tone: [206, 180, 140], seed: 9 }), old = boards({ width: 1.6, tone: [178, 152, 118], seed: 5 }), fine = plaster({ tone: [170, 164, 152], seed: 4 })
  return {
    pole: make(bark, 0xc9bba4), plank: make(sawn, 0xffffff), timber: make(old, 0xffffff), concrete: make(fine, 0xffffff), rope: make(plaster({ tone: [152, 126, 86], seed: 7 }), 0xffffff, 6), earth: make(plaster({ tone: [150, 122, 84], seed: 21 }), 0xffffff), brick: make(plaster({ tone: [196, 146, 116], seed: 13 }), 0xffffff, 2),
    brickwork: make(masonry({ size: 512, metres: 2.4, course: [0.074, 0.078], block: [0.24, 0.26], wobble: 0.06, joint: 0.01, relief: 0.004, tones: [[196, 146, 116], [184, 132, 104], [208, 160, 128]], seed: 6 }), 0xffffff),
    felt: make(plaster({ tone: [92, 90, 87], seed: 17 }), 0xffffff, 0.6), render: make(plaster({ tone: [226, 217, 197], seed: 23 }), 0xffffff), panel: new MeshStandardMaterial({ color: 0xe6dfcd, roughness: 0.75, vertexColors: true }),
    rebar: new MeshStandardMaterial({ color: 0x6e4630, roughness: 0.85, metalness: 0.3 }), iron: new MeshStandardMaterial({ color: 0x2b2a29, roughness: 0.6, metalness: 0.6 })
  }
}
