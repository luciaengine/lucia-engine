mod aerial;
mod aquatic;
mod bamboo;
mod compound;
mod crown;
mod current;
mod debris;
mod floor;
mod flush;
mod ledges;
mod orchid;
mod pockets;
mod runners;
mod spray;
mod tendrils;
mod timber;
mod tree_garden;
use crate::{
    geology::{Stone, bed, bed_normal, channel},
    math::*,
    mesh::*,
};

const BARK: V = V::new(0.112, 0.072, 0.039);
const STEM: V = V::new(0.136, 0.168, 0.034);
const PINE: V = V::new(0.032, 0.104, 0.018);
const LIME: V = V::new(0.182, 0.317, 0.043);
const BANK_PALM: V = V::new(4.41, 0.52, 5.578);

// Only low mats can persist on boulders in the path of a flood.
fn washed(p: V) -> bool {
    if (1.73..3.49).contains(&p.z) && p.x > 0.06 && p.x < 1.617 && p.y < 0.922 {
        return true;
    }
    (10.731..19.43).contains(&p.z)
        && p.y < crate::hydraulics::grade(p.z) + 1.08 + 0.19 * noise(p * 1.56)
        && (p.x - crate::hydraulics::thalweg(p.z)).abs() < 1.841
}

pub struct Grove<'a> {
    pub timber: timber::Timber,
    buds: Vec<flush::Bud>,
    pub stone: &'a Stone,
    pub wood: &'a mut Mesh,
    pub leaves: &'a mut Mesh,
    soil: crate::geology::Soil,
    support: &'a crate::support::Support,
    rng: Rng,
}
impl<'a> Grove<'a> {
    pub fn new(
        stone: &'a Stone,
        wood: &'a mut Mesh,
        leaves: &'a mut Mesh,
        soil: crate::geology::Soil,
        support: &'a crate::support::Support,
    ) -> Self {
        Self {
            timber: timber::Timber::default(),
            buds: Vec::new(),
            stone,
            wood,
            leaves,
            soil,
            support,
            rng: Rng(SEED + 356),
        }
    }
    fn floor(&self, x: f32, z: f32) -> f32 {
        self.soil.height(self.wood, x, z)
    }
    fn anchor(&self, mut p: V) -> V {
        for _ in 0..6 {
            let d = self.stone.dist(p);
            if d.abs() < 0.019 {
                break;
            }
            p -= self.stone.normal(p) * d;
        }
        let n = self.stone.normal(p).normalize_or(V::Y);
        self.support
            .probe(self.wood, p, n)
            .or_else(|| self.support.trace(self.wood, p, n, 0.337))
            .map(|q| q - n * 0.004)
            .or_else(|| {
                self.support
                    .nearest(self.wood, p, 0.691)
                    .map(|(q, axis)| q - axis * 0.004)
            })
            .unwrap_or(p - n * 0.041)
    }
    fn green(&mut self, age: f32) -> V {
        let lime = LIME * v(self.rng.range(0.6, 1.3), 1., self.rng.range(0.42, 1.2));
        let dark = PINE * v(self.rng.range(0.48, 1.31), 1., self.rng.range(0.5, 1.83));
        dark.lerp(lime, age.clamp(0., 1.).powf(1.7)) * self.rng.range(0.71, 1.17)
    }
    // Large stems are included in the flight collider. Sample the radius
    // by distance, since branch points are deliberately non-uniform.
    fn stem_contacts(&mut self, path: &[V], r0: f32, r1: f32) {
        if r0 <= 0.065 {
            return;
        }
        let length = path
            .windows(2)
            .map(|p| p[0].distance(p[1]))
            .sum::<f32>()
            .max(0.001);
        let mut run = 0.;
        for pair in path.windows(2) {
            let [a, b] = [pair[0], pair[1]];
            if a.y.min(b.y) < 6.95
                && a.z.min(b.z) < 6.5
                && a.z.max(b.z) > -24.5
                && a.x.min(b.x) < 5.
                && a.x.max(b.x) > -4.
            {
                self.wood.stems.push(crate::camera::Stem {
                    a,
                    b,
                    radius: mix(r0, r1, run / length),
                });
            }
            run += a.distance(b);
        }
    }

    fn limb(&mut self, path: &[V], r0: f32, r1: f32, color: V, sides: u32) {
        let near = path
            .iter()
            .any(|q| q.x.abs() < 4.892 && q.y < 8.63 && (-25.78..8.974).contains(&q.z));
        if r0 < 0.0105 {
            self.cane(path, r0, r1, color, sides);
            return;
        }
        let thick = if near { 0.036 } else { 0.063 };
        if r0 >= thick && (sides >= 5 || r1 >= 0.0175) {
            self.timber.grow(path, r0, r1, color);
        } else {
            self.timber.twig(path, r0, r1, color, near);
        }
    }

    // Frond stems, aerial roots, climbers and jointed bamboo need their
    // own surface properties and follow their original support curves.
    fn cane(&mut self, path: &[V], r0: f32, r1: f32, color: V, sides: u32) {
        self.stem_contacts(path, r0, r1);
        let axis = (path[1] - path[0]).normalize_or(V::Y);
        let mut u = axis.any_orthonormal_vector();
        let b = self.wood.base();
        let first = self.wood.idx.len();
        let last = path.len() - 1;
        for (i, &p) in path.iter().enumerate() {
            let tangent = (path[(i + 1).min(last)] - path[i.saturating_sub(1)]).normalize_or(axis);
            let w = tangent
                .cross(u)
                .normalize_or(tangent.any_orthonormal_vector());
            u = w.cross(tangent);
            let t = i as f32 / last as f32;
            let r = mix(r0, r1, t);
            for j in 0..sides {
                let a = TAU * j as f32 / sides as f32;
                let n = u * a.cos() + w * a.sin();
                let rr = if sides >= 7 {
                    r * (1. + 0.146 * noise(p * 2.7 + n * 2.4) + 0.085 * (5. * a + 2. * t).sin())
                } else {
                    r
                };
                self.wood.push(Vertex::plain(p + n * rr, n, color, WOOD));
                if i > 0 {
                    let a = b + i as u32 * sides + j;
                    let k = b + i as u32 * sides + (j + 1) % sides;
                    self.wood.quad(a - sides, k - sides, k, a);
                }
            }
        }
        if r0 < 0.022 {
            // Keep the entire length of a rachis or hanging root at
            // distance. Two crossing strips preserve a visible connection
            // to the crown even when a strip turns edge-on.
            if r0 >= 0.0045 && last > 3 {
                let mut strips = Vec::with_capacity(last * 12);
                for j in 0..last {
                    let k = b + sides * j as u32;
                    let edge = |a| [k + a, k + (a + sides / 2) % sides];
                    for [lo, hi] in [edge(0), edge((sides + 1) / 4)] {
                        strips.extend([lo, hi, lo + sides, lo + sides, hi, hi + sides]);
                    }
                }
                self.wood.reduce(first, &strips);
            } else if last <= 3 && r0 >= 0.0045 {
                let mut hull = [0u32; 18];
                for j in 0..last {
                    let a = b + sides * j as u32;
                    hull[j * 6..j * 6 + 6].copy_from_slice(&[
                        a,
                        a + sides / 2,
                        a + sides,
                        a + sides,
                        a + sides / 2,
                        a + sides + sides / 2,
                    ]);
                }
                self.wood.reduce(first, &hull[..6 * last]);
            } else {
                self.wood.reduce(first, &[]);
            }
        }
    }

    fn within_flight(p: V) -> bool {
        p.y < 7. && (-3.76..4.64).contains(&p.x) && (-24.4..6.12).contains(&p.z)
    }

    // Small shoots have a rounded shoulder, a folded margin and a narrow
    // drip tip. Their two coarse triangles are reserved for the far canopy.
    #[allow(clippy::too_many_arguments)]
    fn blade(&mut self, p: V, span: V, side: V, bend: V, c: V, kind: u8, flutter: f32) {
        let m = &mut self.leaves;
        let b = m.base();
        let first = m.idx.len();
        let s = side.normalize_or_zero();
        let mut n = span.cross(side).normalize_or(V::Y);
        if n.y < 0. {
            n = -n;
        }
        let length = span.length();
        let detail = length > 0.042 && p.y < 13.01 && p.x.abs() < 7.3 && p.z < 15.;
        let mid = p + span * 0.43 + bend;
        let fold = n * side.length() * 0.22;
        let seed = ((p.x * 39.12 + p.z * 31.32 + p.y * 23.49).fract().abs() * 31.) as u8;
        let code = kind | (seed << 3);
        m.push(Vertex::new(p, n, c * 0.55, code, 0.5, 0., 0.));
        if detail {
            let width = side.length();
            let accessible = matches!(kind, LEAF | BAMBOO) && Self::within_flight(p);
            let (steps, across) = if accessible && width >= 0.051 {
                (19, 5)
            } else if accessible && width >= 0.024 {
                (16, 5)
            } else if accessible && width >= 0.019 {
                (11, 3)
            } else if accessible && width >= 0.013 {
                (7, 3)
            } else if p.y < 10.36 && p.x.abs() < 5.6 && p.z < 9.3 && length > 0.086 {
                (if length < 0.196 { 3 } else { 5 }, 2)
            } else {
                (2, 2)
            };
            let phase = seed as f32 * 2.396;
            let variation = phase.cos();
            let asymmetry = (phase * 3.719).sin();
            let curve = across > 2;
            for j in 0..steps {
                let v0 = (j as f32 + 1.) / (steps + 1) as f32;
                let t = if curve {
                    mix(v0, v0 * v0 * (3. - 2. * v0), 0.42)
                } else {
                    v0
                };
                let mut center = p + span * t + 4. * t * (1. - t) * bend;
                let mut w = (t * TAU * 0.5).sin().max(0.).powf(0.692) * (1.26 - 0.59 * t);
                let tangent = span + 4. * (1. - 2. * t) * bend;
                let mut normal = tangent.cross(side).normalize_or(n);
                if n.dot(normal) < 0. {
                    normal = -normal;
                }
                // Vary the fullness of the lower third independently from
                // the drip tip. A leaf bends away from its neighbours.
                if curve {
                    let taper = smooth(0.56 + 0.133 * variation, 0.978, t);
                    let lobe = (t.powf(0.967 + 0.177 * variation) * TAU * 0.5)
                        .sin()
                        .max(0.);
                    w = lobe.powf(0.688 + 0.119 * asymmetry)
                        * (1.208 - 0.44 * t)
                        * (1. - taper * (0.39 + 0.133 * asymmetry));
                    center +=
                        side * (0.264 * asymmetry * w * t + 0.21 * (t * TAU).sin() * variation);
                }
                let row = m.base();
                let twist = (seed as f32 * 0.03 - 0.42) * (t - 0.34);
                for k in 0..across {
                    let u = 2. * k as f32 / (across - 1) as f32 - 1.;
                    let mut edge = 0.22 + u * twist;
                    let mut taper = u;
                    let mut slope = u * 0.43;
                    let mut ridge = 0.;
                    if curve {
                        let ripple = (t * 23.07 + phase + u * 1.316).sin();
                        let curl = 0.13 * (t * 8.39 + phase).cos();
                        let fold = 0.311 + 0.093 * asymmetry - t * 0.131;
                        let margin = 0.066 * ripple + curl;
                        taper *= 1. + 0.059 * u * asymmetry + 0.031 * ripple;
                        edge = fold * u.abs() + margin * u * u + twist * u;
                        slope = fold * u.signum() + 1.47 * margin * u + twist;
                        ridge = (0.133 * ripple - 0.122 * curl) * u.abs();
                    }
                    let pos = center + (side * taper + normal * width * edge) * w;
                    m.push(Vertex::new(
                        pos,
                        (normal - s * slope + tangent.normalize_or_zero() * ridge).normalize_or(n),
                        c * (0.66 + t * 0.42),
                        code,
                        u * 0.5 + 0.5,
                        t,
                        flutter * t,
                    ));
                }
                for k in row..row + across - 1 {
                    if j == 0 {
                        m.idx.extend([b, k + 1, k]);
                    }
                    if j + 1 < steps {
                        m.strip(k, across);
                    }
                }
            }
            let tip = m.push(Vertex::new(p + span, n, c * 1.04, code, 0.5, 1., flutter));
            for k in tip - across..tip - 1 {
                m.idx.extend([k, k + 1, tip]);
            }
            if length > 0.105 {
                let i = (steps - 1) / 3 * across;
                let l = b + 1 + i;
                let h = tip - across - i;
                let r = across - 1;
                m.reduce(
                    first,
                    &[b, l, l + r, l, l + r, h, h, l + r, h + r, h, h + r, tip],
                );
            } else {
                m.reduce(first, &[]);
            }
        } else {
            m.push(Vertex::new(
                mid - side + fold,
                (n + s * 0.41).normalize_or(n),
                c * 0.89,
                code,
                0.,
                0.43,
                flutter * 0.4,
            ));
            m.push(Vertex::new(
                mid + side + fold,
                (n - s * 0.41).normalize_or(n),
                c,
                code,
                1.,
                0.43,
                flutter * 0.4,
            ));
            m.push(Vertex::new(p + span, n, c * 1.09, code, 0.5, 1., flutter));
            m.quad(b, b + 1, b + 3, b + 2);
            if length < 0.11 {
                m.reduce(first, &[]);
            }
        }
    }

