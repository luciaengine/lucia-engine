//! A fan of compound fronds. Sample each rachis by arc length. Every
//! opposing pair grows from the same ring, twisted about the local
//! tangent. The secondary veins support deeply lobed, folded pinnae.
use super::*;

struct Frond {
    root: V,
    forward: V,
    age: f32,
    size: f32,
    hanging: f32,
    pigment: V,
    code: u8,
}

#[derive(Clone, Copy)]
struct Rib {
    point: V,
    axis: V,
    up: V,
    side: V,
    bend: f32,
}

impl Grove<'_> {
    pub(super) fn tree_fern(&mut self, p: V, n: V, radius: f32, hanging: f32) {
        let outward = (n - V::Y * n.y).normalize_or(self.rng.dir());
        let side = outward.cross(V::Y);
        let seed = self.rng.angle();
        let base = self.rng.range(0.06, 0.82);
        let green = v(0.034, 0.122, 0.028).lerp(v(0.167, 0.277, 0.048), base);
        let size = radius.min(0.361 + p.y * 0.91);
        let plant = p + n * (size * 0.061);
        self.support
            .shelter(self.wood, p, plant, size * 0.387 + 0.072, 0.821);
        self.cane(&[p - n * 0.021, plant], size * 0.041, size * 0.029, BARK, 7);
        let count = self.rng.range(5.3, 9.87) as u32;
        for i in 0..count {
            let age = (i as f32 + 0.41) / count as f32;
            let turn = seed + 2.399 * i as f32;
            let theta = turn.cos() * 1.341 + 0.381 * turn.sin();
            let forward = outward * theta.cos() + side * theta.sin();
            let dry = age > 0.853 && self.rng.unit() < 0.471;
            let length = size * self.rng.range(0.631, 1.187) * (0.86 + 0.196 * age);
            let fresh = green.lerp(v(0.134, 0.251, 0.028), 0.417 * smooth(0.631, 0.031, age));
            let color = if dry { v(0.228, 0.132, 0.046) } else { fresh };
            let frond = Frond {
                root: plant,
                forward,
                age,
                size: length,
                hanging: (hanging + 0.47 * f32::from(dry)).min(1.),
                pigment: color * self.rng.range(0.724, 1.317) * (1.17 - 0.537 * age),
                code: PINNA | ((self.rng.unit() * 32.) as u8) << 3,
            };
            self.rachis(frond);
        }
    }

    fn rachis(&mut self, f: Frond) {
        let sweep = self.rng.range(-0.49, 0.49);
        let roll = self.rng.range(-0.742, 0.742);
        let first = 1.413 - 0.80 * f.age - 0.237 * f.hanging;
        let last = 0.395 - f.age * 1.92 - f.hanging * 0.677 + self.rng.range(-0.38, 0.37);
        let thickness = self.rng.range(0.81, 1.17);
        let count = (f.size * 19. + 9.).clamp(11., 26.) as u32;
        let step = f.size / count as f32;
        let origin = self.leaves.base();
        let before = self.leaves.idx.len();
        let mut p = f.root;
        let mut prev = V::ZERO;
        let mut nodes = Vec::with_capacity(count as usize + 1);
        for j in 0..=count {
            let s = j as f32 / count as f32;
            let angle = mix(first, last, (s * 0.152 + s * s * 0.848).sqrt());
            let side = f.forward.cross(V::Y);
            let d = f.forward + side * (sweep * s + 0.093 * (s * 6.1 + roll).sin());
            let axis = d.normalize() * angle.cos() + V::Y * angle.sin();
            if j > 0 {
                p += (axis + prev).normalize_or(axis) * step;
            }
            prev = axis;
            let across = axis.cross(V::Y).normalize_or(side);
            let twist = roll * s + 0.231 * (s * 4.137 + sweep * 9.).sin();
            let side = across * twist.cos() + across.cross(axis) * twist.sin();
            let up = side.cross(axis);
            let bend = (0.659 * f.size * s * s).min(0.849);
            let rib = Rib {
                point: p,
                axis,
                side,
                up,
                bend,
            };
            nodes.push(rib);
            let row = self.leaves.base();
            let r = f.size * mix(0.0058, 0.00073, s);
            let pigment = f.pigment.lerp(STEM, 0.336) * (0.446 + 0.714 * s);
            for k in 0..4 {
                let a = TAU * k as f32 * 0.25;
                let n = up * a.cos() + side * a.sin();
                self.leaves
                    .push(Vertex::new(p + n * r, n, pigment, f.code, 0.52, s, bend));
                if j > 0 {
                    let u = row + k;
                    let v = row + (k + 1) % 4;
                    self.leaves.quad(u - 4, u, v, v - 4);
                }
            }
        }
        let mut outline = Vec::new();
        for j in 0..count {
            let u = origin + j * 4;
            outline.extend([u + 1, u + 5, u + 7, u + 1, u + 7, u + 3]);
        }
        self.leaves.reduce(before, &outline);
        let base = 0.151 + 0.091 * self.rng.unit();
        let length = self.rng.range(0.132, 0.231);
        for (j, &node) in nodes.iter().enumerate() {
            let s = j as f32 / count as f32;
            if s <= base {
                continue;
            }
            let age = (s - base) / (1. - base);
            let profile = (0.24 + 0.76 * (age.sqrt() * std::f32::consts::PI).sin()).max(0.161);
            for side in [-1., 1.] {
                let span = f.size * length * profile * self.rng.range(0.887, 1.109);
                let spread = (0.212 + 0.577 * age + 0.21 * f.age).min(0.966);
                let d = node.side * side * (1. - spread * 0.762)
                    + node.axis * spread
                    + node.up * self.rng.range(0.03, 0.213);
                let axial = d.normalize_or(node.axis);
                let tip = span * axial;
                let curl = (node.up * (0.092 + 0.241 * f.age)
                    + V::Y * (0.034 + 0.176 * f.hanging)
                    + node.axis * self.rng.range(-0.11, 0.079))
                    * span;
                let width =
                    step * thickness * (0.467 + 0.223 * profile) * self.rng.range(0.811, 1.137);
                let width = width.min(0.27 * span);
                let color = f.pigment * (0.643 + 0.29 * age) * self.rng.range(0.861, 1.21);
                let code = PINNA | ((self.rng.unit() * 32.) as u8) << 3;
                self.lobed_pinna(node, tip, curl, width, color, code);
            }
        }
    }

    fn lobed_pinna(&mut self, rib: Rib, span: V, curl: V, width: f32, color: V, code: u8) {
        let length = span.length();
        let twist = self.rng.range(-0.406, 0.459);
        let lift = self.rng.range(0.164, 0.376);
        let lobed = self.rng.range(0.69, 0.933) * smooth(0.049, 0.136, length);
        let wave = self.rng.angle();
        let pairs = (length * 54. + 1.).clamp(2., 11.) as u32;
        let total = pairs * 3;
        let m = &mut self.leaves;
        let start = m.idx.len();
        let base = m.base();
        let mut outer = Vec::new();
        for i in 0..=total {
            let t = i as f32 / total as f32;
            let s = (t * 0.91 + 0.064).min(1.);
            let full = (s * std::f32::consts::PI).sin().max(0.).powf(0.621) * (1.24 - 0.57 * s);
            let lobe = match i % 3 {
                0 => 0.,
                1 => 0.74,
                _ => 1.,
            };
            let radius = (width * full) * (1. - lobed * (1. - lobe));
            let point = rib.point + span * t + curl * t * (1. - 2. * t);
            let d = span + curl * (1. - 4. * t);
            let axis = d.normalize_or(rib.axis);
            let side = axis.cross(rib.up).normalize_or(rib.axis);
            let angle = twist * t + 0.16 * (t * 9.137 + wave).sin();
            let across = side * angle.cos() + side.cross(axis) * angle.sin();
            let normal = across.cross(axis);
            let row = m.base();
            let reach = (rib.bend + length * 0.158 * t * t).min(1.);
            for k in [-1f32, 0., 1.] {
                let extension = (0.261 + 0.31 * t) * (1. + 0.213 * k);
                let shift = radius * k.abs();
                let p = point + across * k * radius + (axis * extension - normal * lift) * shift;
                let n = (normal + across * (k * lift * 1.6) + axis * (0.11 * lobe))
                    .normalize_or(normal);
                let pigment = color * (0.834 + 0.316 * t + 0.113 * k.abs());
                m.push(Vertex::new(p, n, pigment, code, 0.5 + 0.5 * k, s, reach));
            }
            if i != 0 {
                m.quad(row - 3, row, row + 1, row - 2);
                m.quad(row - 2, row + 1, row + 2, row - 1);
            }
            if i % 3 == 2 {
                outer.push(row);
            }
        }
        let mut outline = Vec::new();
        outer.insert(0, base);
        outer.push(m.base() - 3);
        for points in outer.windows(2) {
            let [a, b] = [points[0], points[1]];
            outline.extend([a, b, b + 2, a, b + 2, a + 2]);
        }
        m.reduce(start, &outline);
    }
}
