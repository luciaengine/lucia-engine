//! Aerial roots and climbing vines share a flexible stem. A stem hangs
//! freely beyond an overhang and bears on any shelves along its descent.
use super::*;

impl Grove<'_> {
    pub(super) fn drape(&self, path: &mut [V], radius: f32, axis: V) {
        let last = path.len() - 1;
        let mut bias = axis;
        let mut joints = Vec::with_capacity(last);
        let mut prev = path[0];
        for i in 1..=last {
            let free = path[i] - prev;
            prev = path[i];
            let ds = free.length();
            let rest = radius * mix(1., 0.18, i as f32 / last as f32);
            let mut p = path[i - 1] + free;
            for _ in 0..4 {
                let d = self.stone.dist(p);
                if d >= rest + 0.012 {
                    break;
                }
                let n = self.stone.normal(p);
                // On an upward-facing shelf gravity alone supplies no
                // tangent. Retain the heading from the last contact.
                let slide = free - n * free.dot(n).min(0.) + bias * ds * 0.17;
                let step = slide.normalize_or(axis) * ds;
                bias = step.with_y(0.).normalize_or(bias);
                let slip = path[i - 1] + step;
                p = slip + n * (rest + 0.013 - d - n.dot(slip - p)).max(0.);
            }
            // Resolve the relief once per joint. Subsequent iterations
            // use the contact plane, so a strand stays on the same side
            // of a sharp arris as it tightens around it.
            let (n, limit) = if self.stone.dist(p) < 0.103 {
                let n = self.stone.normal(p);
                let at = self
                    .support
                    .probe(self.wood, p, n)
                    .unwrap_or(p - n * self.stone.dist(p));
                (n, n.dot(at) + rest + 0.002)
            } else {
                (V::ZERO, 0.)
            };
            p += n * (limit - p.dot(n)).max(0.);
            path[i] = p;
            joints.push((ds, n, limit));
        }
        // Inextensible links, fixed root. Alternating the sweep direction
        // pulls a free tip back under the last point of support.
        for sweep in 0..12 {
            for j in 0..last {
                let i = if sweep % 2 == 0 { last - j } else { 1 + j };
                let (ds, n, limit) = joints[i - 1];
                let mid = (path[i - 1] + path[(i + 1).min(last)]) * 0.5;
                let mut p = path[i];
                if i < last {
                    p = p.lerp(mid, 0.27);
                }
                let delta = p - path[i - 1];
                let correction = delta.normalize_or_zero() * (delta.length() - ds);
                if i > 1 {
                    path[i - 1] += correction * 0.5;
                    p -= correction * 0.5;
                } else {
                    p -= correction;
                }
                path[i] = p + n * (limit - p.dot(n)).max(0.);
            }
        }
        for (&(ds, n, limit), p) in joints.iter().zip(&mut path[1..]) {
            *p += n * (limit - p.dot(n)).clamp(0., ds);
            let d = self.stone.dist(*p);
            if d < radius + 0.045 {
                let face = self.stone.normal(*p);
                let depth = self
                    .support
                    .probe(self.wood, *p, face)
                    .map_or(d, |hit| (*p - hit).dot(face));
                let clearance = if n == V::ZERO {
                    0.003
                } else {
                    (limit - p.dot(n) + radius * 0.52).max(0.004)
                };
                *p += face * (clearance - depth).clamp(0., ds);
            }
        }
    }

    // A clinging fig develops a paler, less woody skin on the fine
    // hanging roots. The newest rootlets wrap the parent at first,
    // then hang free in the gap between the stem and the cliff.
    pub(super) fn adventitious(&mut self, path: &[V], radius: f32, phase: f32, vine: bool) {
        let start = self.wood.verts.len();
        let sand = v(0.253, 0.166, 0.087);
        let umber = v(0.117, 0.069, 0.034);
        let light = (1. + (phase * 3.47).sin()) * 0.49;
        let color = if vine {
            BARK
        } else {
            umber.lerp(sand, 0.24 + light * 0.76)
        };
        let tip = if vine { 0.243 } else { 0.081 };
        self.cane(path, radius, tip * radius, color, 6);
        for (i, ring) in self.wood.verts[start..]
            .as_chunks_mut::<6>()
            .0
            .iter_mut()
            .enumerate()
        {
            let t = i as f32 / (path.len() - 1) as f32;
            let p = path[i];
            let fresh = smooth(0.734, 1., t);
            let pale = 0.41 * fresh * (0.5 + 0.5 * light);
            let tint = color.lerp(v(0.381, 0.237, 0.112), pale) * (1. + 0.412 * noise(p * 6.19));
            let sun = 0.21 * (i as f32 * 0.47 + phase);
            for (j, v) in ring.iter_mut().enumerate() {
                let ridges = (j as f32 * 2.0944 + sun).sin();
                let fold = 1. + 0.23 * noise(p * 21.62) + 0.117 * ridges;
                let ray = v.pos() - p;
                *v = Vertex::plain(
                    p + ray * fold,
                    v.norm(),
                    tint * (0.91 + 0.09 * ridges),
                    AERIAL,
                );
            }
        }
        let length = path[0].distance(*path.last().unwrap());
        if length < 0.44 || radius < 0.004 {
            return;
        }
        let mut rng = Rng(phase.to_bits() ^ SEED);
        for (i, ab) in path.windows(2).enumerate().step_by(2) {
            let p = ab[0];
            let t = i as f32 / (path.len() - 1) as f32;
            let r = radius * mix(1., tip, t);
            if self.stone.dist(p) < r * 2.8 {
                self.support.shelter(
                    self.wood,
                    p,
                    path[(i + 2).min(path.len() - 1)],
                    r * 2.71,
                    0.36,
                );
            }
            if rng.unit() > 0.137 || p.y < 0.1 || p.y > 5.87 || self.stone.dist(p) < 0.029 {
                continue;
            }
            let spin = rng.angle();
            let sign = if rng.unit() < 0.5 { -1. } else { 1. };
            let count = if rng.unit() < 0.31 { 3 } else { 1 };
            for j in 0..count {
                let h = spin + sign * j as f32 * 0.589;
                let size = rng.range(0.091, 0.409) * mix(1., 0.46, t);
                let lean = rng.range(0.19, 0.78);
                let w = rng.range(0.156, 0.448) * r;
                let mut root = vec![p];
                for k in 1..=13 {
                    let u = k as f32 / 13.;
                    let angle = h + u * 3.18 * sign;
                    let turn = (1. - (-u * 3.37).exp()) * r;
                    let reach = size * u * (1.08 - u * 0.824);
                    let d = dir(angle) * turn
                        + dir(angle * 0.67 + 2.01) * reach * lean
                        + dir(spin + u * 9.468) * (reach * 0.061);
                    let point = p + d - V::Y * (size * u * (0.56 + 0.44 * u));
                    if self.stone.dist(point) < -0.007 {
                        break;
                    }
                    root.push(point);
                }
                if root.len() > 2 {
                    let first = self.wood.verts.len();
                    self.cane(
                        &root,
                        w,
                        0.00026,
                        color.lerp(sand, 0.39 + 0.18 * j as f32),
                        4,
                    );
                    for v in &mut self.wood.verts[first..] {
                        v.tint[3] = AERIAL;
                    }
                }
            }
        }
    }

    pub(super) fn clear_blade(&mut self, first: usize, l: f32) -> V {
        // Flex the stalk if a shoulder touches a wrinkle or
        // if the tip would disappear into a lower shelf.
        let mut slip = V::ZERO;
        let blade = &mut self.leaves.verts[first..];
        let mist = blade[0].pos().z < -17.;
        for _ in 0..if mist { 3 } else { 1 } {
            let start = slip;
            for v in blade
                .iter()
                .filter(|v| v.uv[0] == 0 || v.uv[0] == 65535 || v.uv[1] == 65535)
            {
                let q = v.pos() + slip;
                let d = self.stone.dist(q);
                if d > if mist { 0.083 } else { 0.043 } {
                    continue;
                }
                let normal = self.stone.normal(q);
                let depth = self
                    .support
                    .probe(self.wood, q, normal)
                    .map_or(d, |hit| (q - hit).dot(normal));
                slip += normal * (0.006 - depth).max(0.);
            }
            if (slip - start).length_squared() < 4e-8 {
                break;
            }
        }
        let shift = slip.clamp_length_max(0.67 * l);
        for v in blade {
            v.p = (v.pos() + shift).to_array();
        }
        shift
    }

    pub(super) fn strand(&mut self, root: V, len: f32, r: f32, ivy: bool) {
        let n = (len * 9.).ceil().max(3.) as usize;
        let near = root.x.abs() < 5.8 && root.z.abs() < 26. && root.y - len < 7.9;
        // A seed in the buried portion of a tree cannot develop a shoot.
        // Still draw its traits so neighbours keep their individual forms.
        let viable = !near || self.stone.dist(root) > -0.084;
        let dry = crate::geology::bluff(root);
        let len = len * (1. - dry * if ivy { 0.496 } else { 0.278 });
        let r = r * (1. - 0.376 * dry);
        let r = if near {
            r * if ivy {
                0.67
            } else {
                0.514 + 0.114 * (root.z * 3.4).sin()
            }
        } else {
            r
        };
        let step = if near { 3 } else { 1 };
        let mut path = Vec::with_capacity(n * step + 1);
        let phase = self.rng.angle();
        let direction = self.rng.dir();
        for j in 0..=n * step {
            let u = j as f32 / (n * step) as f32;
            let p = root - V::Y * len * u
                + direction * (u * 0.15 + (u * len * 6. + phase).sin() * u * 0.042)
                + dir(phase + u * len * 5.) * r * 2. * smooth(0., 0.12, u);
            let curl = smooth(0., 0.263, u) * dry;
            let sway =
                dir(phase + 2.63 * u * len) * 0.024 + dir(phase * 1.87 + u * len * 16.36) * 0.009;
            path.push(p + curl * sway);
        }
        if viable && near && path.iter().any(|&p| self.stone.dist(p) < 0.18) {
            self.drape(&mut path, r, direction);
        }
        if ivy {
            for j in 1..=n {
                if self.rng.unit() >= 0.83 {
                    continue;
                }
                let p = path[j * step];
                let mut out = dir(j as f32 * 2.52 + phase);
                let u = j as f32 / n as f32;
                let l = self.rng.range(0.062, 0.169)
                    * (1. - 0.374 * smooth(0.79, 1., u))
                    * (1. - 0.51 * dry);
                let c = self.green(0.479 + 0.23 * u) * self.rng.range(0.57, 1.19);
                if !viable {
                    self.rng.angle();
                    continue;
                }
                let angle = phase + 1.328 * j as f32;
                let mut petiole = p + (out * 0.28 + V::Y * 0.084) * l;
                let mut blade = (out * 0.73 - V::Y * (0.75 + 0.22 * angle.sin())) * l;
                if near && self.stone.dist(p) < l * 1.6 {
                    // Two ranks of leaves spread across the wall. The
                    // stalk stands the shoulder clear of the bark and
                    // tips the blade towards the available light.
                    let n = self.stone.normal(p).normalize_or(out);
                    let side = V::Y.cross(n).normalize_or(out);
                    let rank = if j % 2 == 0 { 1. } else { -1. };
                    let heading =
                        (side * rank * (0.78 + 0.29 * angle.cos()) + n * 0.58 + out * 0.17)
                            .normalize_or(n);
                    let weight = smooth(1.43, 0.24, self.stone.dist(p) / l);
                    out = out.lerp(heading, weight).normalize_or(heading);
                    petiole = p + (out * 0.321 + n * (0.23 * weight) + V::Y * 0.075) * l;
                    blade = (out * 0.61 - V::Y * (0.74 + 0.22 * angle.sin())) * l;
                    for t in [0.35, 0.7, 1.] {
                        let q = petiole + blade * t;
                        let d = self.stone.dist(q);
                        let gap = l * (0.534 - 0.364 * t);
                        if d < gap {
                            blade += self.stone.normal(q) * ((gap - d) / t).min(0.42 * l);
                        }
                    }
                    blade = blade.clamp_length_max(1.27 * l);
                }
                let first = self.leaves.base() as usize;
                self.leaf(
                    petiole,
                    blade,
                    l * (0.333 + 0.054 * angle.cos()),
                    l * (0.101 + 0.061 * angle.cos()),
                    0.68 * angle.sin() - 0.207,
                    c,
                    LEAF,
                    5,
                );
                if near && self.stone.dist(p) < l * 1.72 {
                    petiole += self.clear_blade(first, l);
                }
                self.cane(
                    &[p, p.lerp(petiole, 0.6) + V::Y * 0.046 * l, petiole],
                    l * 0.014,
                    l * 0.007,
                    STEM,
                    4,
                );
            }
        }
        if viable && near {
            self.adventitious(&path, r, phase, ivy);
        } else if viable {
            self.cane(&path, r, r * 0.18, BARK * 0.81, 4);
        }
    }
}