    #[allow(clippy::too_many_arguments)]
    fn leaf(
        &mut self,
        p: V,
        d: V,
        width: f32,
        lift: f32,
        twist: f32,
        c: V,
        mat: u8,
        segments: u32,
    ) {
        let m = &mut self.leaves;
        let base = m.base();
        let first = m.idx.len();
        let side = d.cross(V::Y).normalize_or(V::X);
        let len = d.length();
        let phase = self.rng.angle();
        let seed = ((phase / TAU) * 31.99) as u8;
        let code = mat | (seed << 3);
        let wind = if mat == LITTER {
            0.
        } else {
            (len * 0.71).min(1.)
        };
        let heart = width > len * 0.256 && mat == LEAF;
        let close = p.z.abs() < 3.35 && p.y < 1.6;
        let cordate = heart
            && len > (if close { 0.016 } else { 0.069 })
            && p.y < 6.9
            && p.x.abs() < 5.2
            && p.z < 9.;
        let broad = width > 0.047 && len > 0.245 && mat == LEAF;
        let across = if broad || cordate { 5 } else { 3 };
        let segments = if cordate {
            segments.max(if len < 0.064 { 8 } else { 16 })
        } else if broad {
            segments.max(12)
        } else if width > 0.028 && len > 0.15 {
            segments.max(7)
        } else {
            segments
        };
        // A broad leaf within reach of the camera shows both its drip
        // tip and the two sloping halves of its blade. Give the largest
        // an extra pair of vertices across the secondary veins.
        let reachable = mat == LEAF && Self::within_flight(p);
        let (along, sections) = if !reachable || width < 0.012 {
            (0, 0)
        } else if width < 0.018 {
            (9, 3)
        } else if width < 0.031 {
            (11, 3)
        } else if width < 0.053 {
            (16, 5)
        } else {
            (21, 7)
        };
        let across = across.max(sections);
        let segments = segments.max(along);
        let twist = twist * 0.86;
        let variation = (phase * 5.17).cos();
        let asymmetry = (phase * 9.44).sin();
        for i in 0..=segments {
            let s = i as f32 / segments as f32;
            let t = if cordate {
                s * s * (2. - s)
            } else if reachable {
                mix(s, s * s * (3. - 2. * s), 0.38)
            } else {
                s
            };
            let wave = (t * 4.3 + phase).sin();
            let flex = if reachable {
                0.133 * variation * smooth(0.61, 1., t)
            } else {
                0.
            };
            let angle = twist * (t - 0.18) + 0.089 * wave + flex;
            let axis = (d
                + V::Y * (lift * (1. - 2. * t) * 4.)
                + side * (0.125 * len * (t * 4.3 + phase).cos()))
            .normalize_or(V::Y);
            let across_leaf = side * angle.cos() + side.cross(axis) * angle.sin();
            let normal = across_leaf.cross(axis).normalize_or(V::Y);
            let mid = p
                + d * t
                + V::Y * (lift * t * (1. - t) * 4.)
                + side * (0.029 * len * (wave - phase.sin()));
            let arch = (t * TAU * 0.5).sin().max(0.);
            let shape = if heart {
                // Rounded shoulders and a long drip tip. Curl the margin
                // at different rates on the two sides of the leaf.
                let tip = smooth(0.68, 0.929, t);
                let body = (t.powf(0.664 + 0.053 * variation) * 0.5 * TAU)
                    .sin()
                    .max(0.);
                body.powf(0.657 + 0.064 * asymmetry) * (1.032 - 0.61 * tip)
            } else if reachable {
                // Narrowing below the tip varies independently of the
                // shoulder. One margin often runs slightly ahead of the other.
                let tip = smooth(0.611 + 0.078 * variation, 0.971, t);
                let lobes = (t.powf(0.926 + 0.16 * variation) * TAU * 0.5).sin().max(0.);
                lobes.powf(0.644 + 0.126 * asymmetry)
                    * (1.127 - 0.207 * t)
                    * (1. - tip * (0.283 + 0.097 * asymmetry))
            } else if mat == PINNA {
                arch.powf(0.56) * (1.23 - 0.41 * t)
            } else {
                arch.powf(0.69) * (1.13 - 0.28 * t + 0.16 * (phase + t * 4.).sin())
            };
            let w = width * shape.max(0.008);
            // Both margins meet in one point. Avoid the pair of nearly
            // degenerate triangles at each end of every leaflet.
            if i == 0 || i == segments {
                let center = m.push(Vertex::new(
                    mid,
                    normal,
                    c * if i == 0 { 0.51 } else { 1. },
                    code,
                    0.5,
                    t,
                    wind * t,
                ));
                let row = if i == 0 { center + 1 } else { center - across };
                for k in row..row + across - 1 {
                    if i == 0 {
                        m.idx.extend([center, k + 1, k]);
                    } else {
                        m.idx.extend([k, k + 1, center]);
                    }
                }
                continue;
            }
            let row = m.base();
            for k in 0..across {
                let u = 2. * k as f32 / (across - 1) as f32 - 1.;
                let ripple = (31. * t + phase + u * 1.5).sin();
                let curve = 0.36 + 0.156 * (phase - t * 5.7).sin();
                let corrugation = if reachable {
                    0.026 * (t * 39.83 - 1.42 * u + phase).sin() + 0.048 * asymmetry * wave
                } else {
                    0.
                };
                let edge = (curve * u.abs() - 0.178 * u.powi(2))
                    + (0.084 * ripple + corrugation) * u.powi(2);
                // The two lobes at the base of a heart-shaped leaf extend
                // back along the stalk on either side of the midrib.
                let lobe = if heart {
                    w * (0.861 + 0.162 * phase.sin())
                        * (u.abs() * 2.514).sin()
                        * smooth(0.348, 0.035, t)
                } else {
                    0.
                };
                let width = if heart {
                    1. + 0.085 * u * wave + 0.03 * ripple
                } else if reachable {
                    1. + 0.051 * ripple
                        + 0.084 * asymmetry * u * wave
                        + 0.019 * (t * 57. + phase * u).sin()
                } else {
                    1. + 0.07 * ripple
                };
                let q = mid + across_leaf * w * u * width + normal * w * edge
                    - d.normalize_or(axis) * lobe;
                let slope = if u == 0. {
                    0.
                } else {
                    u.signum() * (curve - 0.238 * u.abs() + 0.139 * ripple + 1.39 * corrugation)
                };
                let n = (normal - across_leaf * slope + axis * 0.129 * ripple * u.abs())
                    .normalize_or(normal);
                let value = 0.51 + 0.48 * smooth(0., 0.52, t) + 0.073 * u.abs();
                m.push(Vertex::new(
                    q,
                    n,
                    c * value,
                    code,
                    0.5 * u + 0.5,
                    t,
                    wind * t,
                ));
            }
            if i + 1 < segments {
                for k in 0..across - 1 {
                    m.strip(row + k, across);
                }
            }
        }
        let tip = m.base() - 1;
        let root = base;
        let row = |i: u32| base + 1 + (i - 1) * across;
        if len > 0.155 && mat != LITTER {
            let l = row(segments / 3);
            let h = row(2 * segments / 3);
            let r = across - 1;
            m.reduce(
                first,
                &[root, l, l + r, l, l + r, h + r, h + r, h, l, h, h + r, tip],
            );
        } else if len > 0.062 && mat != LITTER {
            let mid = row(segments / 2);
            m.reduce(first, &[root, mid, tip, tip, mid + across - 1, root]);
        } else {
            m.reduce(first, &[]);
        }
    }
    // Thin soil and rapidly draining scree limit the spread of large rosettes.
    fn rosette_span(p: V, size: f32) -> f32 {
        let edge =
            smooth(-1.19, -1.42, p.x) * smooth(3.43, 2.52, p.z.abs()) * smooth(1.93, 1.52, p.y);
        // Mature epiphytes in this part of the gorge grow above the
        // flood scour. Only small juveniles survive below the notch.
        let scour = smooth(-0.49, -1.12, p.x)
            * smooth(2.15, 3.32, p.z.abs())
            * smooth(7.86, 6.43, p.z.abs())
            * smooth(2.33, 1.81, p.y);
        size * (1. - edge.max(scour) * (0.737 + 0.21 * noise(p * 5.)))
    }

