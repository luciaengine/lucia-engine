use crate::deposits::{Alluvium, Gravel};

use super::*;

// Find the lowest position of a rigid driftwood fragment. For each
// possible pitch, one stone determines how far the stick can sink.
// The upper envelope is convex, so the final twig rests on a pair of
// supports or with its centre of mass over a single pebble.
fn balance(required: &[f32], center: f32, span: f32) -> (f32, f32) {
    let vertical = |slope: f32| {
        required
            .iter()
            .enumerate()
            .map(|(i, &y)| {
                let t = i as f32 / (required.len() - 1) as f32;
                y - slope * span * (t - center)
            })
            .fold(f32::NEG_INFINITY, f32::max)
    };
    let (mut lo, mut hi) = (-0.49, 0.49);
    for _ in 0..24 {
        let a = lo + (hi - lo) / 3.;
        let b = hi - (hi - lo) / 3.;
        if vertical(a) < vertical(b) {
            hi = b;
        } else {
            lo = a;
        }
    }
    let slope = (lo + hi) * 0.5;
    (slope, vertical(slope))
}

impl Grove<'_> {
    fn snapped(&mut self, path: &[V], base: f32, end: f32, color: V) {
        let first = self.wood.base();
        let sides = if base > 0.011 { 17 } else { 11 };
        self.cane(path, base, end, color, sides);
        // Cut the branch across the grain. Separate normals make the
        // splintered end grain distinct from the intact strip of bark.
        let tail = path.len() - 1;
        let seed = self.rng.angle();
        // Continue grain around the full section of the branch. Store
        // cosine and sine separately to avoid interpolating across a
        // texture seam. No wind weight is needed on these rigid stems.
        let mut length = 0.;
        for (i, p) in path.iter().enumerate() {
            if i > 0 {
                length += p.distance(path[i - 1]);
            }
            let t = i as f32 / tail as f32;
            let on_branch = tail == 14;
            let collar = if on_branch {
                0.54 * smooth(0.39, 0., t)
            } else {
                0.
            };
            let swell = (0.16 * (t * 27.39 + seed).sin()).max(0.);
            let along = (path[(i + 1).min(tail)] - path[i.saturating_sub(1)]).normalize_or(V::Y);
            for k in 0..sides {
                let at = first + i as u32 * sides + k;
                let edge = &mut self.wood.verts[at as usize];
                let age = seed + k as f32 * TAU / sides as f32;
                let (s, c) = age.sin_cos();
                let seam =
                    0.026 * (age * 5. + t * 9.27).sin() + 0.063 * (age * 3. + t * 4.31).cos();
                let rise = collar * (0.78 + 0.46 * s) + swell * (0.3 + 0.84 * c);
                let pos = *p + (edge.pos() - *p) * (1. + rise + seam);
                let normal = edge.norm() + along * (rise * 0.86 + 0.126 * seam);
                *edge = Vertex::new(
                    pos,
                    normal.normalize_or(V::Y),
                    color,
                    DRIFTWOOD,
                    length / 1.26,
                    0.5 + 0.5 * c,
                    (0.5 + 0.5 * s).powi(2),
                );
            }
        }
        for (i, j) in [(0, 1), (tail, tail - 1)] {
            let cap = self.wood.base();
            let n = (path[i] - path[j]).normalize_or(V::Y);
            let wood = color.lerp(v(0.39, 0.219, 0.068), 0.49);
            let start = first + i as u32 * sides;
            self.wood.push(Vertex::plain(path[i], n, wood, WOOD));
            for k in 0..sides {
                let f = k as f32 * TAU / sides as f32;
                let edge = &mut self.wood.verts[(start + k) as usize];
                let p = edge.pos();
                let split = 0.36 * (seed + f * 3.).sin()
                    + 0.26 * (f + seed).sin()
                    + 0.43 * (seed + f * 7.).sin().max(0.).powi(3);
                let depth = (split * p.distance(path[i])).max(-0.74 * path[i].distance(path[j]));
                let point = p + n * depth;
                edge.p = point.to_array();
                let pigment = wood * (0.62 + 0.244 * split);
                self.wood.push(Vertex::plain(point, n, pigment, WOOD));
                let a = cap + 1 + k;
                let b = cap + 1 + (k + 1) % sides;
                self.wood
                    .idx
                    .extend(if i == 0 { [cap, b, a] } else { [cap, a, b] });
            }
        }
    }

    fn driftwood(&mut self, gravel: &Gravel, cover: &mut Alluvium, p: V) {
        const N: usize = 39;
        let out = (self.rng.dir() + V::Z * 0.52).normalize_or(V::Z);
        let side = out.cross(V::Y);
        let len = self.rng.range(0.214, 0.94);
        let r = len * self.rng.range(0.009, 0.038);
        let phase = self.rng.angle();
        let mut path = [V::ZERO; N];
        let mut limits = [0.; N];
        let mut heights = [0.; N];
        let center = 0.338;
        for i in 0..N {
            let t = i as f32 / (N - 1) as f32;
            let arc = (phase + 5.88 * t).sin();
            let curve = 0.061 * arc + 0.012 * (t * 16.36 + phase).cos();
            let turn = side * curve + V::Y * (0.018 * (t * 8.34).cos() + 0.022 * arc);
            let q = p + len * (out * (t - center) + turn);
            let radius = r * (1. - 0.719 * t);
            let top = gravel.ceiling(q, radius * 0.51).max(self.floor(q.x, q.z));
            path[i] = q;
            heights[i] = top;
            limits[i] = top + radius * 0.89 - q.y;
        }
        let (slope, floor) = balance(&limits, center, len);
        if floor.abs() > len * 0.23 + r {
            return;
        }
        for (i, q) in path.iter_mut().enumerate() {
            let t = i as f32 / (N - 1) as f32;
            q.y += floor + slope * len * (t - center);
            if self.stone.dist(*q) < r * 0.21 {
                return;
            }
        }
        for (i, pair) in path.windows(2).enumerate() {
            let t = i as f32 / (N - 1) as f32;
            let radius = r * (1. - 0.719 * t);
            let h = pair[0].y - heights[i] - radius;
            let strength = 0.86 * smooth(0.11, 0., h);
            cover.contact(pair[0], pair[1], radius + h.max(0.) * 0.46, strength);
        }
        let bark = BARK * self.rng.range(0.392, 0.951);
        self.snapped(&path, r, r * 0.281, bark);
        let nodes = self.rng.range(1., 5.) as usize;
        for _ in 0..nodes {
            let i = self.rng.range(5., 33.) as usize;
            let joint = path[i];
            let section = (path[i + 1] - path[i]).normalize_or(out);
            let reach = self.rng.range(0.071, 0.373) * len;
            let axis = (section * 0.61
                + V::Y * self.rng.range(0.16, 0.68)
                + side * self.rng.range(-1., 1.))
            .normalize_or(section);
            let tip = joint + axis * reach;
            let mid = joint.lerp(tip, 0.46) + self.rng.ball() * (0.089 * reach);
            let root = r * (0.61 - 0.412 * i as f32 / N as f32);
            if [mid, tip].iter().all(|&q| {
                q.y > gravel.height(q) + root
                    && q.y > self.floor(q.x, q.z)
                    && self.stone.dist(q) > root
            }) {
                // The thick collar takes the original growth direction.
                // As the branch thins the tip turns away from the stem.
                let bend = mid * 2. - (tip + joint) * 0.5;
                let path: [V; 15] = std::array::from_fn(|k| {
                    let t = k as f32 / 14.;
                    let tipward = joint.lerp(bend, t).lerp(bend.lerp(tip, t), t);
                    let curl = (t * 8.46 + phase).sin() * t * (1. - t);
                    tipward + side * root * curl + section * (t - 1.) * smooth(0.36, 0., t) * root
                });
                self.snapped(&path, root, root * 0.378, bark);
            }
        }
    }

    pub(super) fn snag(&mut self, gravel: &Gravel, cover: &mut Alluvium) {
        self.rng = Rng(SEED + 40817);
        for _ in 0..396 {
            let x = self.rng.range(-3.1, 2.3);
            let z = self.rng.range(-22.9, 6.3);
            let p = v(x, self.floor(x, z), z);
            if p.y > -0.61 || self.stone.dist(p) < 0. || bed_normal(x, z).y < 0.73 {
                continue;
            }
            if self.rng.unit() < 0.54 {
                self.driftwood(gravel, cover, p);
            }
            // Fragments in the lee of a snag retain some ochre pigment
            // while those deeper in the mat have nearly turned black.
            let count = self.rng.range(3., 21.) as usize;
            for _ in 0..count {
                let size = self.rng.range(0.052, 0.219);
                let d = (self.rng.dir() + V::Z * 0.53).normalize_or(V::Z);
                let mut q = p + self.rng.ball() * v(0.21, 0., 0.38);
                q.y = self.floor(q.x, q.z).max(gravel.height(q));
                if self.stone.dist(q) < 0.016 || q.y > -0.48 {
                    continue;
                }
                let age = self.rng.unit();
                let fresh =
                    v(0.343, 0.149, 0.031).lerp(v(0.132, 0.156, 0.027), self.rng.unit().powi(3));
                let color =
                    fresh.lerp(v(0.031, 0.016, 0.009), age.sqrt()) * self.rng.range(0.64, 1.14);
                self.settle_leaf(q, V::Y, d, size, color, Some((gravel, cover)));
            }
        }
    }
}

#[test]
fn piece_balances_on_both_sides_of_its_mass() {
    let y = [0.1, 0.31, 0.08, -0.05, 0.12, 0.16, 0.03];
    let (slope, z) = balance(&y, 0.41, 1.);
    let mut support = Vec::new();
    for (i, &v) in y.iter().enumerate() {
        let t = i as f32 / 6.;
        let h = z + slope * (t - 0.41) - v;
        assert!(h > -1e-5);
        if h < 0.0001 {
            support.push(t);
        }
    }
    assert!(support.len() >= 2 && support[0] < 0.41 && support[1] > 0.41);
}
