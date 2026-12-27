// Younger trees in the gaps below the crown and small shoots on the
// bamboo. Leaves grow in pairs along the last two branch orders.
use super::*;

impl Grove<'_> {
    // Transport the leaf's folded cross section along the rachis. The
    // weight of a mature leaflet bends its tip towards gravity, while the
    // hinge at the base follows the neighbouring pairs.
    #[allow(clippy::too_many_arguments)]
    pub(super) fn pinna(
        &mut self,
        p: V,
        d: V,
        tangent: V,
        width: f32,
        curl: f32,
        lift: V,
        pigment: V,
        seed: f32,
    ) {
        let length = d.length();
        let m = &mut self.leaves;
        let start = m.idx.len();
        let b = m.base();
        let code = PALM | (((2. + seed * 29.99) as u8) << 3);
        let q = d + lift * length;
        let sag = V::Y * curl;
        // The midrib stiffens the basal part. Once a leaflet dries out,
        // individual weak sections fold under its own weight.
        let dry = pigment.x > pigment.y * 1.1;
        let joint = 0.417 + 0.344 * (seed * 17.73).sin().abs();
        let kink = if dry {
            0.413 * smooth(0.684, 0.943, seed)
        } else {
            0.
        };
        let load = sag * (1. + kink * 0.74);
        let mature = (p.z.abs() < 7.01 && p.x > 2.45 && p.y < 4.8)
            || (p.z < -6.13 && p.z > -10.16 && p.x < 3.84 && p.x > 0.42 && p.y < 6.823);
        let sections = if mature {
            17
        } else if p.y < 7. && length > 0.17 {
            9
        } else {
            5
        };
        let stride = if mature { 5 } else { 3 };
        for i in 0..=sections {
            let t = i as f32 / sections as f32;
            let past = (t - joint).max(0.);
            let hinge = V::Y * length * (0.667 * kink);
            let axis =
                (q - load * (2. * t) - hinge * smooth(-0.09, 0.09, t - joint)).normalize_or(V::Y);
            let normal = tangent.cross(axis).normalize_or(V::Y);
            let side = axis.cross(normal);
            let warp = (t * 3.71 + seed * 3.1).sin();
            let wave = (t * 9.79 + seed * 13.41).sin();
            let turn = (seed - 0.48) * 0.91 * t
                + 0.114 * warp
                + 0.143 * wave * t
                + if dry {
                    0.281 * wave + past * kink * 2.1
                } else {
                    0.
                };
            let up = normal * turn.cos() + side * turn.sin();
            let across = side * turn.cos() - normal * turn.sin();
            let shade = pigment * (0.62 + 0.49 * smooth(0., 0.36, t) - 0.07 * t);
            let taper = if mature {
                // Younger leaflets narrow at their growing tips. Mature
                // blades keep their width until the last centimetre.
                (1.002 - t.powi(6)).powf(if dry { 0.293 } else { 0.421 })
            } else {
                (1.004 - t.powi(4)).powf(0.64)
            };
            let w = width * (0.41 + 0.74 * smooth(0., 0.182, t)) * taper;
            let center = p + q * t - load * t * t - hinge * past
                + side * width * (0.32 * warp + 0.36 * wave * t) * t;
            for j in 0..stride {
                let f = 2. * j as f32 / (stride - 1) as f32 - 1.;
                let edge = (0.61 * wave - seed * warp).abs();
                let torn = 1. - 0.61 * smooth(0.721, 1.328, edge) * smooth(0.46, 0.87, t);
                let mut slope = f * (0.51 - 0.37 * t + 0.071 * wave);
                let mut height = f.abs() * (0.33 - 0.22 * t);
                if mature {
                    // A stiff central vein holds a V section. The soft
                    // margins twist down independently as the load grows.
                    let hinge = 0.357 + 0.118 * warp - 0.189 * t;
                    let turn = (t * 12.23 + 4.5 * seed + 1.6 * f).cos();
                    let edge = 0.101 + 0.086 * turn + 0.112 * wave * t;
                    height = f.abs() * hinge - f.abs().powi(3) * edge;
                    slope =
                        hinge * smooth(-0.2, 0.2, f).mul_add(2., -1.) - 2.64 * edge * f * f.abs();
                }
                let n = (up - across * slope).normalize_or(up);
                let pos = center + (f * across + up * height) * w * torn;
                m.push(Vertex::new(
                    pos,
                    n,
                    shade,
                    code,
                    f * 0.5 + 0.5,
                    t,
                    t * length * 0.61,
                ));
            }
            if i < sections {
                for k in 0..stride - 1 {
                    m.strip(b + stride * i + k, stride);
                }
            }
        }
        let i = b + stride * (sections / 3);
        let j = b + stride * (sections * 2 / 3);
        let tip = b + stride * sections + stride / 2;
        let edge = stride - 1;
        m.reduce(
            start,
            &[
                b + stride / 2,
                i,
                i + edge,
                i,
                i + edge,
                j,
                j,
                i + edge,
                j + edge,
                j,
                j + edge,
                tip,
            ],
        );
    }
}