    fn birdsnest(&mut self, p: V, n: V, size: f32, broad: bool) {
        let size = Self::rosette_span(p, size);
        self.support
            .shelter(self.wood, p, p + n * 0.062, size.min(0.82) * 0.58, 0.82);
        let count = if broad { 8 } else { 15 };
        let base = self.rng.angle();
        for j in 0..count {
            let t = j as f32 / count as f32;
            let a = base + 2.4 * j as f32 + self.rng.range(-0.2, 0.2);
            let outward = (dir(a) + n * 0.57).normalize_or(V::Y);
            let len = size * self.rng.range(0.68, 1.1);
            let mut up = 1. - 1.4 * t;
            if j == count - 1 {
                up -= 0.52
            }
            let d = (outward * (0.24 + 0.76 * t) + V::Y * up) * len;
            let mut c = self.green(0.93 - 0.87 * t);
            if j >= count - 2 && self.rng.unit() < 0.23 {
                c = v(0.088, 0.043, 0.013)
            }
            let twist = self.rng.range(-0.92, 0.92);
            let lift = len * (0.08 + 0.28 * t);
            if broad {
                let mut root = p + V::Y * 0.32 * len + outward * len * 0.23;
                let mut blade = d * 0.68;
                let attached = p.y < 6.43 && (p.z < -17. || Self::within_flight(p));
                if attached {
                    for t in [0., 0.32, 0.65, 1.] {
                        let point = root + t * blade + V::Y * (2.32 * lift * t * (1. - t));
                        let clearance = len * (0.154 - 0.09 * t) + 0.026;
                        let gap = clearance - self.stone.dist(point);
                        if gap > 0. {
                            let normal = self.stone.normal(point).normalize_or(n);
                            root += normal * gap * (1. - t);
                            blade += normal * gap * t;
                        }
                    }
                    blade = blade.clamp_length_max(0.94 * len);
                }
                let start = self.leaves.verts.len();
                self.leaf(root, blade, len * 0.157, lift * 0.58, twist, c, LEAF, 9);
                if attached {
                    root += self.clear_blade(start, len);
                }
                self.cane(&[p, root], 0.009 * len, 0.006 * len, STEM, 4);
            } else {
                self.nest_frond(p, d / len, len, len * 0.066, twist, c, false);
            }
        }
    }
    // Pinnate fronds. Juvenile leaves point upwards, older ones bend under
    // their mass. Pinnae occur in alternating pairs and narrow at the tip.
    fn fronds(&mut self, p: V, n: V, size: f32, palm: bool) {
        self.support
            .shelter(self.wood, p, p + n * 0.07, size.min(0.81) * 0.52, 0.73);
        let count = if palm { 15 } else { 7 };
        let phase = self.rng.angle();
        for j in 0..count {
            let t = j as f32 / count as f32;
            let mut radial = dir(phase + j as f32 * 2.399 + self.rng.range(-0.22, 0.22));
            let main_palm = palm && p.x > 0. && size > 1.5 && p.y < 4.;
            let high_palm = palm && p.x > 0. && p.y > 5. && size > 1.8;
            let arch_palm = high_palm && p.x < 3.17 && p.z < 0.;
            let cliff_palm = palm && p.x < 0. && size < 1.28;
            if main_palm || high_palm {
                let spiral = 0.821 + 0.31 * smooth(0.44, 0.8, t) - 0.58 * smooth(0.83, 0.984, t);
                let crown_turn = if main_palm {
                    0.648 * smooth(0.302, 0.523, t) * smooth(0.595, 0.527, t)
                } else {
                    0.
                };
                radial = dir(spiral + crown_turn + j as f32 * 2.399 + 0.118 * radial.x)
                    * v(1., 1., -p.z.signum());
                if main_palm {
                    // The spreading fronds turn out of the shade of
                    // the cliff. The emerging spears remain upright.
                    let toward = -p.z.signum();
                    let side = smooth(0.31, 0.96, radial.x.abs()) * smooth(0.37, 0.6, t);
                    let turn = side * smooth(0.39, -0.46, toward * radial.z);
                    let pool = smooth(0.31, -0.61, radial.x);
                    // The fronds on the bank side reach around the stem
                    // towards a separate gap between the bamboo culms.
                    let bank = smooth(0.26, 0.87, radial.x) * smooth(0.41, 0.58, t);
                    let elbow =
                        0.446 * turn * pool + bank * (0.614 - 2.386 * smooth(0.736, 0.888, t));
                    radial = (radial + V::Z * toward * elbow).normalize();
                }
                if arch_palm {
                    // Above the arch the leaf bases are crowded against
                    // the cliff. The outer pinnae turn down toward water.
                    radial = dir(0.543 + 2.393 * j as f32 + 0.161 * radial.z + 0.116 * radial.x);
                }
            } else if cliff_palm && j == count - 1 {
                radial = dir(1.307);
            }
            let out = if palm {
                radial
            } else {
                (radial + n * 0.35).normalize_or(radial)
            };
            let right = out.cross(V::Y).normalize_or(V::X);
            let mut len = size * self.rng.range(0.69, 1.16);
            let light = smooth(-0.74, 0.06, radial.z * -p.z.signum());
            let spread = if main_palm {
                smooth(0.42, 0.59, t) * smooth(0.76, 0.69, t) * smooth(0.43, 0.76, radial.x.abs())
            } else {
                0.
            };
            if main_palm {
                // The outer fronds stop at the neighbouring bamboo culms.
                len = (len * 0.19 + size * 0.68)
                    * (0.91 + 0.09 * t)
                    * (1. + 0.096 * spread)
                    * (1. - 0.304 * smooth(0.21, 0.88, radial.x));
            } else if high_palm {
                len = 0.36 * len + size * (0.64 - 0.19 * t * t);
                if arch_palm {
                    len *= 1. - 0.182 * smooth(0.61, 0.888, t);
                }
            }
            let opening = if main_palm {
                smooth(0.32, 0.556, t) * smooth(0.761, 0.48, t + 0.073 * radial.x)
            } else {
                0.
            };
            let sweep = out * (0.25 + 0.68 * t.sqrt() + 0.094 * opening) * len;
            let variation = self.rng.range(-0.11, 0.11);
            let mut rise = if main_palm || high_palm {
                len * (0.892 - 1.612 * t - spread * (0.293 + radial.x * 0.009)
                    + 0.48 * variation
                    + 0.172 * light * (1. - smooth(0.77, 0.89, t)))
            } else {
                len * (0.82 - 1.47 * t + variation)
            };
            let mut bow = len
                * (0.09 + 0.18 * t)
                * if palm {
                    0.82 - 0.167 * spread - 0.094 * smooth(0.82, 0.93, t)
                } else {
                    1.
                };
            if main_palm {
                let upright = smooth(0.28, 0.064, t);
                let lateral = smooth(0.46, 0.63, t)
                    * smooth(0.735, 0.683, t)
                    * smooth(0.32, 0.91, radial.x.abs());
                // Mature rachides flatten and begin drooping at the
                // attachment. Upper blades shade these insertion points.
                rise -= len
                    * (upright * 0.095 + (0.054 + 0.026 * radial.x) * lateral + 0.011 * opening);
                bow -= len * (0.037 * lateral + 0.012 * opening);
                // The last green fronds on the water side open further
                // before their bases dry out.
                let free =
                    smooth(0.652, 0.75, t) * smooth(0.819, 0.737, t) * smooth(0.39, 0.76, light);
                rise += len * (0.067 * free - 0.063 * smooth(0.862, 0.929, t));
            } else if arch_palm {
                let age = smooth(0.186, 0.629, t);
                rise = len * (0.937 - 1.742 * t + 0.431 * variation - 0.152 * age);
                bow += len * age * 0.057;
                // Old blades lie against the ledge. Those facing open
                // water can hang further below the shaft.
                let old = smooth(0.61, 0.847, t);
                let wall = smooth(0.8, -0.62, radial.z);
                rise += len * old * (0.24 + 0.38 * wall - 0.142 * smooth(0.68, 0.95, radial.z));
            }
            let petiole = if main_palm {
                smooth(0.731, 0.926, t)
            } else {
                0.
            };
            let spine = |x: f32| {
                p + sweep * x
                    + V::Y * (rise * x + 4. * bow * x * (1. - x) * (1. - petiole * 0.571))
                    + right * len * 0.06 * (x * x - x)
            };
            let age = self.rng.unit();
            let mut color = self.green(age * 0.42 + 0.48 - 0.26 * t);
            if palm {
                color *= v(0.62, 0.67, 0.98);
                if main_palm {
                    let mature = smooth(0.422, 0.596, t);
                    let shade = v(1.051, 1., 1.073).lerp(v(0.869, 0.671, 0.944), mature);
                    color *= (0.801 + 0.192 * light + 0.674 * (1. - t)) * shade;
                    // The oldest blades on the bank side bleach to a
                    // silvery olive before the exposed tips turn brown.
                    let fade = smooth(0.51, 0.683, t) * smooth(0.083, 0.79, radial.x);
                    color = color.lerp(v(0.216, 0.229, 0.109), 0.735 * fade);
                } else if high_palm {
                    color *= if arch_palm {
                        v(0.416, 0.48, 0.93)
                    } else {
                        v(0.56, 0.49, 0.691)
                    };
                }
            }
            if palm && j == count - 1 && p.y < 4.6 {
                color = v(0.169, 0.131, 0.041) * if cliff_palm { 0.397 } else { 1. }
            }
            let steps = if palm { 16 } else { 6 };
            let path = (0..=steps)
                .map(|k| spine(k as f32 / steps as f32))
                .collect::<Vec<_>>();
            self.cane(
                &path,
                len * 0.006,
                len * 0.0007,
                color * 0.87,
                if palm { 6 } else { 3 },
            );
            if palm {
                // Older leaf bases overlap on the crown shaft, tearing
                // into a skirt below the living fronds.
                let base = path[0] - V::Y * size * (0.057 + 0.052 * t);
                let node = base + radial * size * 0.026;
                let buff = BARK.lerp(STEM, 1. - t);
                self.cane(
                    &[base, node, spine(0.026), spine(0.096), spine(0.176)],
                    size * 0.026,
                    len * 0.0058,
                    buff,
                    6,
                );
                if t > 0.49 {
                    let torn = base + radial * size * 0.043 + V::Y * size * 0.043;
                    self.blade(
                        torn,
                        (0.052 * radial - V::Y * (0.088 + 0.064 * age)) * size,
                        right * size * 0.013,
                        radial * size * 0.025,
                        BARK * (0.42 + 0.36 * age),
                        LITTER,
                        0.041,
                    );
                }
            }
            let pairs = if palm { 40 } else { 19 };
            for k in 0..pairs * 2 {
                let offset = self.rng.unit();
                let u = (k as f32 + 0.43 + if palm { 0.59 * (offset - 0.5) } else { 0. })
                    / (2 * pairs) as f32;
                if offset < 0.043 {
                    continue;
                }
                let f = if main_palm {
                    let petiole =
                        0.151 + (0.239 - 0.022 * smooth(0.78, 0.93, t)) * smooth(0.394, 0.612, t);
                    petiole + u * (0.997 - petiole)
                } else if arch_palm {
                    0.091 + u * 0.906
                } else if palm {
                    0.167 + u * 0.829
                } else {
                    0.095 + u * 0.897
                };
                let root = spine(f);
                let tangent = (spine(f + 0.002) - root).normalize_or(out);
                let sign = if k % 2 == 0 { 1. } else { -1. };
                let length =
                    len * if main_palm {
                        0.232 + 0.016 * t - 0.075 * smooth(0.81, 0.94, t)
                            + 0.046 * smooth(0.4, 0.89, radial.x)
                    } else if arch_palm {
                        0.281 - 0.037 * t
                    } else if palm {
                        0.235
                    } else {
                        0.157
                    } * (0.25 + 0.8 * ((1. - u) * 2.46).sin())
                        * self.rng.range(0.84, 1.1);
                let leafdir = (right * sign
                    + V::Y * self.rng.range(-0.24, 0.19)
                    + tangent * (0.26 + u * u * 1.82))
                    .normalize();
                let w = len * self.rng.range(0.32, 0.51) / pairs as f32;
                let span = (leafdir - V::Y * if palm { 0.35 } else { 0.01 }) * length;
                let arch = V::Y * length * if palm { 0.17 } else { 0.08 };
                let c = color * self.rng.range(0.73, 1.22) * (0.65 + 0.45 * u);
                if palm {
                    let phase = self.rng.unit();
                    let droop = smooth(0.78, 0.951, t);
                    let slip = (phase - 0.5) * (0.154 + 0.046 * droop);
                    // The frond rolls about its rachis toward the long
                    // opening over the stream. Torsion builds along the
                    // petiole, then falls off near the flexible tip.
                    let hinge = if main_palm || arch_palm {
                        let gap = v(-0.74, 0., -p.z.signum());
                        let tilt = right.dot(gap) * smooth(0.12, 0.614, t);
                        let roll = tilt * (0.11 + 0.358 * (1.71 + 2.47 * (u - 0.36)).sin());
                        right * roll.cos() - right.cross(tangent) * roll.sin()
                    } else {
                        right
                    };
                    let direction = (hinge * sign
                        + tangent * (0.29 + u * u * 1.72 + slip - 0.127 * droop)
                        + leafdir * 0.37)
                        .normalize_or(right);
                    let curl = length
                        * (0.493 * t + 0.169 + 0.136 * phase + 0.042 * (u * 27. + phase).sin()
                            - 0.188 * droop
                            + if main_palm {
                                0.017 * (11.53 * u + phase * 0.21).cos()
                                    - 0.08 * light
                                    - 0.147 * droop
                            } else if arch_palm {
                                0.013 + 0.056 * t
                            } else {
                                0.
                            });
                    let width = (0.36 * w + 0.38 * len * 0.0092)
                        * if main_palm { 0.783 + 0.159 * droop } else { 1. };
                    let shade = c.lerp(color * (0.61 + u * 0.41), 0.38);
                    let lift = right.cross(tangent) * (0.221 - 0.161 * t - 0.1 * droop);
                    self.pinna(
                        root,
                        direction * length,
                        tangent * -sign,
                        width,
                        curl,
                        lift,
                        shade,
                        phase,
                    );
                } else {
                    let m = &mut self.leaves;
                    let a = m.base();
                    let normal = span.cross(tangent).normalize_or(V::Y) * sign;
                    for k in 0..=3 {
                        let t = k as f32 / 3.;
                        let p = root + span * t + arch * 4. * (1. - t) * t;
                        let w = tangent * w * [0.43, 1.1, 0.83, 0.03][k as usize];
                        m.push(Vertex::new(
                            p - w,
                            (normal + tangent * 0.31).normalize_or(V::Y),
                            c * 0.88,
                            PINNA,
                            0.,
                            t,
                            length * t * 0.41,
                        ));
                        m.push(Vertex::new(
                            p + w,
                            (normal - tangent * 0.31).normalize_or(V::Y),
                            c,
                            PINNA,
                            1.,
                            t,
                            length * t * 0.41,
                        ));
                        if k < 3 {
                            m.strip(a + 2 * k, 2)
                        }
                    }
                    m.reduce(m.idx.len() - 18, &[a, a + 2, a + 7, a + 7, a + 3, a]);
                }
            }
        }
    }
    fn palm(&mut self, p: V, h: f32, r: f32) {
        let mut lean = self.rng.dir() * h * 0.14;
        if p.x > 3.9 && r > 1.5 && p.y < 1. {
            lean = v(-0.331, 0., 0.365 * (-p.z.signum()));
        } else if p.x < 0. && r < 1.28 {
            lean = v(0.201, 0., -0.607);
        } else if p.x > 2.5 && r > 1.8 && p.y > 1.6 && p.z.abs() > 8.58 {
            lean = if p.z < 0. {
                v(-1.137, 0., 1.017)
            } else {
                v(-1.23, 0., -2.63)
            };
        }
        let spine = (0..=16)
            .map(|j| {
                let mut t = j as f32 / 16.;
                // Old leaf scars are closer together in lean years.
                t += t * (1. - t) * 0.081 * noise(p + V::Y * 13. * t);
                p + lean * (1. - (1. - t).powi(2)) + V::Y * h * t
            })
            .collect::<Vec<_>>();
        let top = spine[16];
        // Extend through gaps between the ledge and any accumulated sand.
        let mut foot = p;
        while foot.y > bed(p.x, p.z) - 0.07 && self.stone.dist(foot) > -0.07 {
            foot.y -= 0.11;
        }
        let stem = if p.y < 1. { r * 0.54 } else { r * 0.88 };
        if foot.y < p.y {
            self.cane(&[foot, p], stem * 0.081, stem * 0.058, BARK, 9);
        }
        self.cane(&spine, stem * 0.058, stem * 0.037, BARK * 0.67, 13);
        for (j, &node) in spine.iter().enumerate().take(16).skip(1) {
            let t = j as f32 / 16.;
            let a = stem * mix(0.058, 0.037, t);
            self.cane(
                &[node, node + V::Y * a * 0.37 + lean * 0.007],
                a * 1.096,
                a * 0.85,
                BARK * 0.7,
                8,
            );
        }
        self.fronds(top, V::Y, r, true);
        let seed = self.rng.0;
        // A short skirt of adventitious roots anchors exposed palms.
        for j in 0..29 {
            let d = dir(j as f32 * 2.39);
            let mut end = foot + r * d * self.rng.range(0.083, 0.28);
            end.y = end.y.min(bed(end.x, end.z) - 0.012).max(foot.y - 0.18);
            let mid = foot.lerp(end, 0.48) + V::Y * self.rng.range(0.042, 0.178);
            let start = foot + V::Y * self.rng.range(0.12, 0.29);
            self.cane(&[start, mid, end], r * 0.012, 0.007, BARK, 5);
        }
        for j in (2..12).step_by(2) {
            let d = self.rng.dir();
            let root = spine[j] + stem * 0.037 * d;
            let size = self.rng.range(0.11, 0.26);
            self.birdsnest(root, d, size, false);
        }
        if p.y > 3.27 && p.x > 0. {
            for i in 0..14 {
                let d = dir(i as f32 * 2.4);
                let length = self.rng.range(0.41, 1.353);
                let at = spine[13 + i % 3] + d * stem * 0.041;
                let reach = self.rng.range(0.084, 0.343);
                let curl = self.rng.range(-2.87, 1.93);
                let width = self.rng.range(0.012, 0.047);
                let fade = self.rng.range(0.297, 0.841);
                self.nest_frond(
                    at,
                    d * reach - V::Y * 0.93,
                    length,
                    width,
                    curl,
                    BARK * fade,
                    true,
                );
                self.strand(at, length * 1.1, 0.013, i == 5);
            }
        }
        self.rng.0 = seed;
    }
    fn tuft(&mut self, p: V, normal: V, size: f32, color: V, count: u32) {
        let phase = self.rng.angle();
        let age = smooth(-1.1, -1.58, p.x) * smooth(4.4, 2.1, p.z.abs()) * smooth(3.71, 1.6, p.y);
        let color = color * (1. - 0.42 * age);
        for i in 0..count {
            let scale = size * self.rng.range(0.46, 1.25);
            let d = dir(i as f32 * 2.399 + phase);
            let j = self.rng.range(-0.88, 0.74);
            let fall = (i as f32 / count as f32) * age;
            let span = (d + normal * 0.82 + V::Y * (j - 1.57 * fall)).normalize_or(d) * scale;
            let w = d.cross(V::Y) * scale * self.rng.range(0.132, 0.283) * (1. - 0.34 * age);
            let c = color * self.rng.range(0.59, 1.26);
            if p.y < 5.7 && (-26.5..15.).contains(&p.z) {
                let twist = self.rng.range(-1., 1.);
                self.leaf(
                    p,
                    span,
                    w.length(),
                    scale * (0.159 + 0.22 * fall),
                    twist,
                    c,
                    LEAF,
                    if age > 0.06 {
                        10
                    } else if p.y < 2.6 {
                        7
                    } else {
                        4
                    },
                );
            } else {
                self.blade(p, span, w, V::Y * scale * 0.181, c, LEAF, size * 1.14);
            }
        }
    }

