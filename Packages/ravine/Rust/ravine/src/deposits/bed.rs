//! Temporary height samples on the exposed faces of loose stones.
//! Roots can take hold in the silt between two pebbles, while a blade
//! growing across the same spot has to pass above both.

use super::*;
use glam::{Vec2, Vec3Swizzles};

const RATE: usize = 224;
const COLS: usize = 8 * RATE;
const ROWS: usize = 33 * RATE;
const SW: Vec2 = Vec2::new(-4., -24.);
const FLOOR: f32 = -4.5;

pub struct Gravel(Vec<u16>);
impl Gravel {
    pub fn from_mesh(ground: &Mesh, start: usize) -> Self {
        let mut bed = Self(vec![0; COLS * ROWS]);
        for &tri in ground.idx[start..].as_chunks::<3>().0 {
            let a = ground.verts[tri[0] as usize];
            if a.tint[3] != PEBBLE || a.p[1] > -0.162 {
                continue;
            }
            let [b, c] = [tri[1], tri[2]].map(|i| ground.verts[i as usize].pos());
            bed.splat(a.pos(), b, c);
        }
        bed
    }

    fn splat(&mut self, a: V, b: V, c: V) {
        let project = |p: V| (p.xz() - SW) * RATE as f32 - 0.5;
        let [p, q, r] = [a, b, c].map(project);
        let u = q - p;
        let w = r - p;
        let det = u.perp_dot(w);
        if det.abs() < 1.0e-7 {
            return;
        }
        let lo = p.min(q.min(r)).ceil().max(Vec2::ZERO);
        let hi = p
            .max(q.max(r))
            .floor()
            .min(Vec2::new(COLS as f32 - 1., ROWS as f32 - 1.));
        if lo.cmpgt(hi).any() {
            return;
        }
        let du = Vec2::new(w.y, -w.x) / det;
        let dw = Vec2::new(-u.y, u.x) / det;
        for j in lo.y as usize..=hi.y as usize {
            for i in lo.x as usize..=hi.x as usize {
                let d = Vec2::new(i as f32, j as f32) - p;
                let s = d.dot(du);
                let t = d.dot(dw);
                if s >= -0.0001 && t >= -0.0001 && s + t <= 1.0001 {
                    let y = a.y + s * (b.y - a.y) + t * (c.y - a.y);
                    let k = j * COLS + i;
                    self.0[k] = self.0[k].max(((y - FLOOR) * 12288.).ceil() as u16);
                }
            }
        }
    }

    pub fn height(&self, p: V) -> f32 {
        let cell = ((p.xz() - SW) * RATE as f32).as_ivec2();
        if !(0..COLS as i32).contains(&cell.x) || !(0..ROWS as i32).contains(&cell.y) {
            return FLOOR;
        }
        FLOOR + self.0[cell.y as usize * COLS + cell.x as usize] as f32 / 12288.
    }

    // Reuse the height grid to project the silhouette of the new
    // litter onto loose gravel. The broad ring records soft
    // shelter. The smaller footprints darken just the contact itself.
    pub fn shelter(&mut self, ground: &mut Mesh, wood: usize, leaves: &Mesh, litter: usize) {
        self.0.fill(0);
        for (m, start) in [(&*ground, wood), (leaves, litter)] {
            for &tri in m.idx[start..].as_chunks::<3>().0 {
                let [a, b, c] = tri.map(|k| m.verts[k as usize].pos());
                if a.y < -0.162 {
                    self.splat(a, b, c);
                }
            }
        }
        for v in &mut ground.verts {
            if v.tint[3] != PEBBLE || v.p[1] > -0.23 {
                continue;
            }
            let p = v.pos();
            let sample = |q: V| {
                let d = self.height(q) - p.y;
                smooth(-0.02, 0.002, d) * smooth(0.113, 0.023, d)
            };
            let center = sample(p);
            let ring = |r: f32| {
                let x = V::X * r;
                let z = V::Z * r;
                let a = (x + z) * 0.71;
                let b = (x - z) * 0.71;
                [x, z, a, b]
                    .into_iter()
                    .map(|d| sample(p + d) + sample(p - d))
                    .sum::<f32>()
                    * 0.125
            };
            let cover = center * 0.38 + ring(0.012) * 0.34 + ring(0.039) * 0.28;
            let occlusion = 0.914 * cover * smooth(-0.68, 0.36, v.norm().y);
            v.uv[1] = u16::MAX - ((u16::MAX - v.uv[1]) as f32 * (1. - occlusion)) as u16;
        }
    }

    // At a steep edge a single cell can miss the overhanging shoulder.
    // Sample all around the proposed stem, including its direction of growth.
    pub fn ceiling(&self, p: V, r: f32) -> f32 {
        let dx = V::X * r;
        let dz = V::Z * r;
        [
            p,
            p + dx,
            p - dx,
            p + dz,
            p - dz,
            p + (dx + dz) * 0.71,
            p + (dz - dx) * 0.71,
            p - (dx + dz) * 0.71,
            p - (dz - dx) * 0.71,
        ]
        .map(|s| self.height(s))
        .into_iter()
        .fold(FLOOR, f32::max)
    }
}

#[test]
fn buried_stones_do_not_hide_the_top_face() {
    let mut bed = Gravel(vec![0; COLS * ROWS]);
    let a = v(0., -2., -7.);
    let b = v(0.25, -1.92, -7.);
    let c = v(0., -2., -6.75);
    bed.splat(a, b, c);
    bed.splat(b, a, c);
    bed.splat(a - V::Y, b - V::Y, c - V::Y);
    let p = v(0.071, 0., -6.92);
    assert!((bed.height(p) - (-2. + 0.32 * p.x)).abs() < 0.001);
    assert_eq!(bed.height(p + V::X), FLOOR);
    assert_eq!(bed.height(p + V::Z * 23.), FLOOR);
    assert!(bed.ceiling(p, 0.043) > bed.height(p) + 0.01);
}
