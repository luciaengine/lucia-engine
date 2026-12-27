//! The larger boughs and their trunk share a cambium. Sweep tapered
//! centre lines, then extract the exterior of their smooth union. This
//! makes the collar under a fork continuous with both branches.
//!
//! Only two horizontal planes of the field are resident. Visiting the
//! footprints of the active stems avoids filling the empty air between
//! trees, even at centimetre spacing close to the camera.
mod scar;
use super::*;

const PAD: f32 = 0.105;
const AIR: Sample = Sample { d: 1., piece: 0 };
#[derive(Clone, Copy)]
struct Sample {
    d: f32,
    piece: u32,
}

struct Span {
    start: V,
    end: V,
    r: f32,
    delta: f32,
    proj: V,
    axis: V,
    side: V,
    tint: V,
    stem: u32,
    length: f32,
    rise: f32,
}

impl Span {
    fn bounds(&self) -> (V, V) {
        let margin = V::splat(1.34 * (self.r + self.delta.max(0.)) + PAD);
        (
            self.start.min(self.end) - margin,
            self.start.max(self.end) + margin,
        )
    }

    fn envelope(&self, p: V) -> f32 {
        let d = p - self.start;
        let t = self.proj.dot(d).clamp(0., 1.);
        let radial = d - (self.end - self.start) * t;
        let width = self.r + t * self.delta;
        let distance = radial.length();
        if (distance - width).abs() > width * 0.32 + 0.055 {
            return distance - width;
        }
        // The major growth ribs persist for metres. Two buttresses
        // dominate the cross section, with a shallower set of ridges in
        // the hollows. Twist the transported frame as the stem grows.
        let inv = 1. / distance.max(width * 0.33);
        let x = radial.dot(self.side) * inv;
        let y = radial.dot(self.axis.cross(self.side)) * inv;
        let (x2, y2) = (x * x - y * y, 2. * x * y);
        let (x3, y3) = (x * x2 - y * y2, x * y2 + y * x2);
        let (x5, y5) = (x3 * x2 - y3 * y2, x3 * y2 + y3 * x2);
        let x8 = x3 * x5 - y3 * y5;
        let sides = 0.077 * x2 + 0.077 * y3 - 0.052 * x5 + 0.04 * x8;
        let buttress = x3.max(0.).powi(4);
        let flare = smooth(0.054, 0.276, width);
        distance - width * (1. + sides * (0.66 + 0.53 * flare) + (0.079 + 0.172 * flare) * buttress)
    }

    // Surface coordinates follow a parallel transported frame. The
    // renderer unwraps the angle before interpolation across its seam.
    fn bark(&self, p: V, n: V) -> Vertex {
        let d = p - self.start;
        let t = self.proj.dot(d).clamp(0., 1.);
        let width = (self.r + t * self.delta).min(0.61);
        let x = d.dot(self.side);
        let y = d.dot(self.axis.cross(self.side));
        let turn = y.atan2(x) / TAU + 0.5;
        let arc = self.length + self.rise * t;
        let value = self.tint * (0.942 + 0.117 * noise(p * 1.94));
        Vertex::new(p, n, value, CAMBIUM, turn, arc / 32., width)
    }
}