    fn bough(&mut self, p: V, d: V, r: f32, order: u32, size: f32) {
        // Wind coming through the saddle above the white water strips
        // the exposed tips and favours lateral growth along either rim.
        // Apply the bend to the parent so every fork stays connected.
        let tip = p + d;
        let d = if tip.y > 6.15 && tip.z > 8.0 {
            let x = tip.x + 0.234 * tip.y;
            let z = tip.z + 0.384 * tip.y;
            let reach = ((x - 1.534) / 0.854).powi(2) + ((z - 16.08) / 3.12).powi(2);
            let high = smooth(6.15, 9.28, tip.y);
            let shelter = smooth(1.57, 0.064, reach) * high;
            let side = if p.x + 0.234 * p.y > 1.534 { 1. } else { -1. };
            d * v(1. - 0.618 * shelter, 1., 1. - 0.361 * shelter)
                + V::X * (side * 0.337 * shelter * d.length())
        } else if tip.y > 7.1 && tip.z > -1. && tip.z < 6.1 {
            let x = tip.x + 0.234 * tip.y;
            let z = tip.z + 0.384 * tip.y;
            let span = ((x - 1.62) / 1.241).powi(2) + ((z - 6.361) / 0.869).powi(2);
            let bias = smooth(1.47, 0.061, span) * smooth(7.57, 10.25, tip.y);
            let lateral = v(
                p.x + 0.234 * p.y - 1.77,
                0.,
                (p.z + 0.384 * p.y - 6.67) * 1.21,
            );
            d * v(1. - 0.63 * bias, 1., 1. - 0.62 * bias)
                + lateral.normalize_or(V::Z) * (0.352 * bias * d.length())
        } else {
            d
        };
        let len = d.length();
        let aim = d / len;
        let mid = p + d * 0.48 + self.rng.ball() * len * 0.113;
        let end = p + d;
        self.buds.push(flush::Bud {
            base: p,
            joint: mid,
            apex: end,
            size,
            order,
        });
        if r >= 0.0105 {
            let mut limb = vec![p];
            if order == 0 {
                for j in 0..5 {
                    let u = 0.25 + j as f32 * 0.185;
                    if j == 2 {
                        limb.push(mid);
                    }
                    limb.push(if u < 0.5 {
                        p.lerp(mid, 2. * u)
                    } else {
                        mid.lerp(end, 2. * u - 1.)
                    });
                }
            } else {
                let count = if order == 1 { 5 } else { 4 };
                limb.push(mid);
                for j in 0..count {
                    limb.push(mid.lerp(end, 0.15 + j as f32 / count as f32));
                }
            }
            limb.push(end);
            self.limb(&limb, r, r * 0.49, BARK, if order > 1 { 6 } else { 3 });
        } else {
            self.cane(&[p, mid, end], r, r * 0.49, BARK, 3);
        }
        let phase = self.rng.angle();
        if order == 0 {
            // Alternate lateral sprays on both sides of the terminal shoot.
            let age = self.rng.range(0.04, 0.84);
            let c = self.green(age);
            for j in 0..5 {
                let u = 0.25 + j as f32 * 0.185;
                let start = if u < 0.5 {
                    p.lerp(mid, 2. * u)
                } else {
                    mid.lerp(end, u * 2. - 1.)
                };
                let out =
                    (dir(phase + j as f32 * 2.39) + aim * 0.51 + V::Y * self.rng.range(-0.5, 0.46))
                        .normalize_or(V::X);
                let tip = start + out * size * self.rng.range(0.78, 1.57);
                self.cane(&[start, tip], size * 0.02, size * 0.007, BARK, 3);
                // Wind pruning on the upper branches leaves two windows
                // over the shallows and a narrower one above the rapids.
                let high = smooth(5.61, 8.7, tip.y);
                let x = tip.x + 0.234 * tip.y;
                let z = tip.z + 0.384 * tip.y;
                let gap = |a: f32, b: f32, rx: f32, rz: f32| {
                    let r = ((x - a) / rx).powi(2) + ((z - b) / rz).powi(2);
                    smooth(1.47, 0.11, r)
                };
                let beach = gap(2.53, -7.741, 1.742, 3.037);
                let high = high.max(smooth(3.37, 5.96, tip.y) * beach);
                let prune = (gap(2.41, -8.16, 1.44, 2.41) * 0.923)
                    .max(gap(2.59, -6.95, 0.61, 0.77) * 0.961)
                    .max(gap(3.128, -6.894, 1.173, 1.996) * 0.939)
                    .max(gap(-1.06, -1.47, 0.64, 0.74) * 0.69)
                    .max(gap(1.02, 6.05, 1.31, 1.27) * 0.66)
                    .max(gap(1.612, 6.317, 1.412, 1.08) * 0.94)
                    .max(gap(2.492, 6.14, 0.911, 0.603) * 0.739)
                    .max(gap(0.37, 10.98, 1.027, 2.67) * 0.913)
                    .max(gap(1.68, 12.41, 0.881, 1.76) * 0.954)
                    .max(gap(2.396, 14.74, 1.29, 2.58) * 0.969)
                    .max(gap(0.48, 14.5, 1.797, 3.896) * 0.954)
                    .max(gap(1.534, 16.08, 1.07, 3.32) * 0.986)
                    .max(gap(-0.2, -13.21, 1.46, 2.1) * 0.48);
                let edge = gap(1.72, 10.77, 0.84, 0.92)
                    .max(gap(2.72, 9.91, 1.31, 1.12))
                    .max(gap(-0.296, -1.236, 0.56, 1.22));
                // Light reaches the slender upper shoots of the bamboo
                // through small breaks in the taller evergreen trees.
                let clearing = gap(3.491, -3.067, 1.02, 0.935);
                let crown = smooth(5.47, 7.039, tip.y) * clearing;
                let span =
                    size * ((1. + high * (edge * 0.68 - prune)) * (1. - crown * 0.943)).max(0.286);
                let pigment = c * (0.72 + u * 0.38);
                if tip.y < 5.7 {
                    self.tuft(tip, out, span, pigment, 9);
                } else {
                    let phase = self.rng.angle();
                    let lateral = out.cross(V::Y).normalize_or(V::X);
                    for k in 0..9 {
                        let age = (8 - k) as f32 / 8.;
                        let root = tip.lerp(start, 0.82 * age);
                        let length = span * self.rng.range(0.52, 1.091) * (0.91 + 0.12 * age);
                        let slope = self.rng.range(-0.74, 0.43);
                        let width = length * self.rng.range(0.147, 0.296);
                        let shade = pigment * self.rng.range(0.58, 1.33);
                        let spin = phase * 0.49 + k as f32 * 2.99;
                        let sweep = out * (1.12 - age)
                            + lateral * spin.cos()
                            + V::Y * (0.61 * spin.sin() + slope);
                        let dir = sweep.normalize_or(out);
                        let side = dir.cross(V::Y).normalize_or(lateral);
                        self.blade(
                            root,
                            dir * length,
                            side * width,
                            (V::Y * 0.148 + side * slope * 0.166) * length,
                            shade,
                            LEAF,
                            length * 0.86,
                        );
                    }
                }
            }
            return;
        }
        let count = if order == 1 { 5 } else { 4 };
        for j in 0..count {
            let a = phase + 2.4 * j as f32 + self.rng.range(-0.26, 0.26);
            let rad = dir(a);
            let u = j as f32 / count as f32;
            let origin = mid.lerp(end, u + 0.15);
            let grow =
                (aim * self.rng.range(0.41, 1.31) + rad + V::Y * self.rng.range(-0.36, 0.68))
                    .normalize_or(V::Y);
            let length = len * self.rng.range(0.46, 0.78);
            self.bough(origin, grow * length, r * 0.48, order - 1, size);
        }
    }
    fn tree(&mut self, p: V, h: f32, r: f32, lean: V, level: u32) {
        let bend = self.rng.dir();
        let mut trunk = vec![];
        for j in 0..=11 {
            let t = j as f32 / 11.;
            trunk.push(
                p + lean * t
                    + V::Y * t * h
                    + bend * r * (t * 7.).sin() * 0.99
                    + self.rng.ball() * r * 0.29,
            );
        }
        let mut root = p;
        while root.y > bed(p.x, p.z) - 0.25 && self.stone.dist(root) > -0.18 {
            root.y -= 0.2;
        }
        if p.y > root.y {
            self.limb(&[root, trunk[0]], r * 1.35, r, BARK, 9);
        }
        self.limb(&trunk, r, r * 0.44, BARK, 9);
        if p.x > 2. && p.x < 3.35 && (p.z.abs() - 12.).abs() < 1.47 {
            let save = self.rng.0;
            self.climbers(&trunk, r);
            if (p.z - 11.38).abs() < 0.02 {
                self.lee_branch(trunk[3], true);
            }
            self.rng.0 = save;
        }
        for j in 0..6 {
            let d = dir(j as f32 * 2.39);
            self.limb(
                &[
                    trunk[2],
                    p + d * r * 1.38 + V::Y * r,
                    p + d * r * 3. - V::Y * r * 0.39,
                ],
                r * 0.53,
                r * 0.15,
                BARK,
                6,
            );
        }
        let a = self.rng.angle();
        for j in 0..6 {
            let root = trunk[j + 6];
            let out = dir(a + j as f32 * 2.4);
            let angle = self.rng.range(0.06, 1.1);
            let l = self.rng.range(0.18, 0.36) * h;
            let size = self.rng.range(0.15, 0.265);
            self.bough(root, (out + V::Y * angle) * l, r * 0.51, level, size);
        }
    }
    fn fig(&mut self, sign: f32) {
        let path = [
            v(-2.24, 0.16, -6.58),
            v(-1.96, 0.94, -6.41),
            v(-1.65, 1.44, -6.39),
            v(-1.59, 2.17, -6.31),
            v(-1.66, 2.86, -6.24),
            v(-1.68, 3.54, -6.18),
            v(-1.41, 4.14, -6.43),
            v(-0.93, 4.68, -6.55),
            v(-0.6, 5.21, -6.7),
            v(-0.17, 5.51, -6.51),
            v(0.29, 5.68, -6.76),
            v(0.76, 6.17, -6.77),
        ]
        .map(|p| p * v(1., 1., sign));
        self.limb(&path, 0.184, 0.054, BARK * 0.79, 17);
        let limb = [
            path[5],
            path[5] + v(-0.12, 0.6, 0.3),
            path[6] + v(-0.61, 0.94, 0.3),
            path[6] + v(-0.66, 2.4, 0.5),
        ];
        self.limb(&limb, 0.114, 0.063, BARK, 14);
        self.bough(limb[1], v(0.4, 1.72, 0.63), 0.075, 2, 0.164);
        self.bough(path[8], v(-0.2, 1.83, -0.73), 0.096, 2, 0.166);
        self.bough(path[10], v(1.13, 0.85, -0.47), 0.065, 2, 0.153);
        for (i, &node) in path.iter().enumerate().take(11).skip(2) {
            for _ in 0..6 {
                let p = node + self.rng.ball() * 0.105;
                let size = self.rng.range(0.12, 0.29);
                self.tuft(p, V::Y, size, PINE, 10);
            }
            if i >= 6 {
                let len = self.rng.range(0.24, 1.31);
                self.strand(node, len, 0.014, i % 3 != 0);
            }
        }
        self.strand(path[8], 2.35, 0.008, false);
        self.strand(path[7], 1.7, 0.007, false);
        for &p in &path[1..=4] {
            let r = self.rng.range(0.34, 0.73);
            self.birdsnest(p + v(0.06, 0.02, sign * 0.13), V::X, r, false);
        }
        let keep = self.rng.0;
        self.aerial_roots(&path);
        // Epiphytes occupy the brighter forks of the strangler fig.
        for pair in path[5..].windows(2) {
            let axis = (pair[1] - pair[0]).normalize();
            let radial = axis.cross(V::Z).normalize_or(V::X);
            for _ in 0..15 {
                let t = self.rng.unit();
                let a = self.rng.angle();
                let n = radial * a.cos() + V::Z * a.sin();
                let root = pair[0].lerp(pair[1], t) + n * 0.086;
                let span = self.rng.range(0.038, 0.129);
                let c = self.green(0.47);
                self.tuft(root, n, span, c, 9);
            }
        }
        for i in [6, 8, 10] {
            self.fronds(path[i], V::Y, 0.49, false);
            self.birdsnest(path[i] + V::Y * 0.063, V::Y, 0.52, false);
        }
        // Tangled adventitious roots follow the fork. A few have found
        // damp pockets deep enough for a second generation of epiphytes.
        for (i, pair) in path.windows(2).enumerate().skip(1) {
            for j in 0..5 {
                let t = self.rng.unit();
                let p = pair[0].lerp(pair[1], t);
                let axis = (pair[1] - pair[0]).normalize_or(V::Y);
                let around = axis.cross(V::Z).normalize_or(V::Y);
                let a = self.rng.angle();
                let n = around * a.sin() + axis.cross(around) * a.cos();
                let start = p + n * (0.187 - (i as f32 + t) * 0.012);
                let len = self.rng.range(0.17, 0.41);
                if j == 0 && i < 6 {
                    self.spleenwort(start, n, len, 5);
                } else if j == 1 && i >= 5 {
                    let length = self.rng.range(0.27, 0.87);
                    self.strand(start, length, 0.014, i % 3 == 0);
                } else {
                    let green = self.green(0.37);
                    self.tuft(start, n, len * 0.52, green, 8);
                }
            }
        }
        self.basket(
            path[4] + v(0., 0.06, sign * 0.085),
            v(0.54, 0.22, sign * 0.78),
            0.524,
        );
        self.basket(
            path[2] + v(0., 0.02, sign * 0.096),
            v(0.82, 0.34, sign * 0.55),
            0.362,
        );
        if sign > 0. {
            self.high_twigs(path[9], path[10]);
        }
        self.rng.0 = keep;
        self.orchid(path[4], v(0.84, 0.21, sign * 0.5), 0.37);
        self.orchid(path[3], v(0.93, 0.06, sign * 0.4), 0.32);
    }

