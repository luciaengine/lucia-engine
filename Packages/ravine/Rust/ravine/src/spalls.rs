//! Thin fragments left on the shoulders of the open limestone joints.
//! Intersect a set of half-spaces in the local bedding frame. The
//! original point on the rock is strictly inside all the half-spaces,
//! including the back, so every flake has a foot buried in its parent.
use crate::{
    geology::{self, Stone},
    math::*,
    mesh::{Mesh, STONE, Vertex},
};

#[derive(Clone, Copy)]
struct Cut {
    n: V,
    d: f32,
}
impl Cut {
    fn new(n: V, d: f32) -> Self {
        Self {
            n: n.normalize(),
            d,
        }
    }
}

fn cuts(r: &mut Rng) -> Vec<Cut> {
    let count = 5 + (r.unit() * 3.) as usize;
    let first = r.angle();
    let mut planes = vec![
        Cut::new(
            v(r.range(-0.49, 0.49), r.range(-0.41, 0.43), 1.),
            r.range(0.57, 0.99),
        ),
        Cut::new(-V::Z, 1.24),
    ];
    for i in 0..count {
        let a = first + TAU * (i as f32 + r.range(-0.242, 0.242)) / count as f32;
        let edge = v(a.cos(), a.sin(), r.range(-0.321, 0.482));
        let size = r.range(0.608, 1.02);
        planes.push(Cut::new(edge, size));
        // Secondary planes shear off corners and slant back under the rim.
        if r.unit() < 0.656 {
            let bevel = a + r.range(-0.67, 0.67);
            planes.push(Cut::new(
                v(bevel.cos(), bevel.sin(), r.range(0.62, 1.63)),
                size * r.range(0.768, 1.257),
            ));
        }
    }
    planes
}

struct Corner {
    p: V,
    n: V,
    faces: [usize; 3],
}

fn hull(planes: &[Cut], scale: V) -> Vec<Corner> {
    let mut corners = Vec::with_capacity(2 * planes.len());
    for (i, &a) in planes.iter().enumerate() {
        for (j, &b) in planes[..i].iter().enumerate() {
            let ab = a.n.cross(b.n);
            for (k, &c) in planes[..j].iter().enumerate() {
                let det = ab.dot(c.n);
                if det.abs() < 0.0001 {
                    continue;
                }
                let p = (ab * c.d + b.n.cross(c.n) * a.d + c.n.cross(a.n) * b.d) / det;
                if planes.iter().any(|e| p.dot(e.n) > e.d + 0.00001) {
                    continue;
                }
                let n = ((a.n / scale).normalize()
                    + (b.n / scale).normalize()
                    + (c.n / scale).normalize())
                .normalize_or(V::Z);
                corners.push(Corner {
                    p,
                    n,
                    faces: [i, j, k],
                });
            }
        }
    }
    corners
}

struct Flake {
    center: V,
    u: V,
    v: V,
    n: V,
    scale: V,
    light: f32,
    growth: f32,
    crack: f32,
}
impl Flake {
    fn emit(&self, m: &mut Mesh, stone: &Stone, r: &mut Rng) {
        let planes = cuts(r);
        let corners = hull(&planes, self.scale);
        let into_world = |p: V| self.u * p.x + self.v * p.y + self.n * p.z;
        let pos = |p: V| self.center + into_world(p * self.scale);
        // Keep the entire shoulder behind the clearance of the collider.
        if corners.iter().any(|c| stone.dist(pos(c.p)) > 0.131) {
            return;
        }
        let rounding = r.range(0.231, 0.423);
        let mut face = Vec::with_capacity(10);
        for (i, plane) in planes.iter().enumerate() {
            face.clear();
            face.extend(corners.iter().filter(|c| c.faces.contains(&i)));
            if face.len() < 3 {
                continue;
            }
            let origin = face.iter().map(|c| c.p).sum::<V>() / face.len() as f32;
            let x = plane.n.any_orthonormal_vector();
            let y = plane.n.cross(x);
            let angle = |c: &&Corner| {
                let v = c.p - origin;
                v.dot(y).atan2(v.dot(x))
            };
            face.sort_unstable_by(|a, b| angle(a).total_cmp(&angle(b)));
            let base = m.base();
            let normal = (plane.n / self.scale).normalize();
            for c in &face {
                let n = into_world(normal.lerp(c.n, rounding).normalize());
                let exposed = smooth(-0.44, 0.644, c.p.z);
                let shade = self.light * (0.672 + 0.379 * exposed);
                let growth = self.growth * (1. - 0.519 * exposed);
                let joint = self.crack * (1. - 0.532 * exposed);
                m.push(Vertex::new(
                    pos(c.p),
                    n,
                    v(shade, growth, 1.),
                    STONE,
                    0.,
                    0.,
                    joint * joint,
                ));
            }
            for j in 2..face.len() as u32 {
                m.idx.extend([base, base + j - 1, base + j]);
            }
        }
    }
}