impl Grove<'_> {
    /// Nodal rings and the alternating fans of fine shoots. A node in a
    /// rock crevice remains dormant. Exposed ones send branches towards
    /// the sky gap above the water.
    pub(super) fn culm(&mut self, p: V, height: f32, lean: V, radius: f32, foot: f32) {
        let keep = self.rng.0;
        let spacing = self.rng.range(0.28, 0.47);
        let phase = self.rng.angle();
        let sections = (height / spacing) as usize;
        let axis = (V::Y * height + lean).normalize();
        for i in 0..sections {
            let f = i as f32 / sections as f32;
            let drift = if f < 0.56 {
                0.38 * f / 0.56
            } else {
                0.38 + 0.62 * (f - 0.56) / 0.44
            };
            let at = p + height * f * V::Y + lean * drift;
            if f < foot || self.stone.dist(at) < -radius {
                continue;
            }
            let r = radius * (1. - 0.48 * f);
            let shade = STEM * (0.39 + 0.46 * self.rng.unit());
            self.cane(
                &[at - axis * r * 0.17, at, at + axis * r * 0.26],
                r * 1.16,
                r * 1.05,
                shade,
                7,
            );
            if at.y > 5.2 || self.rng.unit() < 0.25 {
                continue;
            }
            let d = dir(phase + 3.07 * i as f32);
            let outward = (d - V::X * (0.53 + 0.42 * f)).normalize_or(-V::X);
            let length = self.rng.range(0.31, 1.14);
            let tip = at + length * (outward + V::Y * self.rng.range(-0.2, 0.57));
            let bow = V::Y * length * 0.17;
            let path =
                [0., 0.26, 0.49, 0.78, 1.].map(|t| at.lerp(tip, t) + bow * 4. * t * (1. - t));
            self.cane(&path, r * 0.18, 0.002, shade, 4);
            let c = self.green(0.44) * v(0.66, 0.51, 0.79);
            for (j, &node) in path[1..].iter().enumerate() {
                let side = if j % 2 == 0 { 1. } else { -1. };
                let spread = outward.cross(V::Y) * (side * self.rng.range(0.19, 0.41));
                let lift = V::Y * self.rng.range(-0.21, 0.08);
                let shoot = (outward * 0.21 + spread + lift) * length;
                let leaf = self.rng.range(0.117, 0.231);
                self.spray(node, shoot, leaf, true, c);
            }
        }
        self.rng.0 = keep;
    }

    fn spray(&mut self, p: V, direction: V, length: f32, bamboo: bool, pigment: V) -> V {
        let span = direction.length();
        let tangent = direction.normalize_or(V::Y);
        let side = tangent.cross(V::Y).normalize_or(V::Z);
        let lift = self.rng.range(0.06, 0.24);
        let curve = self.rng.range(-0.15, 0.15);
        let spine =
            |u: f32| p + direction * u + (side * curve + V::Y * lift) * (4. * u * (1. - u) * span);
        let path = [0., 0.24, 0.55, 0.8, 1.].map(spine);
        self.cane(&path, span * 0.012, span * 0.002, STEM, 3);
        let count = if bamboo { 9 } else { 11 };
        let age = self.rng.range(0.75, 1.23);
        let roll = self.rng.range(-0.62, 0.62);
        for j in 0..count {
            let f = (j as f32 + self.rng.range(0.16, 0.89)) / count as f32;
            let k = (f * 4.) as usize;
            let root = path[k].lerp(path[k + 1], (f * 4.).fract());
            let d = (spine(f + 0.01) - spine(f)).normalize_or(tangent);
            let sign = if j % 2 == 0 { 1. } else { -1. };
            let len = length * self.rng.range(0.68, 1.19) * (1. - f * 0.29);
            // Thin, wind-exposed laterals leave a small sunfleck at the
            // lower edge of the gravel terrace.
            let gap = ((root.x + 0.234 * root.y - 3.176) / 0.958).powi(2)
                + ((root.z + 0.384 * root.y + 6.75) / 1.072).powi(2);
            let len = len * (1. - 0.893 * smooth(1.43, 0.126, gap) * smooth(4.213, 7.25, root.y));
            let w = len * if bamboo { 0.074 } else { 0.211 };
            let sag = if bamboo { -0.77 } else { -0.21 };
            let tilt = self.rng.range(-0.27, 0.31) + roll * sign;
            let axis =
                (side * sign * (1.1 - f * 0.78) + d * (f * 0.83 + 0.37) + V::Y * (sag + tilt))
                    .normalize_or(d);
            let across = axis.cross(V::Y + side * tilt).normalize_or(side);
            let c = pigment * age * self.rng.range(0.59, 1.18) * (0.71 + 0.52 * f);
            let bend = V::Y * len * self.rng.range(0.061, 0.24);
            self.blade(
                root,
                axis * len,
                across * w,
                bend,
                c,
                if bamboo { BAMBOO } else { LEAF },
                len * 0.96,
            );
        }
        path[2]
    }

    fn tracery(&mut self, p: V, direction: V, size: f32, radius: f32, bamboo: bool) -> V {
        // The small trees below the stand put their energy into the
        // leaders in the gap. Side shoots under the bamboo stay short,
        // with smaller, darker leaves on the lower branches.
        let overlap = if bamboo {
            0.
        } else {
            smooth(1.967, 3.54, p.x)
                * smooth(9.54, 7.029, p.z.abs())
                * smooth(2.612, 4.32, p.y)
                * smooth(7.13, 5.854, p.y)
        };
        let direction = direction
            * v(
                1. - 0.442 * overlap,
                1. - 0.301 * overlap,
                1. - 0.34 * overlap,
            );
        let size = size * (1. - 0.406 * overlap);
        let aim = direction.normalize_or(V::X);
        let across = aim.cross(V::Y).normalize_or(V::Z);
        let lift = self.rng.range(-0.11, 0.23);
        let span = direction.length();
        let c = if bamboo {
            v(0.146, 0.202, 0.016)
        } else {
            self.green(0.74 - 0.362 * overlap)
                * v(1.13, 1., 0.77).lerp(v(0.48, 0.574, 0.879), overlap)
        };
        let mut path = vec![p];
        for i in 1..=8 {
            let t = i as f32 / 8.;
            let growth = V::Y * lift * 4. * t * (1. - t) + self.rng.ball() * 0.044;
            path.push(p + direction * t + growth * span);
        }
        self.cane(
            &path,
            radius,
            radius * 0.16,
            BARK * 0.74,
            if bamboo { 4 } else { 6 },
        );
        let phase = self.rng.angle();
        for j in 0..19 {
            let f = (j as f32 + 0.41) / 19.;
            let k = (1. + 6.75 * f) as usize;
            let start = path[k].lerp(path[k + 1], self.rng.unit());
            let angle = phase + 2.39 * j as f32;
            let axis = across * angle.sin()
                + V::Y * (angle.cos() * 0.46 + self.rng.range(-0.23, 0.3))
                + aim * (f * 0.8 + 0.32);
            let len = span * self.rng.range(0.16, 0.43) * (1. - 0.41 * f);
            let branch = axis.normalize_or(aim) * len;
            let joint = self.spray(start, branch, size, bamboo, c);
            if j % 3 != 0 {
                let lateral =
                    (axis + across * self.rng.range(-1., 1.) + V::Y * self.rng.range(-0.52, 0.52))
                        .normalize_or(aim);
                self.spray(joint, lateral * len * 0.67, size * 0.79, bamboo, c);
            }
        }
        if !bamboo && span > 1.17 {
            let j = self.rng.range(2., 6.9) as usize;
            let l = self.rng.range(0.33, 1.109);
            self.strand(path[j], l, 0.006, j.is_multiple_of(3));
        }
        path[5]
    }

    pub(super) fn climbers(&mut self, trunk: &[V], r: f32) {
        for j in 0..9 {
            let mut path = vec![];
            let angle = self.rng.angle();
            let speed = self.rng.range(-0.24, 0.27);
            let stop = self.rng.range(21., 43.) as usize;
            for k in 0..=stop {
                let t = k as f32 / 4.;
                let i = t as usize;
                let axis = dir(angle + k as f32 * speed);
                let height = trunk[i].lerp(trunk[i + 1], t.fract());
                let p = height + axis * r * (1.07 - 0.049 * t) + self.rng.ball() * 0.026;
                path.push(p);
                if self.rng.unit() < 0.34 {
                    let len = self.rng.range(0.069, 0.211);
                    let d = axis * len + V::Y * self.rng.range(-0.11, 0.07);
                    let c = self.green(0.52);
                    self.blade(
                        p,
                        d,
                        axis.cross(V::Y) * len * 0.38,
                        V::Y * len * 0.17,
                        c,
                        LEAF,
                        0.1,
                    );
                }
            }
            self.cane(&path, 0.024, 0.002, BARK, 5);
            if j % 3 == 0 {
                let root = path[stop - 3];
                self.fronds(root, V::X, 0.62, false);
            }
        }
        for &origin in &trunk[3..=10] {
            let angle = self.rng.angle();
            let d = dir(angle) * self.rng.range(0.83, 1.87) + V::Y * self.rng.range(0.28, 1.26);
            let joint = self.tracery(origin, d, 0.222, 0.04, false);
            self.tracery(joint, d * 0.51 + V::Z * 0.86, 0.198, 0.029, false);
        }
    }

    pub(super) fn high_twigs(&mut self, fork: V, tip: V) {
        self.rng = Rng(SEED + 80129);
        let elbow = fork + v(-0.15, 0.638, 0.12);
        self.limb(
            &[fork, fork + v(0.014, 0.36, 0.042), elbow],
            0.083,
            0.054,
            BARK,
            8,
        );
        for dir in [
            v(0.521, 0.636, -0.41),
            v(-0.507, 0.116, 0.632),
            v(0.47, 0.422, 0.378),
        ] {
            self.bough(elbow, dir, 0.044, 2, 0.133);
        }
        let west = elbow + v(-0.721, 0.371, 0.317);
        self.limb(
            &[elbow, elbow + v(-0.249, 0.326, 0.099), west],
            0.042,
            0.029,
            BARK,
            5,
        );
        for d in [
            v(-0.695, 0.31, 0.53),
            v(-0.411, -0.096, 0.127),
            v(0.133, 0.591, -0.611),
        ] {
            self.tracery(west, d, 0.18, 0.031, false);
        }
        for d in [
            v(0.87, 0.272, 0.216),
            v(0.419, 0.517, 0.072),
            v(0.914, 0.218, -0.39),
        ] {
            self.tracery(tip, d, 0.146, 0.031, false);
        }
        for i in 0..15 {
            let p = fork.lerp(tip, self.rng.unit()) + self.rng.ball() * 0.055;
            let len = self.rng.range(0.16, 0.637);
            self.strand(p, len, 0.005, i % 4 == 0);
            let green = self.green(0.41);
            self.tuft(p, -V::Y, 0.16, green, 8);
        }
    }

    // Lateral growth reaches out below the upper crowns. The sprays
    // turn upward on reaching the light above the river, sheltering
    // the vertical face and leaving the outer ridge exposed.
    pub(super) fn lee_branch(&mut self, root: V, east: bool) {
        self.rng = Rng(SEED + if east { 619113 } else { 117347 });
        let elbow = if east {
            v(1.295, 4.314, 9.669)
        } else {
            v(1.154, 3.78, -11.874)
        };
        let reach = if east {
            v(0.98, 4.625, 9.226)
        } else {
            v(0.473, 4.367, -12.261)
        };
        let crotch = elbow.lerp(root, 0.38) + v(0.031, 0.104, -0.129);
        let turn = elbow.lerp(reach, 0.531) + v(-0.054, -0.062, 0.076);
        self.limb(
            &[
                root,
                crotch,
                crotch.lerp(elbow, 0.61) + v(-0.021, -0.044, 0.039),
                elbow,
                turn,
                turn.lerp(reach, 0.47) + v(0.023, 0.017, -0.042),
                reach,
            ],
            0.073,
            0.023,
            BARK * 0.68,
            8,
        );
        for (start, delta) in [
            (reach, v(-0.232, 0.301, 0.081)),
            (reach, v(0.241, 0.231, -0.331)),
            (reach, v(0.075, 0.17, 0.316)),
            (elbow, v(-0.197, 0.084, -0.224)),
        ] {
            self.bough(start, delta, 0.018, 1, if east { 0.151 } else { 0.131 });
        }
        for (start, delta) in [
            (turn, v(0.09, 0.14, 0.198)),
            (elbow, v(-0.063, 0.163, 0.118)),
        ] {
            self.bough(start, delta, 0.011, 1, 0.127);
        }
        self.strand(crotch, 0.89, 0.009, false);
    }

    // The light in the saddle draws two crowns out over the white water.
    // A sparse lower storey intercepts the reflection off the stream.
    pub(super) fn over_riffles(&mut self) {
        self.rng = Rng(SEED + 13521);
        let stems = [
            (
                v(-1.958, 4.371, 14.769),
                v(-1.421, 4.723, 14.817),
                v(-0.894, 4.881, 14.631),
                0.059,
            ),
            (
                v(-1.546, 2.612, 15.79),
                v(-1.132, 3.162, 15.741),
                v(-0.853, 3.686, 15.338),
                0.039,
            ),
            (
                v(1.464, 4.372, 16.534),
                v(1.052, 6.324, 16.901),
                v(0.388, 6.892, 16.724),
                0.072,
            ),
        ];
        for (i, (base, joint, tip, r)) in stems.into_iter().enumerate() {
            self.attach(base, r, false);
            let sway = dir(self.rng.angle());
            let elbow = base.lerp(joint, 0.426) + sway * r;
            let turn = joint.lerp(tip, 0.61) - sway * r * 1.14;
            self.limb(&[base, elbow, joint, turn, tip], r, r * 0.42, BARK, 7);
            let s = -base.x.signum();
            let spread = if i == 1 { 0.91 } else { 1. };
            self.bough(
                tip,
                v(s * 0.277, 0.399, -0.41) * spread,
                r * 0.39,
                2,
                0.114 * spread,
            );
            self.bough(
                turn,
                v(s * 0.41, 0.184, 0.29) * spread,
                r * 0.316,
                2,
                0.108 * spread,
            );
            self.bough(elbow, v(0.155 * s, -0.157, -0.264), r * 0.293, 1, 0.093);
            self.bough(
                joint,
                v(s * 0.449, 0.273, -0.514) * spread,
                r * 0.317,
                1,
                0.101,
            );
            self.strand(turn, 0.79 * spread, 0.006, i == 0);
            if i == 2 {
                self.bough(elbow, v(-0.491, 0.314, 0.457), 0.019, 1, 0.118);
                self.bough(base, v(-0.372, 0.486, -0.419), 0.024, 2, 0.106);
            }
        }
    }

    // A mature tree at the foot of the upper channel. Its inner fork
    // follows the opening over the river. The shorter outer fork spreads
    // across the rock roof, sheltering the palms at the edge.
    pub(super) fn rim_fork(&mut self) {
        self.rng = Rng(SEED + 677511);
        let trunk = [
            v(2.84, 4.35, -12.49),
            v(2.947, 5.197, -12.47),
            v(2.851, 5.675, -12.32),
            v(2.745, 6.14, -12.43),
            v(2.246, 6.61, -12.32),
            v(1.914, 7.17, -12.25),
            v(1.45, 7.687, -12.47),
            v(1.33, 8.243, -12.36),
        ];
        let fork = [
            trunk[3],
            v(2.763, 6.821, -12.27),
            v(2.427, 7.48, -12.07),
            v(2.414, 8.02, -11.621),
            v(2.072, 8.604, -11.236),
        ];
        self.attach(trunk[0], 0.2, false);
        self.limb(&trunk, 0.189, 0.061, BARK * 0.68, 13);
        self.limb(&fork, 0.115, 0.064, BARK * 0.71, 11);
        let save = self.rng.0;
        self.lee_branch(trunk[0], false);
        self.rng.0 = save;
        for (root, d, r, len) in [
            (trunk[4], v(-0.831, 0.381, -0.23), 0.047, 0.172),
            (trunk[5], v(-0.93, 0.84, -0.814), 0.064, 0.204),
            (trunk[6], v(-0.716, 0.253, 0.13), 0.046, 0.193),
            (trunk[7], v(-0.814, 0.934, 0.481), 0.065, 0.189),
            (fork[2], v(0.671, 1.31, 0.19), 0.063, 0.225),
            (fork[3], v(-0.94, 0.73, 0.43), 0.051, 0.27),
            (fork[4], v(-0.351, 0.517, 0.481), 0.064, 0.31),
            (fork[4], v(0.481, 0.43, 0.716), 0.053, 0.263),
        ] {
            self.bough(root, d, r, 2, len);
        }
        for &root in &trunk[2..6] {
            for i in 0..5 {
                let p = root + self.rng.ball() * 0.122;
                let len = self.rng.range(0.517, 1.98);
                self.strand(p, len, 0.011, i == 1);
            }
        }
        let elbow = v(1.461, 8.263, -10.54);
        self.limb(
            &[fork[3], v(1.89, 8.314, -11.259), elbow],
            0.07,
            0.032,
            BARK,
            7,
        );
        for d in [
            v(-0.49, 0.3, -0.41),
            v(-0.1, 0.72, 0.513),
            v(0.311, 0.583, 0.36),
            v(-0.711, 0.13, 0.36),
            v(-0.18, -0.11, 0.62),
        ] {
            self.tracery(elbow, d, 0.239, 0.036, false);
        }
        let twig = v(1.09, 8.43, -9.41);
        self.limb(
            &[elbow, v(1.217, 8.345, -10.07), twig],
            0.033,
            0.025,
            BARK,
            5,
        );
        for d in [
            v(0.46, 0.61, 0.272),
            v(-0.77, 0.13, -0.41),
            v(-0.41, -0.231, 0.31),
        ] {
            self.tracery(twig, d, 0.224, 0.024, false);
        }
    }

    // Trace backwards from the last fork to a root on the canyon rim.
    fn attach(&mut self, p: V, radius: f32, bamboo: bool) {
        if self.stone.dist(p) < -radius {
            return;
        }
        let shoot = !bamboo && p.x >= 3.64 && p.y < 5.19 && p.z.abs() < 8.29;
        let radius = if shoot { radius * 0.656 } else { radius };
        let d = if bamboo {
            v(0.17, -1., 0.06)
        } else if shoot {
            v(0.277, -1., -0.11 * p.z.signum())
        } else {
            v(p.x.signum(), -0.64, 0.12)
        };
        let mut path = vec![p];
        let phase = p.z * 12.39 + p.x * 0.43;
        for i in 1..=48 {
            let t = i as f32 * 0.146;
            let root = p
                + d * t
                + dir(phase) * t.sin() * if shoot { 0.243 } else { 0.13 }
                + V::Z * (t * 3. + phase).sin() * if bamboo { 0.01 } else { 0.046 };
            path.push(root);
            if self.stone.dist(root) < -radius || root.y < bed(root.x, root.z) - 0.07 {
                break;
            }
        }
        let color = if bamboo { STEM } else { BARK };
        path.reverse();
        self.cane(&path, radius * 1.53, radius, color, 6);
        if bamboo {
            for i in (0..path.len() - 1).step_by(2) {
                let r = radius * (1.71 - i as f32 / path.len() as f32 * 0.53);
                let top = path[i].lerp(path[i + 1], 0.112);
                self.cane(&[path[i], top], r, r * 0.94, color * 0.63, 6);
            }
        }
    }

    /// Shade-tolerant shrubs take root in cracks between the canes.
    /// Branches lean away from the cliff before dividing towards light.
    pub(super) fn thicket(&mut self, sign: f32) {
        let keep = self.rng.0;
        self.rng = Rng(SEED + 52145 + (sign < 0.) as u32 * 631);
        for i in 0..79 {
            let z = self.rng.range(4.29, 7.77) * sign;
            let y = self.rng.range(0.6, 4.46);
            let pos = v(4.46, y, z);
            let root = self.anchor(pos);
            if self.stone.dist(root).abs() > 0.158 || root.x < 3.19 || root.x > 5.34 {
                continue;
            }
            let n = self.stone.normal(root);
            if n.x > 0.17 || n.y < -0.74 {
                continue;
            }
            let reach = self.rng.range(0.37, 0.87);
            if i % 7 == 0 {
                self.birdsnest(root, n, reach * 0.77, i % 3 == 0);
                continue;
            }
            if i % 5 == 0 {
                self.spleenwort(root, n, reach * 0.86, 5);
                continue;
            }
            // The dense palm canopy starves shoots growing into the
            // lowest ring of leaflets. Estimate exposure at the tip of
            // the new shoot before growing either order of side branch.
            let palm = BANK_PALM * v(1., 1., sign) + v(-0.331, 2.463, -0.365 * sign);
            let branch = self.rng.ball() * 0.43 + n * 0.29 + v(-0.49, 0.71, 0.);
            let tip = root + (branch + 0.152 * V::Y + n * 0.31) * reach;
            let crown = (tip - palm + V::Y * 0.281) * v(1., 1.61, 1.);
            let shade = smooth(1.672, 0.784, crown.length());
            let reach = reach * (1. - 0.633 * shade);
            let emergence = root + n * reach * 0.31;
            let direction = branch.normalize_or(V::Y);
            let width = reach * 0.021;
            let shoulder = emergence + branch * reach * 0.54;
            let tip = emergence + (branch + 0.152 * V::Y) * reach;
            self.cane(
                &[root - n * 0.028, emergence, shoulder, tip],
                width,
                width * 0.24,
                BARK,
                5,
            );
            let age = self.rng.range(0.23, 0.56);
            let color = self.green(age) * v(0.46, 0.43, 0.66);
            let phase = self.rng.angle();
            for j in 0..6 {
                let f = j as f32 / 5.;
                let joint = if f < 0.5 {
                    emergence.lerp(shoulder, 2. * f)
                } else {
                    shoulder.lerp(tip, 2. * f - 1.)
                };
                let aim = dir(phase + j as f32 * 2.39);
                let axial = aim * (0.74 - 0.31 * f) + direction * (0.158 + 0.38 * f);
                let size = reach * self.rng.range(0.19, 0.31);
                let twig = self.spray(joint, axial * reach * 0.73, size, false, color);
                self.spray(
                    twig,
                    (aim + V::Y * 0.19) * reach * 0.46,
                    size * 1.14,
                    false,
                    color,
                );
            }
        }
        // The narrow bench at the base of the fissure supports woody
        // saplings. Smaller ferns occupy the damp root pockets below.
        for i in 0..28 {
            let z = sign * self.rng.range(6.23, 7.88);
            let y = self.rng.range(1.02, 3.54);
            // The softer, scoured bed won't support a sapling.
            if sign < 0. && y < 1.94 {
                continue;
            }
            let mut p = v(2.46, y, z);
            for _ in 0..28 {
                let gap = self.stone.dist(p);
                if gap < 0.009 {
                    break;
                }
                p.x += (gap * 0.68).min(0.19);
            }
            if self.stone.dist(p).abs() > 0.032 || p.x > 4.8 {
                continue;
            }
            let origin = self.anchor(p);
            let n = self.stone.normal(p);
            if n.y < -0.78 {
                continue;
            }
            if i % 7 == 0 {
                let lift = origin + v(-0.37, 0.68, 0.14 * sign);
                let fork = lift + v(-0.092, 0.73, -0.076 * sign);
                self.cane(
                    &[origin - n * 0.057, origin + n * 0.128, lift, fork],
                    0.032,
                    0.012,
                    BARK,
                    5,
                );
                self.tracery(fork, v(-0.68, 0.34, 0.23 * sign), 0.17, 0.014, false);
                self.tracery(fork, v(0.21, 0.46, -0.41 * sign), 0.185, 0.011, false);
            } else {
                let scale = self.rng.range(0.31, 0.68);
                if i % 3 == 0 {
                    self.birdsnest(origin, n, scale, false);
                } else {
                    self.spleenwort(origin, n, scale, 6);
                }
            }
        }
        self.basket(
            self.anchor(v(3.43, 2.95, 7.42 * sign)),
            v(-0.82, 0.39, -0.46 * sign),
            0.553,
        );
        self.rng.0 = keep;
    }

    pub fn understory(&mut self) {
        for sign in [1., -1.] {
            self.rng = Rng(SEED + 521 + (sign < 0.) as u32 * 1211);
            // Small, bright crowns on the eastern lip. Leave an opening
            // over the water between the last fingers of opposite trees.
            let fork = if sign > 0. {
                v(2.65, 5.63, -12.3)
            } else {
                v(1.67, 5.55, 11.38)
            };
            self.attach(fork, 0.117, false);
            for j in 0..23 {
                let p = v(
                    self.rng.range(2.17, 4.52),
                    self.rng.range(4.26, 7.23),
                    -self.rng.range(if sign > 0. { 11.72 } else { 10.27 }, 14.4) * sign,
                );
                let d = v(
                    -self.rng.range(0.72, 2.1),
                    self.rng.range(-0.44, 1.26),
                    self.rng.range(-1., 1.16),
                );
                let root = fork;
                self.cane(
                    &[root, root.lerp(p, 0.4) + V::Y * 0.24, p],
                    0.045,
                    0.018,
                    BARK,
                    5,
                );
                self.tracery(p, d, if j % 3 == 0 { 0.237 } else { 0.166 }, 0.021, false);
            }
            // Fine, drooping sprays extend outside the bamboo stand.
            for _ in 0..41 {
                let z = -self.rng.range(4.8, 9.4) * sign;
                let p = v(self.rng.range(4.05, 5.81), self.rng.range(4.93, 7.01), z);
                let d = v(
                    -self.rng.range(0.51, 1.87),
                    self.rng.range(-0.76, 0.72),
                    self.rng.range(-1.07, 0.93),
                );
                let len = self.rng.range(0.138, 0.37);
                self.attach(p, 0.027, true);
                self.tracery(p, d, len, 0.018, true);
            }
            // Understory trees behind both shoulders of the channel.
            for j in 0..32 {
                let z = -self.rng.range(11.9, 22.17) * sign;
                let west = j % 2 == 0;
                let channel = channel(z);
                let x = if west {
                    channel[0] - 0.18
                } else {
                    channel[1] + 0.28
                };
                let y = self.rng.range(3.89, 8.52);
                let root = v(x, y, z);
                let d = v(
                    -x.signum() * self.rng.range(0.73, 2.02),
                    self.rng.range(-0.84, 1.09),
                    self.rng.range(-0.81, 0.83),
                );
                self.attach(root, 0.039, false);
                self.tracery(root, d, 0.181, 0.034, false);
            }
            for j in 0..25 {
                let z = -self.rng.range(3.6, 9.74) * sign;
                let left = j % 4 != 0;
                let root = if left {
                    v(-2.78, self.rng.range(3.3, 6.41), z)
                } else {
                    v(3.86, self.rng.range(3.72, 4.88), z)
                };
                let d = v(
                    if left { 1. } else { -1. } * self.rng.range(0.66, 1.62),
                    self.rng.range(-0.42, 0.68),
                    self.rng.range(-1., 1.),
                );
                self.attach(root, 0.031, false);
                self.tracery(root, d, 0.157, 0.026, false);
            }
        }
    }
}