    pub fn canopy(&mut self) {
        for sign in [1., -1.] {
            self.rng = Rng(SEED + 356 + (sign < 0.) as u32 * 597);
            self.fig(sign);
            self.palm(BANK_PALM * v(1., 1., -sign), 2.463, 1.638);
            self.thicket(sign);
            // Root the crown above the arch on the stone roof itself.
            if sign > 0. {
                self.palm(v(3.441, 3.373, -8.813), 2.226, 1.961);
            } else {
                self.palm(v(3.27, 1.74, 11.15), 4.22, 2.32);
            }
            self.palm(v(-4., 2.46, -7.2 * sign), 3.44, 1.61);
            self.palm(v(-4.11, 1.2, -15.71 * sign), 3.72, 1.48);
            // Bamboo clumps break up the vertical wall.
            for j in 0..16 {
                let z = -self.rng.range(3.6, 9.3) * sign;
                let x = self.rng.range(4.25, 5.85);
                let p = v(x, 1.53, z);
                let lean = self.rng.dir() * 1.39;
                let h = self.rng.range(4.8, 8.52);
                let r = self.rng.range(0.025, 0.079);
                // Bamboo takes root on the last ledge it crosses. A
                // straight stalk down to the sand would puncture the
                // ceiling of the hollow underneath that ledge.
                let knee = p + V::Y * h * 0.56 + lean * 0.38;
                let mut foot = 0.;
                for k in (1..=31).rev() {
                    let t = k as f32 / 32.;
                    if self.stone.dist(p.lerp(knee, t)) < -r {
                        foot = t;
                        break;
                    }
                }
                if foot == 0. && self.stone.dist(p) > -r {
                    let mut base = p;
                    let ground = self.floor(x, z) - 0.07;
                    while base.y > ground && self.stone.dist(base) > -r {
                        base.y -= 0.075;
                    }
                    self.cane(&[base, p], r * 1.14, r, STEM, 6);
                }
                self.cane(
                    &[p.lerp(knee, foot), knee, p + V::Y * h + lean],
                    r * (1. - 0.269 * foot),
                    r * 0.52,
                    STEM,
                    6,
                );
                self.culm(p, h, lean, r, foot * 0.56);
                if j % 2 == 0 {
                    self.bough(
                        p + V::Y * h * 0.69 + lean * 0.51,
                        v(-1.26, 0.49, sign * 0.51),
                        0.028,
                        2,
                        0.162,
                    );
                }
            }
        }
        // Crown heights and shade vary with the two rim profiles.
        self.rng = Rng(SEED + 7411);
        for j in 0..36 {
            let z = self.rng.range(-27.6, 21.);
            let [l, r, lh, rh, _] = channel(z);
            let side = if j % 2 == 0 { -1. } else { 1. };
            let x = if side < 0. { l - 1.6 } else { r + 1.6 };
            let height = if side < 0. { lh } else { rh };
            let h = self.rng.range(5.2, 9.);
            let base = v(x, height - 1.42, z);
            let lean = v(
                -side * self.rng.range(0.31, 2.71),
                0.,
                self.rng.range(-1., 1.),
            );
            let radius = self.rng.range(0.13, 0.31);
            self.tree(base, h, radius, lean, 2);
        }
        for i in 0..12 {
            let x = self.rng.range(-4.3, 4.2);
            let z = if i % 2 == 0 {
                -self.rng.range(25.8, 29.)
            } else {
                self.rng.range(18.9, 22.7)
            };
            let h = self.rng.range(5.7, 11.);
            let lean = self.rng.dir() * 1.64;
            // Exclude the bed where floods scour the root plate.
            let x = if z > 18. && x.abs() < 1.38 {
                1.68f32.copysign(x)
            } else if z < -25. && (x + 1.4).abs() < 1.23 {
                0.345
            } else {
                x
            };
            self.tree(v(x, 3.48, z), h, 0.26, lean, 2);
        }
        self.tree(v(3.12, 2.56, -13.02), 4.05, 0.16, v(-0.7, 0., 0.38), 2);
        self.tree(v(2.42, 2.65, 11.38), 5.36, 0.25, v(-1.21, 0., 0.), 2);
        // A low spreading bough shelters the edge of the gravel fan.
        let elbow = v(0.31, 7.42, -0.87);
        self.limb(
            &[
                v(-4., 5.8, -1.43),
                v(-3.16, 6.374, -1.47),
                v(-2.87, 6.491, -1.653),
                v(-2.36, 6.812, -1.767),
                v(-2.102, 7.011, -1.683),
                v(-1.36, 7.37, -1.95),
                v(-0.783, 7.452, -1.87),
                v(-0.264, 7.346, -1.492),
                v(0.134, 7.273, -1.236),
                v(0.295, 7.33, -1.132),
                elbow,
            ],
            0.171,
            0.072,
            BARK,
            9,
        );
        self.bough(elbow, v(-0.49, 0.81, -0.27), 0.076, 2, 0.215);
        self.bough(elbow, v(0.74, 0.66, 0.18), 0.058, 2, 0.195);
        // Another low fork shades the debris caught between the two
        // projecting rocks. A window remains above the channel.
        self.rng = Rng(SEED + 77681);
        self.bough(elbow, v(-0.998, 0.338, 0.767), 0.059, 2, 0.246);
        // A branch from the high eastern rim shelters the back of the
        // sandbar. Below its crown a narrower opening lights the water.
        self.rng = Rng(SEED + 12917);
        let fork = v(2.14, 7.39, 1.488);
        let shoulder = v(3.77, 6.78, 3.13);
        self.limb(
            &[
                v(5.36, 5.29, 3.54),
                v(4.847, 5.931, 3.319),
                v(4.19, 6.327, 3.382),
                shoulder,
                v(3.23, 7.27, 2.83),
                v(2.917, 7.353, 2.733),
                v(2.655, 7.448, 2.344),
                v(2.527, 7.571, 1.881),
                fork,
            ],
            0.19,
            0.085,
            BARK,
            9,
        );
        self.bough(fork, v(-1.31, 0.41, -0.46), 0.091, 2, 0.312);
        self.bough(fork, v(-1.54, 0.67, 0.46), 0.067, 2, 0.277);
        self.bough(fork, v(-0.385, 0.17, -1.02), 0.062, 2, 0.257);
        self.bough(shoulder, v(-1.55, 0.73, 1.36), 0.084, 2, 0.211);
        self.bough(shoulder, v(-1.889, 0.478, 0.633), 0.082, 2, 0.269);
        self.bough(shoulder, v(-1.369, 0.42, -0.317), 0.059, 2, 0.23);
        self.rim_fork();
        self.over_riffles();
        self.rng = Rng(SEED + 52151);
        self.palm(v(-2.423, 3.257, -3.534), 0.912, 0.939);
        self.bamboo_stand();
    }

