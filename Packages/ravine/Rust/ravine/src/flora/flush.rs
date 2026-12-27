//! A second flush on the evergreen trees. New shoots form at nodes
//! on an older axis, with plagiotropic fans along the limbs and upright
//! sprays near the tips. Exposure limits extension on the windward rim.
use super::*;

pub(super) struct Bud {
    pub base: V,
    pub joint: V,
    pub apex: V,
    pub size: f32,
    pub order: u32,
}

// Clearance measured along the solar direction. A few small breaks in
// the crown let light reach the sand below the arch and the plunge pool.
fn skylight(p: V) -> f32 {
    let x = p.x + 0.234 * p.y;
    let z = p.z + 0.384 * p.y;
    let hole = |a: f32, b: f32, rx: f32, rz: f32| {
        let q = ((x - a) / rx).powi(2) + ((z - b) / rz).powi(2);
        smooth(1.38, 0.317, q)
    };
    hole(2.44, -7.984, 1.53, 2.38)
        .max(hole(3.017, -6.79, 1.32, 1.942))
        .max(hole(3.49, -3.067, 1.076, 0.952))
        .max(hole(-1.06, -1.47, 0.614, 0.756))
        .max(hole(1.624, 6.311, 1.609, 1.248))
        .max(hole(1.364, 12.722, 1.832, 4.356))
        .max(hole(1.57, 16., 1.47, 3.319))
        .max(hole(-0.2, -13.21, 1.21, 1.837) * 0.647)
}

