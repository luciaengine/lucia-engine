//! Short probes for roots and debris on the *displaced* cliff mesh.
//! Keep just the triangle indices during growth. The signed distance field
//! still handles large-scale placement and collision after this is dropped.
use crate::{math::*, mesh::Mesh};

const END: u32 = u32::MAX;
const X: usize = 64;
const Y: usize = 64;
const Z: usize = 224;

pub struct Support {
    heads: Vec<u32>,
    links: Vec<u32>,
}

pub struct Landing {
    pub time: f32,
    pub vertices: [u32; 3],
    pub weights: [f32; 3],
}

fn cell(p: V) -> glam::UVec3 {
    ((p + v(8., 4., 31.)) * 4.)
        .clamp(V::ZERO, v((X - 1) as f32, (Y - 1) as f32, (Z - 1) as f32))
        .as_uvec3()
}
fn offset(x: u32, y: u32, z: u32) -> usize {
    x as usize + X * (y as usize + Y * z as usize)
}

impl Support {
    pub fn new(rock: &Mesh) -> Self {
        let mut heads = vec![END; X * Y * Z];
        let mut links = Vec::with_capacity(rock.idx.len() / 3);
        for (i, &tri) in rock.idx.as_chunks::<3>().0.iter().enumerate() {
            let [a, b, c] = tri.map(|k| rock.verts[k as usize].pos());
            let p = cell((a + b + c) * (1. / 3.));
            let id = offset(p.x, p.y, p.z);
            links.push(std::mem::replace(&mut heads[id], i as u32));
        }
        Self { heads, links }
    }

    // At centimetre scale the irradiance probes miss the small patch
    // of shade around a root or a stranded leaf. Integrate the footprint
    // into the rock vertices before the moss shoots inherit their light.
    pub fn shelter(&self, m: &mut Mesh, a: V, b: V, r: f32, density: f32) {
        let lo = cell(a.min(b) - V::splat(r + 0.097));
        let hi = cell(a.max(b) + V::splat(r + 0.097));
        let axis = b - a;
        let scale = 1. / axis.length_squared().max(1e-9);
        let inv = 1. / (r * r);
        let triangles = m.idx.as_chunks::<3>().0;
        for z in lo.z..=hi.z {
            for y in lo.y..=hi.y {
                for x in lo.x..=hi.x {
                    let mut i = self.heads[offset(x, y, z)];
                    while i != END {
                        let tri = triangles[i as usize];
                        i = self.links[i as usize];
                        for k in tri {
                            let v = &mut m.verts[k as usize];
                            let delta = v.pos() - a;
                            let t = (delta.dot(axis) * scale).clamp(0., 1.);
                            let d = (delta - t * axis).length_squared() * inv;
                            if d < 1. {
                                let light = 1. - density * (1. - d).powi(3);
                                v.tint[2] = v.tint[2].min((light * 255.) as u8);
                            }
                        }
                    }
                }
            }
        }
    }

    // Intersect a descending parabola with the displaced rock. Project
    // gravity onto the plane of each candidate triangle, then use the
    // barycentric coordinates of the first contact to route the water.
    pub fn landing(&self, m: &Mesh, p: V, velocity: V, mut end: f32) -> Option<Landing> {
        debug_assert!(velocity.y <= 0.);
        let last = p + velocity * end - V::Y * (4.905 * end * end);
        let lo = cell(p.min(last) - 0.194);
        let hi = cell(p.max(last) + 0.194);
        let mut hit = None;
        let triangles = m.idx.as_chunks::<3>().0;
        for z in lo.z..=hi.z {
            for y in (lo.y..=hi.y).rev() {
                for x in lo.x..=hi.x {
                    let mut i = self.heads[offset(x, y, z)];
                    while i != END {
                        let tri = triangles[i as usize];
                        i = self.links[i as usize];
                        let [a, b, c] = tri.map(|k| m.verts[k as usize].pos());
                        let u = b - a;
                        let w = c - a;
                        let normal = u.cross(w);
                        let pos = p - a;
                        let accel = -4.905 * normal.y;
                        let speed = normal.dot(velocity);
                        let height = normal.dot(pos);
                        let disc = speed * speed - 4. * accel * height;
                        if disc < 0. || normal.length_squared() < 1e-18 {
                            continue;
                        }
                        // The product of the roots avoids cancellation
                        // on nearly vertical planes. An exactly parallel
                        // or linear case has at most one finite root.
                        let q = -0.5 * (speed + disc.sqrt().copysign(speed));
                        for t in [q / accel, height / q] {
                            if !(t > 0. && t < end) {
                                continue;
                            }
                            let d = pos + velocity * t - V::Y * (4.905 * t * t);
                            let area = normal.length_squared();
                            let s = d.cross(w).dot(normal);
                            let r = u.cross(d).dot(normal);
                            if s >= 0. && r >= 0. && s + r <= area {
                                end = t;
                                hit = Some(Landing {
                                    time: t,
                                    vertices: tri,
                                    weights: [(area - s - r) / area, s / area, r / area],
                                });
                            }
                        }
                    }
                }
            }
        }
        hit
    }