    // Grow on exposed shelves, cracks and the edges of the alluvial fan.
    pub fn colonize(&mut self, stone_vertices: usize) {
        self.rng = Rng(SEED + 623);
        // Adjacent triangles sample the same patch of soil. Only the
        // first seedling can claim the nutrients in a 14 cm pocket.
        let mut occupied = std::collections::HashSet::with_capacity(65_536);
        for i in 0..stone_vertices {
            let vert = self.wood.verts[i];
            let p = vert.pos();
            let n = vert.norm();
            if p.y > 11. || p.y < 0.121 || p.x.abs() > 7.6 || p.z > 22.4 || n.y < -0.66 {
                continue;
            }
            if p.z < -23.8
                && p.y < 5.78
                && (p.x - crate::hydraulics::feeder_axis(crate::hydraulics::BRINK.z - p.z)).abs()
                    < 0.73
            {
                continue;
            }
            if p.y < bed(p.x, p.z) + 0.01 || washed(p) {
                continue;
            }
            let damp = noise(p * 0.83) * 0.43 + 0.52;
            let sun = (n.y * 0.62 + 0.47).clamp(0.06, 1.);
            let slope = 0.28 + 0.72 * sun;
            let low = smooth(0.11, 0.92, p.y);
            let near = (p.z < -19. || p.z.abs() < 13.4) && p.y < 6.2;
            let edge = smooth(0.6, 2., p.x.abs()) * 0.82 + 0.18;
            let front = p.z.abs() < 2.74 && p.y < 1.6;
            let scoured = p.z < -6.31 && p.z > -8.294 && p.x > 2.4 && p.x < 3.76 && p.y < 1.81;
            let cover = if front || scoured {
                0.
            } else if p.x < -1.07 && (3.3..7.5).contains(&p.z.abs()) && p.y < 1.97 {
                damp * slope * low * 0.108
            } else {
                damp * slope * low * (edge + smooth(2., 6., p.y) * 0.93)
            };
            // A stable germination seed per root keeps nearby colonies independent.
            let cell = (p * 7.).round().as_ivec3();
            self.rng.0 = SEED.wrapping_add((cell.x + cell.y * 197 + cell.z * 47219) as u32);
            let q = self.rng.unit();
            if !occupied.insert(cell) {
                continue;
            }
            if q < 0.15 * cover {
                let c = self.green(damp * 0.7);
                let r = self.rng.range(0.115, 0.29) * (if near { 1. } else { 1.45 });
                self.tuft(p - n * 0.026, n, r, c, 12);
            }
            if q < 0.029 * cover && near {
                let size = self.rng.range(0.23, 0.79);
                self.fronds(p - n * 0.054, n, size, false);
            } else if q > 1. - 0.017 * cover {
                let size = self.rng.range(0.23, 0.74);
                let broad = self.rng.unit() < 0.38;
                self.birdsnest(p, n, size, broad);
            } else if q > 0.38 && q < 0.38 + 0.038 * cover && p.y > 1.8 {
                let len = self.rng.range(0.45, 3.54).min(p.y - 0.18);
                let thick = self.rng.range(0.004, 0.022);
                let ivy = self.rng.unit() < 0.36;
                self.strand(p - n * 0.012, len, thick, ivy);
            }
        }
        // The mobile surface of the point bar cannot support roots.
        // The stable, damp soil above it hosts a much denser understory.
        self.rng = Rng(SEED + 93172);
        for _ in 0..1000 {
            let z = self.rng.range(-19., 14.);
            let x = channel(z)[4] + self.rng.range(1.17, 4.76);
            let p = v(x, self.floor(x, z), z);
            let mobile = z > 2.71 && z < 8.67 && x < 3.7 + 0.24 * noise(p);
            if mobile
                || (p.z.abs() > 6.2 && p.z.abs() < 9.71 && x > 3.64)
                || p.y < 0.08
                || self.stone.dist(p) < -0.1
            {
                continue;
            }
            let cover = noise(p * 0.82) + 0.4 * noise(p * 2.7);
            let c = self.green(0.25 + cover);
            let size = self.rng.range(0.11, 0.39);
            let k = self.rng.unit();
            if k < 0.09 && cover > 0. {
                self.birdsnest(p, V::Y, size * 1.52, true);
            } else if k > 0.91 {
                self.fronds(p, V::Y, size * 1.52, false);
            } else if cover > -0.25 {
                self.tuft(p, V::Y, size, c, 14);
            }
        }
        // Explore both ways from the small outcrop at the trailhead.
        self.rng = Rng(SEED + 9481);
        for sign in [1., -1.] {
            let a = -4.31 * sign;
            let b = -4.57 * sign;
            let x = if sign > 0. { 4.087 } else { 3.92 };
            let root = v(x, self.floor(x, a), a);
            self.birdsnest(root, V::Y, 0.83, true);
            let x = if sign > 0. { 4.114 } else { 3.71 };
            let shelter = if sign > 0. { 0.467 } else { 0.79 };
            self.fronds(v(x, self.floor(x, b), b), V::Y, shelter, false);
            self.fronds(self.anchor(v(-2.01, 1.63, -3.69 * sign)), V::X, 0.81, false);
            self.fronds(self.anchor(v(-1.63, 0.68, -3.54 * sign)), V::Y, 0.53, false);
            if sign > 0. {
                self.orchid(
                    self.anchor(v(-1.96, 1.85, -2.647)),
                    v(0.865, -0.39, 0.34),
                    0.162,
                );
            } else {
                self.orchid(
                    self.anchor(v(-2.75, 1.925, 3.176)),
                    v(0.82, -0.07, -0.58),
                    0.196,
                );
            }
        }
        self.spleenwort(self.anchor(v(-0.156, 1.084, -1.783)), V::X, 0.304, 7);
        self.spleenwort(self.anchor(v(-0.478, 1.101, -1.636)), V::Z, 0.142, 5);
        let foot = self.anchor(v(-0.291, 1.056, -1.686));
        self.birdsnest(foot, V::Y, 0.157, true);
        self.orchid(foot, V::Y, 0.108);
        self.spleenwort(self.anchor(v(1.397, 0.777, 2.46)), V::Y, 0.211, 6);
    }
    pub fn detail(&mut self, cover: &mut crate::deposits::Alluvium) {
        self.rng = Rng(SEED + 481);
        // Stranded litter in the eddies near the high-water mark.
        for _ in 0..1670 {
            let z = self.rng.range(-21., 12.);
            let x = channel(z)[4] + self.rng.range(-0.52, 2.57);
            let p = v(x, self.floor(x, z) + 0.0014, z);
            if self.stone.dist(p) < -0.1 || noise(p * 1.7) < -0.18 {
                continue;
            }
            let d = self.rng.dir();
            let n = bed_normal(x, z);
            let aim = (d - n * d.dot(n)).normalize_or(d);
            // The wash strips larger leaves from the low spit, leaving
            // small fragments wedged in the shingle or stranded at its rim.
            let washed = smooth(3.41, 4.23, z) * smooth(7.6, 6.13, z) * smooth(0.244, 0.101, p.y);
            let l = self.rng.range(0.047, 0.216) * (1. - 0.761 * washed);
            if self.rng.unit() < 0.27 {
                let k = l * 1.26;
                let mut tip = p + aim * k;
                tip.y = self.floor(tip.x, tip.z) + 0.001;
                let mid = p + aim * k * 0.58 + d.cross(n) * k * 0.18;
                self.cane(&[p, mid, tip], l * 0.043, 0.002, BARK, 4);
                cover.contact(p, mid, l * 0.032, 0.64);
                cover.contact(mid, tip, l * 0.017, 0.53);
                self.cane(
                    &[mid, mid + d.cross(n) * k * 0.51],
                    l * 0.026,
                    0.001,
                    BARK,
                    4,
                );
            } else {
                let color = v(0.084, 0.035, 0.009).lerp(v(0.46, 0.221, 0.056), self.rng.unit());
                let mut end = p + aim * l;
                end.y = self.floor(end.x, end.z) + 0.002;
                self.leaf(p, end - p, l * 0.233, l * 0.079, 0.41, color, LITTER, 6);
                cover.contact(p.lerp(end, 0.26), p.lerp(end, 0.74), l * 0.131, 0.59);
            }
        }
        self.buttresses(cover);
        self.banks();
        self.aroids();
        self.seep_garden(cover);
        self.rng = Rng(SEED + 77203);
        // Lianas attached to the near cliff. Root tips follow gravity.
        for s in [-1., 1.] {
            for j in 0..56 {
                let z = -s * self.rng.range(2.6, 7.6);
                let mut a = v(-0.7, self.rng.range(2.91, 6.38), z);
                for _ in 0..52 {
                    if self.stone.dist(a) < 0.03 {
                        break;
                    }
                    a.x -= 0.098;
                }
                let length = self.rng.range(0.77, 3.7).min(a.y - 0.13);
                let r = self.rng.range(0.005, 0.017);
                self.strand(self.anchor(a), length, r, j % 6 == 0);
            }
        }
    }