#[test]
fn vine_clears_the_overhang_without_detaching() {
    let stone = &crate::tests::WORLD;
    let mut rock = Mesh::default();
    stone.mesh(&mut rock);
    stone.refine(&mut rock);
    let support = crate::support::Support::new(&rock);
    let soil = crate::geology::soil(&mut rock);
    let mut leaves = Mesh::default();
    let grove = Grove::new(stone, &mut rock, &mut leaves, soil, &support);
    let root = grove.anchor(v(-2.08, 3.419, -5.26));
    let mut chain: Vec<_> = (0..=48).map(|i| root - V::Y * (0.034 * i as f32)).collect();
    assert!(chain.iter().any(|&p| stone.dist(p) < -0.024));
    grove.drape(&mut chain, 0.009, V::X);
    assert_eq!(chain[0], root);
    let length: f32 = chain.windows(2).map(|s| s[0].distance(s[1])).sum();
    assert!(
        (1.44..1.88).contains(&length),
        "stretched to {length} metres"
    );
    for &p in chain.iter().skip(1) {
        let n = stone.normal(p);
        let gap = support
            .probe(grove.wood, p, n)
            .map_or_else(|| stone.dist(p), |q| (p - q).dot(n));
        assert!(
            p.is_finite() && gap > -0.003,
            "penetration at {p}, clearance {gap}"
        );
    }
}