// The last orders of branches are thinner than a cell of the stem
// field. Loft full rings with the same bark coordinates along them.
// Keep every point at which a spray or a fork meets its parent.
struct Twig {
    path: Vec<V>,
    r0: f32,
    r1: f32,
    tint: V,
    near: bool,
}
impl Twig {
    fn append(&self, m: &mut Mesh, seed: &mut Rng) {
        let first = &self.path;
        let length: f32 = first.windows(2).map(|p| p[0].distance(p[1])).sum();
        if length < 0.00001 {
            return;
        }
        let sides = if self.near {
            9 + (self.r0 * 123.) as u32
        } else {
            6
        };
        let tone = self.tint * seed.range(0.667, 1.173);
        let phase = seed.angle();
        let offset = seed.range(0.0, 12.);
        let last = first.len() - 1;
        let mut side = (first[1] - first[0])
            .normalize_or(V::Y)
            .any_orthonormal_vector();
        let mut along = 0.;
        let mut tip = V::Y;
        let mut previous = 0;
        for i in 0..=last {
            let from = first[i.saturating_sub(1)];
            let to = first[i];
            let next = first[(i + 1).min(last)];
            let h = from.distance(to);
            let d = (to - from).normalize_or(tip);
            let enter = if i < 2 {
                d
            } else {
                (to - first[i - 2]).normalize_or(d)
            };
            let leave = (next - from).normalize_or(d);
            let spacing = if self.near { 0.063 } else { 0.184 };
            let steps = (h / spacing).ceil().max(1.) as usize;
            // Each growth interval has a low bow under its own weight
            // and a smaller lateral crook. Match both position and slope
            // at every node so that child shoots stay attached.
            let turn = phase + 3.99 * i as f32;
            let arc =
                side * (0.087 * turn.sin()) + d.cross(side) * (0.071 * turn.cos()) - V::Y * 0.052;
            let bow = arc - d * arc.dot(d);
            for j in 1..=steps {
                let t = j as f32 / steps as f32;
                let b = 1. - t;
                let g = along + h * t;
                let u = g / length;
                let curve = bow * (16. * t * t * b * b);
                let slope = bow * (32. * t * b * (1. - 2. * t));
                let p = from.lerp(to, t * t * (3. - 2. * t))
                    + t * b * h * (b * enter - t * leave)
                    + h * curve;
                tip = if i == 0 {
                    leave
                } else {
                    ((6. * t * b) * d
                        + enter * (b * b - 2. * t * b)
                        + leave * (t * t - 2. * t * b)
                        + slope)
                        .normalize_or(d)
                };
                side = (side - tip * side.dot(tip)).normalize_or(tip.any_orthonormal_vector());
                let across = tip.cross(side);
                let pulse =
                    0.075 * (phase + 17.01 * g).sin() + 0.039 * (phase * 1.76 + 41.13 * g).cos();
                let neck = 0.673 * smooth(self.r0 * 4.06, 0., g);
                let r = mix(self.r0, self.r1, u) * (1. + pulse + neck);
                let vein = phase + g * 1.42;
                let row = m.base();
                for j in 0..sides {
                    let a = j as f32 / sides as f32;
                    let phi = a * TAU;
                    let n = side * phi.cos() + across * phi.sin();
                    let rr = r
                        * (1. + 0.092 * (3. * phi + vein).cos() + 0.046 * (4. * phi + phase).sin());
                    let normal = (n + tip * (0.154 * pulse + 0.24 * neck)).normalize_or(n);
                    m.push(Vertex::new(
                        p + rr * n,
                        normal,
                        tone,
                        CAMBIUM,
                        a,
                        (offset + g * 3.47) / 32.,
                        r,
                    ));
                    if row > previous && i != 0 {
                        let k = (j + 1) % sides;
                        m.quad(previous + j, previous + k, row + k, row + j);
                    }
                }
                previous = row;
            }
            along += h;
        }
        let point = m.push(Vertex::new(
            first[last] + tip * self.r1 * 0.42,
            tip,
            tone * 0.62,
            CAMBIUM,
            0.5,
            (offset + length * 3.47) / 32.,
            self.r1,
        ));
        for j in 0..sides {
            m.idx
                .extend([previous + j, previous + (j + 1) % sides, point]);
        }
    }
}

