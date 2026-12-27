use super::*;
use crate::deposits::Alluvium;

impl Grove<'_> {
    // In the narrow cleft above the bar, ferns grow on the sheltered
    // side and leaf litter collects on the opposite sloping shoulder.
    // The lee of the block remains moist after the rest has dried out.
    pub fn talus_colony(&mut self) {
        self.rng = Rng(SEED + 913703);
        for (root, span, leaves, hang) in [
            (v(1.754, 0.741, 2.001), 0.357, 9, 0.41),
            (v(1.901, 0.867, 2.11), 0.353, 10, 0.216),
            (v(2.07, 0.791, 2.314), 0.463, 10, 0.284),
            (v(1.972, 0.796, 2.63), 0.276, 9, 0.137),
            (v(1.461, 0.779, 2.564), 0.303, 6, 0.34),
            (v(1.771, 0.598, 1.924), 0.157, 8, 0.202),
            (v(1.288, 0.614, 2.437), 0.092, 6, 0.158),
            (v(0.745, 0.767, 2.59), 0.075, 6, 0.379),
        ] {
            let p = self.anchor(root);
            let n = (self.stone.normal(p) + V::Y * 0.281).normalize_or(V::Y);
            self.fern_fan(p, n, span, leaves, hang, true);
        }
        let litter = [
            (v(0.577, 0.778, 2.041), 0.067, 0.8),
            (v(0.615, 0.778, 2.061), 0.048, 3.414),
            (v(0.618, 0.778, 2.032), 0.036, 4.971),
            (v(1.715, 0.886, 2.131), 0.089, 0.279),
            (v(1.734, 0.892, 2.133), 0.079, 1.835),
            (v(1.707, 0.867, 2.158), 0.056, 1.89),
            (v(0.283, 0.736, 2.703), 0.081, 2.963),
            (v(0.332, 0.778, 2.673), 0.04, -0.561),
            (v(0.312, 0.759, 2.719), 0.047, 1.463),
        ];
        for (root, length, angle) in litter {
            let p = self.anchor(root);
            let n = self.stone.normal(p);
            let c = v(0.223, 0.068, 0.019).lerp(v(0.613, 0.321, 0.162), self.rng.unit());
            self.fallen(p, n, dir(angle), length, c);
        }
    }

    /// Each fine root starts on its parent. The older end emerges from
    /// the bank while the tapered tip dives back under the loose sand.
    fn runner(
        &mut self,
        cover: &mut Alluvium,
        p: V,
        direction: V,
        len: f32,
        width: f32,
        branch: bool,
    ) {
        let s = direction.cross(V::Y).normalize_or(V::Z);
        let phase = self.rng.angle();
        let lift = self.rng.range(0.1, 1.97);
        let curl = self.rng.range(-0.15, 0.22);
        let n = (len * 26.).ceil().max(8.) as usize;
        let mut path = Vec::with_capacity(n + 1);
        for j in 0..=n {
            let t = j as f32 / n as f32;
            let turn = (10.4 * t + phase).sin() * 0.039 + (21.37 * t - phase).cos() * 0.0071;
            let arc = t * (1. - t);
            let mut q = p + len * (direction * t + s * (turn * arc * 4. + curl * t * t));
            let twist = noise(q * 4.74);
            let tip = smooth(0.71, 1., t);
            let exposed = lift * (11.7 * t + phase).sin() + 0.48 + 0.69 * twist - 2.37 * tip;
            let root = self.floor(q.x, q.z) + width * exposed;
            q.y = mix(p.y, root, smooth(0., 0.19, t));
            path.push(q);
        }
        let color = BARK * self.rng.range(0.61, 1.31);
        let first = self.wood.verts.len();
        self.cane(&path, width, 0.0017, color, if branch { 8 } else { 5 });
        for vert in &mut self.wood.verts[first..] {
            vert.tint[3] = ROOT;
        }
        for (i, pair) in path.windows(2).enumerate() {
            let q = (pair[0] + pair[1]) * 0.5;
            let r = mix(width, 0.0017, (i as f32 + 0.5) / n as f32);
            let gap = q.y - self.floor(q.x, q.z);
            let occlusion = smooth(-r * 1.6, -r * 0.3, gap) * smooth(r * 4.8, r * 0.91, gap);
            if occlusion > 0.01 {
                cover.contact(pair[0], pair[1], r, 0.86 * occlusion);
            }
        }
        if branch {
            let forks = (len * 2.83).round().max(1.) as usize;
            for k in 0..forks {
                let t = self.rng.range(0.18, 0.77);
                let r = width * (1. - t) * self.rng.range(0.36, 0.73);
                let a = path[(n as f32 * t) as usize];
                let lateral = if k % 2 == 0 { 1. } else { -1. };
                let d =
                    (direction + s * lateral * self.rng.range(0.39, 1.58)).normalize_or(direction);
                let h = len * self.rng.range(0.17, 0.47);
                self.runner(cover, a, d, h, r.max(0.003), false);
            }
        }
    }

    // A clump rooted in the damp soil among the palm roots. Each
    // petiole supports a single blade partway along its lower surface.
    pub(super) fn aroids(&mut self) {
        self.rng = Rng(SEED + 23911);
        let x = 4.241;
        let z = -5.044;
        let root = v(x, self.floor(x, z) - 0.027, z);
        for (i, (joint, span, roll)) in [
            (v(4.129, 1.073, -5.029), v(-0.539, -0.009, -0.173), 0.237),
            (v(4.239, 0.953, -4.907), v(-0.28, -0.066, 0.397), 0.307),
            (v(3.967, 0.734, -4.97), v(-0.327, -0.142, 0.081), -0.107),
            (v(4.081, 0.657, -5.363), v(-0.323, -0.225, -0.237), 0.056),
            (v(4.137, 0.546, -4.84), v(-0.086, -0.247, 0.226), 0.391),
            (v(4.224, 1.143, -5.212), v(-0.058, 0.187, -0.188), -0.44),
        ]
        .into_iter()
        .enumerate()
        {
            let axis = span.with_y(0.).normalize_or(V::X);
            let side = axis.cross(V::Y);
            let phase = self.rng.angle();
            let seed = (phase * 15.99 / TAU) as u8;
            let young = i == 5;
            let len = span.length();
            let color = v(0.037, 0.109, 0.032)
                * self.rng.range(0.74, 1.09)
                * if young { v(1.31, 1.15, 0.66) } else { V::ONE };
            let petiole = STEM * self.rng.range(0.47, 0.883);
            let base = root + 0.024 * axis;
            let stem = (0..=17)
                .map(|k| {
                    let t = k as f32 / 17.;
                    base.lerp(joint, t)
                        + t * (1. - t) * ((0.183 - 0.128 * t) * axis + 0.206 * phase.sin() * side)
                })
                .collect::<Vec<_>>();
            self.cane(&stem, 0.016, 0.0065, petiole, 11);
            self.cane(&stem[..5], 0.029, 0.015, petiole * 0.61, 9);
            self.cane(&stem[15..], 0.008, 0.012, petiole * 1.13, 11);

            // The two basal lobes curl behind the petiole. Alternating
            // lateral veins add stiffness, leaving narrower troughs in
            // the blade and a wavy, unsupported margin.
            let surface = |t: f32, u: f32| {
                let line = u.abs();
                let along = (span + V::Y * len * (0.32 - 0.79 * t)).normalize_or(axis);
                let angle = roll * t + 0.087 * (t * 6.1 + phase).sin();
                let edge = angle.cos() * side + angle.sin() * side.cross(along);
                let n = edge.cross(along).normalize_or(V::Y);
                let profile = ((t.powf(0.594) * TAU * 0.5).sin().max(0.)).powf(0.81);
                let shoulder = 1. - 0.54 * smooth(0.716, 0.983, t);
                let wave = (t * 37.74 + 1.21 * u + phase).sin();
                let arc = (8.5 * (t - line * 0.25 * (1. - 0.65 * t)) + 0.11 * u) * TAU;
                let width = len * if young { 0.243 } else { 0.389 } * profile * shoulder;
                let lobe = width * (2.79 * line).sin() * smooth(0.237, 0.003, t) * 0.562;
                let rim = width * u * (1. + 0.059 * u + 0.021 * wave + 0.019 * arc.cos());
                let rib = 0.097 * (-(u * 15.).powi(2)).exp();
                let fold = (0.31 + 0.09 * (phase + t * 4.).sin()) * line - 0.379 * line * line
                    + 0.065 * wave * line * line
                    + 0.039 * arc.cos() * line
                    + rib * 0.31 * smooth(0., 0.081, (t - 0.177).abs());
                let s = t - 0.177;
                let spine = span * s + V::Y * len * (0.32 - 0.395 * (t + 0.177)) * s;
                joint + spine + edge * rim + n * width * fold - along * lobe
            };
            let m = &mut self.leaves;
            const LEVELS: u32 = 77;
            const ROW: u32 = 33;
            for k in 0..=LEVELS {
                let t = k as f32 / LEVELS as f32;
                let count = if k == 0 || k == LEVELS { 1 } else { ROW };
                let row = m.base();
                for j in 0..count {
                    let u = if count == 1 {
                        0.
                    } else {
                        (2 * j) as f32 / (ROW - 1) as f32 - 1.
                    };
                    let a = t.clamp(0.005, 0.995);
                    let ds = surface(a, u + 0.003) - surface(a, u - 0.003);
                    let dt = surface(a + 0.002, u) - surface(a - 0.002, u);
                    let n = ds.cross(dt).normalize_or(V::Y);
                    let pigment =
                        color * (0.891 + 0.147 * u.abs() + 0.12 * (t * 7.7 + phase).sin());
                    let cantilever = ((t - 0.177).powi(2) + (u * 0.39).powi(2)).sqrt();
                    let bend = (0.104 + 0.316 * t + 0.17 * u.abs())
                        * len
                        * smooth(0.03, 0.249, cantilever);
                    m.push(Vertex::new(
                        surface(t, u),
                        n,
                        pigment,
                        AROID | (seed << 3),
                        0.5 + 0.5 * u,
                        t,
                        bend,
                    ));
                }
                if k == 0 {
                    continue;
                }
                for j in 0..ROW - 1 {
                    if k == 1 {
                        m.idx.extend([row - 1, row + j + 1, row + j]);
                    } else if k == LEVELS {
                        m.idx.extend([row - ROW + j, row - ROW + j + 1, row]);
                    } else {
                        m.strip(row - ROW + j, ROW);
                    }
                }
            }
        }
    }

    // Broken limestone and palm roots form pockets of moist soil at
    // the edge of the sand. The lowest ferns cant out towards the pool.
    pub(super) fn seep_garden(&mut self, cover: &mut Alluvium) {
        self.rng = Rng(SEED + 22398);
        for (u, w, length, width, vigor) in [
            (4.144, -5.173, 0.187, 0.477, 0.31),
            (4.091, -4.524, 0.179, 0.409, 0.189),
            (4.053, -6.281, 0.203, 0.446, 0.168),
            (3.984, -6.819, 0.192, 0.361, 0.141),
        ] {
            for _ in 0..31 {
                let x = u + self.rng.range(-length, length);
                let z = w + self.rng.range(-width, width);
                let p = v(x, self.floor(x, z), z);
                let distance = self.stone.dist(p);
                if distance < -0.084 || p.y < 0.042 {
                    continue;
                }
                let n = bed_normal(x, z);
                let p = p - n * 0.006;
                let size = self.rng.range(0.34, 1.) * vigor;
                let variety = self.rng.unit();
                if variety < 0.113 {
                    self.spleenwort(p, n, size * 1.29, 5);
                } else if variety < 0.19 {
                    self.birdsnest(p, n, size * 0.94, false);
                } else {
                    let c = self.green(0.39) * 0.64;
                    self.tuft(p, n, size * 0.58, c, 7);
                }
                cover.contact(p, p, size * 0.107, 0.65);
            }
        }
        for _ in 0..211 {
            let z = self.rng.range(-6.631, -4.22);
            let edge = 3.94 + 0.074 * (z + 5.733) + 0.131 * noise(v(1., z * 7.9, 1.));
            let x = edge + self.rng.range(-0.219, 0.47);
            let p = v(x, self.floor(x, z), z);
            if p.y < 0.014 || self.stone.dist(p) < 0.012 {
                continue;
            }
            let n = bed_normal(x, z);
            let d = self.rng.dir() - V::Z * self.rng.range(-0.19, 0.69);
            let axis = (d - n * d.dot(n)).normalize_or(V::X);
            let l = self.rng.range(0.038, 0.155);
            let mid = p + n * 0.002;
            let tip = mid + axis * l;
            let color = v(0.248, 0.124, 0.032) * self.rng.range(0.307, 1.481);
            if self.rng.unit() < 0.3 {
                self.cane(
                    &[mid, mid.lerp(tip, 0.37) + n * 0.004, tip],
                    l * 0.034,
                    0.00112,
                    color * 0.66,
                    4,
                );
                cover.contact(mid, tip, l * 0.046, 0.69);
            } else {
                let width = self.rng.range(0.047, 0.229);
                let curl = self.rng.range(0.038, 0.146);
                let twist = self.rng.range(-0.91, 1.08);
                self.leaf(mid, axis * l, l * width, l * curl, twist, color, LITTER, 8);
                cover.contact(
                    mid.lerp(tip, 0.213),
                    mid.lerp(tip, 0.817),
                    l * width * 0.83,
                    0.69,
                );
            }
        }
    }

    pub(super) fn buttresses(&mut self, cover: &mut Alluvium) {
        self.rng = Rng(SEED + 7736);
        for j in 0..54 {
            let z = self.rng.range(-17., 11.);
            let x = channel(z)[4] + self.rng.range(1.43, 2.38);
            let dir = v(-1., 0., self.rng.range(-1., 1.)).normalize();
            let len = self.rng.range(0.64, 1.58);
            let width = self.rng.range(0.013, 0.041);
            let p = v(x, self.floor(x, z) - width * 0.41, z);
            if self.stone.dist(p) > 0.26 && j % 3 != 0 {
                continue;
            }
            self.runner(cover, p, dir, len, width, true);
        }
        // Exposed palm roots fan into the bank where the water scours
        // a hollow around each trunk. The finer ends trap driftwood.
        for sign in [1., -1.] {
            let mut foot = BANK_PALM * v(1., 1., sign);
            foot.y = self.floor(foot.x, foot.z);
            for j in 0..12 {
                let d = dir((j as f32 + 0.18) * TAU / 12.);
                let len = self.rng.range(0.83, 1.64);
                let width = self.rng.range(0.016, 0.043);
                let p = foot + V::Y * self.rng.range(0.01, 0.17);
                self.runner(cover, p, d, len, width, true);
            }
        }
        // The flow cuts the bank obliquely behind the two teeth.
        // Palm roots exposed by the cut hold a pocket of damp humus.
        self.rng = Rng(SEED + 223872);
        let foot = BANK_PALM.with_y(self.floor(BANK_PALM.x, BANK_PALM.z));
        for (z, length, r) in [
            (-0.28, 1.284, 0.036),
            (-0.456, 1.652, 0.032),
            (-0.681, 1.254, 0.017),
            (-1.432, 1.716, 0.027),
            (-1.878, 2.011, 0.025),
        ] {
            self.runner(cover, foot, v(-1., 0., z).normalize(), length, r, true);
        }
        for _ in 0..53 {
            let z = self.rng.range(3.12, 5.26);
            let x = self.rng.range(3.18, 3.91) + 0.161 * (z - 4.2);
            let p = v(x, self.floor(x, z), z);
            if self.stone.dist(p) < -0.023 || p.y < 0.267 {
                continue;
            }
            let n = bed_normal(x, z);
            let size = self.rng.range(0.124, 0.347);
            let root = p - n * 0.013;
            if self.rng.unit() < 0.33 {
                self.fern_fan(root, n, size * 1.24, 8, 0.074, true);
            } else {
                let c = self.green(0.52) * 0.666;
                self.tuft(root, n, size * 0.61, c, 10);
            }
            cover.contact(p, p, size * 0.317, 0.67);
        }
    }

    // Soil and litter accumulate at the foot of the pillars. The middle
    // of the point bar dries out too quickly for these shade-loving ferns.
    pub(super) fn banks(&mut self) {
        self.rng = Rng(SEED + 91380);
        for (x, z, width, length) in [
            (2.61, -8.74, 0.53, 1.02),
            (3.45, -7.81, 0.54, 0.61),
            (3.46, -9.83, 0.67, 1.04),
            (3.9, -5.73, 0.39, 1.09),
            (2.71, 8.28, 1.1, 0.81),
            (4.05, 5.83, 0.37, 0.72),
        ] {
            for _ in 0..79 {
                let d = self.rng.dir() * self.rng.unit().sqrt();
                let (x, z) = (x + width * d.x, z + length * d.z);
                let y = self.floor(x, z);
                let mut p = v(x, y, z);
                let dist = self.stone.dist(p);
                // Floods sweep through the mouth of the cave. Loose
                // sediment and a lack of light prevent establishment.
                if z > 5.47 && x > 3.41 && (x - 4.26 - 0.628 * (z - 7.68)).abs() < 0.86 {
                    continue;
                }
                if y < 0.042 || !(-0.174..0.38).contains(&dist) {
                    continue;
                }
                let mut n = bed_normal(x, z);
                if dist < 0.0 {
                    p.y += self.rng.range(0.06, 0.42);
                    n = self.stone.normal(p);
                    p = self.anchor(p);
                    if n.y < -0.22 || p.y < self.floor(p.x, p.z) {
                        continue;
                    }
                }
                let crown = smooth(-6.64, -8.22, z) * smooth(-10.14, -9.41, z);
                let size = self.rng.range(0.052, 0.28) * (1. + 0.379 * crown);
                let a = p - n * 0.007;
                let s = self.rng.unit();
                if s < 0.142 {
                    self.spleenwort(a, n, size * 1.35, 5);
                } else if s < 0.199 {
                    self.birdsnest(a, n, size * 0.89, true);
                } else {
                    let c = self.green(0.43);
                    self.tuft(a, n, size * 0.57, c, 9);
                }
            }
        }
    }
}