impl Grove<'_> {
    pub fn flush(&mut self) {
        let mut seeds = Rng(SEED + 830572);
        let mut tips = Rng(SEED + 8627);
        for bud in std::mem::take(&mut self.buds) {
            let p = bud.apex;
            if p.y < 4.2 || p.x.abs() > 8.3 || p.z < -29.8 || p.z > 14.83 {
                continue;
            }
            let windward = smooth(-8.74, -14.53, p.z) * smooth(-28.84, -22.6, p.z);
            let across = 0.51 + 0.336 * noise(p * 0.976) + 0.216 * noise(p * 2.35);
            let light = skylight(p);
            self.rng = Rng(seeds.0 ^ 0x79102eb3);
            self.lateral_shoots(&bud, light);
            if p.y > 5.841
                && p.z < -7.21
                && p.z > -25.76
                && p.x.abs() < 6.7
                && tips.unit() < (0.147 + 0.619 * windward + 0.116 * across + 0.24 * light)
            {
                self.rng = Rng(tips.0 ^ 0x7955abcd);
                self.sun_leaves(&bud, light, windward);
            }
            let density = (0.294 + 0.653 * windward + 0.321 * across) * (1. - 0.872 * light);
            let vigor = smooth(3.9, 6.36, p.y) * (0.57 + 0.57 * across);
            if seeds.unit() > density * vigor {
                continue;
            }
            self.rng = Rng(seeds.0 ^ 0x7773621);
            let color = self.green(seeds.range(0.23, 0.913)) * seeds.range(0.647, 0.952);
            let aim = (bud.apex - bud.joint).normalize_or(V::Y);
            let growth = (0.963 + 0.57 * windward) * (1. - 0.588 * light);
            let size = bud.size * growth * seeds.range(0.841, 1.113);
            let angle = seeds.angle();
            let side = aim.cross(V::Y).normalize_or(V::X);
            if bud.order == 0 {
                let fans = (seeds.range(1.76, 3.16) + 1.62 * windward) as usize;
                for i in 0..fans {
                    let t = i as f32 / fans as f32;
                    let bearing = dir(angle + i as f32 * 2.3999631);
                    let slope = seeds.range(-0.406, 0.617);
                    let d = aim * (0.597 + 0.527 * t) + bearing + V::Y * slope;
                    let len = size * seeds.range(1.214, 2.039);
                    self.sprig(bud.apex, d.normalize_or(aim), len, size, color);
                }
            } else {
                // Latent buds on the underside of an open limb become
                // spreading laterals. Each one terminates in a leaf fan.
                for root in [bud.joint, bud.apex] {
                    let mut points = vec![root];
                    let sign = if root == bud.joint { -1. } else { 1. };
                    let mut d = (side * sign
                        + aim * 0.33
                        + dir(angle) * 0.431
                        + V::Y * seeds.range(-0.371, 0.23))
                    .normalize_or(aim);
                    let length =
                        size * seeds.range(2.037, 3.926) * if bud.order > 1 { 1.43 } else { 1. };
                    let count = seeds.range(5., 9.) as usize;
                    for k in 0..count {
                        let t = (k + 1) as f32 / count as f32;
                        let lean = V::Y * (0.017 + 0.173 * t) + seeds.ball() * 0.187;
                        d = (d + lean).normalize_or(aim);
                        let q = points[k] + d * (length / count as f32);
                        points.push(q);
                        if k > 0 {
                            let outward = dir(angle + k as f32 * 2.3999631);
                            let delta =
                                outward + d * (0.36 + t * 0.72) + V::Y * seeds.range(-0.51, 0.461);
                            self.sprig(
                                q,
                                delta.normalize_or(d),
                                size * seeds.range(0.85, 1.711),
                                size * 0.897,
                                color,
                            );
                        }
                    }
                    self.limb(&points, length * 0.0167, 0.0023, BARK * 0.726, 5);
                }
            }
        }
    }

    // Retained axillary buds sprout along exposed leaders. A lateral
    // starts in the collar, bends away from the previous internode and
    // turns back towards an opening. Narrow leaves present a small
    // cross section to the sun at the rim of a light well.
    fn lateral_shoots(&mut self, bud: &Bud, light: f32) {
        let p = bud.apex;
        let delta = p - bud.joint;
        let ridge = smooth(-6.34, -10.9, p.z) * smooth(-24.57, -20.71, p.z);
        let edge = smooth(5.3, 2.4, p.x.abs()) * smooth(6.6, 8.2, p.y) * smooth(16.1, 13.4, p.y);
        let vigor = ridge * edge * smooth(0.081, 0.312, delta.length());
        if vigor < 0.021 {
            return;
        }
        let phase = self.rng.angle();
        let sun = v(-0.234, 1., -0.384).normalize();
        let along = delta.normalize_or(V::Y);
        let wide = along
            .cross(sun)
            .normalize_or(along.any_orthonormal_vector());
        let out = wide.cross(along);
        // Long, widely spaced nodes on mature leaders leave larger
        // openings. Laterals occupy that space before increasing the
        // number of leaves on each twig.
        let span = delta.length() + bud.joint.distance(bud.base);
        let extension = smooth(0.39, 1.31, span) * smooth(8.57, 11.06, p.y);
        let power = if bud.order > 0 {
            1.
        } else {
            0.411 + 0.539 * extension
        };
        let rate = power * vigor * (1. - 0.69 * light);
        if self.rng.unit() > rate {
            return;
        }
        let reach = bud.size * (0.877 + 0.429 * power) + extension * span.min(2.44) * 0.064;
        let extent = reach.min(0.378) * (1. - 0.612 * light);
        let shade = self.rng.range(0.497, 0.984);
        let pigment = self.green(shade) * self.rng.range(0.571, 0.893);
        let num = if extension > 0.651 {
            5
        } else if extension > 0.321 || bud.order > 0 {
            3
        } else {
            2
        };
        for j in 0..num {
            // Start the quarter-point shoots at the same nodes
            // that support the first flush of leaves.
            let base = match j {
                1 => bud.joint,
                2 if bud.order == 0 => bud.joint.lerp(p, 0.61),
                3 if bud.order == 0 => bud.base.lerp(bud.joint, 0.5),
                3 => bud.joint.lerp(p, 0.15),
                _ => p,
            };
            let angle = phase + 2.399963 * j as f32;
            let dir = wide * angle.cos() + out * angle.sin();
            let altitude = self.rng.range(-0.573, 0.187);
            let start =
                (along * self.rng.range(0.24, 0.943) + dir + sun * altitude).normalize_or(dir);
            let nodes = 6;
            let len = extent * self.rng.range(1.11, 2.39);
            let mut segment = [base; 7];
            let mut d = start;
            let mut twist = angle;
            for k in 1..=nodes {
                let t = k as f32 / nodes as f32;
                let tip = segment[k - 1] + d * (len / nodes as f32);
                segment[k] = tip;
                d = (d + sun * (0.061 + t * 0.153 + 0.17 * light) + self.rng.ball() * 0.163)
                    .normalize_or(d);
                if k % 2 != 0 && (k < 3 || extension < 0.593) {
                    continue;
                }
                let hand = d.cross(sun).normalize_or(wide);
                let lateral = hand * twist.sin() + sun * twist.cos();
                let aim = (d * (0.276 + t) + lateral * (0.87 - 0.36 * t) + sun * light * 0.482)
                    .normalize_or(d);
                twist += self.rng.range(2.56, 3.271);
                let span = extent.min(0.321) * self.rng.range(0.476, 0.854);
                let tint = pigment * self.rng.range(0.821, 1.28);
                self.sprig(tip, aim, span * 1.82, span, tint);
            }
            self.cane(&segment, len * 0.0163, 0.0016, BARK * 0.631, 4);
        }
    }

    // The highest twigs around the light wells carry narrow alternating
    // leaflets. Their rachis leans toward the sky, so light can still
    // pass between adjacent fans to the water below.
    fn sun_leaves(&mut self, bud: &Bud, light: f32, windward: f32) {
        let axis = (bud.apex - bud.joint).normalize_or(V::Y);
        let sun = v(-0.234, 1., -0.384).normalize();
        let phase = self.rng.angle();
        let count = (2.76 + 1.79 * windward + self.rng.unit()) as usize;
        let size = bud.size * (0.6 + 0.38 * windward) * (1. - 0.49 * light);
        let amber = self.rng.unit();
        let age = self.rng.range(0.269, 0.968);
        let color = self
            .green(age)
            .lerp(v(0.331, 0.174, 0.031), 0.24 * amber.powi(3));
        for j in 0..count {
            let age = j as f32 / count as f32;
            let radial = dir(phase + j as f32 * 2.399963);
            let d = axis * (0.493 + 0.731 * age)
                + radial * (1.07 - 0.492 * light)
                + sun * (light * 0.973 + self.rng.range(-0.376, 0.458));
            let ray = d.normalize_or(axis);
            let side = ray.cross(sun).normalize_or(ray.any_orthonormal_vector());
            let up = side.cross(ray);
            let length = size * self.rng.range(1.51, 2.597);
            let down = self.rng.range(-0.168, 0.27);
            let base = if j % 3 == 1 { bud.joint } else { bud.apex };
            let mut path = vec![base];
            let nodes = self.rng.range(8., 13.) as usize;
            let sway = self.rng.range(-0.201, 0.186);
            for k in 1..=nodes {
                let t = k as f32 / nodes as f32;
                let tip =
                    base + length * (t * ray + t * (1. - t) * (sway * side + up * (0.614 + down)));
                path.push(tip);
                if k == 1 {
                    continue;
                }
                let hand = if k % 2 == 1 { -1. } else { 1. };
                let out = (ray * (0.43 + 0.76 * t)
                    + up * (down * (1. - t) + 0.478 * (1. - 2. * t))
                    + side * (hand * (1.096 - 0.42 * t)))
                    .normalize_or(ray);
                let width = out.cross(up).normalize_or(side);
                let span = size * self.rng.range(0.584, 0.839) * (1. - 0.36 * t * t);
                let fold = up * self.rng.range(0.044, 0.189) + width * (0.094 * sway);
                let c = color * (0.747 + 0.37 * t) * self.rng.range(0.847, 1.161);
                self.blade(
                    tip,
                    out * span,
                    width * (span * 0.184),
                    fold * span,
                    c,
                    LEAF,
                    span,
                );
            }
            self.cane(&path, length * 0.0071, 0.00057, STEM, 3);
        }
    }

    fn sprig(&mut self, base: V, direction: V, length: f32, span: f32, color: V) {
        let mut d = direction;
        let mut path = vec![base];
        let count = self.rng.range(7., 13.) as usize;
        let mut across = d.cross(V::Y).normalize_or(V::X);
        let phase = self.rng.angle();
        let incline = self.rng.range(-0.25, 0.435);
        let droop = self.rng.range(-0.687, 0.147);
        let tissue = color.lerp(LIME, 0.11 * self.rng.unit());
        let broad = self.rng.range(0.14, 0.297);
        let mut spin = phase;
        for i in 1..=count {
            let u = i as f32 / count as f32;
            let turn = across * (0.069 * (u * 7.61 + phase).cos());
            d = (d + turn + V::Y * ((incline + droop * u) * 0.254) + self.rng.ball() * 0.044)
                .normalize_or(direction);
            across = (across - d * d.dot(across)).normalize_or(direction.any_orthonormal_vector());
            let p = path[i - 1] + d * (length / count as f32);
            path.push(p);
            if i == 1 && count > 8 {
                continue;
            }
            spin += self.rng.range(2.633, 3.371);
            let rising = V::Y * (0.397 * spin.sin() + self.rng.range(-0.59, 0.36));
            let out = d * (0.302 + 0.861 * u) + across * spin.cos() + rising;
            let out = out.normalize_or(d);
            let side = out
                .cross(V::Y + across * (0.41 * phase.cos()))
                .normalize_or(across);
            let size = span * self.rng.range(0.561, 0.962) * (0.853 + 0.27 * (3.92 * u).sin());
            let tip = side * (size * broad * self.rng.range(0.85, 1.084));
            let bend = (V::Y * self.rng.range(0.076, 0.195) + side * (0.073 * spin.sin())) * size;
            let pigment = tissue * self.rng.range(0.68, 1.263) * (0.79 + 0.39 * u);
            self.blade(p, out * size, tip, bend, pigment, LEAF, size * 1.193);
        }
        let r = (length * 0.011).clamp(0.0016, 0.0058);
        self.cane(&path, r, 0.00072, BARK.lerp(STEM, 0.431), 3);
    }
}