#[derive(Default)]
pub struct Timber {
    spans: Vec<Span>,
    scars: Vec<scar::Scar>,
    twigs: Vec<Twig>,
    stems: u32,
}
impl Timber {
    pub(super) fn twig(&mut self, path: &[V], r0: f32, r1: f32, tint: V, near: bool) {
        self.twigs.push(Twig {
            path: path.to_vec(),
            r0,
            r1,
            tint,
            near,
        });
    }
    pub(super) fn grow(&mut self, path: &[V], r0: f32, r1: f32, color: V) {
        let mut seed = Rng(SEED + (self.stems + 1) * 7879);
        let mut p = path[0];
        let mut r = r0;
        let mut side = (path[1] - p).normalize_or(V::Y).any_orthonormal_vector();
        let mut length = seed.range(0., 11.);
        let grain_scale = (0.131 / r0).clamp(0.69, 2.14);
        let mut grain = length;
        self.stems += 1;
        let tone = color * seed.range(0.792, 1.176);
        let phase = seed.angle();
        let mut run = 0.;
        let total: f32 = path.windows(2).map(|p| p[0].distance(p[1])).sum();
        if total < 0.003 {
            return;
        }
        for i in 0..path.len() - 1 {
            let from = path[i];
            let to = path[i + 1];
            let chord = to - from;
            let h = chord.length();
            if h < 0.00001 {
                continue;
            }
            let last = i + 1 == path.len() - 1;
            let entry = if i == 0 {
                chord
            } else {
                (to - path[i - 1]).normalize_or(chord / h) * h
            };
            let exit = if last {
                chord
            } else {
                (path[i + 2] - from).normalize_or(chord / h) * h
            };
            let samples = (h / (0.076 + 0.394 * r)).ceil().max(3.) as usize;
            let bow = (seed.ball() * 0.653 + V::Y * 0.164) * h.min(0.76) * 0.111;
            let bend = bow - chord * (chord.dot(bow) / (h * h));
            for k in 1..=samples {
                let u = k as f32 / samples as f32;
                let b = 1. - u;
                let tip = from
                    + chord * (u * u * (3. - 2. * u))
                    + u * b * (b * entry - u * exit)
                    + bend * (16. * u * u * b * b);
                let rise = p.distance(tip);
                if rise < 0.00001 {
                    continue;
                }
                let axis = (tip - p) / rise;
                side = (side - axis * side.dot(axis)).normalize_or(axis.any_orthonormal_vector());
                let turn = rise * (0.41 * (length * 1.548 + phase).cos() + 0.123);
                side = side * turn.cos() + axis.cross(side) * turn.sin();
                let t = (run + h * u) / total;
                let radius = mix(r0, r1, t.powf(0.887));
                let neck = smooth(2.46 * r0, 0., run + h * u);
                let growth =
                    0.049 * (length * 4.12 + phase).sin() + 0.031 * (length * 8.46 + phase).cos();
                let next = radius * (1. + growth + neck * 0.238);
                self.spans.push(Span {
                    start: p,
                    end: tip,
                    r,
                    delta: next - r,
                    proj: axis / rise,
                    axis,
                    side,
                    tint: tone,
                    stem: self.stems,
                    length: grain,
                    rise: rise * grain_scale,
                });
                length += rise;
                grain += rise * grain_scale;
                p = tip;
                r = next;
            }
            run += h;
        }
    }

    // Sample the fitted axis and its varying radius, including the
    // curved shoulders between growth nodes. Flexible twigs yield.
    pub fn colliders(&self, stems: &mut Vec<crate::camera::Stem>) {
        for span in &self.spans {
            let a = span.start;
            let b = span.end;
            let r = span.r + span.delta.max(0.);
            if r > 0.029
                && a.y.min(b.y) < 6.924
                && a.x.max(b.x) > -3.945
                && a.x.min(b.x) < 5.03
                && a.z.min(b.z) < 6.419
                && a.z.max(b.z) > -24.367
            {
                stems.push(crate::camera::Stem {
                    a,
                    b,
                    radius: 1.16 * r,
                });
            }
        }
    }

    pub fn surface(&self) -> Mesh {
        let mut bounds = (V::splat(1e3), V::splat(-1e3));
        for part in &self.spans {
            let (lo, hi) = part.bounds();
            bounds = (bounds.0.min(lo), bounds.1.max(hi));
        }
        let (lo, hi) = bounds;
        let x = knots(lo.x, hi.x, |s| s.abs() - 2.53);
        let y = knots(lo.y, hi.y, |s| s - 6.49);
        let z = knots(lo.z, hi.z, |s| (-s - 23.76).max(s - 5.839));
        let mut layers = vec![Vec::<Footprint>::new(); y.len()];
        for (i, tube) in self.spans.iter().enumerate() {
            let (lo, hi) = tube.bounds();
            let stamp = Footprint {
                piece: i as u32,
                x: bounds_of(&x, lo.x, hi.x),
                z: bounds_of(&z, lo.z, hi.z),
            };
            for layer in &mut layers[bounds_of(&y, lo.y, hi.y)] {
                layer.push(stamp.clone());
            }
        }
        let sites = x.len() * z.len();
        let mut a = Plane::new(sites);
        let mut b = Plane::new(sites);
        let mut prev = Cells::new(sites);
        let mut next = Cells::new(sites);
        let mut mesh = Mesh::sized(5_100_000, 10_400_000);
        for k in 1..y.len() {
            b.stamp(&self.spans, &layers[k], &x, y[k], &z);
            let section = Slab {
                a: &a,
                b: &b,
                x: &x,
                z: &z,
                base: y[k - 1],
                top: y[k],
                spans: &self.spans,
            };
            section.build(&mut mesh, &mut next, &prev);
            std::mem::swap(&mut a, &mut b);
            std::mem::swap(&mut prev, &mut next);
        }
        let mut seed = Rng(SEED + 56731);
        for twig in &self.twigs {
            twig.append(&mut mesh, &mut seed);
        }
        for scar in &self.scars {
            scar.append(&mut mesh);
        }
        mesh
    }
}