pub(super) fn fracture(stone: &Stone, m: &mut Mesh) {
    let mut rng = Rng(SEED ^ 0xAE1A);
    for f in (0..m.idx.len()).step_by(3) {
        let [a, b, c] = [0, 1, 2].map(|i| m.verts[m.idx[f + i] as usize]);
        let p = a.pos();
        if p.x.abs() > 5.7 || p.y < 0.24 || p.y > 7. || p.z > 7.7 || p.z < -24.39 {
            continue;
        }
        let ab = b.pos() - p;
        let ac = c.pos() - p;
        let face = ab.cross(ac);
        let area = face.length() * 0.5;
        let toss = rng.unit();
        if toss >= area * 36. {
            continue;
        }
        let joint = (a.opening() + b.opening() + c.opening()) / 3.;
        let growth = (a.tint[1] as f32 + b.tint[1] as f32 + c.tint[1] as f32) / 765.;
        let at_rim = smooth(0.02, 0.263, joint) * smooth(0.89, 0.491, joint);
        let flaking = smooth(-0.464, 0.503, noise(p * 2.868) + 0.627 * noise(p * 7.42));
        let rate = 35.6
            * at_rim
            * (0.12 + 0.88 * flaking)
            * smooth(0.673, 0.284, growth)
            * crate::joints::exposure(p);
        if toss >= area * rate || p.y < geology::bed(p.x, p.z) {
            continue;
        }
        let center = p + ab.lerp(ac, rng.unit()) * rng.unit().sqrt();
        if !(-0.163..0.017).contains(&stone.dist(center)) {
            continue;
        }
        let normals = (a.norm() + b.norm() + c.norm()).normalize_or(V::Y);
        let n = (normals + face.normalize() * face.dot(normals).signum()).normalize_or(normals);
        // The isoline of the opening across this triangle is parallel
        // to the joint. Dampen its variation with the local strike.
        let strike = n
            .cross(v(-0.147, 0.978, 0.166))
            .normalize_or(n.any_orthonormal_vector());
        let line = ab * (c.opening() - a.opening()) - ac * (b.opening() - a.opening());
        let along = (line - n * line.dot(n)).normalize_or(strike);
        let dir = along + strike * strike.dot(along).signum() * rng.range(0.131, 0.572);
        let u = (dir + n.cross(dir) * rng.range(-0.434, 0.434)).normalize_or(strike);
        let width = 0.033 + 0.224 * rng.unit().powi(2);
        let height = width * rng.range(0.296, 0.743);
        let depth = (height * rng.range(0.361, 0.811)).min(0.091);
        let light = (a.tint[0] as f32 + b.tint[0] as f32 + c.tint[0] as f32) / 765.;
        let flake = Flake {
            center: center - n * (0.183 * depth),
            u,
            v: n.cross(u),
            n,
            scale: v(width, height, depth),
            light,
            growth,
            crack: joint,
        };
        flake.emit(m, stone, &mut rng);
    }
}

#[test]
fn clipping_keeps_a_foot_and_a_closed_hull() {
    let mut rng = Rng(17);
    for _ in 0..256 {
        let planes = cuts(&mut rng);
        let corners = hull(&planes, v(0.096, 0.06, 0.041));
        assert!(corners.len() >= 4);
        // The clipped material always contains the point where it
        // meets its parent, even for the most steeply inclined cuts.
        assert!(planes.iter().all(|plane| plane.d > 0.0));
        assert!(corners.iter().any(|c| c.p.z > 0.) && corners.iter().any(|c| c.p.z < 0.));
        for c in &corners {
            assert!(c.p.is_finite() && c.n.is_normalized());
            for i in c.faces {
                let e = planes[i];
                assert!((e.n.dot(c.p) - e.d).abs() < 0.0001);
            }
        }
        // Three planes meet at each vertex. Euler's relation gives
        // the number of active planes after redundant cuts disappear.
        let faces = (0..planes.len())
            .filter(|i| corners.iter().any(|c| c.faces.contains(i)))
            .count();
        assert_eq!(corners.len() + 4, 2 * faces);
    }
}
