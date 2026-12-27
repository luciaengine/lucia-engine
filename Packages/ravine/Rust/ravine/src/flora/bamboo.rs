//! A clump spreads along a buried rhizome. Successive internodes
//! lengthen in the middle of the culm, then shorten towards the top.
use super::*;

impl Grove<'_> {
    pub(super) fn bamboo_stand(&mut self) {
        let keep = self.rng.0;
        for side in [-1., 1.] {
            for (i, (x, z, height, reach, dz, radius)) in [
                (4.624, 5.431, 6.43, 2.609, 0.534, 0.031),
                (4.863, 5.144, 6.61, 2.285, 0.477, 0.039),
                (4.799, 4.163, 7.44, 1.221, 0.829, 0.032),
                (4.991, 4.247, 6.09, 0.592, 0.659, 0.027),
                (4.456, 3.913, 5.972, 1.739, 0.361, 0.032),
                (4.604, 3.92, 5.991, 0.781, 0.84, 0.029),
                (4.769, 5.282, 5.941, 2.119, 0.290, 0.024),
                (4.912, 4.487, 7.34, 1.826, 0.03, 0.027),
            ]
            .into_iter()
            .enumerate()
            {
                self.rng = Rng(SEED + 783113 + (side > 0.) as u32 * 132 + i as u32 * 577);
                let base = v(x, self.floor(x, side * z) - 0.07, z * side);
                let lean = v(-reach, 0., dz * side);
                let phase = self.rng.angle();
                let count = (height / self.rng.range(0.274, 0.402)).round() as usize;
                let axis = dir(phase);
                let sway = axis * self.rng.range(0.011, 0.136);
                let path: Vec<V> = (0..=count)
                    .map(|k| {
                        let t = k as f32 / count as f32;
                        let h = t - 0.034 * (TAU * t).sin();
                        base + lean * (0.39 * h + 0.61 * h * h)
                            + V::Y * h * height
                            + sway * (TAU * h).sin()
                            + self.rng.ball() * 0.008
                    })
                    .collect();
                // In the thicker part of a clump the parent rhizome may
                // meet a raised shelf before it reaches the sandy bank.
                let first = path
                    .iter()
                    .rposition(|&p| self.stone.dist(p) < -0.037)
                    .unwrap_or(0);
                if first + 3 >= count {
                    continue;
                }
                let color = match i {
                    1 => v(0.147, 0.102, 0.056),
                    4 | 7 => v(0.061, 0.083, 0.019),
                    _ => v(0.038, 0.088, 0.036),
                };
                let bark = self.wood.verts.len();
                let full = radius * (1. - 0.74 * first as f32 / count as f32);
                self.cane(&path[first..], full, radius * 0.26, color, 10);
                for k in first..count {
                    self.wood.stems.push(crate::camera::Stem {
                        a: path[k],
                        b: path[k + 1],
                        radius: radius * (1. - 0.74 * k as f32 / count as f32),
                    });
                }
                for k in first + 1..count {
                    let p = path[k];
                    let along = (path[k + 1] - path[k - 1]).normalize_or(V::Y);
                    let r = radius * (1. - 0.74 * k as f32 / count as f32);
                    // The waxy bloom below a node is rubbed off on its rim.
                    let joint = [-0.73, -0.23, -0.077, 0.109, 0.263].map(|u| p + along * (r * u));
                    self.cane(&joint[..2], r * 1.037, r * 1.041, color * 1.91, 8);
                    self.cane(&joint[1..3], r * 1.041, r * 1.173, color * 0.724, 8);
                    self.cane(&joint[2..4], r * 1.173, r * 1.14, color * 0.41, 8);
                    self.cane(&joint[3..], r * 1.14, r * 0.979, color * 0.765, 8);
                }
                for v in &mut self.wood.verts[bark..] {
                    v.tint[3] = CULM;
                }
                for (k, &p) in path.iter().enumerate().skip(first + 1) {
                    if p.y < 2.32 || p.y > 6.982 || self.stone.dist(p) < radius {
                        continue;
                    }
                    // Lower buds largely remain dormant in the shade of
                    // the palm. Mature open sprays bow under their leaves.
                    let open = smooth(3.268, 4.22, p.y);
                    if self.rng.unit() > 0.102 + 0.81 * open {
                        continue;
                    }
                    let sidebud = dir(phase + 3.073 * k as f32);
                    let d = (sidebud + v(-0.831, -0.081, 0.31 * side)).normalize_or(-V::X);
                    let size = self.rng.range(0.491, 1.41) * (0.284 + 0.731 * open);
                    self.bamboo_fan(p, d, size, open);
                    if open > 0.62 && self.rng.unit() < 0.453 {
                        let fork = (d * 0.42 + v(-0.86, 0.12, side * 0.31)).normalize();
                        self.bamboo_fan(p, fork, size * 0.862, open);
                    }
                }
            }
        }
        self.rng.0 = keep;
    }

    fn bamboo_fan(&mut self, p: V, d: V, len: f32, open: f32) {
        let aim = d.cross(V::Y).normalize_or(V::Z);
        let rise = self.rng.range(0.11, 0.541);
        let sag = self.rng.range(0.257, 0.68);
        let lean = aim * self.rng.range(-0.19, 0.19);
        let shoot: [V; 9] = std::array::from_fn(|i| {
            let t = i as f32 / 8.;
            p + len * t * (d + V::Y * (rise - sag * t) + lean * t) + self.rng.ball() * t * 0.013
        });
        let grass = v(0.094, 0.139, 0.027);
        self.cane(&shoot, len * 0.01, 0.0016, grass, 5);
        let young = self.rng.unit();
        let healthy = v(0.033, 0.103, 0.024).lerp(v(0.174, 0.233, 0.026), open * young);
        let tan = v(0.317, 0.193, 0.052);
        for k in 2..=8 {
            let age = (8 - k) as f32 / 6.;
            let hand = if k % 2 == 0 { 1. } else { -1. };
            let side = hand * aim;
            let tip = shoot[k];
            let f = (shoot[k] - shoot[k - 1]).normalize_or(d);
            let bias = self.rng.range(0.062, 0.316);
            let axis =
                (f * (1. - 0.51 * age) + side * (bias + 0.681 * age) + V::Y * bias).normalize_or(f);
            let branch = self.rng.range(0.146, 0.414) * len;
            let fold = self.rng.range(-0.38, 0.19);
            let twig = [0., 0.267, 0.51, 0.774, 1.]
                .map(|t| tip + branch * t * (axis + V::Y * (0.17 + fold * t) + side * t * 0.126));
            self.cane(&twig, 0.0025, 0.00087, grass, 4);
            let dry = self.rng.unit() < 0.067;
            let length = self.rng.range(0.122, 0.232) * (0.824 + 0.251 * open);
            let angle = self.rng.range(-0.83, 0.71);
            let roll = self.rng.range(-0.276, 0.254);
            let light = self.rng.range(0.73, 1.19);
            for j in 0..7 {
                let i = j / 2;
                let u = (j as f32 + 0.23) / 7.;
                let s = if j % 2 == 0 { 1. } else { -1. };
                let start = twig[i].lerp(twig[i + 1], self.rng.range(0.34, 0.964));
                let blade = length * self.rng.range(0.733, 1.256) * (1.08 - 0.324 * u);
                let sep = self.rng.range(0.76, 1.319) * (1.17 - u);
                let bow = self.rng.range(0.316, 0.673) + age * 0.17;
                let out = (axis + side * s * sep + V::Y * (s * angle * sep - bow)).normalize_or(d);
                let span = out * blade;
                let across = out
                    .cross(V::Y + side * (angle + roll * s))
                    .normalize_or(aim);
                let curl = V::Y * blade * self.rng.range(0.087, 0.214);
                let width = blade * self.rng.range(0.039, 0.063);
                let color = if dry && self.rng.unit() < 0.67 {
                    tan
                } else {
                    healthy
                };
                let tint = color * light * self.rng.range(0.694, 1.137);
                self.blade(
                    start,
                    span,
                    across * width,
                    curl,
                    tint,
                    BAMBOO,
                    blade * 0.924,
                );
            }
        }
    }
}
