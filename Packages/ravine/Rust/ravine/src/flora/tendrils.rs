//! Aerial roots follow the return walls down to the pool. Woody roots
//! and leafy climbers share a holdfast. Young shoots branch off the
//! older roots at their nodes and seek light further into the gorge.
use super::*;

impl Grove<'_> {
    pub fn rain_roots(&mut self) {
        let mut scatter = Rng(SEED + 17057);
        let mut sites = Vec::<V>::new();
        for (bank, first, last, samples) in [
            (-1., -8.04, -16.74, 97),
            (-1., -15.67, -21.38, 34),
            (1., -14.01, -20.71, 63),
            (1., -3.617, 3.54, 39),
        ] {
            for _ in 0..samples {
                let z = scatter.range(first, last);
                let mut y = scatter.range(1.812, 5.331);
                if z > -7. {
                    y += 0.23;
                }
                // On the eastern side of the arch, the bank starts
                // beyond the pier, across the narrower side channel.
                let side = z > -15.01 && z < -12.98 && bank > 0.;
                let mut q = v(if side { 2.28 } else { -0.21 }, y, z);
                let air = V::X * (-bank);
                for _ in 0..43 {
                    let d = self.stone.dist(q);
                    if d < 0.042 || q.x.abs() > 4.92 {
                        break;
                    }
                    q -= air * (d * 0.682).clamp(0.026, 0.31);
                }
                if q.x.abs() < 1.56 || q.x.abs() > 4.879 {
                    continue;
                }
                let Some((p, n)) = self.support.surface(self.wood, q, air, 0.351) else {
                    continue;
                };
                if n.dot(air) < 0.039 || n.y > 0.693 || p.y < bed(p.x, p.z) + 1.2 {
                    continue;
                }
                if sites
                    .iter()
                    .any(|a| (*a - p).length_squared() < 0.944 * 0.944)
                {
                    continue;
                }
                let lift = smooth(-0.49, 0.518, noise(p * 1.234) + 0.531 * noise(p * 2.83));
                if scatter.unit() > 0.27 + 0.524 * lift {
                    continue;
                }
                sites.push(p);
                self.rng = Rng(scatter.0 ^ 0x5281);
                let face = (n * 0.71 + air).normalize_or(air);
                let scale = if z > -7. { 0.77 } else { 1. };
                self.holdfast(p, face, lift, scale);
            }
        }
    }

    // The hanging portion carries tensile load into several attachment
    // points. Use a short fan of partially buried roots to keep the
    // attachment continuous over the edges of small ridges.
    fn gripping_roots(&mut self, p: V, n: V, crown: V, phase: f32, dry: bool) {
        let keep = self.rng.0;
        let y = V::Y;
        let u = n.cross(y).normalize_or(n.any_orthonormal_vector());
        let w = u.cross(n);
        for i in 0..8 {
            let angle = phase + 2.399 * i as f32;
            let travel = u * angle.cos() + w * (angle.sin() + 0.331);
            let d = self.rng.range(0.063, 0.257);
            let point = p + travel * d;
            if let Some((q, axis)) = self.support.surface(self.wood, point, n, 0.149) {
                let t = self.rng.range(-0.02, 0.02);
                let mut path = vec![crown];
                for j in 1..=7 {
                    let s = j as f32 / 7.;
                    let knot = V::Y * (0.041 * s * (1. - s)) + u * t * (s * TAU).sin();
                    path.push(crown.lerp(q - axis * 0.012, s) + knot + n * 0.073 * s * (1. - s));
                }
                let radius = self.rng.range(0.0071, 0.0197);
                self.cane(&path, radius, radius * 0.34, BARK * 0.696, 5);
                self.support.shelter(self.wood, p, q, 0.074, 0.386);
            }
        }
        let dye = self.green(if dry { 0.212 } else { 0.638 });
        self.tuft(crown, n, 0.154, dye, 13);
        self.rng.0 = keep;
    }

    fn holdfast(&mut self, p: V, n: V, richness: f32, scale: f32) {
        let out = v(n.x, 0., n.z).normalize_or(n);
        let across = out.cross(V::Y);
        let phase = self.rng.angle();
        let size = self.rng.range(0.37, 0.81) * scale;
        let reach = (self.rng.range(1.19, 3.37) * scale).min(p.y - 0.09);
        let dark = self.rng.unit() < 0.224;
        self.support
            .shelter(self.wood, p, p + out * 0.118, 0.246, 0.736);
        let crown = p + n * 0.076;
        self.cane(&[p - n * 0.04, crown], 0.023, 0.01, BARK, 7);
        self.gripping_roots(p, n, crown, phase, dark);
        // Keep more open space below a dry, senescent basket.
        if !dark {
            let age = self.rng.range(0.214, 0.718);
            let shade = self.green(age);
            self.tuft(crown, n, size * 0.616, shade, 14);
        }
        let count = self.rng.range(5., 11.) as usize;
        let lean = across * self.rng.range(-0.321, 0.321);
        for j in 0..count {
            let leafy = !dark && j <= 1 + (richness * 2.89) as usize;
            let turn = phase + j as f32 * 2.399;
            let lateral = turn.cos() * self.rng.range(0.124, 0.589);
            let heading = n * self.rng.range(0.117, 0.517) + across * lateral;
            let start = p + n * 0.076;
            let span = (reach * self.rng.range(0.315, 1.063)).min(p.y - 0.177);
            let stem = self.rng.range(0.257, 1.);
            let radius = if leafy {
                0.0031 + 0.0044 * stem
            } else {
                0.0011 + 0.0093 * stem * stem
            };
            let tangle = turn.sin();
            let nodes = (span * 19.6).ceil() as usize + 3;
            let mut path = Vec::with_capacity(nodes + 1);
            for k in 0..=nodes {
                let s = k as f32 / nodes as f32;
                let t = s * span;
                let slide = 1. - (-t * 4.186).exp();
                let twist = 0.081 * (turn + 2.013 * t).cos() + 0.031 * (phase + t * 5.623).sin();
                let knot =
                    0.022 * (turn + 6.01 * t).sin() + 0.008 * (turn * 6.817 + t * 18.349).cos();
                let coil =
                    dir(turn + 5.73 * t) * (0.024 + 0.04 * stem) + dir(phase + 12.61 * t) * 0.014;
                let curl = across * twist + out * (knot + 0.056 * tangle) + coil;
                let bow = (heading + curl) * slide + lean * s;
                let descent = V::Y * (0.133 * slide + t * 0.916);
                path.push(start + bow - descent);
            }
            self.drape(&mut path, radius, out);
            self.root_bundle(&path, radius, turn, leafy);
            if leafy {
                let length = self.rng.range(0.123, 0.253) * scale;
                self.hanging_leaves(&path, n, length, turn);
            }
        }
    }

    // Subdivide a draped stem without moving its leaf nodes. Short
    // side roots wind around the parent before detaching under gravity.
    fn root_bundle(&mut self, path: &[V], radius: f32, phase: f32, leafy: bool) {
        let mut stem = Vec::with_capacity(path.len() * 3);
        stem.push(path[0]);
        for (i, pair) in path.windows(2).enumerate() {
            let [a, b] = [pair[0], pair[1]];
            let prev = path[i.saturating_sub(1)];
            let next = path[(i + 2).min(path.len() - 1)];
            let length = a.distance(b);
            let d0 = ((b - prev) * 0.5).clamp_length_max(length * 1.21);
            let d1 = ((next - a) * 0.5).clamp_length_max(length * 1.21);
            for t in [1. / 3., 2. / 3.] {
                let p = a.lerp(b, t * t * (3. - 2. * t)) + t * (1. - t) * (d0 * (1. - t) - d1 * t);
                stem.push(p);
            }
            stem.push(b);
        }
        let base = self.wood.base() as usize;
        self.adventitious(&stem, radius, phase, leafy);
        let wet = 0.36 + 0.27 * phase.sin();
        for (i, vtx) in self.wood.verts[base..base + 6 * stem.len()]
            .iter_mut()
            .enumerate()
        {
            let t = (i / 6) as f32 / (stem.len() - 1) as f32;
            let young = smooth(0.82, 1., t);
            let skin =
                (0.44 + 0.43 * noise(stem[i / 6] * 4.73) + 0.29 * young + 0.137 * phase.cos())
                    .clamp(0.183, 0.96);
            let color =
                V::from_array([vtx.tint[0], vtx.tint[1], vtx.tint[2]].map(|x| x as f32 / 255.));
            let dry = color * skin;
            let fresh = v(0.051, 0.092, 0.016) * (0.41 + 0.59 * skin);
            let tint = dry.lerp(fresh, wet * smooth(0.41, 0.81, noise(stem[i / 6] * 8.73)));
            let taper = 1. - 0.393 * smooth(0.19, 1., t);
            let p = stem[i / 6].lerp(vtx.pos(), taper);
            *vtx = Vertex::plain(p, vtx.norm(), tint, AERIAL);
        }
        if radius < 0.0044 {
            return;
        }
        let mut rng = Rng(phase.to_bits() ^ 0x2148766);
        for j in 0..rng.range(1.0, 4.7) as usize {
            let base = rng.range(0.025, 0.743);
            let length = rng.range(0.17, 0.94);
            let sense = if j % 2 == 0 { 1. } else { -1. };
            let turn = rng.range(2.61, 8.48);
            let drift = rng.dir() * rng.range(0.07, 0.31);
            let start = (base * (stem.len() - 1) as f32) as usize;
            if self.stone.dist(stem[start]) < 0.051 {
                continue;
            }
            let mut pieces = vec![stem[start]];
            let letgo = rng.range(0.132, 0.427);
            let hand = radius * rng.range(0.076, 0.294);
            for k in 1..=31 {
                let t = k as f32 / 31.;
                let index = (start as f32 + 58. * t * length).min(stem.len() as f32 - 1.001);
                let m = index as usize;
                let axis = stem[m].lerp(stem[m + 1], index - m as f32);
                let free = smooth(0., letgo, t);
                let angle = phase + sense * t * turn;
                let curve =
                    dir(angle) * (radius * (0.714 + 0.58 * t) + 0.013 * free) * smooth(0., 0.07, t);
                let fall = stem[start] + (drift * (1. - 0.69 * t) - V::Y) * (length * t);
                let p = axis.lerp(fall, free) + curve;
                if p.y < 0.021 || self.stone.dist(p) < 0.019 {
                    break;
                }
                pieces.push(p);
            }
            if pieces.len() < 3 {
                continue;
            }
            let b = self.wood.base() as usize;
            self.cane(
                &pieces,
                hand,
                hand * 0.047,
                BARK * rng.range(0.386, 1.66),
                4,
            );
            for v in &mut self.wood.verts[b..] {
                v.tint[3] = AERIAL;
            }
        }
    }

    fn hanging_leaves(&mut self, path: &[V], n: V, length: f32, phase: f32) {
        let mut gap = 0.;
        let mut sign = 1.;
        let side = n.cross(V::Y).normalize_or(V::Z);
        let color = v(0.018, 0.097, 0.031).lerp(v(0.081, 0.186, 0.051), self.rng.unit());
        for (i, pair) in path.windows(2).enumerate() {
            let p = pair[1];
            let t = (i + 1) as f32 / (path.len() - 1) as f32;
            gap += p.distance(pair[0]);
            if gap < length * 0.393 || p.y < 0.177 {
                continue;
            }
            gap = -length * self.rng.range(-0.26, 0.392);
            sign = -sign;
            let theta = phase + t * 10.438;
            let reach = length * self.rng.range(0.651, 1.13) * (1. - 0.51 * t * t);
            let d = (n * (0.713 + 0.281 * theta.sin()) + side * (sign + 0.479 * theta.cos()))
                .normalize_or(n);
            let mut stalk = p + (d * 0.248 + n * 0.119 + V::Y * 0.073) * reach;
            let span =
                (d * self.rng.range(0.473, 0.769) - V::Y * self.rng.range(0.62, 0.973)) * reach;
            let age = (t - 0.59).max(0.);
            let c = color.lerp(v(0.193, 0.267, 0.043), age) * self.rng.range(0.781, 1.231);
            let width = reach * self.rng.range(0.284, 0.476);
            let first = self.leaves.verts.len();
            self.leaf(
                stalk,
                span,
                width,
                reach * 0.196,
                theta.sin() * 0.49,
                c,
                LEAF,
                9,
            );
            if self.stone.dist(stalk) < reach {
                stalk += self.clear_blade(first, reach);
            }
            self.cane(
                &[p, p.lerp(stalk, 0.5) + V::Y * 0.052 * reach, stalk],
                reach * 0.013,
                reach * 0.009,
                STEM,
                4,
            );
        }
    }
}
