//! Close contact against the final displaced surface. The coarse signed
//! field keeps the player outside the solid. In highly eroded regions it
//! isn't a metric distance. A bit per occupied 38 mm cell catches lips
//! and narrow projections missed by the coarse field.
use super::{MAX, MIN};
use crate::{
    math::*,
    mesh::{Mesh, STONE},
};
use std::sync::Arc;

const H: f32 = 0.038;
const BLOCK: f32 = 4. * H;
const PAD: f32 = 0.38;
const ORIGIN: V = V::new(MIN.x - PAD, MIN.y - PAD, MIN.z - PAD);
const fn blocks(d: f32) -> u32 {
    ((d + 2. * PAD) / BLOCK) as u32 + 1
}
const NX: u32 = blocks(MAX.x - MIN.x);
const NY: u32 = blocks(MAX.y - MIN.y);
const NZ: u32 = blocks(MAX.z - MIN.z);

fn index([i, j, k]: [u32; 3]) -> usize {
    (i + NX * (j + NY * k)) as usize
}

#[derive(Clone, Default)]
pub(super) struct Skin(Arc<[u64]>);
impl Skin {
    pub fn from_mesh(ground: &Mesh) -> Self {
        let mut cells = vec![0u64; (NX * NY * NZ) as usize];
        let mut mark = |p: V| {
            let q = (p - ORIGIN) / H;
            let block = q.as_uvec3() / 4;
            if q.min_element() >= 0. && block.x < NX && block.y < NY && block.z < NZ {
                let [x, y, z] = q.as_uvec3().to_array();
                cells[index(block.to_array())] |= 1u64 << ((x & 3) + 4 * (y & 3) + 16 * (z & 3));
            }
        };
        // All limestone precedes the alluvium and tree geometry.
        for vert in ground.verts.iter().take_while(|v| v.tint[3] == STONE) {
            mark(vert.pos());
        }
        for &[a, b, c] in ground.idx.as_chunks::<3>().0 {
            if ground.verts[a as usize].tint[3] != STONE {
                break;
            }
            let [p, q, r] = [a, b, c].map(|i| ground.verts[i as usize].pos());
            let upper = V::splat(PAD);
            if p.min(q).min(r).cmpgt(MAX + upper).any() || p.max(q).max(r).cmplt(MIN - upper).any()
            {
                continue;
            }
            // Cover the interiors of larger triangles as well as their
            // corners. No point of a face is more than 35 mm from a
            // sample before quantization.
            let d2 = p
                .distance_squared(q)
                .max(p.distance_squared(r))
                .max(q.distance_squared(r));
            if d2 <= 0.059 * 0.059 {
                continue;
            }
            let n = (d2.sqrt() / 0.059).ceil() as u32;
            let u = (q - p) / n as f32;
            let v = (r - p) / n as f32;
            for x in 0..n {
                for y in 0..=n - x {
                    mark(p + u * x as f32 + v * y as f32);
                }
            }
        }
        Self(cells.into())
    }

    pub fn nearest(&self, p: V, radius: f32) -> Option<V> {
        if self.0.is_empty() {
            return None;
        }
        debug_assert!(radius <= BLOCK);
        let b = (p - ORIGIN) / BLOCK;
        let bound = glam::UVec3::new(NX - 1, NY - 1, NZ - 1);
        let lo = (b - V::ONE).as_uvec3();
        let hi = (b + V::ONE).as_uvec3().min(bound);
        let mut nearest = None;
        let mut best = radius * radius;
        for z in lo.z..=hi.z {
            for y in lo.y..=hi.y {
                for x in lo.x..=hi.x {
                    let mut bits = self.0[index([x, y, z])];
                    while bits != 0 {
                        let bit = bits.trailing_zeros();
                        bits &= bits - 1;
                        let i = 4 * x + (bit & 3);
                        let j = 4 * y + ((bit >> 2) & 3);
                        let k = 4 * z + (bit >> 4);
                        let voxel = ORIGIN + (v(i as f32, j as f32, k as f32) + V::splat(0.5)) * H;
                        let d = p.distance_squared(voxel);
                        if d < best {
                            nearest = Some(voxel);
                            best = d;
                        }
                    }
                }
            }
        }
        nearest
    }
}

#[test]
fn catches_a_ledge_between_the_original_vertices() {
    use crate::mesh::Vertex;
    let mut m = Mesh::default();
    let center = v(1.46, 0.36, -12.);
    for corner in [v(-0.74, 0., 0.74), v(0., 0., -0.8), v(0.74, 0., 0.74)] {
        let i = m.push(Vertex::plain(center + corner, V::Y, V::ONE, STONE));
        m.idx.push(i);
    }
    let skin = Skin::from_mesh(&m);
    for step in -10..=10 {
        let p = center + v(step as f32 * 0.023, 0., 0.);
        let near = skin.nearest(p + V::Y * 0.071, 0.134).unwrap();
        assert!(near.distance(p) < 0.075);
        assert!(skin.nearest(p + V::Y * 0.18, 0.134).is_none());
    }
}
