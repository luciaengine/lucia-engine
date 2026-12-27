// Fern colonies growing on ledges exposed to spray.
use super::*;

struct Shelf {
    point: V,
    normal: V,
    vigor: f32,
    span: f32,
    seed: u32,
}

impl Grove<'_> {
    // Let the growing tip turn away from the cliff. Reserve room for
    // the pinnae on either side of the rachis. The first few internodes
    // follow the face normal until the blade clears the crevice.
    pub(super) fn over_lip(&self, path: &mut [V], n: V, length: f32) {
        let last = path.len() - 1;
        let mut previous = path[0];
        let mut tangent = n;
        for i in 1..=last {
            let t = i as f32 / last as f32;
            let delta = path[i] - previous;
            previous = path[i];
            let base = path[i - 1];
            let len = delta.length();
            let full = length * 0.173 * (1.07 - 0.523 * t * t) + 0.051;
            let clearance = full * smooth(0., 0.221, t);
            let mut d = tangent
                .lerp(delta.normalize_or(tangent), smooth(0., 0.234, t) * 0.82)
                .normalize_or(tangent);
            for _ in 0..4 {
                let p = base + d * len;
                let gap = clearance - self.stone.dist(p);
                if gap <= 0. {
                    break;
                }
                let out = self.stone.normal(p).normalize_or(n);
                d = (d * len + out * (1.24 * gap)).normalize_or(out);
            }
            tangent = d;
            path[i] = base + d * len;
        }
    }

    /// Rank cracks on the two walls by moisture and exposure to mist.
    /// A mature rhizome occupies a whole crevice. Small trailing shoots
    /// take the gaps where a larger fan cannot establish itself.
    pub fn spray_garden(&mut self, count: usize) {
        let center = crate::hydraulics::IMPACT;
        let mut sites = Vec::new();
        for vert in &self.wood.verts[..count] {
            let p = vert.pos();
            if !(-25.52..-17.24).contains(&p.z)
                || !(-4.18..2.62).contains(&p.x)
                || !(0.93..6.26).contains(&p.y)
            {
                continue;
            }
            let n = vert.norm().normalize_or(V::Y);
            let across = (p.x - center.x).abs();
            let plume = v(center.x, p.y.min(4.5), center.z);
            let damp = vert.tint[1] as f32 / 255.;
            let wind = (plume - p + v(0., 0.35, 1.58)).normalize_or(V::Y);
            let face = smooth(-0.2, 0.64, n.dot(wind));
            let clearance = across + 0.22 * (p.z - center.z).max(0.) - 0.725;
            if face < 0.043 || n.y < -0.46 || clearance < 0.142 || damp < 0.145 {
                continue;
            }
            let mist = smooth(6.43, 1.13, p.distance(plume));
            let rise = smooth(0.94, 2.38, p.y) * smooth(6.26, 4.87, p.y);
            let bank = if p.x > center.x { 1. } else { 0.64 };
            let runoff = smooth(0.187, 0.611, damp);
            let sap = (0.32 + 0.68 * runoff) * (0.35 + 0.65 * face) * (0.24 + 0.76 * mist);
            let fertility = rise * bank * sap * (0.78 + 0.557 * noise(p * 1.1));
            let cell = (p * 13.).round().as_ivec3();
            let seed = SEED
                .wrapping_add(781_071)
                .wrapping_add((cell.x + 73 * cell.y + 47971 * cell.z) as u32);
            let mut rng = Rng(seed);
            let vigor = fertility * rng.range(0.27, 1.);
            if vigor < 0.087 {
                continue;
            }
            let span = (rng.range(0.315, 0.917) * (0.63 + sap * 0.62)).min(clearance * 0.74);
            if span > 0.19 {
                sites.push(Shelf {
                    point: p,
                    normal: n,
                    vigor,
                    span,
                    seed: rng.0,
                });
            }
        }
        sites.sort_unstable_by(|a, b| b.vigor.total_cmp(&a.vigor));
        let mut growing: Vec<(V, f32)> = Vec::new();
        let mut trailing: Vec<V> = Vec::new();
        for shelf in sites {
            let Shelf {
                point,
                normal,
                vigor,
                span,
                seed,
            } = shelf;
            if growing
                .iter()
                .any(|&(p, r)| point.distance_squared(p) < (r + span * 0.232).powi(2))
            {
                continue;
            }
            let n = normal;
            let root = self.anchor(point);
            if self.stone.dist(root + n * 0.183) < 0.046 || self.washed_out(root) {
                continue;
            }
            growing.push((root, 0.143 + span * 0.285));
            let spread = span * (1.09 + 0.29 * smooth(-1., 0.68, root.x));
            self.rng.0 = seed;
            let form = self.rng.unit();
            if form < 0.68 {
                let count = (5. + (vigor * 9.).min(5.)) as u32;
                let hang = self.rng.range(0.572, 1.) * (0.28 + 0.72 * smooth(0.93, -0.23, n.y));
                self.fern_fan(root, n, spread, count, hang, false);
            } else if form < 0.87 {
                self.birdsnest(root, n, spread * 0.86, true);
            } else {
                let len = (span * self.rng.range(1.62, 2.883)).min(root.y - 0.64);
                self.strand(root, len, span * 0.016, true);
            }
            if root.y > 2.66
                && root.x > -0.718
                && n.y > -0.19
                && trailing.iter().all(|p| root.distance_squared(*p) > 0.646)
            {
                trailing.push(root);
                self.hanging_shoots(root, n, spread);
            }
        }
    }

    // At the edge of a shelf, creeping shoots run out of support.
    // Leaf pairs open to alternating sides of the hanging stem.
    fn hanging_shoots(&mut self, root: V, n: V, spread: f32) {
        let heading = n.with_y(0.).normalize_or(V::Z);
        let side = V::Y.cross(heading);
        let count = 3 + (self.rng.unit() * 3.) as u32;
        let vigor = (0.54 + 0.78 * spread).min(1.38);
        let base = self.green(0.315) * v(0.583, 0.778, 0.697);
        for i in 0..count {
            let rank = i as f32 / (count - 1) as f32 - 0.5;
            let out = (heading * self.rng.range(0.31, 1.) + side * rank * 2.08).normalize();
            let span = self.rng.range(0.65, 2.079) * vigor;
            let radius = self.rng.range(0.0026, 0.0058) * vigor;
            let reach = self.rng.range(0.23, 0.543) * vigor;
            let phase = self.rng.angle();
            let steps = (span * 21.).ceil() as usize;
            let mut path = Vec::with_capacity(steps + 1);
            for j in 0..=steps {
                let t = j as f32 / steps as f32;
                let stem = reach * (1. - (-6.19 * t).exp()) * out;
                let curl =
                    t * (side * 0.058 * (t * 8. + phase).sin() + 0.028 * dir(t * 24. - phase));
                let sag = V::Y * (0.113 * (t * 5.2).sin() - span * t.powf(1.14));
                path.push(root + stem + curl + sag);
            }
            self.drape(&mut path, radius, out);
            // Tips clear of the cliff are swept out in the air column.
            for (j, p) in path.iter_mut().enumerate().skip(1) {
                let t = j as f32 / steps as f32;
                let free = smooth(0.051, 0.371, self.stone.dist(*p)) * smooth(0., 0.41, t);
                *p +=
                    free * (side * 0.117 * (8.2 * t + phase).sin() + 0.041 * dir(phase + 18. * t));
            }
            self.cane(&path, radius, radius * 0.28, BARK * 0.61 + STEM * 0.34, 4);
            let mature = self.rng.range(0.071, 0.134) * vigor;
            let tilt = self.rng.angle();
            let turn = self.rng.range(2.382, 3.376);
            for j in 1..steps {
                if self.rng.unit() < 0.264 {
                    continue;
                }
                let p = path[j].lerp(path[j + 1], self.rng.unit() * 0.661);
                let t = j as f32 / steps as f32;
                let along = (path[j + 1] - path[j - 1]).normalize_or(-V::Y);
                let u = along.cross(heading).normalize_or(side);
                let v = u.cross(along);
                let angle = tilt
                    + turn * j as f32
                    + 0.584 * (phase + 8. * t).cos()
                    + self.rng.range(-0.49, 0.49);
                let radial = u * angle.cos() + v * angle.sin();
                let l = mature * self.rng.range(0.732, 1.14) * (1. - 0.563 * smooth(0.746, 1., t));
                let mut d = radial * 0.94 + along * 0.268 - V::Y * self.rng.range(-0.14, 1.17);
                let brush = self.stone.dist(p);
                if brush < l + 0.06 {
                    let normal = self.stone.normal(p);
                    d += normal * (0.78 - d.dot(normal)).max(0.);
                }
                let axis = d.normalize_or(radial);
                let width = self.rng.range(0.185, 0.306) * l;
                let dye = base * self.rng.range(0.586, 1.37) * (0.719 + 0.51 * t);
                let r = p + (axis + V::Y * 0.38) * l * 0.24;
                let twist = self.rng.range(-0.817, 0.91);
                let first = self.leaves.verts.len();
                self.leaf(r, axis * l, width, l * 0.196, twist, dye, LEAF, 5);
                let petiole = r + self.clear_blade(first, l);
                self.cane(&[p, petiole], l * 0.013, l * 0.0071, dye * 0.83, 3);
                if brush > 0.253 && self.rng.unit() < 0.159 && t < 0.815 {
                    self.tendril(p, axis, l, dye);
                }
            }
        }
    }

    fn tendril(&mut self, p: V, out: V, len: f32, dye: V) {
        let side = V::Y.cross(out).normalize_or(V::Z);
        let phase = self.rng.angle();
        let arm = out.with_y(0.21).normalize_or(out);
        let reach = len * self.rng.range(1.7, 3.8);
        let step = |t: f32| {
            p + reach
                * (arm * (t - 0.418 * t * t) + side * (0.113 * t * (5.33 * t + phase).sin())
                    - V::Y * (0.821 * t * t))
        };
        let mut path: Vec<_> = (0..=9).map(|k| step(k as f32 / 9.)).collect();
        if path.iter().any(|q| self.stone.dist(*q) < 0.082) {
            self.drape(&mut path, len * 0.018, arm);
        }
        self.cane(&path, len * 0.018, len * 0.004, STEM * 0.62, 3);
        for k in 1..9 {
            let t = k as f32 / 9.;
            let along = (path[k + 1] - path[k - 1]).normalize_or(out);
            let radial = side * if k % 2 == 0 { 1. } else { -1. };
            let axis = (along * 0.66 + radial - V::Y * t).normalize_or(along);
            let width = axis.cross(V::Y).normalize_or(out);
            let size = len * self.rng.range(0.487, 0.993) * (1. - 0.45 * t);
            let start = self.leaves.verts.len();
            self.blade(
                path[k],
                axis * size,
                width * (size * 0.211),
                V::Y * size * 0.154,
                dye * 1.17,
                PINNA,
                size * 0.43,
            );
            if self.stone.dist(path[k]) < size + 0.052 {
                let slip = self.clear_blade(start, size);
                if slip.length() > 0.0007 {
                    self.cane(&[path[k], path[k] + slip], 0.00088, 0.00038, dye, 3);
                }
            }
        }
    }

    fn washed_out(&self, p: V) -> bool {
        let upstream = crate::hydraulics::BRINK.z - p.z;
        upstream > -0.4 && (p.x - crate::hydraulics::feeder_axis(upstream)).abs() < 0.86
    }
}