// Continuous spacing allows the surface of an angled fork to cross
// from fine to coarse resolution without stitching separate meshes.
fn knots(lo: f32, hi: f32, reach: impl Fn(f32) -> f32) -> Vec<f32> {
    let mut x = lo - 0.085;
    let mut v = vec![];
    while x < hi + 0.117 {
        v.push(x);
        x += 0.01361 + 0.03049 * smooth(-0.36, 3.874, reach(x));
    }
    v
}
fn bounds_of(values: &[f32], a: f32, b: f32) -> std::ops::Range<usize> {
    values.partition_point(|x| *x < a)..values.partition_point(|x| *x <= b)
}
#[derive(Clone)]
struct Footprint {
    piece: u32,
    x: std::ops::Range<usize>,
    z: std::ops::Range<usize>,
}
struct Plane {
    data: Vec<Sample>,
    visited: Vec<usize>,
}
impl Plane {
    fn new(n: usize) -> Self {
        Self {
            data: vec![AIR; n],
            visited: Vec::new(),
        }
    }
    fn stamp(&mut self, spans: &[Span], active: &[Footprint], x: &[f32], y: f32, z: &[f32]) {
        for i in self.visited.drain(..) {
            self.data[i] = AIR;
        }
        for item in active {
            let tube = &spans[item.piece as usize];
            let k = tube.r * 0.628;
            for j in item.z.clone() {
                let row = j * x.len() + item.x.start;
                for (offset, &s) in x[item.x.clone()].iter().enumerate() {
                    let d = tube.envelope(v(s, y, z[j]));
                    if d > PAD {
                        continue;
                    }
                    let i = row + offset;
                    let old = self.data[i];
                    if d >= old.d + k {
                        continue;
                    }
                    let blended = if old.d > PAD {
                        self.visited.push(i);
                        d
                    } else if spans[old.piece as usize].stem == tube.stem {
                        d.min(old.d)
                    } else {
                        smin(old.d, d, k)
                    };
                    let piece = if old.d < d { old.piece } else { item.piece };
                    self.data[i] = Sample { d: blended, piece };
                }
            }
        }
    }
}

struct Cells {
    ids: Vec<u32>,
    touched: Vec<usize>,
}
impl Cells {
    fn new(n: usize) -> Self {
        Self {
            ids: vec![u32::MAX; n],
            touched: vec![],
        }
    }
}
struct Slab<'a> {
    a: &'a Plane,
    b: &'a Plane,
    x: &'a [f32],
    z: &'a [f32],
    base: f32,
    top: f32,
    spans: &'a [Span],
}