    fn aerial_roots(&mut self, branch: &[V]) {
        // Climbers spiral around the parent axis until they reach a fork.
        for j in 0..15 {
            let phase = self.rng.angle();
            let f = self.rng.range(0.37, 1.37);
            let mut path = vec![];
            let steps = if j < 4 {
                55
            } else {
                self.rng.range(12., 32.) as usize
            };
            for i in 0..steps {
                let u = 0.2 * i as f32;
                let k = u as usize;
                let t = u.fract();
                let p = branch[k].lerp(branch[k + 1], t);
                let tangent = (branch[k + 1] - branch[k]).normalize_or(V::Y);
                let across = tangent.cross(V::Z).normalize_or(V::X);
                let angle = phase + u * f + 0.38 * (u * 3.1 + phase).sin();
                let n = across * angle.sin() + V::Z * angle.cos();
                let root = p + n * (0.19 - 0.0124 * u) + self.rng.ball() * 0.012;
                path.push(root);
                if self.rng.unit() < 0.47 {
                    let span = self.rng.range(0.074, 0.19);
                    let d = (n * 0.68 + self.rng.ball() * 0.48 - V::Y * 0.58) * span;
                    let c = self.green(0.51);
                    self.leaf(root, d, span * 0.34, span * 0.32, f - 0.72, c, LEAF, 5);
                }
            }
            self.cane(&path, 0.026, 0.006, BARK * 0.64, 4);
        }
    }

    pub fn outcrops(&mut self, count: usize) {
        self.rng = Rng(SEED + 8641);
        for i in (0..count).step_by(2) {
            let root = self.wood.verts[i];
            let p = root.pos();
            let n = root.norm();
            if p.y < 0.24
                || p.y > 5.5
                || n.y < -0.26
                || p.z.abs() > 15.
                || p.x.abs() > 5.7
                || p.y < bed(p.x, p.z)
            {
                continue;
            }
            let near = p.z.abs() < 3.35 && p.y < 1.6;
            // Small, mat-forming plants accumulate in pockets where soil is retained.
            let moss = noise(p * 2.7) * 0.43 + 0.33 * n.y + noise(p * 0.91) * 0.36;
            if near && p.z < -1.12 && p.y < 1.24 && crate::geology::cleft(p).abs() < 0.196 {
                continue;
            }
            if near && n.y > 0.64 && self.rng.unit() < 0.077 {
                let base = p - n * 0.002;
                let axis = self.rng.dir();
                let l = self.rng.range(0.061, 0.138);
                let c = v(0.245, 0.077, 0.012).lerp(v(0.68, 0.301, 0.082), self.rng.unit());
                self.fallen(base, n.normalize_or(V::Y), axis, l, c);
            }
            if self.rng.unit() > if near { 0.27 } else { 0.038 } || moss < 0.031 {
                continue;
            }
            let size = if near {
                self.rng.range(0.024, 0.067)
            } else {
                self.rng.range(0.063, 0.17)
            };
            for _ in 0..4 {
                let offset = self.rng.ball() * size;
                let a = p + offset - n * n.dot(offset);
                let start = if near {
                    self.support.probe(self.wood, a, n).unwrap_or(p) - n * 0.002
                } else {
                    a - n * (self.stone.dist(a) + 0.011)
                };
                let base = self.rng.angle();
                let c = self.green((moss + 0.34).min(1.));
                for j in 0..6 {
                    let angle = base + j as f32 * 2.4;
                    let out = dir(angle);
                    let l = size * self.rng.range(0.43, 1.);
                    let d = (n * 0.46 + out - V::Y * 0.24) * l;
                    if near {
                        self.leaf(
                            start,
                            d,
                            l * 0.317,
                            l * 0.194,
                            0.33,
                            c * v(0.67, 0.66, 0.9),
                            LEAF,
                            3,
                        );
                    } else {
                        self.blade(
                            start,
                            d,
                            out.cross(V::Y) * l * 0.23,
                            V::Y * l * 0.24,
                            c,
                            LEAF,
                            l,
                        );
                    }
                }
            }
        }

        let resume = self.rng.0;
        self.strand_line();
        // Stranded litter in the joint, including some leaves trapped
        // against the upper lips by the roots of the rock garden.
        for (center, angle, len, age) in [
            (v(-1.257, 1.11, -1.637), -0.946, 0.113, 0.092),
            (v(-0.719, 1.07, -1.45), 0.71, 0.087, 0.72),
            (v(-0.787, 1.02, -1.811), 1.46, 0.103, 0.63),
            (v(-0.591, 1.149, -1.769), 2.1, 0.114, 0.35),
            (v(-0.404, 1.129, -1.683), 1.24, 0.091, 0.12),
            (v(-0.382, 1.063, -1.616), -1.41, 0.101, 0.74),
            (v(-0.554, 1.165, -1.783), -0.833, 0.129, 0.36),
            (v(-0.797, 0.973, -1.536), 0.47, 0.083, 0.83),
            (v(-0.669, 0.93, -1.673), -1.18, 0.11, 0.87),
            (v(-0.361, 1.051, -1.632), 1.17, 0.121, 0.13),
            (v(-0.48, 1.075, -1.592), 0.001, 0.105, 0.61),
            (v(-1.036, 0.981, -1.59), -2.63, 0.065, 0.46),
        ] {
            let center = self.anchor(center);
            let n = self.stone.normal(center).normalize_or(V::Y);
            let c = v(0.821, 0.353, 0.113).lerp(v(0.19, 0.069, 0.023), age);
            self.fallen(center, n, dir(angle), len, c);
        }
        self.spleenwort(self.anchor(v(-0.257, 0.94, -1.699)), V::Z, 0.169, 5);
        self.spleenwort(self.anchor(v(-0.599, 1.01, -1.649)), -V::X, 0.123, 6);
        self.spleenwort(self.anchor(v(-0.687, 1.103, -1.73)), -V::X, 0.091, 5);
        self.spleenwort(self.anchor(v(-1.334, 1.117, -1.723)), V::X, 0.139, 4);
        self.rng.0 = resume;

        // Crevices facing the stream collect spray. A runner follows the face,
        // emitting alternate woody stalks and leaf pairs that overhang the ledge.
        for _ in 0..460 {
            let z = self.rng.range(-19., 12.);
            let sign = if self.rng.unit() < 0.56 { -1. } else { 1. };
            let y = self.rng.range(0.61, 5.51);
            let mut a = v(0., y, z);
            for _ in 0..51 {
                let d = self.stone.dist(a);
                if d < 0.044 || a.x.abs() > 5.71 {
                    break;
                }
                a.x += sign * (d * 0.65).clamp(0.033, 0.34);
            }
            if a.x.abs() > 5.71 || a.x.abs() < 0.54 || noise(a * 0.97) < -0.07 {
                continue;
            }
            let mut path = vec![];
            let size = self.rng.range(0.058, 0.171);
            let n = self.stone.normal(a);
            path.push(a - n * (self.stone.dist(a) + 0.048));
            let length = self.rng.range(4., 12.) as usize;
            let tangent = n.cross(V::Y).normalize_or(V::Z);
            let slope = tangent * self.rng.range(-0.45, 0.45) - V::Y;
            let base = self.green(0.46);
            for i in 0..length {
                a += slope * size * 0.46 + self.rng.ball() * 0.022;
                let normal = self.stone.normal(a);
                a += normal * (0.03 - self.stone.dist(a)).clamp(-0.015, 0.08);
                if a.y < 0.12 {
                    break;
                }
                path.push(a);
                let c = base * self.rng.range(0.66, 1.39);
                let out = (n * 0.85 + tangent * if i % 2 == 0 { 1. } else { -1. }
                    - V::Y * self.rng.range(0.24, 0.81))
                .normalize_or(n);
                let span = size * self.rng.range(0.6, 1.28);
                let angle = 2.953 * i as f32 + 3.975 * a.z;
                let direction = out + tangent * 0.39 * angle.sin();
                let node = a + direction * span * 0.26 + V::Y * 0.16 * span;
                self.cane(&[a, node], 0.0028, 0.0016, STEM, 4);
                self.leaf(
                    node,
                    (direction - V::Y * 0.30) * span,
                    span * (0.32 + 0.07 * angle.cos()),
                    span * (0.047 + 0.025 * angle.sin()),
                    angle.cos() * 0.964,
                    c,
                    LEAF,
                    10,
                );
            }
            if path.len() > 1 {
                self.cane(&path, 0.005, 0.002, STEM, 3);
            }
        }
    }