    // Drop a sample into the joint from above, after surface displacement.
    // The cleft is narrower than one cell in the collision field.
    pub fn cleft(&self, m: &Mesh, z: f32, across: f32) -> Option<V> {
        let x = across - crate::geology::cleft(v(0., 0.915, z));
        [1.207, 0.939, 0.671]
            .into_iter()
            .find_map(|y| self.probe(m, v(x, y, z), V::Y))
    }

    // Seedlings on the edge of a deep fissure can have their entire
    // normal line in the opening. In this case the nearest rim is a more
    // plausible support than extending the root through empty space.
    pub fn nearest(&self, m: &Mesh, p: V, radius: f32) -> Option<(V, V)> {
        let margin = V::splat(radius + 0.151);
        let lo = cell(p - margin);
        let hi = cell(p + margin);
        let mut best = radius * radius;
        let mut result = None;
        let triangles = m.idx.as_chunks::<3>().0;
        for z in lo.z..=hi.z {
            for y in lo.y..=hi.y {
                for x in lo.x..=hi.x {
                    let mut i = self.heads[offset(x, y, z)];
                    while i != END {
                        let tri = triangles[i as usize];
                        i = self.links[i as usize];
                        let [a, b, c] = tri.map(|k| m.verts[k as usize]);
                        let nearest = closest_point(p, a.pos(), b.pos(), c.pos());
                        let d = nearest.distance_squared(p);
                        if d < best {
                            let n = (b.pos() - a.pos())
                                .cross(c.pos() - a.pos())
                                .normalize_or_zero();
                            if n == V::ZERO {
                                continue;
                            }
                            best = d;
                            result = Some((nearest, n));
                        }
                    }
                }
            }
        }
        result
    }

    /// Find the closest intersection in either direction along the local
    /// normal. The extra margin includes centroids in neighbouring bins.
    pub fn probe(&self, m: &Mesh, p: V, n: V) -> Option<V> {
        self.trace(m, p, n, 0.14)
    }

    pub fn trace(&self, m: &Mesh, p: V, n: V, reach: f32) -> Option<V> {
        self.surface(m, p, n, reach).map(|(p, _)| p)
    }

    // Runners turn with the slope. Interpolate the same surface normal
    // as the material to avoid a sudden kink at a triangle edge.
    pub fn surface(&self, m: &Mesh, p: V, n: V, reach: f32) -> Option<(V, V)> {
        let margin = reach * n.abs() + 0.141;
        let lo = cell(p - margin);
        let hi = cell(p + margin);
        let mut best = reach;
        let mut result = None;
        let triangles = m.idx.as_chunks::<3>().0;
        for z in lo.z..=hi.z {
            for y in lo.y..=hi.y {
                for x in lo.x..=hi.x {
                    let mut i = self.heads[offset(x, y, z)];
                    while i != END {
                        let tri = triangles[i as usize];
                        i = self.links[i as usize];
                        let [a, b, c] = tri.map(|k| m.verts[k as usize].pos());
                        let u = b - a;
                        let v = c - a;
                        let perp = n.cross(v);
                        let det = u.dot(perp);
                        if det.abs() < 1e-10 {
                            continue;
                        }
                        let d = p - a;
                        let s = d.dot(perp) / det;
                        if !(-0.00001..=1.00001).contains(&s) {
                            continue;
                        }
                        let q = d.cross(u);
                        let t = n.dot(q) / det;
                        if t < -0.00001 || s + t > 1.00001 {
                            continue;
                        }
                        let h = v.dot(q) / det;
                        if h.abs() < best {
                            best = h.abs();
                            let [a, b, c] = tri.map(|k| m.verts[k as usize].norm());
                            let normal = (a * (1. - s - t) + b * s + c * t).normalize_or(n);
                            result = Some((p + n * h, normal));
                        }
                    }
                }
            }
        }
        result
    }
}

fn closest_point(p: V, a: V, b: V, c: V) -> V {
    let ab = b - a;
    let ac = c - a;
    let ap = p - a;
    let normal = ab.cross(ac);
    let s = ap.cross(ac).dot(normal);
    let t = ab.cross(ap).dot(normal);
    let det = normal.length_squared();
    if det > 1e-20 && s >= 0. && t >= 0. && s + t <= det {
        return a + (ab * s + ac * t) / det;
    }
    let project = |a: V, b: V| {
        let axis = b - a;
        a + axis * ((p - a).dot(axis) / axis.length_squared().max(1e-20)).clamp(0., 1.)
    };
    let nearer = |a: V, b: V| {
        if a.distance_squared(p) < b.distance_squared(p) {
            a
        } else {
            b
        }
    };
    nearer(project(a, b), nearer(project(b, c), project(c, a)))
}
