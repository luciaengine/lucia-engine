use super::*;
use crate::deposits::{Alluvium, Gravel};

impl Grove<'_> {
    // The thin film of attached algae survives on immersed, upward
    // facing stone. A swift current scours exposed heads and transports
    // fragments into more sheltered colonies in the lee of each ridge.
    // The moisture byte doubles as film thickness below the waterline.
    pub fn periphyton(&mut self, triangles: usize) {
        let mut rng = Rng(SEED + 8517);
        for a in &mut self.wood.verts {
            let p = a.pos();
            if a.tint[3] != STONE || p.y > -0.061 || p.y < -3.64 || p.x.abs() > 5. {
                continue;
            }
            let normal = a.norm();
            let sun = 0.24 + 0.76 * smooth(-0.77, 0.69, normal.y);
            let source = noise(p * 1.6) * 0.46 + noise(p * 4.74) * 0.39;
            let age = noise(p * 9.67 + V::X * 5.84) * 0.26;
            let wash = smooth(-18.02, -22.47, p.z) + smooth(5.43, 9.12, p.z);
            let shear = (0.32 - 0.21 * normal.z) * wash;
            let habitat = 0.38 + source + age + normal.y * 0.27 - shear;
            let depth = smooth(-0.062, -0.326, p.y) * smooth(-3.87, -1.86, p.y);
            let growth = sun * depth * smooth(-0.01, 0.93, habitat);
            a.tint[1] = (255. * growth) as u8;
        }
        let shoots = &mut self.leaves.shoots;
        for tri in self.wood.idx.as_chunks::<3>().0.iter().take(triangles) {
            let [a, b, c] = tri.map(|i| self.wood.verts[i as usize]);
            let p = a.pos();
            if p.y > -0.18
                || p.y < -3.27
                || p.x.abs() > 3.96
                || p.z < -24.21
                || p.z > 7.79
                || a.tint[1] < 51
            {
                continue;
            }
            let cover = (a.tint[1] as f32 + b.tint[1] as f32 + c.tint[1] as f32) / 765.;
            let m = smooth(0.27, 0.842, cover);
            let u = b.pos() - p;
            let w = c.pos() - p;
            let density = 13980. * m * m;
            let count = (0.5 * u.cross(w).length() * density + rng.unit()) as u32;
            if count == 0 || p.y < bed(p.x, p.z) {
                continue;
            }
            let n = (a.norm() + b.norm() + c.norm()).normalize_or(V::Y);
            let age = smooth(
                -0.36,
                0.743,
                noise(p * 2.3 + V::X * 7.77) + 0.18 * noise(p * 19.1),
            );
            let color = v(0.042, 0.091, 0.014).lerp(v(0.161, 0.204, 0.03), cover);
            let base = color.lerp(v(0.208, 0.103, 0.024), age * 0.81);
            let vigour = smooth(-0.741, 0.62, noise(p * 5.93) + 0.21 * noise(p * 17.));
            let light = (a.tint[2] as f32 + b.tint[2] as f32 + c.tint[2] as f32) / 765.;
            for _ in 0..count {
                let anchor = p + u.lerp(w, rng.unit()) * rng.unit().sqrt();
                if anchor.y > -0.104 {
                    continue;
                }
                let scale = m * rng.range(0.33, 1.08) * (0.28 + 0.71 * vigour);
                let rank = (1.14 / rng.unit().sqrt().max(0.27)).min(3.64);
                let color = base * (0.29 + 0.71 * light) * rng.range(0.54, 1.23);
                shoots.push(Vertex::new(
                    anchor,
                    n,
                    color,
                    (rank * 63.75) as u8,
                    rng.unit(),
                    scale,
                    cover,
                ));
            }
        }
    }

    // Whorls of short paired leaves on a flexible stem. A new pair
    // rotates around the stem as it lengthens towards the surface.
    fn water_star(&mut self, root: V, n: V, length: f32, tint: V) {
        let start = self.leaves.idx.len();
        let phase = self.rng.angle();
        let code = RIBBON | (((phase / TAU) * 15.99) as u8) << 3;
        let up = (V::Y * 0.68 + n * 0.57 + V::Z * 0.51).normalize_or(n);
        let u = up.any_orthonormal_vector();
        let v = u.cross(up);
        let around = |s: f32| u * s.cos() + v * s.sin();
        let stems = if length > 0.14 { 3 } else { 2 };
        for i in 0..stems {
            let h = length * self.rng.range(0.7, 1.31);
            let x = phase + i as f32 * 2.39;
            let side = around(x + 1.57);
            let shoot = around(x) * self.rng.range(0.19, 0.64);
            let base = root - 0.007 * n;
            let branches = if h > 0.12 { 9 } else { 6 };
            let b = self.leaves.base();
            let spiral = self.rng.range(0.43, 1.82);
            let width = h * 0.0108;
            let branch = self.rng.range(0.29, 0.58);
            // Stems keep a circular section even when seen edge on.
            // Use opposite points on each ring for the leaf insertion.
            const SIDES: u32 = 6;
            for j in 0..=branches {
                let s = j as f32 / branches as f32;
                let d = up
                    + shoot * (1. - 0.45 * s)
                    + V::Z * (s * s * 0.521)
                    + side * (0.084 * (s * TAU + x).sin());
                let p = base + h * s * d;
                let stem = tint * (0.08 + 0.69 * s);
                let tangent = (d - shoot * (0.45 * s)
                    + V::Z * (s * s * 1.042)
                    + side * (0.084 * s * TAU * (s * TAU + x).cos()))
                .normalize_or(up);
                let major = tangent.cross(side).normalize_or(u);
                let minor = major.cross(tangent);
                let row = self.leaves.base();
                for k in 0..SIDES {
                    let f = k as f32 / SIDES as f32;
                    let (sn, cs) = (f * TAU).sin_cos();
                    let radial = sn * major + cs * minor;
                    let swell = 1.035 + 0.136 * (s * 13.13 + x).sin();
                    self.leaves.push(Vertex::new(
                        p + radial * width * swell * (1. - 0.843 * s),
                        radial,
                        stem,
                        code,
                        f,
                        s,
                        h * s,
                    ));
                    if j > 0 {
                        let a = row + k;
                        let next = row + (k + 1) % SIDES;
                        self.leaves.quad(a - SIDES, next - SIDES, next, a);
                    }
                }
            }
            for j in 1..=branches {
                let s = j as f32 / branches as f32;
                let ring = &self.leaves.verts[(b + j * SIDES) as usize..];
                let p = (ring[0].pos() + ring[(SIDES / 2) as usize].pos()) * 0.5;
                let angle = x + spiral * j as f32;
                let transverse = around(angle);
                let side = around(angle + 1.57);
                let span = branch * h * (0.38 + 0.67 * (s * 3.1).sin()) * self.rng.range(0.74, 1.);
                for r in [-1., 1.] {
                    // A young blade is cupped against the tip of the stem.
                    // Older pairs open out into the current, then roll over.
                    let vein =
                        (transverse * r + up * (0.12 + 0.95 * s * s) + V::Z * (0.24 + 0.18 * s))
                            .normalize_or(up);
                    let normal = vein.cross(side * r).normalize_or(up);
                    let width = normal.cross(vein);
                    let bend = V::Z * (0.39 + 0.133 * angle.sin()) + V::Y * (0.53 * s - 0.18);
                    let curl = 0.114 + 0.113 * (angle * 4.1 + r * x).sin();
                    let wide = 0.107 + 0.061 * (2.31 * x + s).cos();
                    let arc = span * (0.89 + 0.14 * (1.7 * angle + r).cos());
                    let color = tint * (0.28 + 0.81 * s) * self.rng.range(0.77, 1.26);
                    let wind = h * s;
                    let root = self.leaves.base();
                    self.leaves
                        .push(Vertex::new(p, normal, color * 0.34, code, 0.5, 0., wind));
                    let sections = if arc > 0.041 {
                        10
                    } else if arc > 0.019 {
                        7
                    } else {
                        5
                    };
                    let phase = angle * 1.36 + r * x * 2.71;
                    let spoon = 0.48 + 0.36 * phase.cos();
                    let age = (1. - s) * (1. - s);
                    for k in 1..=sections {
                        let z = k as f32 / sections as f32;
                        // Sample more densely around the rounded shoulders.
                        let t = 0.5 - 0.5 * (z * 0.5 * TAU).cos();
                        let undulation = 11.93 * t + phase;
                        let mid = p + arc
                            * (vein * t
                                + bend * (0.47 * t * t)
                                + normal
                                    * (curl * t * (1. - t) + 0.009 * t * undulation.sin()
                                        - 0.19 * age * t.powi(3)));
                        let tangent = (vein + bend * (0.94 * t) + normal * (curl * (1. - 2. * t)))
                            .normalize_or(vein);
                        let twist = t * (0.93 * angle.sin() + 0.41 * r) + 0.13 * undulation.cos();
                        let rib = (width * twist.cos() + normal * twist.sin()).normalize_or(width);
                        let surface = tangent.cross(rib).normalize_or(normal);
                        let wind = wind + 0.69 * t * arc;
                        let b = self.leaves.base();
                        if k == sections {
                            self.leaves.push(Vertex::new(
                                mid,
                                surface,
                                color * 1.13,
                                code,
                                0.5,
                                1.,
                                wind,
                            ));
                            self.leaves.idx.extend([b - 3, b - 2, b, b - 2, b - 1, b]);
                            break;
                        }
                        let radius = arc
                            * wide
                            * (std::f32::consts::PI * t)
                                .sin()
                                .max(0.)
                                .powf(0.81 - 0.47 * spoon)
                            * (0.58 + 0.76 * t)
                            * (1. + 0.057 * undulation.sin());
                        for l in [-1.0_f32, 0., 1.] {
                            let slant = (0.28 + 0.14 * phase.cos() + 0.49 * s * s) * (1. - 0.5 * t)
                                + 0.112 * (undulation + l).cos();
                            let n = (surface - rib * l * slant).normalize_or(surface);
                            let c = color * (0.52 + 0.52 * t + 0.12 * (l * r) + 0.18 * l.abs());
                            let margin = radius
                                * (1.
                                    + l * (0.069 * phase.sin()
                                        + 0.104 * (undulation + 0.46 * l).sin()));
                            self.leaves.push(Vertex::new(
                                mid + (rib * l + surface * l.abs() * slant * 0.81) * margin,
                                n,
                                c,
                                code,
                                0.5 + 0.5 * l,
                                t,
                                wind,
                            ));
                        }
                        if k == 1 {
                            self.leaves.idx.extend([root, b, b + 1, root, b + 1, b + 2]);
                        } else {
                            self.leaves.strip(b - 3, 3);
                            self.leaves.strip(b - 2, 3);
                        }
                    }
                }
            }
        }
        self.leaves.reduce(start, &[]);
    }

    // Probe the sediment in a spiral around a drifting seed. On the
    // outside of the bend, coarse gravel can prevent it from anchoring.
    pub(super) fn sprout(&self, gravel: &Gravel, p: V, angle: f32) -> Option<V> {
        for i in 0..79 {
            let d = 0.024 * (i as f32).sqrt();
            let mut q = p + dir(angle + 2.3999631 * i as f32) * d;
            q.y = self.floor(q.x, q.z);
            if q.y < -0.31
                && gravel.ceiling(q, 0.023) < q.y + 0.013
                && gravel.ceiling(q, 0.042) < q.y + 0.045
                && self.stone.dist(q) > 0.019
            {
                return Some(q);
            }
        }
        None
    }

    // Follow the centre line by arc length. Lateral growth gives way
    // to buoyancy and drag, and a slow twist rolls each blade in the flow.
    fn pondweed(&mut self, gravel: &Gravel, cover: &mut Alluvium, seed: V, scale: f32, olive: V) {
        let start = self.leaves.idx.len();
        let phase = self.rng.angle();
        let open = self.sprout(gravel, seed, phase);
        let p = open.unwrap_or(seed);
        let n = bed_normal(p.x, p.z);
        let lean = v(0.223 * phase.sin(), 0., 0.73 + 0.28 * (p.z * 1.17).cos());
        let count = self.rng.range(7., 17.) as u32;
        let slender = self.rng.unit() < 0.57;
        for i in 0..count {
            let age = i as f32 / count as f32;
            let wilt = age * age;
            let out = dir(phase + 2.4 * i as f32);
            let across = out.cross(V::Y);
            let length = scale * self.rng.range(0.58, 1.1) * (1. - age * 0.52);
            let length = length.min(-p.y * 0.91);
            let width =
                self.rng.range(0.014, 0.038) * length.min(0.43) * if slender { 1. } else { 1.8 };
            let twist = self.rng.range(-2.87, 2.87);
            let ripple = self.rng.angle();
            let mut mid = p - 0.011 * n + 0.012 * age * (out - n * n.dot(out));
            let hue = olive.lerp(v(0.277, 0.167, 0.051), age.powi(3) * 0.63);
            let color = hue * self.rng.range(0.49, 1.11);
            if open.is_none() {
                continue;
            }
            let b = self.leaves.base();
            let first = self.leaves.idx.len();
            let steps = (16. + length * 48.) as u32;
            let ds = length / steps as f32;
            let code = RIBBON | (((ripple / TAU) * 15.99) as u8) << 3;
            let mut side = across;
            let mut tangent = n;
            for j in 0..=steps {
                let t = j as f32 / steps as f32;
                let wave = (ripple + (7.4 + 0.83 * twist) * t).sin();
                let goal = (V::Y * (0.39 + 0.69 * t - 1.74 * wilt * t + 0.32 * wave * t)
                    + n * (1. - t) * 0.67
                    + lean * t * t * (1.78 + 0.71 * age)
                    + out * (0.18 + 0.77 * age + 0.254 * wave)
                    + across * (ripple + t * 6.82).cos() * 0.22)
                    .normalize_or(n);
                let blade = if slender {
                    (0.68 + 0.32 * (2.84 * t).sin()) * (1. - t.powi(6)).powf(0.78)
                } else {
                    0.13 + 0.91 * (0.5 * TAU * t).sin().max(0.).powf(0.68) - 0.125 * t
                };
                let r = width * blade.max(0.014) * (1. + 0.097 * (15.6 * t + ripple).cos());
                if j > 0 {
                    // Anticipate a contact before the tip collides. The
                    // blade can rise along a rock and turn downstream
                    // again once it has cleared the shoulder.
                    let look = mid + goal * (ds * 3.1);
                    let gap = look.y - gravel.ceiling(look, r + 0.011);
                    let lift = smooth(0.051, -0.009, gap);
                    let desired = goal.lerp(V::Y, lift * 0.94);
                    let tip = (tangent
                        + (desired - tangent).clamp_length_max(ds / (0.019 + 1.6 * r)))
                    .normalize_or(goal);
                    let mut next = mid + tip * ds;
                    if next.y < gravel.ceiling(next, r + 0.004) + r * 0.69 {
                        next = mid + V::Y * ds;
                    }
                    tangent = (next - mid).normalize_or(tip);
                    mid = next;
                }
                side = (side - tangent * side.dot(tangent)).normalize_or(across);
                let angle = twist * t + 0.29 * wave + 0.12 * (ripple + t * 14.19).cos();
                let rib = side * angle.cos() + side.cross(tangent) * angle.sin();
                let surface = tangent.cross(rib).normalize_or(n);
                let gap = mid.y - gravel.ceiling(mid, r + 0.009);
                let contact = (mid.y - self.floor(mid.x, mid.z))
                    .min(gap)
                    .min(self.stone.dist(mid));
                let wind = t * t * length * smooth(0.021, 0.139, contact - r);
                let occlusion = 0.34 + 0.66 * smooth(-0.006, 0.075, contact);
                let albedo = color * (0.21 + 0.82 * smooth(0., 0.48, t) + 0.097 * wave) * occlusion;
                let fold = 0.43 - 0.18 * t + 0.143 * wave;
                let mut valid = true;
                for k in 0..3 {
                    let s = k as f32 - 1.;
                    let margin = r * (1. + 0.114 * s * (ripple + t * 12.61).sin());
                    let at = mid + (rib * s + surface * fold * s.abs()) * margin;
                    if at.y > p.y + 0.028
                        && (at.y < gravel.ceiling(at, 0.005) + 0.002 || self.stone.dist(at) < 0.)
                    {
                        valid = false;
                        break;
                    }
                    self.leaves.push(Vertex::new(
                        at,
                        (surface - rib * s * fold).normalize_or(n),
                        albedo * (0.89 + 0.147 * s.abs() + 0.109 * s * wave),
                        code,
                        k as f32 * 0.5,
                        t,
                        wind,
                    ));
                }
                if !valid {
                    self.leaves.verts.truncate(b as usize);
                    self.leaves.idx.truncate(first);
                    break;
                }
                if j < steps {
                    self.leaves.strip(b + j * 3, 3);
                    self.leaves.strip(b + j * 3 + 1, 3);
                }
            }
        }
        if self.leaves.idx.len() > start {
            cover.contact(p, p + V::Z * (0.11 * scale), 0.012 + 0.051 * scale, 0.86);
        }
        self.leaves.reduce(start, &[]);
    }

    // Small water moss attaches directly to submerged limestone. Sample
    // area, not vertices, so refinement never changes the cover density.
    pub fn water_moss(&mut self, triangles: usize) {
        self.rng = Rng(SEED + 9717);
        for i in 0..triangles {
            let [a, b, c] =
                std::array::from_fn(|j| self.wood.verts[self.wood.idx[3 * i + j] as usize]);
            let p = a.pos();
            if p.y > -0.164
                || p.y < -2.94
                || p.x.abs() > 3.62
                || p.z > 7.23
                || p.z < -24.41
                || a.norm().y < -0.41
            {
                continue;
            }
            let n = (a.norm() + b.norm() + c.norm()).normalize_or(V::Y);
            let fertility = 0.46 * noise(p * 1.6) + 0.39 * noise(p * 4.74) + 0.27 * n.y;
            if fertility < 0.124 {
                continue;
            }
            let u = b.pos() - p;
            let w = c.pos() - p;
            let pop = 184. * u.cross(w).length() * fertility;
            let count = (pop + self.rng.unit()) as usize;
            if count == 0 || p.y < bed(p.x, p.z) + 0.026 {
                continue;
            }
            let deep = smooth(-0.2, -2.61, p.y);
            let hue = (0.32 + 0.43 * noise(p * 2.6) + 0.38 * fertility).clamp(0., 1.);
            let nursery = noise(p * 2.3 + V::X * 7.77);
            let ochre = smooth(0.14, 0.67, nursery + 0.28 * noise(p * 6.4));
            let color = v(0.027, 0.054, 0.008)
                .lerp(v(0.204, 0.251, 0.043), hue)
                .lerp(v(0.273, 0.158, 0.033), ochre)
                * (1. - deep * 0.21);
            for _ in 0..count {
                let root = p + u.lerp(w, self.rng.unit()) * self.rng.unit().sqrt();
                let len = self.rng.range(0.024, 0.136) * (0.58 + fertility);
                self.support.shelter(
                    self.wood,
                    root - n * 0.011,
                    root + n * 0.008 + V::Z * (0.16 * len),
                    0.027 + 0.52 * len,
                    0.72,
                );
                if len > 0.044
                    && nursery + 0.61 * noise(root * 10.47) > 0.229
                    && -root.y > len * 2.1
                {
                    self.water_star(root, n, len * 1.27, color);
                    continue;
                }
                let start = self.leaves.idx.len();
                let phase = self.rng.angle();
                let up = (V::Y * 0.57 + n * 0.82 + V::Z * 0.51).normalize_or(n);
                let side = up.any_orthonormal_vector();
                let axis = side.cross(up);
                let fine = nursery < -0.07;
                let blades = if fine { 11 } else { 7 };
                for k in 0..blades {
                    let azimuth = phase + 2.4 * k as f32;
                    let ray = side * azimuth.cos() + axis * azimuth.sin();
                    let growth = len * self.rng.range(0.41, 1.19) * if fine { 1.24 } else { 0.87 };
                    let age = k as f32 / blades as f32;
                    let ripple = phase + 1.91 * azimuth;
                    let stress = age * age;
                    let base = root - n * 0.004 + ray * growth * (0.03 + 0.09 * stress);
                    let width =
                        growth * self.rng.range(0.026, 0.099) * if fine { 0.38 } else { 1. };
                    let amber = v(0.189, 0.123, 0.029);
                    let col = color.lerp(amber, stress * 0.62) * self.rng.range(0.74, 1.46);
                    let code = RIBBON | (((ripple / TAU).fract() * 15.99) as u8) << 3;
                    let b = self.leaves.base();
                    let slices = (9.5 + 91. * growth).min(25.) as u32;
                    let across = ray.cross(up);
                    let roll = 1.82 * (azimuth * 1.72).cos() + 0.36;
                    let downstream = V::Z * (0.56 + 0.48 * ripple.sin());
                    let splay = 0.13 + 1.21 * age;
                    let mut p = base;
                    let mut side = across;
                    let mut tangent = up;
                    for j in 0..=slices {
                        let u = j as f32 / slices as f32;
                        let s = u + 0.119 * (u * std::f32::consts::PI).sin();
                        let bend = ripple + s * (8.5 + 2.93 * phase.cos());
                        let wave = bend.sin();
                        // Move along the length of the blade in the local
                        // current. Young blades stay upright while the lower
                        // leaves curl around and stream along the rock.
                        let goal = (up * (1.14 - 1.58 * s * stress)
                            + downstream * (s * s * 1.67)
                            + ray * (splay * (1.3 - s) + 0.39 * wave * s)
                            + across * (s * 0.32 * bend.cos())
                            - n * (s * s * (0.61 + 0.42 * age)))
                            .normalize_or(up);
                        if j == 0 {
                            tangent = goal;
                        } else {
                            // Elastic bending limits curvature near the
                            // turn, even where current and buoyancy cancel.
                            let step =
                                (1. + 0.374 * (u * std::f32::consts::PI).cos()) / slices as f32;
                            let ds = growth * step;
                            let limit = ds / (width * 2.67 + 0.009);
                            let lateral = goal - tangent * goal.dot(tangent);
                            let tip =
                                (tangent + lateral.clamp_length_max(limit)).normalize_or(tangent);
                            p += (tangent + tip).normalize_or(tangent) * ds;
                            tangent = tip;
                        }
                        side = (side - tangent * side.dot(tangent)).normalize_or(across);
                        let twist = s * roll + 0.24 * wave;
                        let rib = side * twist.cos() + tangent.cross(side) * twist.sin();
                        let normal = tangent.cross(rib);
                        let profile = if fine {
                            (1. - 0.746 * s).sqrt() * (1. - s.powi(6)).sqrt()
                        } else {
                            (s * std::f32::consts::PI).sin().max(0.).powf(0.61) * (0.73 + s * 0.44)
                        };
                        let pigment = col * (0.164 + 0.84 * smooth(0., 0.67, s) + 0.061 * wave);
                        for l in 0..2 {
                            let u = (l * 2) as f32 - 1.;
                            let shape = profile * (1. + 0.148 * (bend + u * azimuth).sin());
                            self.leaves.push(Vertex::new(
                                p + rib * width * shape.max(0.016) * u,
                                (normal - rib * (u * (0.36 - 0.17 * s))).normalize_or(n),
                                pigment * (1. + 0.103 * u * wave),
                                code,
                                l as f32,
                                s,
                                growth * s * s,
                            ));
                        }
                        if j < slices {
                            self.leaves.strip(b + j * 2, 2);
                        }
                    }
                }
                self.leaves.reduce(start, &[]);
            }
        }
    }
    pub fn streambed(&mut self, gravel: &mut Gravel, cover: &mut Alluvium) {
        self.rng = Rng(SEED + 7381);
        for _ in 0..740 {
            let x = self.rng.range(-3.4, 3.2);
            let z = self.rng.range(-22.8, 8.2);
            let p = v(x, self.floor(x, z), z);
            if p.y > -0.52 || self.stone.dist(p) < -0.05 || noise(p * 0.81) < -0.02 {
                continue;
            }
            let n = bed_normal(x, z);
            let r = self.rng.range(0.14, 0.64) * (0.63 + 0.55 * n.y);
            let color = v(0.053, 0.151, 0.026).lerp(v(0.214, 0.273, 0.043), self.rng.unit());
            self.pondweed(gravel, cover, p, r, color);
            for _ in 0..3 {
                let mut q = p + self.rng.dir() * self.rng.range(0.038, 0.15);
                q.y = self.floor(q.x, q.z);
                if q.y < -0.45 && self.stone.dist(q) > -0.04 {
                    let scale = self.rng.range(0.22, 0.79);
                    self.pondweed(gravel, cover, q, r * scale, color);
                }
            }
        }
        let wood = self.wood.idx.len();
        let litter = self.leaves.idx.len();
        self.snag(gravel, cover);
        gravel.shelter(self.wood, wood, self.leaves, litter);
    }
}
