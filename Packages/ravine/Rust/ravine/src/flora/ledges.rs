use super::*;

impl Grove<'_> {
    // Flood debris follows the bottom of the joint. Most of the
    // leaves here are already faded and dark from immersion.
    pub(super) fn strand_line(&mut self) {
        self.rng = Rng(SEED + 713407);
        for i in 0..37 {
            let z = self.rng.range(-2.227, -1.36);
            let x = self.rng.range(-0.103, 0.103);
            let Some(p) = self.support.cleft(self.wood, z, x) else {
                continue;
            };
            let n = self.stone.normal(p).normalize_or(V::Y);
            if p.y > 1.071 || p.y < 0.735 || n.y < 0.216 {
                continue;
            }
            let d = self.rng.dir();
            if i < 13 {
                let mut path = vec![];
                let r = self.rng.range(0.002, 0.005);
                let step = 0.017 * d + v(0.008, 0., 0.021);
                for j in -2..=2 {
                    let a = p + step * j as f32;
                    if let Some(q) = self.support.probe(self.wood, a, V::Y) {
                        path.push(q + V::Y * r + self.rng.ball() * r * 0.57);
                    }
                }
                if path.len() > 1 {
                    self.cane(&path, r, r * 0.6, BARK * 1.09, 5);
                }
            } else {
                let len = self.rng.range(0.037, 0.109);
                let c = v(0.589, 0.28, 0.071).lerp(v(0.105, 0.033, 0.008), self.rng.unit().sqrt());
                self.fallen(p, n, d, len, c);
            }
        }
    }
    // Runoff collects in seams on the walls of the upper gorge. Branches
    // rooted there lean out toward the channel, then droop over the face.
    pub fn rain_fringe(&mut self) {
        self.rng = Rng(SEED + 239471);
        let mut occupied = std::collections::HashSet::new();
        for j in 0..611 {
            let west = j % 5 < 3;
            let sign = if west { -1. } else { 1. };
            let z = if west {
                self.rng.range(9.08, 18.91)
            } else {
                self.rng.range(8.7, 15.62)
            };
            let low = if west { 0.79 } else { 1.37 };
            let y = self.rng.range(low, 7.24);
            let mut a = v(0., y, z);
            for _ in 0..25 {
                let d = self.stone.dist(a);
                if d < 0.024 || a.x.abs() > 3.87 {
                    break;
                }
                a.x += sign * (d * 0.68).min(0.39);
            }
            if self.stone.dist(a) > 0.047 || a.y < bed(a.x, a.z) + 0.48 || washed(a) {
                continue;
            }
            let n = self.stone.normal(a);
            let damp = noise(a * v(0.919, 1.56, 0.791));
            if n.y < -0.37
                || damp + 0.36 * n.y < -0.137
                || !occupied.insert((a * 3.19).round().as_ivec3())
            {
                continue;
            }
            let p = self.anchor(a);
            let outward = (n + v(-sign, 0.07, -0.36) * 0.77).normalize_or(n);
            let size = self.rng.range(0.291, 0.681) * (1. + 0.26 * damp);
            self.spill(p, n, outward, size);
        }
        // Same community along the crown of the bridge, where roots
        // can hang freely but the lower, polished opening stays clear.
        self.rng = Rng(SEED + 347644);
        for i in 0..378 {
            let front = i % 5 < 3;
            let y = self.rng.range(if front { 1.81 } else { 1.09 }, 5.37);
            let (mut a, step) = if front {
                (v(self.rng.range(1.09, 3.55), y, -9.821), -V::Z)
            } else {
                (v(-0.175, y, self.rng.range(-13.49, -10.51)), V::X)
            };
            for _ in 0..24 {
                let gap = self.stone.dist(a);
                if gap < 0.022 || a.x > 3.64 || a.z < -13.6 {
                    break;
                }
                a += step * (gap * 0.68).min(0.271);
            }
            if self.stone.dist(a).abs() > 0.041 || a.x > 3.52 || a.z < -13.591 {
                continue;
            }
            let n = self.stone.normal(a);
            let drip = noise(a * v(3.84, 0.89, 3.32));
            let moist = 0.37 * n.y + drip + 0.38 * noise(a * 4.29);
            if n.y < -0.657 || moist < -0.16 || !occupied.insert((a * 3.47).round().as_ivec3()) {
                continue;
            }
            let p = self.anchor(a);
            let outward = (n + v(-0.27, 0.08, 0.24)).normalize_or(n);
            let size =
                self.rng.range(0.171, 0.436) * (0.91 + 0.24 * moist) * smooth(0.84, 1.773, p.y);
            if self.rng.unit() < 0.21 && p.y > 2.32 {
                let len = self.rng.range(0.396, 1.818).min(p.y - 1.42);
                self.strand(p, len, 0.008, i % 4 == 0);
            }
            if i % 7 == 0 {
                self.spleenwort(p, outward, size * 1.23, 7);
            } else {
                self.spill(p, n, outward, size);
            }
        }
    }

    pub(super) fn spill(&mut self, p: V, n: V, outward: V, size: f32) {
        self.support
            .shelter(self.wood, p, p + outward * 0.041, size * 0.67, 0.76);
        let age = self.rng.range(0.12, 0.68);
        let base = self.green(age) * self.rng.range(0.42, 0.99);
        let phase = self.rng.angle();
        for arm in 0..4 {
            let spin = phase + arm as f32 * 2.39;
            let axis = (outward + dir(spin) * 0.78).normalize_or(n);
            let lateral = axis.cross(V::Y).normalize_or(V::Z);
            let reach = size * self.rng.range(0.53, 1.27);
            let sag = self.rng.range(0.41, 1.84);
            let path: [V; 6] = std::array::from_fn(|k| {
                let t = k as f32 / 5.;
                p + reach
                    * t
                    * (axis * (1. - 0.38 * t)
                        + V::Y * (0.62 - sag * t)
                        + lateral * 0.08 * (spin + 4.31 * t).sin())
            });
            self.cane(&path, reach * 0.012, reach * 0.003, STEM, 3);
            for k in 0..12 {
                let t = (k as f32 + 0.79) / 12.;
                let u = t * 5.;
                let i = u as usize;
                let root = path[i].lerp(path[i + 1], u.fract());
                let s = if k % 2 == 0 { 1. } else { -1. };
                let along = (path[i + 1] - path[i]).normalize_or(axis);
                let d = (axis * 0.41
                    + along * (0.48 + t)
                    + s * lateral
                    + V::Y * self.rng.range(-0.49, 0.23))
                .normalize_or(axis);
                let len = self.rng.range(0.144, 0.33) * (0.35 + 0.85 * reach) * (1. - 0.36 * t * t);
                let span = d * len;
                let side = d.cross(V::Y).normalize_or(lateral) * len * self.rng.range(0.193, 0.344);
                let bend = V::Y * len * self.rng.range(0.126, 0.293) + side * 0.24 * s;
                let c = base * self.rng.range(0.54, 1.39) * (0.66 + t * 0.59);
                self.blade(root, span, side, bend, c, LEAF, len * 0.91);
            }
        }
    }

    // Let the midrib bridge cracks, while the thinner lamina conforms
    // to the relief. Solve just the displacement normal to the rock.
    pub(super) fn fallen(&mut self, p: V, n: V, d: V, len: f32, c: V) {
        self.settle_leaf(p, n, d, len, c, None);
    }

    pub(super) fn settle_leaf(
        &mut self,
        p: V,
        n: V,
        d: V,
        len: f32,
        c: V,
        mut river: Option<(&crate::deposits::Gravel, &mut crate::deposits::Alluvium)>,
    ) {
        const ROWS: usize = 15;
        const COLS: usize = 5;
        let axis = (d - n * n.dot(d)).normalize_or(V::X);
        let side = axis.cross(n).normalize_or(V::Z);
        let phase = self.rng.angle();
        let mat = LITTER | (((phase / TAU * 31.99) as u8) << 3);
        let twist = 0.71 * phase.cos();
        let mut points = [[V::ZERO; COLS]; ROWS];
        let mut floor = [[0.; COLS]; ROWS];
        let mut lift = floor;
        for i in 0..ROWS {
            let t = i as f32 / (ROWS - 1) as f32;
            let bend = (5.4 * t + phase).sin();
            let w =
                (t * (TAU * 0.5)).sin().max(0.005).powf(0.67) * (0.214 - t * 0.041 + 0.018 * bend);
            for j in 0..COLS {
                let u = (j as f32 - 2.) * 0.5;
                let ripple = (27. * t + 2. * u + phase).cos();
                let curl = u.abs() * (0.18 + 0.28 * u * u + 0.14 * ripple) + u * twist * bend;
                let x = w * u * (1. + 0.084 * ripple - curl * 0.26) + 0.038 * bend;
                let y = w * curl + 0.31 * (t - 0.44).powi(2) + 0.022 * bend;
                let pos = p + len * (axis * (t - 0.47) + side * x + n * y);
                points[i][j] = pos;
                let limit = if let Some((gravel, _)) = river.as_ref() {
                    let y = self.floor(pos.x, pos.z).max(gravel.ceiling(pos, 0.0026));
                    if (y - p.y).abs() > 0.39 * len || self.stone.dist(pos.with_y(y)) < -0.003 {
                        return;
                    }
                    pos.with_y(y)
                } else {
                    self.support
                        .probe(self.wood, pos, n)
                        .unwrap_or(p - n * 0.021)
                };
                let cushion = smooth(0.39, 0.78, p.y) * smooth(0., 0.189, t);
                floor[i][j] = (limit - pos).dot(n) + 0.0016 + 0.0051 * cushion;
                lift[i][j] = floor[i][j];
            }
        }
        // A thin, elastic blade under its own weight. Project each
        // relaxation step out of the triangles beneath it.
        let steps = if river.is_some() { 28 } else { 14 };
        for _ in 0..steps {
            let prev = lift;
            for i in 0..ROWS {
                for j in 0..COLS {
                    let span = prev[i][j.saturating_sub(1)] + prev[i][(j + 1).min(COLS - 1)];
                    let rib = prev[i.saturating_sub(1)][j] + prev[(i + 1).min(ROWS - 1)][j];
                    let bent =
                        0.19 * span + 0.31 * rib - if river.is_some() { 0.000069 } else { 0.00014 };
                    lift[i][j] = floor[i][j].max(bent);
                }
            }
        }
        for i in 0..ROWS {
            for j in 0..COLS {
                points[i][j] += n * lift[i][j];
                // A leaf cannot stretch across a vertical step in the gravel.
                if river.is_some()
                    && i > 0
                    && (points[i][j].y - points[i - 1][j].y).abs() > len * 0.107
                {
                    return;
                }
            }
        }
        let m = &mut self.leaves;
        let start = m.idx.len();
        for i in 0..ROWS {
            let t = i as f32 / (ROWS - 1) as f32;
            for j in 0..COLS {
                let u = j as f32 / (COLS - 1) as f32;
                let across = points[i][(j + 1).min(COLS - 1)] - points[i][j.saturating_sub(1)];
                let along = points[(i + 1).min(ROWS - 1)][j] - points[i.saturating_sub(1)][j];
                let normal = across.cross(along).normalize_or(n);
                let dead = (0.19 + 0.83 * u) * (t * 7. + phase + 1.5 * u).sin();
                let mut tint = c * (0.948 + 0.36 * dead - 0.29 * t * t);
                if river.is_some() {
                    let rot = 0.46 + 0.54 * smooth(-0.49, 0.32, noise(points[i][j] * 44.));
                    tint *= rot;
                }
                let k = m.push(Vertex::new(points[i][j], normal, tint, mat, u, t, 0.));
                if i + 1 < ROWS && j + 1 < COLS {
                    m.strip(k, COLS as u32);
                }
            }
        }
        m.reduce(start, &[]);
        if let Some((_, cover)) = river.as_mut() {
            for pair in points.windows(2) {
                let span = (pair[0][0] - pair[0][4]).length() * 0.32;
                cover.contact(pair[0][2], pair[1][2], span, 0.78);
            }
        } else {
            self.support.shelter(
                self.wood,
                points[3][2],
                points[11][2],
                0.039 + len * 0.183,
                0.86,
            );
        }
        let root = points[0][2];
        let stem = (root - points[2][2]).normalize_or(-axis);
        let tip = root + stem * len * 0.153;
        let tip = if let Some((gravel, _)) = river {
            tip.with_y(tip.y.max(gravel.height(tip)).max(self.floor(tip.x, tip.z)))
        } else {
            tip
        };
        self.cane(&[tip, root, points[1][2]], 0.0008, 0.00046, c * 0.48, 3);
    }

    // Undivided bird's-nest fronds grow out of a narrow basal cup. The
    // margins grow faster than the midrib, buckling on alternate sides
    // of the blade. Once dry, the same leaf curls and tears along veins.
    #[allow(clippy::too_many_arguments)]
    pub(super) fn nest_frond(
        &mut self,
        p: V,
        direction: V,
        length: f32,
        width: f32,
        twist: f32,
        pigment: V,
        dry: bool,
    ) {
        let phase = self.rng.angle();
        let seed = phase / TAU;
        let code = (if dry { LITTER } else { ASPLENIUM }) | ((seed * 31.99) as u8) << 3;
        let leaf = &mut self.leaves;
        let first = leaf.idx.len();
        let root = leaf.base();
        let large = length > 0.224 && p.x < -0.83 && p.y < 4.96 && p.z.abs() < 8.;
        let columns = if large { 5 } else { 3 };
        let sections = if large {
            if dry { 94 } else { 89 }
        } else if dry {
            32
        } else if length > 0.38 {
            16
        } else {
            10
        };
        let axis = direction.normalize_or(V::Y);
        let radial = v(axis.x, 0., axis.z).normalize_or(V::X);
        let side = radial.cross(V::Y);
        let angle = axis.y.clamp(-1., 1.).asin();
        let arch = (1. - angle.sin().max(0.)) * 0.88 + 0.12;
        let reach = length * direction.length().clamp(0.64, 1.19);
        let mut mid = p;
        let mut tangent = V::Y;
        let wave =
            |x: f32| (x * (21.4 + seed * 9.) + phase).sin() + 0.62 * (x * 43.8 - phase).cos();
        let wilt = smooth(0.843, -0.36, axis.y);
        let age = (seed * 7.31).fract();
        for i in 0..=sections {
            let t = i as f32 / sections as f32;
            let u = (t - 0.5 / sections as f32).max(0.);
            let curvature = if dry {
                -1.584 - 0.043 * seed + 2.15 * (-(7.1 + 6.8 * seed) * u).exp() + 0.143 * wave(u)
            } else {
                angle + arch * (0.849 - 1.364 * u - 0.74 * u.powi(3))
                    - wilt * (0.053 + age * 0.241) * u
                    + 0.059 * wave(u)
            };
            let sway = if dry { 0.24 } else { 0.132 };
            let d = radial * curvature.cos()
                + V::Y * curvature.sin()
                + side * (sway * (6.26 * u + phase).sin() - 0.094 * twist * u);
            let next = d.normalize_or(axis);
            if i > 0 {
                mid += next * (reach / sections as f32);
            }
            tangent = if i == 0 {
                next
            } else {
                tangent.lerp(next, 0.82).normalize_or(next)
            };
            let s = (side - tangent * side.dot(tangent)).normalize_or(side);
            let a = twist * (t - 0.18) + wave(t) * (if dry { 0.274 } else { 0.096 });
            let across = s * a.cos() + s.cross(tangent) * a.sin();
            let n = across.cross(tangent);
            let shape = (0.087 + 0.89 * smooth(0., 0.33, t))
                * (1. - smooth(0.79 + 0.062 * seed, 1.012, t)).sqrt();
            let w = width * shape * (if dry { 0.921 } else { 0.813 + 0.144 * wilt });
            let shade = 0.37 + 0.69 * smooth(0., 0.39, t) - 0.073 * t;
            // Growth along the soft margins exceeds that along the stiff
            // midrib, so the two edges buckle independently. Tears run
            // inward from an edge and spare the central vascular strand.
            for j in 0..columns {
                let f = 2. * j as f32 / (columns - 1) as f32 - 1.;
                let s = f.abs();
                let corrugation =
                    (49.1 + 25.7 * age) * t + 1.33 * f + 2.69 * wave(0.38 * t) + phase;
                let ripple = wave(t + 0.043 * f) + 0.637 * corrugation.sin();
                let ragged = 0.63 * (t * (51. + 25.71 * seed) + phase * 3.48 + f * 2.02).cos()
                    + 0.48 * (t * (82.7 + 24.9 * age) + phase + f).sin()
                    + 0.23 * wave(t + f);
                let tear = if dry {
                    (0.357 + 0.312 * age)
                        * smooth(0.463 - 0.21 * t, 1.243, ragged)
                        * smooth(0.03, 0.51, t)
                } else {
                    0.185 * smooth(0.82, 1.32, ragged) * wilt
                };
                let margin = 1. - tear * s + 0.043 * ripple;
                let fold = 0.282 + 0.104 * ripple + if dry { 0.193 } else { 0. };
                let roll = (0.116 + 0.125 * wilt) * ripple - 0.241;
                let shape = s * fold + roll * s * s * s;
                let pos = mid
                    + (across * f * margin
                        + n * shape
                        + tangent * s * s * (0.047 * corrugation.cos() - 0.079 * tear))
                        * w;
                let normal = (n
                    - across * (f * (fold + 2.16 * s * roll))
                    - tangent * s * s * (0.47 * corrugation.cos() + 0.093 * wave(t)))
                .normalize_or(n);
                let tint = pigment
                    * if dry { 0.396 + 0.681 * (1. - tear) } else { 1. }
                    * shade
                    * (0.859 + 0.264 * s + 0.052 * ripple);
                leaf.push(Vertex::new(
                    pos,
                    normal,
                    tint,
                    code,
                    0.5 + 0.5 * f,
                    t,
                    t * reach * if dry { 0.31 } else { 0.62 },
                ));
            }
            if i < sections {
                for j in 0..columns - 1 {
                    leaf.strip(root + i * columns + j, columns);
                }
            }
        }
        if large {
            // Trace the actual two tangents of the buckled surface. A
            // weathered edge can double back over a neighbour, so limit
            // this correction with the midrib's transported frame.
            let rows = &mut leaf.verts[root as usize..];
            let stride = columns as usize;
            for k in 0..rows.len() {
                let j = k % stride;
                let here = rows[k].pos();
                let along = rows.get(k + stride).map_or(here, Vertex::pos)
                    - if k >= stride {
                        rows[k - stride].pos()
                    } else {
                        here
                    };
                let across = rows[(k + 1).min(k - j + stride - 1)].pos()
                    - rows[k - usize::from(j != 0)].pos();
                let axis = rows[k].norm();
                let face = across.cross(along).normalize_or(axis);
                let influence = smooth(-0.15, 0.42, face.dot(axis)) * 0.85;
                rows[k].set_normal(axis.lerp(face, influence).normalize_or(axis));
            }
        }
        let lo = root + columns * (sections / 3);
        let hi = root + columns * (2 * sections / 3);
        let tip = root + columns * sections + columns / 2;
        leaf.reduce(
            first,
            &[
                root + columns / 2,
                lo,
                lo + columns - 1,
                lo,
                lo + columns - 1,
                hi,
                hi,
                lo + columns - 1,
                hi + columns - 1,
                hi,
                hi + columns - 1,
                tip,
            ],
        );
    }

    // The stalk of a spleenwort curves towards daylight as it unfurls,
    // then sags under the load of the leaflets. The youngest pinnae are
    // folded up on either side of the tip of the frond.
    pub(super) fn spleenwort(&mut self, p: V, n: V, size: f32, count: u32) {
        self.fern_fan(p, n, size, count, 0., false);
    }

    pub(super) fn fern_fan(&mut self, p: V, n: V, size: f32, count: u32, hang: f32, spread: bool) {
        let size = size * (1. - 0.449 * crate::geology::bluff(p));
        let spur = smooth(-2.123, -1.471, p.x)
            * smooth(-0.49, -1.127, p.x)
            * smooth(-2.517, -3.043, p.z)
            * smooth(-3.954, -3.56, p.z)
            * smooth(1.71, 1.169, p.y);
        let size = size * (1. - 0.664 * spur);
        self.support
            .shelter(self.wood, p, p + n * 0.028, 0.04 + size * 0.43, 0.74);
        let phase = self.rng.angle();
        let age = self.rng.range(0.39, 0.68);
        let base = self.green(age);
        for j in 0..count {
            let age = (j as f32 + 0.12) / count as f32;
            let a = phase + j as f32 * 2.39;
            let length = size * self.rng.range(0.59, 1.18);
            let d = if spread {
                (dir(a) + n * 0.276).normalize_or(n)
            } else {
                (dir(a) + n * (0.81 + hang * 0.836)).normalize_or(n)
            };
            let side = d.cross(V::Y).normalize_or(V::X);
            // Fronds hanging over a wet ledge turn downward as the
            // leaflets unfurl, while young spears rise out of the spray.
            let droop = hang * smooth(0., 0.74, age);
            let axial =
                d * (0.39 + 0.53 * age - 0.47 * droop) + V::Y * (0.69 - age * 1.12 - 0.64 * droop);
            let bow = V::Y * (0.44 + 0.62 * age + 0.15 * droop)
                + side * self.rng.range(-0.15, 0.25)
                + d * 0.57 * droop;
            // The creeping rhizomes on the banks have room to spread.
            // Fronds leave the crown upright, curve into the light, then
            // turn down at the free end as their own weight increases.
            let shoot = |x: f32| {
                if spread {
                    let rise = 0.92 - 0.51 * age - 0.28 * hang;
                    let turn = 0.767 + 0.22 * age;
                    let bend = rise * x - (rise + 0.61 * hang - 0.184 + 0.24 * age) * x * x * x;
                    p + length * (V::Y * bend + d * x * turn + side * x * x * bow.dot(side))
                } else {
                    p + length * (axial * x + bow * x * (1. - x * x))
                }
            };
            let steps = if size > 0.32 { 13 } else { 8 };
            let mut path: Vec<_> = (0..=steps)
                .map(|i| shoot(i as f32 / steps as f32))
                .collect();
            if hang > 0. {
                self.over_lip(&mut path, n, length);
            }
            let spine = |x: f32| {
                if hang == 0. {
                    return shoot(x);
                }
                let h = x * steps as f32;
                let k = (h as usize).min(steps - 1);
                path[k].lerp(path[k + 1], h - k as f32)
            };
            let pigment =
                base * self.rng.range(0.79, 1.27) * (1.31 - 0.68 * age) * (1. - 0.23 * hang);
            let pigment = if spread {
                pigment * v(0.837, 0.843, 0.614)
            } else {
                pigment
            };
            self.cane(&path, length * 0.0076, length * 0.00134, pigment * 0.73, 3);
            let pairs = self.rng.range(13., 20.) as i32 + if spread { 5 } else { 0 };
            let bank = self.rng.range(-0.48, 0.48);
            let corrugation = self.rng.range(0.04, 0.16);
            for k in 0..(2 * pairs) {
                let t = (k as f32 + self.rng.range(0.09, 0.63)) / (pairs * 2) as f32;
                if self.rng.unit() < 0.019 + 0.078 * age * age {
                    continue;
                }
                let s = if k % 2 == 0 { 1. } else { -1. };
                let x = 0.16 + 0.833 * t;
                let origin = spine(x);
                let tangent = (spine(x + 0.002) - origin).normalize_or(d);
                let normal = side.cross(tangent).normalize_or(V::Y);
                let l =
                    length * 0.133 * (0.13 + 0.94 * (1. - t).sqrt()) * self.rng.range(0.81, 1.24);
                let direction = (side * s
                    + normal * (bank * s + 0.165 + 0.36 * t)
                    + tangent * (0.26 + 1.87 * t * t))
                    .normalize_or(side);
                let right = direction.cross(normal).normalize_or(tangent) * s;
                let half = l * self.rng.range(0.121, 0.192) * if spread { 0.816 } else { 1. };
                let color = pigment * self.rng.range(0.64, 1.17) * (0.82 + t * 0.33);
                let grain = (self.rng.unit() * 31.) as u8;
                let mat = PINNA | (grain << 3);
                let flutter = self.rng.range(0.05, 0.35);
                // On the boulder field the furthest pinnae reach down
                // past the midrib. Curl them over the raised moss too.
                let tip = origin + l * (direction - V::Y * flutter);
                let mut bend = V::ZERO;
                if spread && self.stone.dist(tip) < 0.074 {
                    let out = self.stone.normal(tip);
                    if let Some(q) = self.support.probe(self.wood, tip, out) {
                        bend = out * (0.008 - out.dot(tip - q)).max(0.);
                    }
                }
                let m = &mut self.leaves;
                let b = m.base();
                let start = m.idx.len();
                let divisions = if l < 0.043 { 3 } else { 5 };
                let wind = 0.39 * l;
                for i in 0..=divisions {
                    let u = i as f32 / divisions as f32;
                    let arc = u * (1. - u);
                    let ripple = if i % 2 == 0 { 1. } else { -1. };
                    let center = origin
                        + l * (direction * u + normal * (0.28 * arc + 0.019 * ripple * u)
                            - V::Y * flutter * u * u)
                        + bend * u * u;
                    let width = half
                        * (0.38 + 0.68 * smooth(0., 0.22, u))
                        * (1. - u.powi(3) + 0.01)
                        * (1. + corrugation * ripple);
                    let curl = 2. * u * bend.dot(normal) / l;
                    let tilt = normal + direction * (0.53 * u - 0.23 + 0.068 * ripple - curl);
                    for edge in [-1., 1.] {
                        let position = center + (right + direction * 0.42) * edge * width;
                        let n = (tilt - right * (0.29 * edge + 0.16 * ripple)).normalize_or(normal);
                        m.push(Vertex::new(
                            position,
                            n,
                            color * (0.56 + 0.46 * smooth(0., 0.37, u)),
                            mat,
                            edge * 0.5 + 0.5,
                            u,
                            wind * u,
                        ));
                    }
                    if i < divisions {
                        m.strip(b + 2 * i, 2)
                    }
                }
                if size > 0.35 {
                    let i = b + 2 * (divisions / 2);
                    let end = b + 2 * divisions;
                    m.reduce(start, &[b, i, end, end, i + 1, b]);
                } else {
                    m.reduce(start, &[]);
                }
            }
        }
    }

    // A rosette retains dead material around its rootstock. Old fronds
    // hang from their bases, trap litter and shelter the pendulous roots.
    pub(super) fn basket(&mut self, p: V, n: V, r: f32) {
        let r = Self::rosette_span(p, r);
        self.support
            .shelter(self.wood, p, p - V::Y * r * 0.35, r * 0.55, 0.86);
        let root = p + n * r * 0.196;
        self.cane(&[p - n * 0.064, root], 0.102 * r, r * 0.078, BARK, 7);
        let phase = self.rng.angle();
        for j in 0..22 {
            let age = j as f32 / 21.;
            let dry = j >= 14;
            let direction = dir(phase + j as f32 * 2.399);
            let l = self.rng.range(0.67, 1.21) * r;
            let bias = (direction + 0.56 * n).normalize_or(direction);
            let mut out = bias * (0.256 + 1.091 * age) + V::Y * (1. - age * 1.684);
            let mut c = self.green(0.94 - 0.85 * age);
            let mut twist = self.rng.range(-0.82, 0.92);
            if dry {
                out = 0.18 * direction + 0.12 * n - V::Y * self.rng.range(0.896, 1.34);
                c = v(0.042, 0.026, 0.014).lerp(v(0.173, 0.104, 0.039), self.rng.unit());
                twist *= 2.6;
            }
            let start = root + direction * r * (0.03 + 0.054 * age);
            let width = l * self.rng.range(0.047, 0.099);
            self.nest_frond(start, out, l, width, twist, c, dry);
        }
        // Old leaf bases remain attached to the creeping stem. Their
        // narrow brown strips insulate a nest of damp, decaying litter.
        if r > 0.34 && n.y < 0.66 {
            let keep = self.rng.0;
            for k in 0..11 {
                let d = dir(phase + (k + 22) as f32 * 2.399);
                let l = self.rng.range(0.73, 1.52) * r;
                let w = self.rng.range(0.021, 0.061) * r;
                let hue = self.rng.unit();
                let c = v(0.029, 0.016, 0.011).lerp(v(0.142, 0.071, 0.024), hue * hue);
                let turn = self.rng.range(-2.01, 2.38);
                let start = root + d * r * 0.055 - V::Y * r * 0.031;
                self.nest_frond(start, d * 0.38 + 0.09 * n - V::Y, l, w, turn, c, true);
            }
            self.rng.0 = keep;
        }
        for j in 0..13 {
            let d = dir(phase + 2.39 * j as f32);
            let len = r * self.rng.range(0.56, 1.51);
            let down = -V::Y * len;
            let mut path = vec![root];
            for i in 1..13 {
                let u = i as f32 / 12.;
                path.push(
                    root + down * u
                        + d * (0.14 * r * smooth(0., 0.43, u))
                        + self.rng.ball() * 0.03 * r,
                );
            }
            self.cane(&path, 0.012 * r, 0.001, BARK * 1.31, 4);
        }
    }

    // A creeping rhizome sends a succession of fronds over the rock.
    // The youngest stand upright. The older blades bear longer, heavier
    // pinnae and droop, turning their photosynthetic side toward the sky.
    fn polypody(&mut self, root: V, out: V, size: f32, count: u32) {
        let size = size * (1. - 0.351 * crate::geology::bluff(root));
        let p = self.anchor(root);
        let n = self.stone.normal(p).normalize_or(V::Y);
        let side = out.cross(V::Y).normalize_or(V::X);
        let growth = self.green(0.61).lerp(v(0.151, 0.301, 0.038), 0.68);
        self.support.shelter(
            self.wood,
            p,
            p + out * (0.39 * size),
            0.072 + size * 0.531,
            0.951,
        );
        let spin = self.rng.angle();
        for j in 0..count {
            let age = (j as f32 + 0.07) / count as f32;
            let a = spin + 2.39 * j as f32;
            let reach = size * self.rng.range(0.73, 1.21);
            let dir = (out + side * 1.41 * a.sin() + n * 0.36).normalize_or(out);
            let rib = dir.cross(V::Y).normalize_or(side);
            let bank = self.rng.range(-0.54, 0.54);
            let stem = |s: f32| {
                p + reach
                    * s
                    * (dir * (0.68 + 0.19 * age - 0.18 * s)
                        + n * 0.13
                        + V::Y * (0.97 - 0.54 * age - (0.34 + 0.896 * age) * s)
                        + rib * (0.15 * s * a.cos()))
            };
            let length = 15;
            let path: Vec<_> = (0..=length)
                .map(|i| stem(i as f32 / length as f32))
                .collect();
            let color = growth * self.rng.range(0.77, 1.28) * (1.36 - age * 0.71);
            self.cane(&path, reach * 0.009, reach * 0.0017, color * 0.66, 4);
            let pairs = self.rng.range(8., 13.) as u32;
            let spacing = 0.782 / (2 * pairs) as f32;
            for k in 0..2 * pairs {
                let t = (k as f32 + 0.25) / (2 * pairs) as f32;
                let x = 0.211 + 0.782 * t;
                let s = if k % 2 == 0 { 1. } else { -1. };
                let start = stem(x);
                let tangent = (stem(x + 0.001) - start).normalize_or(dir);
                let lateral = (rib + rib.cross(tangent) * bank * (1.03 - t)).normalize_or(rib);
                let normal = lateral.cross(tangent).normalize_or(n);
                let axis =
                    (s * lateral + tangent * (0.31 + 1.94 * t * t) + normal * 0.134).normalize();
                let across = normal.cross(axis).normalize_or(tangent);
                let len = reach
                    * 0.195
                    * (0.92 + 0.23 * (7. * t).sin() - 0.59 * t * t)
                    * self.rng.range(0.91, 1.117);
                let half = reach
                    * spacing
                    * (0.996 + 0.311 * (5.71 * t).sin())
                    * self.rng.range(0.83, 1.14);
                let curl = self.rng.range(0.19, 0.47);
                let tint = color * self.rng.range(0.71, 1.27);
                let mat = LEAF | ((self.rng.unit() * 31.) as u8) << 3;
                let m = &mut self.leaves;
                let b = m.base();
                let first = m.idx.len();
                const SEGMENTS: u32 = 16;
                for i in 0..=SEGMENTS {
                    let u = i as f32 / SEGMENTS as f32;
                    let tooth = if i % 2 == 0 { 0.87 } else { 1.067 };
                    let width = half
                        * tooth
                        * (0.29 + 0.81 * smooth(0., 0.27, u))
                        * (1. - u.powf(1.71) + 0.011);
                    let spine = start
                        + len
                            * u
                            * (axis + normal * (0.273 - curl * u) + tangent * 0.158 * u
                                - V::Y * 0.13 * u);
                    let tilt = normal - axis * (0.256 - 2. * u * curl);
                    for edge in [-1., 0., 1.] {
                        let p = spine
                            + width
                                * (across * edge + axis * (tooth * 0.62 - 0.17) * edge * edge
                                    - normal * (0.21 * edge * edge));
                        let normal =
                            (tilt + across * (0.47 * edge + 0.081 * s * tooth)).normalize();
                        let c =
                            tint * (0.39 + 0.639 * smooth(0., 0.47, u) + 0.06 * (1. - edge.abs()));
                        m.push(Vertex::new(
                            p,
                            normal,
                            c,
                            mat,
                            0.5 + edge * 0.5,
                            u,
                            0.33 * len * u,
                        ));
                    }
                    if i < SEGMENTS {
                        m.strip(b + 3 * i, 3);
                        m.strip(b + 3 * i + 1, 3);
                    }
                }
                let mid = b + 3 * SEGMENTS / 2;
                let end = b + 3 * SEGMENTS;
                m.reduce(first, &[b, mid, end, end, mid + 2, b]);
            }
        }
    }

    // At the inlet, deep pockets around the upper joint support mature
    // bird's-nest ferns. Below them the thin soil on the backs of fallen
    // blocks only holds small fronds with creeping rhizomes.
    fn cove(&mut self) {
        self.rng = Rng(SEED + 34427);
        let out = v(0.69, -0.132, -0.718);
        let crown = self.anchor(v(-2.01, 2.733, 4.987));
        self.basket(crown, v(0.31, 0.12, -0.942), 0.524);
        self.strand(crown, 1.518, 0.012, true);
        for (pt, size) in [
            (v(-1.862, 2.329, 5.547), 0.493),
            (v(-2.038, 2.058, 4.941), 0.476),
            (v(-2.253, 2.081, 4.72), 0.384),
            (v(-2.43, 2.44, 4.438), 0.486),
            (v(-2.251, 2.373, 3.54), 0.343),
            (v(-2.31, 1.823, 3.366), 0.403),
            (v(-2.591, 0.96, 3.346), 0.302),
            (v(-2.612, 0.852, 3.219), 0.267),
            (v(-2.478, 0.647, 3.715), 0.293),
            (v(-2.587, 0.672, 3.182), 0.345),
            (v(-2.578, 0.442, 3.772), 0.148),
            (v(-2.681, 0.491, 3.473), 0.293),
        ] {
            self.polypody(pt, out, size, 7);
        }
        for (pt, reach) in [
            (v(-1.807, 2.606, 5.49), 0.41),
            (v(-2.446, 1.709, 3.3), 0.27),
            (v(-2.574, 1.112, 3.63), 0.34),
            (v(-2.493, 0.766, 3.571), 0.193),
            (v(-2.473, 0.692, 3.854), 0.26),
            (v(-2.655, 0.515, 3.329), 0.307),
            (v(-2.578, 0.494, 3.691), 0.188),
        ] {
            self.spleenwort(self.anchor(pt), out, reach, 6);
        }
        let main = self.anchor(v(-2.417, 3.58, 4.991));
        self.strand(main, 2.65, 0.01, false);
        self.strand(self.anchor(v(-2.429, 2.73, 3.771)), 1.354, 0.014, true);
    }

    // Narrow fractures at the damp end of the bluff retain a little
    // soil high above the shelf. The larger ferns spread out over the
    // slope, the smaller ones root in the drier horizontal cracks.
    fn shade_garden(&mut self) {
        self.rng = Rng(SEED + 62723);
        for (pt, size) in [
            (v(-1.867, 2.639, -2.056), 0.267),
            (v(-1.976, 2.296, -2.167), 0.183),
            (v(-2.114, 1.933, -2.124), 0.386),
            (v(-1.99, 1.879, -2.351), 0.272),
            (v(-2.251, 1.962, -3.992), 0.183),
            (v(-2.019, 1.785, -4.467), 0.202),
            (v(-1.794, 1.215, -4.874), 0.152),
        ] {
            let p = self.anchor(pt);
            let n = self.stone.normal(p);
            self.spleenwort(p, (v(0.923, 0.12, 0.54) + n).normalize_or(n), size, 7);
        }
        for (pt, size) in [
            (v(-2.047, 2.155, -2.18), 0.197),
            (v(-2.144, 1.818, -2.132), 0.329),
            (v(-1.967, 1.682, -2.246), 0.169),
            (v(-1.821, 1.474, -2.462), 0.113),
        ] {
            let p = self.anchor(pt);
            let n = self.stone.normal(p);
            self.polypody(
                p,
                (n * 0.56 + v(0.56, -0.27, 0.92)).normalize_or(n),
                size,
                7,
            );
        }
        for (pt, r) in [
            (v(-2.08, 1.936, -2.366), 0.263),
            (v(-1.91, 1.789, -2.34), 0.124),
            (v(-1.827, 1.582, -2.642), 0.146),
        ] {
            let p = self.anchor(pt);
            self.basket(p, self.stone.normal(p), r);
        }
        let p = self.anchor(v(-1.965, 2.394, -2.197));
        self.birdsnest(p, V::X, 0.218, true);
        for (pt, len, r) in [
            (v(-1.97, 2.671, -2.226), 0.767, 0.013),
            (v(-2.136, 3.147, -3.376), 2.441, 0.016),
            (v(-2.21, 3.392, -4.487), 2.527, 0.012),
            (v(-2.141, 3.446, -4.438), 1.242, 0.009),
        ] {
            self.strand(self.anchor(pt), len, r, false);
        }
    }

    // The small ledges facing the stream receive spray and retain enough humus for ferns.
    pub fn ledges(&mut self, triangles: usize) {
        self.rng = Rng(SEED + 95713);
        let mut occupied = std::collections::HashSet::new();
        for i in 0..triangles {
            let [a, b, c] =
                std::array::from_fn(|j| self.wood.verts[self.wood.idx[3 * i + j] as usize]);
            let p = a.pos();
            if p.y < 0.24 || p.y > 5.5 || p.x.abs() > 4.6 || p.z > 13. || p.z < -26.4 {
                continue;
            }
            let n = (a.norm() + b.norm() + c.norm()).normalize_or(V::Y);
            if n.y < -0.5 {
                continue;
            }
            let u = b.pos() - p;
            let w = c.pos() - p;
            let area = 0.5 * u.cross(w).length();
            let local = p.z.abs();
            let west = p.x < -1.22 && local < 8.;
            let deck = local < 3.12 && p.y < 1.38 && p.x < 0.;
            let falls = p.z < -19.2;
            let near = p.x > 1.3 && local < 10.5;
            if p.z < 2.8 && p.z > 0.42 && p.x >= 0.08 && p.y < 1.38 {
                continue;
            }
            let worn = west && (3.37..7.3).contains(&local) && p.y < 2.03;
            let dens = if west {
                if deck {
                    19.
                } else if worn {
                    1.83
                } else if local < 4.2 && n.x > 0.26 && p.y < 3.6 {
                    15.9
                } else {
                    6.7
                }
            } else if deck {
                8.
            } else if falls {
                1.15
            } else if near {
                1.65
            } else {
                0.51
            };
            let moisture = 0.32 + 0.89 * (a.tint[1] as f32 / 255.);
            let slope = 0.5 + 0.57 * n.y + 0.28 * n.x.abs();
            let seed = self.rng.unit();
            if seed > area * dens * moisture * slope {
                continue;
            }
            let root = p + u.lerp(w, self.rng.unit()) * self.rng.unit().sqrt();
            if root.y < bed(root.x, root.z) + 0.04 || washed(root) {
                continue;
            }
            if falls && (root.x + 1.6).abs() < 0.73 {
                continue;
            }
            if n.x * root.x > 1.29 && n.y < 0.43 {
                continue;
            }
            if !occupied.insert((root * 5.4).round().as_ivec3()) {
                continue;
            }
            let age = self.rng.unit();
            let size = self.rng.range(0.19, 0.64)
                * if deck && root.y > 0.83 && root.x > -1.32 && root.z < 0. {
                    0.264
                } else if deck || worn {
                    0.55
                } else {
                    1.
                };
            if age < 0.56 {
                let count = self.rng.range(3., 7.) as u32;
                self.spleenwort(root - n * 0.007, n, size, count);
            } else if age < 0.621 && !deck && !worn {
                let distance = root.distance(v(-1.979, 2.61, -4.924));
                let free = smooth(0.231, 0.491, distance);
                self.basket(root, n, size * (0.11 + 0.75 * free));
            } else {
                let green = self.green(0.47);
                self.tuft(root - n * 0.013, n, size * 0.42, green, 10);
                if n.y < 0.56 {
                    let len = self.rng.range(0.29, 1.43).min(root.y - 0.113);
                    self.strand(root - n * 0.008, len, 0.0043, age > 0.879);
                }
            }
        }
        // Smaller ferns catch light just above the lower shelf as it
        // turns toward the stream. Mature plants drape over the lip.
        let keep = self.rng.0;
        self.rng = Rng(SEED + 57208);
        for (pt, size) in [
            (v(-1.24, 1.14, -1.88), 0.18),
            (v(-1.513, 1.23, -2.265), 0.193),
            (v(-1.857, 1.326, -2.358), 0.331),
            (v(-1.338, 1.087, -2.765), 0.238),
            (v(-1.712, 1.629, -2.838), 0.406),
            (v(-1.981, 1.749, -3.684), 0.352),
            (v(-1.781, 2.183, -5.157), 0.626),
            (v(-1.643, 2.131, -5.634), 0.531),
            (v(-1.541, 2.224, -6.21), 0.607),
            (v(-0.233, 0.939, -1.741), 0.194),
            (v(-0.407, 1.05, -1.656), 0.14),
        ] {
            let p = self.anchor(pt);
            let n = (self.stone.normal(p) * 0.43 + v(0.29, -0.56, 1.)).normalize();
            self.spleenwort(p, n, size, 6);
        }
        let p = self.anchor(v(-1.979, 2.61, -4.924));
        self.basket(p, v(0.31, 0.062, 0.95), 0.643);
        // The shelf below the fig catches seeds and diverts runoff into
        // the fracture. Long roots follow the water down the exposed face.
        self.rng = Rng(SEED + 66013);
        let root = self.anchor(v(-1.824, 2.139, -5.074));
        self.basket(root, v(0.56, 0.17, 0.844), 0.289);
        self.polypody(root, v(0.41, -0.14, 0.94), 0.446, 8);
        for (pt, len, radius, ivy) in [
            (v(-1.84, 3.012, -3.04), 1.848, 0.016, false),
            (v(-1.69, 3.136, -3.16), 1.483, 0.009, false),
            (v(-1.92, 2.534, -3.07), 0.947, 0.008, true),
            (v(-2.21, 3.787, -5.07), 2.75, 0.012, false),
            (v(-2.08, 3.419, -5.26), 1.21, 0.018, true),
            (v(-1.87, 2.089, -4.88), 0.75, 0.011, true),
            (v(-1.611, 2.163, -5.12), 0.66, 0.016, true),
            (v(-1.514, 2.16, -5.461), 0.93, 0.009, false),
        ] {
            self.strand(self.anchor(pt), len, radius, ivy);
        }
        let p = self.anchor(v(-1.923, 2.044, -2.588));
        self.polypody(p, v(0.83, -0.14, 0.62), 0.282, 9);
        for (pt, size) in [
            (v(-1.668, 1.215, -2.61), 0.211),
            (v(-1.746, 1.307, -2.16), 0.312),
            (v(-1.893, 1.709, -2.257), 0.164),
            (v(-1.834, 1.616, -2.82), 0.198),
            (v(-1.706, 2.097, -5.24), 0.343),
        ] {
            self.polypody(self.anchor(pt), v(0.86, -0.23, 0.58), size, 7);
        }
        self.rng = Rng(SEED + 65054);
        for (root, d, size, count) in [
            (v(-0.288, 1.07, -1.621), v(0.074, -0.21, 0.87), 0.181, 6),
            (v(-0.174, 1.047, -1.781), v(0.17, -0.11, 0.84), 0.204, 7),
            (v(-0.111, 1.023, -1.907), v(0.82, 0.22, 0.24), 0.239, 6),
            (v(-0.158, 0.876, -1.614), v(0.35, -0.27, 0.87), 0.194, 5),
            (v(-0.522, 1.129, -1.638), v(-0.48, 0.12, 0.75), 0.102, 4),
            (v(-0.454, 1.19, -1.916), v(-0.76, 0.18, -0.38), 0.142, 4),
            (v(-0.128, 0.903, -2.16), v(0.91, 0., 0.24), 0.221, 5),
            (v(-0.399, 0.771, -1.366), v(-0.48, 0.22, 0.81), 0.186, 5),
            (v(-1.28, 1.17, -1.93), v(-0.34, -0.19, 0.91), 0.133, 5),
        ] {
            self.polypody(root, d, size, count);
        }
        self.rng.0 = keep;
        // The large, mature epiphytes require a pocket with enough depth.
        // Find an exposed face, then root them partway into the rock.
        for (z, y, size) in [
            (-2.87, 3.11, 0.38),
            (-5.41, 2.77, 0.401),
            (-5.09, 1.31, 0.26),
            (3.85, 3.29, 0.58),
            (5.16, 2.81, 0.55),
            (3.75, 1.11, 0.32),
            (-21.41, 2.11, 0.44),
        ] {
            let mut p = v(-0.49, y, z);
            for _ in 0..51 {
                let d = self.stone.dist(p);
                if d < 0.006 {
                    break;
                }
                p.x -= (d * 0.7).min(0.23);
            }
            if self.stone.dist(p) > 0.025 || p.x < -4.58 {
                continue;
            }
            let n = self.stone.normal(p);
            self.basket(self.anchor(p), n, size);
        }
        self.shade_garden();
        self.cove();
        self.rng = Rng(SEED + 78312);
        for side in [-1., 1.] {
            for i in 0..44 {
                let z = side * self.rng.range(1.86, 3.34) * if side < 0. { 1. } else { 1.29 };
                let y = self.rng.range(0.72, 3.43);
                let mut p = v(-0.62, y, z);
                for _ in 0..37 {
                    let d = self.stone.dist(p);
                    if d < 0.009 {
                        break;
                    }
                    p.x -= (d * 0.68).min(0.23);
                }
                if p.x < -3.2 || p.x > -1.24 || (1.97..2.84).contains(&p.y) && p.z.abs() > 2.61 {
                    continue;
                }
                let n = self.stone.normal(p);
                let p = self.anchor(p);
                let size = self.rng.range(0.18, 0.49);
                if i % 4 == 0 {
                    let len = self.rng.range(0.38, 1.56).min(p.y - 0.18);
                    self.strand(p, len, 0.008, i % 8 != 0);
                } else if i % 4 == 1 {
                    self.spleenwort(p, n, size * 1.14, 4);
                } else {
                    let green = self.green(0.51);
                    self.tuft(p, n, size * 0.61, green, 8);
                }
            }
        }
    }
}
