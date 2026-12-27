//! Freshwater plants root in pockets of silt between the pebbles.
//! Vallisneria spreads by runners into slower water beside the main
//! channel. Resolve every blade along its centreline, including the
//! twist as the tip becomes entrained in the current.
use super::*;
use crate::deposits::{Alluvium, Gravel};

#[derive(Clone, Copy)]
struct Bed {
    p: V,
    buoyancy: V,
    drift: V,
    pigment: V,
    height: f32,
}

fn stream(p: V) -> V {
    let side = 0.36 * noise(p * v(0.61, 0.44, 0.57)) + 0.211 * (p.z * 0.78).sin();
    let speed =
        0.602 + 0.402 * noise(p * v(0.973, 0.621, 0.51)) + 0.324 * smooth(-15.27, -21.65, p.z);
    v(side, 0.037, speed)
}
fn margin(p: V) -> f32 {
    let path = -0.343 - 0.939 * smooth(-7.36, -21.14, p.z) + 0.163 * (p.z * 0.621).sin();
    smooth(0.193, 1.11, (p.x - path).abs())
}

impl Grove<'_> {
    // Submerged rock is a different habitat from the gravel. Anchor
    // epiphytes in actual surface triangles, in clumps separated by clean
    // rock scoured by the current. The rootstock stays on the outcrop.
    pub fn shelf_plants(&mut self, triangles: usize) {
        let mut seeds = Rng(SEED + 65421);
        let mut used = std::collections::HashSet::new();
        for i in 0..triangles {
            let [a, b, c] =
                std::array::from_fn(|j| self.wood.verts[self.wood.idx[3 * i + j] as usize]);
            let p = a.pos();
            if p.y > -0.216
                || p.y < -3.4
                || p.x.abs() > 4.88
                || p.z < -23.71
                || p.z > 7.93
                || a.norm().y < -0.63
            {
                continue;
            }
            let u = b.pos() - p;
            let w = c.pos() - p;
            let area = 0.5 * u.cross(w).length();
            if p.y < self.floor(p.x, p.z) + 0.026 {
                continue;
            }
            let n = (a.norm() + b.norm() + c.norm()).normalize_or(V::Y);
            let out = (n + V::Y * 0.531).normalize_or(n);
            if self.stone.dist(p + out * 0.172) < 0.018 {
                continue;
            }
            let lee = noise(p * 0.93 + V::Y * 8.116) * 0.63 + noise(p * 2.15) * 0.42;
            let nutrients = smooth(-0.49, 0.527, lee + n.y * 0.18);
            let demand = area * (0.977 + 9.137 * nutrients);
            for _ in 0..(demand + seeds.unit()) as usize {
                let root = p + u.lerp(w, seeds.unit()) * seeds.unit().sqrt();
                if !used.insert((root * 5.87).round().as_ivec3()) {
                    continue;
                }
                let color = noise(root * 1.829) * 0.59 + 0.416 * seeds.unit() + 0.16;
                let fern = noise(root * 0.726 + V::X * 31.1) + noise(root * 3.84) * 0.27;
                let h = seeds.range(0.18, 0.622)
                    * (0.557 + 0.685 * nutrients)
                    * (0.574 + 0.458 * margin(root));
                let height = h.min(-root.y * 0.86 - 0.058);
                if height < 0.121 {
                    continue;
                }
                let shade = smooth(-2.87, -0.41, root.y);
                let pigment = v(0.034, 0.092, 0.039)
                    .lerp(v(0.159, 0.211, 0.041), color.clamp(0., 1.))
                    * (0.89 + 0.243 * shade);
                let plant = Bed {
                    p: root - n * 0.004,
                    buoyancy: out,
                    drift: stream(root),
                    pigment,
                    height,
                };
                self.support.shelter(
                    self.wood,
                    root,
                    root + out * 0.051,
                    0.032 + height * 0.259,
                    0.91,
                );
                self.rng = Rng(seeds.0 ^ 0x934567);
                if fern > 0.338 && height > 0.186 {
                    self.milfoil(plant);
                } else {
                    self.ripple_leaf(plant);
                }
            }
        }
    }

    fn ripple_leaf(&mut self, plant: Bed) {
        let start = self.leaves.idx.len();
        let phase = self.rng.angle();
        let count = self.rng.range(7., 15.) as usize;
        let up = plant.buoyancy;
        let across = up.any_orthonormal_vector();
        let width = self.rng.range(0.046, 0.151);
        let compact = smooth(0.053, 0.139, width);
        let folds = self.rng.range(14.131, 32.091);
        let copper = smooth(0.047, 0.748, noise(plant.p * 1.41 + V::Z * 11.54));
        for j in 0..count {
            let age = j as f32 / count as f32;
            let phi = phase + 2.3999631 * j as f32 + self.rng.range(-0.246, 0.246);
            let ray = across * phi.cos() + up.cross(across) * phi.sin();
            let seed = self.rng.angle();
            let turn = self.rng.range(-1.43, 1.43);
            let length =
                plant.height * self.rng.range(0.793, 1.131) * (0.83 + 0.295 * (age * 3.951).sin());
            let half = width * length * self.rng.range(0.817, 1.17);
            let petiole = self.rng.range(0.113, 0.276);
            let steps = 22 + (length * 25.) as usize;
            let ds = length / steps as f32;
            let color = plant.pigment.lerp(
                v(0.264, 0.072, 0.019),
                age.powf(1.37) * (0.357 + 0.631 * copper),
            ) * self.rng.range(0.821, 1.318);
            let code = RIPPLE_LEAF | ((self.rng.unit() * 16.) as u8) << 3;
            let chip = self.rng.range(0.34, 0.941);
            let torn = self.rng.unit() < age * 0.698;
            let mut center = plant.p;
            let mut axis = (up + 0.151 * ray).normalize();
            let mut side = up.cross(ray);
            for k in 0..=steps {
                let s = k as f32 / steps as f32;
                let t = smooth(petiole - 0.061, petiole + 0.182, s);
                let r = ((s - petiole) / (1. - petiole)).max(0.);
                let wave = (s * 9.234 + seed).sin();
                let lift = up * (1.07 - 0.79 * s - 0.53 * age * t)
                    + V::Y * (0.817 * s - 0.973 * age * s * s + 0.129 * wave);
                let fan = ray * (0.106 + age * (1.7 - 0.83 * s) + 0.37 * s);
                let target =
                    lift + fan + plant.drift * (s * (0.52 + 0.82 * s)) + side * (0.14 * wave);
                if k > 0 {
                    let mut goal = target.normalize_or(axis);
                    let head = center + goal * 0.083;
                    let stone = self.stone.dist(head);
                    if stone < 0.092 {
                        let n = self.stone.normal(head);
                        goal += n * (0.81 - goal.dot(n)) * smooth(0.092, 0.012, stone);
                    }
                    goal.y += 1.65 * smooth(0.084, 0.016, head.y - self.floor(head.x, head.z));
                    let stiffness = 0.029 + 0.053 * t;
                    axis = (axis
                        + (goal.normalize_or(axis) - axis).clamp_length_max(ds / stiffness))
                    .normalize_or(axis);
                    center += axis * ds;
                }
                side = (side - axis * side.dot(axis)).normalize_or(up.cross(ray));
                let roll = turn * s + 0.192 * wave;
                let lateral = side * roll.cos() + axis.cross(side) * roll.sin();
                let normal = lateral.cross(axis).normalize_or(up);
                let stroke = (1. - r).max(0.0002);
                let width = half
                    * ((0.043 + 0.033 * (1. - s)) * (1. - t)
                        + t * (1.63 - 0.67 * r)
                            * stroke.powf(0.752 - 0.296 * compact)
                            * (0.342 + 0.76 * r.sqrt() + 0.097 * compact));
                let free = smooth(0.006, 0.136, self.stone.dist(center));
                let spring = length * 0.726 * s * s * free;
                let light = (0.209 + 0.941 * smooth(0., 0.746, s)) * (0.487 + 0.521 * free);
                let row = self.leaves.base();
                for a in [-1f32, -0.47, 0., 0.47, 1.] {
                    let curl = (seed + a * 1.173 + r * folds + 0.324 * wave).sin();
                    let bite = if torn && a > 0.9 {
                        0.493 * smooth(0.072, 0., (s - chip).abs())
                    } else {
                        0.
                    };
                    let span = width * (1. + 0.091 * curl + 0.086 * a * wave - bite);
                    let fold = 0.274 + 0.312 * curl;
                    let bend = span * (fold * a.abs() * a.abs() - 0.173 * a.abs());
                    let point = center + lateral * (a * span) + normal * bend;
                    let facing = (normal
                        - lateral * (2. * fold * a - 0.18 * a.signum())
                        - axis
                            * (0.257
                                * (seed + a * 1.173 + r * folds + 0.324 * wave).cos()
                                * a
                                * a))
                        .normalize_or(normal);
                    self.leaves.push(Vertex::new(
                        point,
                        facing,
                        color * light,
                        code,
                        a * 0.5 + 0.5,
                        r,
                        spring,
                    ));
                }
                if k > 0 {
                    for i in row - 5..row - 1 {
                        self.leaves.strip(i, 5);
                    }
                }
            }
        }
        self.leaves.reduce(start, &[]);
    }

    // Water milfoil has a fine axis with whorls of divided leaves.
    // Share flexibility at each junction, from the stem down to each
    // individual filament, so it remains one plant as it bends.
    fn milfoil(&mut self, bed: Bed) {
        let start = self.leaves.idx.len();
        let phase = self.rng.angle();
        let stems = self.rng.range(1.151, 3.8) as usize;
        let olive = 0.41 + 0.53 * noise(bed.p * 2.7);
        let tint = v(0.076, 0.127, 0.041).lerp(v(0.214, 0.172, 0.031), olive.clamp(0., 1.));
        let copper = v(0.134, 0.072, 0.023);
        for b in 0..stems {
            let code = RIBBON | ((self.rng.unit() * 16.) as u8) << 3;
            let turn = phase + 2.399 * b as f32;
            let length = bed.height * self.rng.range(0.82, 1.119);
            let nodes = 6 + (9.432 * length) as usize;
            let delta = length / nodes as f32;
            let up = bed.buoyancy;
            let ray = dir(turn);
            let mut side = up.any_orthonormal_vector();
            let mut p = bed.p;
            let mut prev = self.leaves.base();
            for j in 0..=nodes {
                let t = j as f32 / nodes as f32;
                let axis = (up * (1.07 - 0.779 * t)
                    + V::Y * (0.937 * t)
                    + ray * (0.461 - 0.352 * t)
                    + bed.drift * (1.137 * t * t)
                    + dir(phase + 9.47 * t) * 0.109)
                    .normalize_or(up);
                if j > 0 {
                    p += delta * axis;
                }
                side = (side - axis * side.dot(axis)).normalize_or(axis.any_orthonormal_vector());
                let cross = axis.cross(side);
                let shade = 0.124 + 0.93 * smooth(0., 1., t);
                let rad = length * (0.00643 - 0.00414 * t);
                let flex = t * t * length;
                let row = self.leaves.base();
                for k in 0..5 {
                    let f = k as f32 / 5.;
                    let (sn, cs) = (f * TAU).sin_cos();
                    let n = side * cs + cross * sn;
                    let stem = copper.lerp(tint, t.powi(3)) * shade;
                    self.leaves
                        .push(Vertex::new(p + rad * n, n, stem, code, f, t, flex));
                    if j > 0 {
                        let w = (k + 1) % 5;
                        self.leaves.quad(prev + k, prev + w, row + w, row + k);
                    }
                }
                prev = row;
                if j <= 1 {
                    continue;
                }
                let color = bed.pigment.lerp(tint, t) * shade;
                let reach = (0.086 + 0.141 * (t * 2.74).sin()) * length;
                let klen = if j == nodes { 5 } else { 4 };
                let lift = 0.15 + 0.24 * t + 1.671 * t.powi(5);
                for k in 0..klen {
                    let theta = turn
                        + j as f32 * 2.3999631
                        + k as f32 * TAU / klen as f32
                        + self.rng.range(-0.15, 0.15);
                    let lateral = side * theta.cos() + cross * theta.sin();
                    let across = axis.cross(lateral);
                    let span = reach * self.rng.range(0.691, 1.147);
                    let mut q = p;
                    let tip = color * self.rng.range(0.81, 1.247);
                    for i in 0..=6 {
                        let u = i as f32 / 6.;
                        let front = (lateral + axis * (lift + 0.38 * u) + bed.drift * (0.48 * u))
                            .normalize_or(axis);
                        let normal = front.cross(across).normalize_or(axis);
                        if i > 0 {
                            q += front * (span / 6.);
                        }
                        let spine = self.leaves.base();
                        let spring = flex + u * span * 0.49;
                        for sign in [-1f32, 1.] {
                            self.leaves.push(Vertex::new(
                                q + across * (0.0083 * sign * span),
                                normal,
                                tip,
                                code,
                                sign * 0.5 + 0.5,
                                u,
                                spring,
                            ));
                        }
                        if i > 0 {
                            self.leaves.strip(spine - 2, 2);
                        }
                    }
                    // Pair the pinnules on either side of the rachis at each node.
                    let root = self.leaves.base() - 14;
                    for i in 1..6 {
                        let u = i as f32 / 6.;
                        let spring = flex + u * span * 0.49;
                        let q = (self.leaves.verts[(root + 2 * i) as usize].pos()
                            + self.leaves.verts[(root + 2 * i + 1) as usize].pos())
                            * 0.5;
                        let foil = span * ((0.458 - 0.294 * u) * self.rng.range(0.743, 1.173));
                        for sign in [-1f32, 1.] {
                            let out = (lateral * (0.298 + 0.738 * u)
                                + across * sign
                                + axis
                                    * (0.23
                                        + 0.41 * u
                                        + 0.32 * lift
                                        + self.rng.range(-0.232, 0.236)))
                            .normalize_or(axis);
                            let n = (axis + across * (sign * 0.297) - lateral * lift)
                                .normalize_or(axis);
                            let w = n.cross(out) * (span * self.rng.range(0.0143, 0.0331));
                            let mid = q + out * foil * 0.58;
                            let end = q + out * foil + axis * foil * 0.21;
                            let row = self.leaves.base();
                            let c = tip * self.rng.range(0.591, 1.185);
                            for (point, v) in [(q, 0.), (mid, 0.58)] {
                                for a in [-1f32, 1.] {
                                    self.leaves.push(Vertex::new(
                                        point + w * a,
                                        n,
                                        c,
                                        code,
                                        0.5 + 0.5 * a,
                                        v,
                                        spring + v * foil * 0.369,
                                    ));
                                }
                            }
                            self.leaves.push(Vertex::new(
                                end,
                                n,
                                c * 1.179,
                                code,
                                0.5,
                                1.,
                                spring + 0.369 * foil,
                            ));
                            self.leaves.strip(row, 2);
                            self.leaves.idx.extend([row + 2, row + 3, row + 4]);
                        }
                    }
                }
            }
        }
        self.leaves.reduce(start, &[]);
    }

    pub fn grass_beds(&mut self, gravel: &Gravel, cover: &mut Alluvium) {
        let mut seeds = Rng(SEED + 28394);
        let mut used = std::collections::HashSet::new();
        for _ in 0..758 {
            let z = seeds.range(-22.421, 6.901);
            let x = seeds.range(-3.427, 3.257);
            let p = v(x, self.floor(x, z), z);
            if p.y > -0.396 || self.stone.dist(p + V::Y * 0.127) < -0.09 {
                continue;
            }
            let edge = margin(p);
            let lee = noise(p * 0.813) * 0.63 + noise(p * 2.15) * 0.32;
            let nutrients = smooth(-0.49, 0.39, lee + edge * 0.27);
            if seeds.unit() > 0.23 + 0.729 * nutrients {
                continue;
            }
            let height = seeds.range(0.467, 1.314) * (0.71 + 0.44 * nutrients);
            let count = seeds.range(5., 17.) as usize;
            let shade = seeds.unit();
            let pigment = v(0.061, 0.143, 0.037).lerp(v(0.229, 0.284, 0.041), shade);
            let radius = seeds.range(0.218, 0.796);
            let offset = seeds.angle();
            let drift = stream(p);
            // Runners split near the basal rosette. Smaller plants toward
            // the exposed edge have narrower, less scarred leaves.
            for j in 0..count {
                let t = j as f32 / count as f32;
                let about = dir(offset + 2.399 * j as f32) * radius * t.sqrt();
                let mut seed = p + about + V::Z * (0.317 * t);
                seed.y = self.floor(seed.x, seed.z);
                let Some(root) = self.sprout(gravel, seed, seeds.angle()) else {
                    continue;
                };
                if !used.insert((root * 15.3).round().as_ivec3())
                    || self.stone.dist(root + V::Y * 0.271) < 0.054
                {
                    continue;
                }
                let scale = seeds.range(0.618, 1.213) * (1. - 0.519 * t);
                let height =
                    (height * scale * (0.311 + 0.857 * margin(root))).min(-root.y * 0.93 - 0.071);
                if height < 0.124 {
                    continue;
                }
                let sun = smooth(-3.6, -0.54, root.y);
                let shoot = Bed {
                    p: root,
                    buoyancy: (V::Y + bed_normal(root.x, root.z) * 0.72).normalize_or(V::Y),
                    drift,
                    pigment: pigment * seeds.range(0.773, 1.182) * (0.86 + 0.39 * sun),
                    height,
                };
                self.rng = Rng(seeds.0 ^ 0x872494);
                self.tape(shoot, gravel);
                cover.contact(root, root + drift * 0.117, 0.047 + 0.039 * height, 0.961);
            }
        }
    }

    fn tape(&mut self, bed: Bed, gravel: &Gravel) {
        let start = self.leaves.idx.len();
        let phase = self.rng.angle();
        let count = self.rng.range(8., 16.) as u32;
        let width = self.rng.range(0.0069, 0.0186) * (0.713 + 0.419 * bed.height);
        for j in 0..count {
            let age = (j as f32 + 0.11) / count as f32;
            let ray = dir(phase + j as f32 * 2.399);
            let length = bed.height * self.rng.range(0.626, 1.126) * (1. - 0.409 * age * age);
            let length = length.min(-bed.p.y * 0.917 - 0.041);
            let radius = width * self.rng.range(0.74, 1.187);
            let turn = self.rng.range(-4.37, 5.63);
            let code = RIBBON | ((self.rng.unit() * 16.) as u8) << 3;
            let seed = self.rng.angle();
            let bend = self.rng.range(0.816, 1.174);
            let mature = age.powi(3);
            let color = bed.pigment.lerp(v(0.281, 0.117, 0.039), 0.909 * mature)
                * self.rng.range(0.671, 1.184);
            let steps = (14. + length * 23.).ceil() as u32;
            let delta = length / steps as f32;
            let mut center = bed.p + ray * age * 0.011 - bed.buoyancy * 0.013;
            let mut axis = (bed.buoyancy + ray * (0.126 + 0.817 * age)).normalize();
            let across = ray.cross(V::Y);
            let mut width_axis = across;
            for k in 0..=steps {
                let s = k as f32 / steps as f32;
                let wav = (phase + 0.514 * seed + s * 8.796).sin();
                let fold = 0.146 + 0.118 * (turn + s * 4.86).cos();
                let taper = (1. - s.powi(9)).max(0.0004).powf(0.614);
                let w = radius * taper * (0.676 + 0.321 * (s * 3.43).sin() + 0.044 * wav);
                if k > 0 {
                    let lift = V::Y * (0.817 - mature * s * 1.161 - 0.371 * s * s + 0.119 * wav);
                    let drag = bed.drift * (s * (0.79 + 0.431 * s + 0.43 * age) * bend);
                    let twist = across * (0.22 + 0.263 * age) * (seed + s * 5.91).cos();
                    let fan = ray * ((0.136 + 1.197 * age) * (1. - 0.741 * s) + 0.193 * wav);
                    let mut goal = (lift + fan + drag + twist).normalize_or(axis);
                    let ahead = center + goal * 0.082;
                    let stone = self.stone.dist(ahead);
                    if stone < 0.097 {
                        let normal = self.stone.normal(ahead);
                        goal += normal * (0.82 - goal.dot(normal)) * smooth(0.097, 0.01, stone);
                    }
                    if s < 0.432 || axis.y < 0.22 {
                        let ground = self
                            .floor(ahead.x, ahead.z)
                            .max(gravel.ceiling(ahead, 0.028));
                        goal += V::Y * (1.72 * smooth(0.068, 0., ahead.y - ground));
                    }
                    let tension = delta / (0.061 + 0.092 * s + 0.863 * radius);
                    axis = (axis + (goal.normalize_or(axis) - axis).clamp_length_max(tension))
                        .normalize_or(axis);
                    center += axis * delta;
                }
                width_axis = (width_axis - axis * axis.dot(width_axis)).normalize_or(across);
                let roll = turn * s + 0.343 * wav + 0.163 * (seed + s * 13.692).sin();
                let side = width_axis * roll.cos() + axis.cross(width_axis) * roll.sin();
                let normal = axis.cross(side).normalize_or(V::Y);
                let clearance =
                    (center.y - self.floor(center.x, center.z)).min(self.stone.dist(center));
                let free = smooth(0.01, 0.171, clearance);
                let spring = (length * 0.863 * s * s * free).min(1.);
                let light = (0.219 + 0.857 * smooth(0., 0.556, s)) * (0.46 + 0.577 * free);
                let row = self.leaves.base();
                for u in [-1f32, 0., 1.] {
                    let curling = w * (fold * u.abs() + 0.104 * u * wav);
                    let point = center + normal * curling + side * (u * w);
                    let facing =
                        (normal - side * (u * fold * 1.8 + 0.104 * wav)).normalize_or(normal);
                    self.leaves.push(Vertex::new(
                        point,
                        facing,
                        color * light,
                        code,
                        u * 0.5 + 0.5,
                        s,
                        spring,
                    ));
                }
                if k > 0 {
                    self.leaves.strip(row - 3, 3);
                    self.leaves.strip(row - 2, 3);
                }
            }
        }
        self.leaves.reduce(start, &[]);
    }
}