    // Area sampling on the displaced rock. Store a rooted shoot rather
    // than one vertex stream per leaf. Its spiral of leaves opens in the
    // vertex shader with all ages and dimensions fixed in world space.
    pub fn cushions(&mut self, triangles: usize) {
        let mut rng = Rng(SEED + 715);
        let mut mist = Rng(SEED + 716);
        let mut plumes = Rng(SEED + 717);
        let shoots = &mut self.leaves.shoots;
        shoots.reserve_exact(4_310_000);
        for tri in self.wood.idx.as_chunks::<3>().0.iter().take(triangles) {
            let [a, b, c] = tri.map(|i| self.wood.verts[i as usize]);
            let p = a.pos();
            if p.y < 0.064
                || p.y > 6.48
                || p.x.abs() > 4.89
                || p.z < -25.6
                || p.z > 10.9
                || a.tint[1] < 71
                || p.y < bed(p.x, p.z)
            {
                continue;
            }
            let n = (a.norm() + b.norm() + c.norm()).normalize_or(V::Y);
            let u = b.pos() - p;
            let w = c.pos() - p;
            let [ma, mb, mc] = [a, b, c].map(|v| v.tint[1] as f32 / 255.);
            let moisture = (ma + mb + mc) / 3.;
            let wet = smooth(0.33, 0.68, moisture);
            let slope = smooth(-0.74, 0.46, n.y);
            let density = 6810. * wet * (0.66 + 0.34 * slope);
            let area = 0.5 * u.cross(w).length();
            let count = (area * density + rng.unit()) as u32;
            // Smaller secondary shoots colonize damp edges between the
            // older tufts. The shader resolves the last few millimetres
            // of moisture variation using the same grain as the rock.
            let margin = smooth(2.93, 1.36, p.distance(crate::hydraulics::IMPACT));
            let infill = (area * 22_106. * wet * margin + mist.unit()) as u32;
            if count + infill == 0 {
                continue;
            }
            let age = (0.46 + 0.42 * noise(p * 6.2) + 0.28 * noise(p * 17.27)).clamp(0., 1.);
            let light = (a.tint[2] as f32 + b.tint[2] as f32 + c.tint[2] as f32) / 765.;
            let bounce = (a.tint[0] as f32 + b.tint[0] as f32 + c.tint[0] as f32) / 765.;
            let light = light * (0.39 + 0.69 * bounce);
            let pigment = v(0.041, 0.069, 0.013).lerp(v(0.213, 0.248, 0.044), age);
            for i in 0..count + infill {
                let rng = if i < count { &mut rng } else { &mut mist };
                let x = rng.unit();
                let y = rng.unit().sqrt();
                let root = p + u.lerp(w, x) * y;
                let local = mix(ma, mix(mb, mc, x), y);
                let facing = a.norm().lerp(b.norm().lerp(c.norm(), x), y).normalize_or(n);
                // Larger, more mature specimens are resolved from further
                // away. The alpha byte is the distance at which a shoot
                // tapers into the material, expressed in 4/255 m steps.
                let rank = rng.unit();
                let scale = if i < count { 1. } else { 0.578 };
                let radius = (1.05 / rank.sqrt().max(0.29)).min(3.64) * scale;
                let length = (0.28 + 0.73 * rng.unit()) * (0.62 + 0.38 * wet) * scale;
                let color = pigment * light * rng.range(0.653, 1.34);
                shoots.push(Vertex::new(
                    root,
                    facing,
                    color,
                    (radius * 63.75) as u8,
                    rng.unit(),
                    length,
                    local,
                ));
                // Long, feathered shoots grow in spreading mats. A
                // separate group of fine stalks comes into fruit together.
                if i >= count || local < 0.462 || facing.y < -0.75 {
                    continue;
                }
                let colony = noise(root * 3.272 + V::X * 4.683);
                let spot = noise(root * 11.41 + V::Z * 5.61);
                let suit = smooth(0.453, 0.749, local) * (1. - margin * 0.68);
                let patch = smooth(-0.172, 0.47, colony + 0.591 * spot);
                let feather = 0.251 * suit * (0.096 + 0.904 * patch);
                if plumes.unit() < feather {
                    let size = plumes.range(0.314, 1.) * (0.62 + 0.38 * patch);
                    let tint = color.lerp(v(0.089, 0.162, 0.021) * light, 0.41)
                        * plumes.range(0.717, 1.367);
                    let radius = 1.573 + 1.963 * size;
                    shoots.push(
                        Vertex::new(
                            root,
                            facing,
                            tint,
                            (radius * 63.75) as u8,
                            plumes.unit(),
                            size,
                            0.,
                        )
                        .shoot(Shoot::Feather),
                    );
                }
                let seed = 0.153
                    * suit
                    * smooth(0.42, 0.81, spot - 0.69 * colony)
                    * smooth(-0.31, 0.53, facing.y);
                if plumes.unit() < seed {
                    let size = plumes.range(0.231, 0.997);
                    let tint = v(0.462, 0.174, 0.036) * light * plumes.range(0.726, 1.21);
                    shoots.push(
                        Vertex::new(
                            root,
                            facing,
                            tint,
                            plumes.range(123., 231.) as u8,
                            plumes.unit(),
                            size,
                            0.,
                        )
                        .shoot(Shoot::Capsule),
                    );
                }
            }
        }
    }

    // Growth along the shaded wall begins on tiny shelves with room for
    // roots. Bias the growth direction out of the rock and towards the sky.
    pub fn cliff_garden(&mut self) {
        self.rng = Rng(SEED + 2351);
        for sign in [1., -1.] {
            for _ in 0..172 {
                let z = sign * self.rng.range(0.55, 4.59);
                let mut a = v(-0.49, self.rng.range(0.48, 4.5), z);
                for _ in 0..49 {
                    let gap = self.stone.dist(a);
                    if gap < 0.042 || a.x < -4.97 {
                        break;
                    }
                    a.x -= (gap * 0.71).min(0.3);
                }
                let n = self.stone.normal(a);
                if n.y < -0.8 || a.x < -4.97 || a.x > -1.14 || a.y < bed(a.x, a.z) {
                    continue;
                }
                let c = noise(a * 1.93);
                if c < -0.24 {
                    continue;
                }
                let a = self.anchor(a);
                let size = self.rng.range(0.21, 0.64);
                let chance = self.rng.unit();
                if chance < 0.105 {
                    self.fronds(a, n, size, false);
                } else if chance < 0.18 {
                    self.birdsnest(a, n, size * 0.73, false);
                } else if chance < 0.36 {
                    let len = self.rng.range(0.39, 1.81).min(a.y - 0.18);
                    self.strand(a, len, size * 0.022, chance < 0.251);
                } else {
                    let color = self.green(c + 0.37);
                    self.tuft(a, n, size * 0.36, color, 12);
                }
            }
            // Small woody shoots extend beyond the lip into the clearing.
            for j in 0..13 {
                let z = sign * self.rng.range(3.21, 12.53);
                let x = if j % 3 == 0 { -2.8 } else { 3.75 };
                let a = v(x, self.rng.range(3.05, 6.17), z);
                let b = v(
                    -x * 0.29,
                    self.rng.range(-0.34, 0.74),
                    self.rng.range(-0.51, 0.76),
                );
                if self.stone.dist(a) < 0.2 {
                    let base = if self.stone.dist(a) > -0.032 {
                        self.anchor(a)
                    } else {
                        a
                    };
                    self.bough(base, b, 0.031, 1, 0.128);
                }
            }
        }
        // Ferns thrive on shelves reached by spray, between the bamboo and the beach.
        for sign in [1., -1.] {
            for _ in 0..26 {
                let mut a = v(
                    2.4,
                    self.rng.range(0.8, 4.4),
                    self.rng.range(4.46, 8.6) * sign,
                );
                for _ in 0..28 {
                    let d = self.stone.dist(a);
                    if d < 0.042 || a.x > 5.84 {
                        break;
                    }
                    a.x += d.min(0.23);
                }
                if a.x > 5.84 || self.stone.dist(a) < -0.13 {
                    continue;
                }
                let n = self.stone.normal(a);
                let r = self.rng.range(0.37, 0.87)
                    * if a.z < -5.66 && a.y < 1.868 {
                        0.237
                    } else {
                        1.
                    };
                self.fronds(self.anchor(a), n, r, false);
            }
            self.fronds(self.anchor(v(4.56, 0.46, 4.72 * sign)), V::Y, 0.79, true);
            self.palm(v(4.11, 2.92, 8.26 * sign), 3.18, 2.41);
        }
        // Pockets of finer ferns under the arch, with exposed pendant roots.
        for _ in 0..56 {
            let mut a = v(self.rng.range(1.33, 4.46), self.rng.range(2.26, 4.51), -7.);
            for _ in 0..38 {
                let d = self.stone.dist(a);
                if d < 0.026 || a.z < -12. {
                    break;
                }
                a.z -= (d * 0.61).min(0.27);
            }
            if a.z < -12. || a.z > -7.3 {
                continue;
            }
            let n = self.stone.normal(a);
            let a = self.anchor(a);
            let size = self.rng.range(0.21, 0.73);
            if self.rng.unit() < 0.21 {
                self.fronds(a, n, size, false);
            } else {
                let color = self.green(0.34);
                self.tuft(a, n, size * 0.5, color, 11);
                if self.rng.unit() < 0.27 {
                    self.strand(a, size * 1.83, 0.012, true);
                }
            }
        }
    }
}