impl Slab<'_> {
    fn build(&self, m: &mut Mesh, now: &mut Cells, prev: &Cells) {
        let stride = self.x.len();
        for i in now.touched.drain(..) {
            now.ids[i] = u32::MAX;
        }
        for plane in [self.a, self.b] {
            for &k in &plane.visited {
                if plane.data[k].d >= 0. {
                    continue;
                }
                for i in [k, k - 1, k - stride, k - stride - 1] {
                    if now.ids[i] != u32::MAX {
                        continue;
                    }
                    now.touched.push(i);
                    now.ids[i] = self.node(m, i, stride);
                }
            }
        }
        let a = &self.a.data;
        let b = &self.b.data;
        let later = &now.ids;
        let earlier = &prev.ids;
        for &i in &now.touched {
            if later[i] >= u32::MAX - 1 {
                continue;
            }
            let inside = a[i].d < 0.;
            let mut face = |left, diagonal, right| {
                debug_assert!(left < m.base() && diagonal < m.base() && right < m.base());
                if inside {
                    m.quad(later[i], left, diagonal, right);
                } else {
                    m.quad(later[i], right, diagonal, left);
                }
            };
            if (a[i + 1].d < 0.) != inside {
                face(earlier[i], earlier[i - stride], later[i - stride]);
            }
            if (b[i].d < 0.) != inside {
                face(later[i - stride], later[i - stride - 1], later[i - 1]);
            }
            if (a[i + stride].d < 0.) != inside {
                face(later[i - 1], earlier[i - 1], earlier[i]);
            }
        }
    }
    fn node(&self, m: &mut Mesh, i: usize, stride: usize) -> u32 {
        let a = &self.a.data;
        let b = &self.b.data;
        let sites = [
            a[i],
            a[i + 1],
            b[i],
            b[i + 1],
            a[i + stride],
            a[i + stride + 1],
            b[i + stride],
            b[i + stride + 1],
        ];
        if sites.iter().all(|s| s.d < 0.) {
            return u32::MAX - 1;
        }
        let d = sites.map(|s| s.d);
        let x = i % stride;
        let z = i / stride;
        let size = v(
            self.x[x + 1] - self.x[x],
            self.top - self.base,
            self.z[z + 1] - self.z[z],
        );
        let origin = v(self.x[x], self.base, self.z[z]);
        let mut crossings = V::ZERO;
        let mut count = 0.;
        let mut nearest = sites[0];
        for (k, s) in sites.iter().enumerate() {
            if s.d.abs() < nearest.d.abs() {
                nearest = *s;
            }
            let corner = v((k & 1) as f32, ((k >> 1) & 1) as f32, (k >> 2) as f32);
            for (bit, axis) in [(1, V::X), (2, V::Y), (4, V::Z)] {
                if k & bit != 0 || (s.d < 0.) == (d[k + bit] < 0.) {
                    continue;
                }
                crossings += corner + axis * (s.d / (s.d - d[k + bit]));
                count += 1.;
            }
        }
        let p = origin + (crossings / count) * size;
        let n = v(
            d[1] - d[0] + d[3] - d[2] + d[5] - d[4] + d[7] - d[6],
            d[2] - d[0] + d[3] - d[1] + d[6] - d[4] + d[7] - d[5],
            d[4] - d[0] + d[5] - d[1] + d[6] - d[2] + d[7] - d[3],
        ) / size;
        let span = &self.spans[nearest.piece as usize];
        let vertex = span.bark(p, n.normalize_or(V::Y));
        let junction = sites
            .iter()
            .any(|s| s.d < PAD && self.spans[s.piece as usize].stem != span.stem);
        m.push(if junction { vertex.junction() } else { vertex })
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::collections::{HashMap, HashSet};

    #[test]
    fn a_fork_has_a_single_closed_surface() {
        let mut tree = Timber::default();
        let knee = v(0.061, 0.87, 0.04);
        let top = v(0.294, 1.54, 0.19);
        tree.grow(&[V::ZERO, knee, top], 0.197, 0.089, BARK);
        tree.grow(
            &[knee, v(-0.253, 1.087, 0.183), v(-0.75, 1.216, 0.244)],
            0.104,
            0.056,
            BARK,
        );
        let m = tree.surface();
        assert!(m.verts.len() > 700);
        let mut adj = vec![Vec::<u32>::new(); m.verts.len()];
        let mut boundary = HashMap::<(u32, u32), i32>::new();
        for &[a, b, c] in m.idx.as_chunks::<3>().0 {
            assert!(a != b && b != c && a != c);
            for (i, j) in [(a, b), (b, c), (c, a)] {
                adj[i as usize].push(j);
                *boundary.entry((i.min(j), i.max(j))).or_default() += if i < j { 1 } else { -1 };
            }
        }
        assert!(boundary.values().all(|&count| count == 0));
        let mut seen = HashSet::new();
        let mut pending = vec![0];
        while let Some(i) = pending.pop() {
            if seen.insert(i) {
                pending.extend(&adj[i as usize]);
            }
        }
        assert_eq!(seen.len(), m.verts.len());
        assert!(
            m.verts
                .iter()
                .all(|v| v.pos().is_finite() && v.norm().length_squared() > 0.91)
        );
    }
}
