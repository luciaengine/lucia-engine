//! Creeping figs. A runner follows the rock in small increments, sends
//! rootlets into the face and forks before it reaches a lip. The newer
//! leaves have a thinner cuticle and stand further off the surface.
use super::*;

#[derive(Clone, Copy)]
struct Node {
    p: V,
    normal: V,
    tangent: V,
}

impl Grove<'_> {
    pub(super) fn creeper(&mut self, p: V, n: V, size: f32, moisture: f32) {
        let spread = (0.483 + size * 1.611) * self.rng.range(0.814, 1.31);
        let width = (0.043 + size * 0.074) * self.rng.range(0.83, 1.17);
        let age = self.rng.unit() * 0.43;
        let mature = self.green(age);
        let shoots = self.rng.range(2.216, 5.643) as u32;
        let up = (V::Y - n * n.y).normalize_or(n.any_orthonormal_vector());
        let side = n.cross(up);
        let first = self.rng.angle();
        let base = Node {
            p,
            normal: n,
            tangent: up,
        };
        self.support
            .shelter(self.wood, p, p + up * 0.061, 0.153, 0.861);
        for i in 0..shoots {
            let angle = first + 2.399 * i as f32;
            let tangent = up * angle.cos() + side * angle.sin();
            let start = Node { tangent, ..base };
            let len = spread * self.rng.range(0.547, 1.134);
            let scale = width * self.rng.range(0.69, 1.068);
            self.wall_runner(start, len, scale, moisture, mature, true);
        }
    }

    fn wall_runner(&mut self, start: Node, reach: f32, scale: f32, wet: f32, color: V, fork: bool) {
        let mut stem = vec![start.p];
        let mut node = start;
        let step = 0.427 * scale;
        let drift = self.rng.range(-0.19, 0.19);
        let mut distance = 0.;
        let mut bend = 0.;
        let mut side = if self.rng.unit() < 0.5 { 1. } else { -1. };
        let mut first_fork = reach * self.rng.range(0.173, 0.466);
        let mut bud = step * 0.89;
        let mut path = Vec::new();
        let mut children = Vec::new();
        let offset = 0.003 + wet * 0.013;
        for i in 0..72 {
            if distance > reach {
                break;
            }
            let n = node.normal;
            let side_axis = node.tangent.cross(n);
            bend = bend * 0.77 + self.rng.range(-0.179, 0.179);
            let heading = node.tangent + side_axis * bend + V::Y * drift;
            let heading = (heading - n * heading.dot(n)).normalize_or(node.tangent);
            let q = node.p + heading * step;
            let Some((point, hit)) = self.support.surface(self.wood, q, n, step * 1.42) else {
                break;
            };
            if point.y < 0.121
                || hit.dot(n) < -0.164
                || point.distance_squared(start.p) < step * step * 0.34
            {
                break;
            }
            let normal = (n * 0.342 + hit).normalize_or(hit);
            let chord = point - node.p;
            let tangent = (chord - normal * chord.dot(normal)).normalize_or(heading);
            if heading.dot(tangent) < 0.121 {
                break;
            }
            let root = point + normal * offset;
            distance += chord.length();
            stem.push(root);
            node = Node {
                p: point,
                normal,
                tangent,
            };
            let shoot = Node { p: root, ..node };
            if fork && distance >= first_fork && distance < reach * 0.79 {
                first_fork += reach * self.rng.range(0.32, 0.67);
                let tangent =
                    (tangent * 0.462 + normal.cross(tangent) * side).normalize_or(tangent);
                children.push(Node { tangent, ..shoot });
            }
            if i % 4 == 1 {
                self.cane(&[root, point - normal * 0.006], 0.00116, 0.00071, BARK, 3);
                self.support
                    .shelter(self.wood, point, root, scale * 0.61, 0.614);
            }
            if distance >= bud {
                let age = distance / reach;
                let size = scale * self.rng.range(0.69, 1.16) * (1. - 0.496 * age * age);
                path.push((shoot, size, side, age));
                side = -side;
                bud = distance + scale * self.rng.range(0.289, 0.638);
            }
        }
        if stem.len() < 2 {
            return;
        }
        self.cane(&stem, scale * 0.045, scale * 0.011, BARK, 5);
        for (root, size, side, age) in path {
            self.fig_leaf(root, size, side, age, color);
        }
        for child in children {
            let len = reach * self.rng.range(0.291, 0.557);
            self.wall_runner(child, len, scale * 0.731, wet, color, false);
        }
    }

    fn fig_leaf(&mut self, node: Node, len: f32, sign: f32, age: f32, base: V) {
        let Node {
            p,
            normal: n,
            tangent,
        } = node;
        let flank = n.cross(tangent) * sign;
        let side_shoot =
            flank * self.rng.range(0.381, 1.348) + tangent * self.rng.range(0.11, 0.939);
        let outward = self.rng.range(0.253, 0.649) + 0.163 * age;
        let heading = (side_shoot + n * outward - V::Y * 0.136).normalize_or(flank);
        let width = len * self.rng.range(0.273, 0.453);
        let side = n.cross(heading).normalize_or(tangent);
        let top = heading.cross(side).normalize_or(n);
        let radius = len * 0.0097;
        let joint = p + len * (0.092 * heading + 0.138 * n);
        let root = joint + len * (0.132 * heading + 0.071 * n);
        self.cane(&[p, joint, root], radius, radius * 0.67, STEM, 3);
        let age = age.clamp(0., 1.);
        let young = smooth(0.437, 1.1, age);
        let pigment = match self.rng.unit() {
            d if d < 0.021 => v(0.228, 0.113, 0.033),
            d if d < 0.073 => v(0.212, 0.214, 0.049),
            _ => base.lerp(v(0.133, 0.236, 0.041), young),
        } * self.rng.range(0.686, 1.386);
        let tag = LEAF | ((self.rng.range(0., 32.) as u8) << 3);
        let m = &mut self.leaves;
        let first = m.idx.len();
        let start = m.base();
        let curl = self.rng.range(-0.74, 0.77);
        let asym = self.rng.range(-0.121, 0.121);
        let lift = self.rng.range(0.057, 0.173);
        let wind = len * 0.67;
        let lobe = self.rng.range(0.074, 0.319);
        m.push(Vertex::new(root, top, pigment * 0.536, tag, 0.5, 0., 0.));
        for (i, (s, w)) in [
            (0.081, 0.719),
            (0.199, 0.929),
            (0.349, 1.),
            (0.553, 0.896),
            (0.721, 0.627),
            (0.865, 0.341),
            (0.941, 0.139),
        ]
        .into_iter()
        .enumerate()
        {
            let angle = curl * (s - 0.18);
            let across = side * angle.cos() + top * angle.sin();
            let center = root
                + len * (heading * s + top * (4. * lift * s * (1. - s)))
                + across * (s * w * width * asym);
            let dir = heading + top * (4. * lift * (1. - 2. * s));
            let axis = dir.cross(across).normalize_or(top);
            let row = m.base();
            for ix in [-1f32, 0., 1.] {
                let l = ix.abs();
                let ear = if i < 2 {
                    lobe * width * (1. - i as f32 * 0.759)
                } else {
                    0.
                };
                let offset = (across * ix * (1. + ix * asym) + axis * l * 0.193) * (width * w)
                    - heading * (l * ear);
                let normal = (axis - across * ix * 0.338).normalize_or(axis);
                let color = pigment * (0.706 + 0.36 * s + 0.069 * l);
                m.push(Vertex::new(
                    center + offset,
                    normal,
                    color,
                    tag,
                    ix * 0.5 + 0.5,
                    s,
                    s * s * wind,
                ));
            }
            for b in [row, row + 1] {
                if i == 0 {
                    m.idx.extend([start, b, b + 1]);
                } else {
                    m.quad(b - 3, b, b + 1, b - 2);
                }
            }
        }
        let tip = m.push(Vertex::new(
            root + heading * len,
            (top + heading * lift * 4.).normalize_or(top),
            pigment,
            tag,
            0.5,
            1.,
            wind,
        ));
        m.idx.extend([tip - 3, tip, tip - 2, tip - 2, tip, tip - 1]);
        let a = start;
        m.reduce(
            first,
            &[
                a,
                a + 7,
                a + 9,
                a + 7,
                a + 13,
                a + 9,
                a + 13,
                a + 15,
                a + 9,
                a + 13,
                tip,
                a + 15,
            ],
        );
    }
}
