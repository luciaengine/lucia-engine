use super::*;

struct Flower {
    center: V,
    normal: V,
    up: V,
    side: V,
    size: f32,
    color: V,
    seed: u8,
}

impl Flower {
    // The orchid is bilaterally symmetric, with three sepals behind two
    // broad petals. A third, modified petal forms the landing lip below
    // the column. Each part rolls towards its own local axis.
    fn whorl(&self, m: &mut Mesh, part: u32, phase: f32) {
        let angle =
            [0., 2.23, -2.23, 1.173, -1.173, TAU * 0.5, 0.][part as usize] + 0.058 * phase.cos();
        let petal = part == 3 || part == 4;
        let lip = part == 5;
        let column = part == 6;
        let axis = self.up * angle.cos() + self.side * angle.sin();
        let across = axis.cross(self.normal).normalize_or(self.side);
        let width = if lip {
            0.29
        } else if petal {
            0.609
        } else if column {
            0.124
        } else {
            0.397
        };
        let size = self.size * (0.937 + 0.086 * phase.sin());
        let rows = if column { 8 } else { 12 };
        let cols = 8;
        let base = m.base();
        let start = m.idx.len();
        for i in 0..=rows {
            let s = i as f32 / rows as f32;
            let t = s * s * (3. - 2. * s);
            let turn = phase * 0.34 + 5.9 * t;
            let arch = (t * TAU * 0.5).sin().max(0.);
            let mut r = width * arch.powf(if petal { 0.405 } else { 0.574 }) * (0.59 + 0.63 * t);
            if lip {
                r *= 1. - 0.44 * (t * TAU * 2.33).sin();
            }
            let (along, depth, slope) = if lip {
                (
                    0.51 * t,
                    0.06 + 0.48 * t + 0.146 * arch,
                    0.78 + 0.83 * (t * TAU * 0.5).cos(),
                )
            } else if column {
                (0.33 * t - 0.18 * t * t, 0.71 * t, 3.8)
            } else if petal {
                (t, 0.071 + 0.61 * t - 0.39 * t * t, 0.61 - 0.78 * t)
            } else {
                (0.94 * t, 0.29 * t - 0.13 * t * t, 0.29 - 0.26 * t)
            };
            let mid = self.center + size * (axis * along + self.normal * depth);
            let normal = (self.normal - slope * axis).normalize_or(self.normal);
            let col = match part {
                5 => v(0.61, 0.04, 0.251).lerp(v(0.95, 0.62, 0.147), smooth(0.62, 0.21, t)),
                6 => v(0.964, 0.736, 0.29),
                3 | 4 => self.color,
                _ => self.color * v(0.83, 0.64, 0.93),
            };
            for k in 0..=cols {
                let x = 2. * k as f32 / cols as f32 - 1.;
                let ripple = (turn + 7.61 * x).sin();
                let fold = if lip {
                    0.73
                } else if column {
                    0.97
                } else {
                    0.29
                };
                let rim = fold * x * x + 0.06 * ripple * (x * x + t);
                let lobe = if lip { 0.12 * x.abs() } else { 0.024 * ripple };
                let curl = -0.34 * t * t * t * x * x * r;
                let surface = mid
                    + size
                        * (across * x * r * (1. + 0.048 * ripple)
                            + normal * (r * rim + curl)
                            + axis * lobe * arch);
                let n = (normal - across * (2. * fold * x + 0.17 * ripple)).normalize_or(normal);
                let shade = col * (0.36 + 0.67 * smooth(0., 0.71, t) + 0.089 * x * x);
                m.push(Vertex::new(
                    surface,
                    n,
                    shade,
                    PETAL | (self.seed << 3),
                    0.5 * x + 0.5,
                    t,
                    0.068 * size * t,
                ));
                if i < rows && k < cols {
                    m.strip(base + i * (cols + 1) + k, cols + 1);
                }
            }
        }
        m.reduce(start, &[]);
    }
}
impl Grove<'_> {
    // Opposite ranks of leathery leaves and exposed, silvery roots.
    // The rosette and the flowers of a raceme share one point of growth.
    fn orchid_base(&mut self, p: V, n: V, cross: V, size: f32) {
        let axis = (n + V::Y * 0.56).normalize_or(n);
        let crown = p + axis * size * 0.213;
        self.cane(
            &[p - n * 0.017, p, crown],
            size * 0.064,
            size * 0.039,
            STEM,
            7,
        );
        for i in 0..9 {
            let t = i as f32 * 0.125;
            let s = if i % 2 == 0 { 1. } else { -1. };
            let root = p.lerp(crown, 1. - 0.84 * t);
            let span = size * self.rng.range(0.39, 0.74);
            let outward = (axis * 0.28
                + s * cross * self.rng.range(0.47, 0.82)
                + V::Y * (0.53 - 1.32 * t)
                + self.rng.ball() * 0.16)
                .normalize_or(cross);
            let twist = self.rng.range(-0.88, 0.83);
            let c = self.green(0.71 - 0.47 * t) * v(0.86, 0.82, 1.42);
            self.leaf(
                root,
                span * outward,
                size * 0.083,
                span * (0.126 + 0.161 * t),
                twist,
                c,
                LEAF,
                11,
            );
        }
        for _ in 0..8 {
            let spread = cross * self.rng.range(-0.56, 0.56);
            let down = V::Y * self.rng.range(0.16, 0.95);
            let seed = self.rng.ball();
            let path: Vec<_> = (0..=12)
                .map(|k| {
                    let t = k as f32 / 12.;
                    let curl = (t * 13. + 2.67 * seed.y).sin();
                    p + size
                        * (axis * (0.14 + curl * 0.033) + spread * t - down * t * t
                            + seed * t * (0.107 + 0.063 * curl))
                })
                .collect();
            self.cane(&path, size * 0.012, size * 0.003, v(0.198, 0.183, 0.112), 5);
        }
    }

    pub(super) fn orchid(&mut self, p: V, n: V, size: f32) {
        let n = n.normalize_or(V::X);
        let cross = n.cross(V::Y).normalize_or(V::X);
        let seed = self.rng.0;
        self.orchid_base(p, n, cross, size);
        self.rng.0 = seed;
        let tone = self.rng.unit();
        let c = v(0.72, 0.136, 0.482).lerp(v(0.793, 0.408, 0.89), tone);
        let stem = |t: f32| {
            p + size
                * (n * t * 0.92
                    + V::Y * (0.84 * t - 0.63 * t * t)
                    + cross * (t * t * 0.37 - 0.15 * t))
        };
        let path: Vec<_> = (0..=14).map(|k| stem(k as f32 / 14.)).collect();
        self.cane(&path, 0.018 * size, 0.008 * size, STEM, 6);
        for i in 0..8 {
            let t = i as f32 / 7.;
            let s = if i % 2 == 0 { 1. } else { -1. };
            let root = stem(0.47 + 0.53 * t);
            let scatter = self.rng.ball();
            let center = root
                + size
                    * (0.149 * n + s * cross * 0.157 + 0.049 * scatter + V::Y * (0.18 - 0.22 * t));
            let facing = if n.y > 0.71 { v(0.27, 0.44, 0.81) } else { n };
            let normal = (facing + cross * s * 0.37 + scatter * 0.39 + V::Y * 0.12).normalize_or(n);
            self.cane(
                &[root, center - normal * 0.061 * size, center],
                size * 0.009,
                size * 0.014,
                STEM,
                5,
            );
            let side = normal.cross(V::Y).normalize_or(cross);
            let up = side.cross(normal);
            let tone = self.rng.unit();
            let phase: [f32; 5] = std::array::from_fn(|_| self.rng.angle());
            let f = Flower {
                center,
                normal,
                up,
                side,
                size: size * (0.114 + 0.012 * phase[0].cos() - 0.032 * t),
                color: c.lerp(v(0.976, 0.713, 0.796), 0.019 + 0.29 * tone),
                seed: (31.99 * tone) as u8,
            };
            for j in 0..7 {
                f.whorl(self.leaves, j, phase[(j % 5) as usize]);
            }
        }
    }
}
