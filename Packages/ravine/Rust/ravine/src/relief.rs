// Local refinement of the surface net. All triangles sharing an edge use
// exactly the same split, including at the boundary of each detail zone.
use crate::{
    geology::Stone,
    math::*,
    mesh::{Mesh, STONE, Vertex},
};

const NONE: u32 = u32::MAX;
struct EdgeCache {
    heads: Vec<u32>,
    links: Vec<[u32; 3]>,
    level: u32,
}
impl EdgeCache {
    fn split(&mut self, mesh: &mut Mesh, x: u32, y: u32) -> u32 {
        let i = x.min(y);
        let j = x.max(y);
        let mut link = self.heads[i as usize];
        while link != NONE {
            let [end, vertex, next] = self.links[link as usize];
            if end == j {
                return vertex;
            }
            link = next;
        }
        let a = mesh.verts[i as usize];
        let b = mesh.verts[j as usize];
        let p = (a.pos() + b.pos()) * 0.5;
        let edge = b.pos() - a.pos();
        let size = edge.length_squared();
        if self.level == 0 {
            if p.y > 8.53
                || p.y < -3.2
                || p.x.abs() > 5.97
                || (p.z > 9.51 && (p.z > 18.51 || p.y > 3.61 || p.x.abs() > 2.67))
                || p.z < -26.6
                || size < 0.105 * 0.105
            {
                return NONE;
            }
        } else if self.level >= 2 {
            let priority = p.distance_squared(crate::hydraulics::IMPACT) < 2.26 * 2.26;
            if self.level == 2 {
                if size < 0.023 * 0.023 {
                    return NONE;
                }
                if !priority {
                    let k = crate::joints::exposure(p);
                    if k < 0.18
                        || p.y > 6.85
                        || (p.y < 0.54 && (p.x > 3.32 || p.y < -2.31))
                        || ((p.y < 0. || p.y > 5.62 || size < 0.057 * 0.057)
                            && !crate::joints::near_plane(p, 0.131))
                    {
                        return NONE;
                    }
                }
            } else if size < 0.021 * 0.021
                || p.y > 5.16
                || p.y < 0.07
                || p.z > 5.13
                || p.x.abs() > 4.64
                || crate::joints::exposure(p) < 0.477
                || !crate::joints::near_plane(p, 0.051)
            {
                return NONE;
            }
        } else {
            let outcrop = p.y < 2.1 && p.y > -0.5 && p.z.abs() < 3.35 && p.x.abs() < 3.42;
            let sill =
                p.z < -22.1 && p.z > -26.1 && p.y > -0.81 && p.y < 5.55 && (p.x + 1.6).abs() < 2.3;
            let riffles =
                (9.1..15.6).contains(&p.z) && p.y < 2.14 && p.y > -0.36 && p.x.abs() < 2.29;
            let wall = p.y < 3.6 && p.y > -0.7 && p.z.abs() < 7.65 && p.x < -0.76 && p.x > -3.67;
            let bridge = p.y < 3.4 && p.y > -0.38 && p.z.abs() < 15.74 && p.x > 0.21 && p.x < 4.96;
            if size < 0.049 * 0.049
                || !(outcrop
                    || sill
                    || wall
                    || bridge
                    || riffles
                    || (p.y < 7.7
                        && p.y > -2.73
                        && crate::joints::exposure(p) > 0.144
                        && !(p.y < -0.52 && p.x > 3.5)))
            {
                return NONE;
            }
        }
        // Project onto the two endpoint tangent planes. The bend is limited
        // at sharp corners and the tips of thin overhangs.
        let n = (a.norm() + b.norm()).normalize_or(a.norm());
        let delta = 0.125 * edge.dot(b.norm() - a.norm());
        let light = (a.tint[0] as f32 + b.tint[0] as f32) / 510.;
        let id = mesh.push(Vertex::plain(
            p + n * delta.clamp(-0.02, 0.02),
            n,
            V::splat(light),
            STONE,
        ));
        let head = &mut self.heads[i as usize];
        self.links.push([j, id, *head]);
        *head = self.links.len() as u32 - 1;
        id
    }
}
fn subdivide(mesh: &mut Mesh, original: &[u32], level: u32) {
    let mut edges = EdgeCache {
        heads: vec![NONE; mesh.verts.len()],
        links: vec![],
        level,
    };
    let extra = match level {
        2 => 3 * 3_200_000,
        3 => 3 * 2_400_000,
        _ => original.len(),
    };
    mesh.idx.reserve(original.len() + extra);
    for &[a, b, c] in original.as_chunks::<3>().0 {
        let mut t = [a, b, c];
        let mut m = [
            edges.split(mesh, a, b),
            edges.split(mesh, b, c),
            edges.split(mesh, c, a),
        ];
        match m.iter().filter(|&&id| id != NONE).count() {
            0 => mesh.idx.extend(t),
            1 => {
                let k = m.iter().position(|&id| id != NONE).unwrap();
                t.rotate_left(k);
                let [a, b, c] = t;
                mesh.idx.extend([a, m[k], c, m[k], b, c]);
            }
            2 => {
                let k = (m.iter().position(|&id| id == NONE).unwrap() + 1) % 3;
                t.rotate_left(k);
                m.rotate_left(k);
                let [a, b, c] = t;
                let [u, v, _] = m;
                let pos = |i: u32| mesh.verts[i as usize].pos();
                mesh.idx.extend([u, b, v]);
                if pos(a).distance_squared(pos(v)) < pos(c).distance_squared(pos(u)) {
                    mesh.idx.extend([a, u, v, v, c, a])
                } else {
                    mesh.idx.extend([a, u, c, c, u, v])
                }
            }
            _ => {
                let [u, v, w] = m;
                mesh.idx.extend([a, u, w, u, b, v, v, c, w, u, v, w]);
            }
        }
    }
}

// The normals on a projecting ridge converge inside the rock. An
// incision deeper than the local radius would turn the ridge inside
// out. Estimate the two limiting curvatures along its incident edges.
fn curvature(m: &Mesh) -> Vec<[f32; 2]> {
    let mut bounds = vec![[0.0f32; 2]; m.verts.len()];
    for &[a, b, c] in m.idx.as_chunks::<3>().0 {
        for (i, j) in [(a, b), (b, c), (c, a)] {
            if i >= j {
                continue;
            }
            let [p, q] = [i, j].map(|i| m.verts[i as usize]);
            let delta = q.pos() - p.pos();
            let k = (q.norm() - p.norm()).dot(delta) / delta.length_squared().max(0.000061);
            let side = usize::from(k < 0.);
            for i in [i, j] {
                let v = &mut bounds[i as usize][side];
                *v = v.max(k.abs());
            }
        }
    }
    bounds
}
fn limit(d: f32, curvature: [f32; 2]) -> f32 {
    let k = curvature[usize::from(d >= 0.)];
    let radius = if d >= 0. { 0.13 } else { 0.327 };
    let compression = (d.abs() * (1.12 * k).max(1. / radius) - 0.58).max(0.);
    d / (1. + compression * compression / (compression + 0.42))
}

// At the tip of an exceptionally narrow joint, opposite faces may
// still cross as they recede. Open a small projected area using its
// gradient in the tangent plane, preserving the depth of the incision.
fn open_rims(m: &mut Mesh, rest: &[V]) {
    for _ in 0..2 {
        for &face in m.idx.as_chunks::<3>().0 {
            let [a, b, c] = face.map(|i| m.verts[i as usize]);
            let (p, q, r) = (a.pos(), b.pos(), c.pos());
            let tri = (q - p).cross(r - p);
            let [x, y, z] = face.map(|i| rest[i as usize]);
            let dir = (y - x).cross(z - x);
            let dot = tri.dot(dir);
            if dot > 0. && dot * dot >= 0.003 * tri.length_squared() * dir.length_squared() {
                continue;
            }
            let n = dir.normalize_or(V::Y);
            let grad = [n.cross(r - q), n.cross(p - r), n.cross(q - p)];
            let sq = grad.iter().map(|g| g.length_squared()).sum::<f32>();
            let step = ((0.063 * tri.length() - n.dot(tri)) / sq.max(1e-10)).clamp(0., 0.116);
            for (i, g) in face.into_iter().zip(grad) {
                let vert = &mut m.verts[i as usize];
                vert.p = (vert.pos() + (g * step).clamp_length_max(0.007)).to_array();
            }
        }
    }
}

impl Stone {
    pub fn refine(&self, m: &mut Mesh) {
        // Use the entire second subdivision for reflections. Each pass
        // has one watertight topology, so edges shared between draw cells
        // can carry just as much displacement as the rest of the cliff.
        for level in 0..2 {
            let previous = std::mem::take(&mut m.idx);
            subdivide(m, &previous, level);
        }
        let mirror = std::mem::take(&mut m.idx);
        subdivide(m, &mirror, 2);
        let ledges = std::mem::take(&mut m.idx);
        subdivide(m, &ledges, 3);
        drop(ledges);
        m.reduce(0, &mirror);
        drop(mirror);
        let curvature = curvature(m);
        let rest = m.verts.iter().map(Vertex::pos).collect::<Vec<_>>();
        for (vert, curves) in m.verts.iter_mut().zip(curvature) {
            let p = vert.pos();
            let n = vert.norm().normalize_or(V::Y);
            let q = v(
                p.x + 0.21 * p.z,
                p.y + 0.11 * p.x - 0.09 * p.z,
                p.z - 0.17 * p.x,
            );
            let band = noise(q * v(3.21, 6.17, 3.54));
            let moisture = 0.42 * noise(p * 0.96) + 0.22 * noise(p * 2.83) + 0.16 * band;
            let near_water = smooth(0., 0.133, p.y) * smooth(2.07, 0.34, p.y);
            let exposure =
                smooth(0.56, 0.94, n.y) * smooth(0.56, 0.91, p.y) * smooth(3.13, 1.86, p.z.abs());
            let exposed = smooth(-0.16, 0.39, noise(q * 1.83) + 0.49 * noise(p * 4.2));
            let seep = smooth(-1.18, -1.95, p.x)
                * smooth(8.42, 3.8, p.z.abs())
                * smooth(0.22, 0.72, p.y)
                * smooth(4.85, 2.52, p.y);
            let runoff = noise(p * v(4.7, 0.95, 4.7));
            let bench = smooth(-0.49, -1.26, p.x)
                * smooth(7.74, 6.76, p.z.abs())
                * smooth(3.82, 4.65, p.z.abs())
                * smooth(3.01, 2.14, p.y);
            let wash = bench
                * smooth(1.74, 1.17, p.y + 0.183 * band)
                * smooth(-0.013, 0.34, p.y)
                * smooth(-0.23, 0.56, n.z * -p.z.signum() + 0.49 * n.x);
            let cove = bench * smooth(3.47, 5.29, p.z);
            let scree =
                smooth(-0.93, -1.46, p.x) * smooth(3.82, 2.98, p.z.abs()) * smooth(2.12, 1.63, p.y);
            let terrace = smooth(0.18, 1., p.x)
                * smooth(4.73, 6.42, -p.z)
                * smooth(11.28, 10., -p.z)
                * smooth(1.62, 0.31, p.y);
            let seepage = smooth(2.17, 2.71, p.x)
                * smooth(3.98, 3.54, p.x)
                * smooth(-9.33, -8.65, p.z)
                * smooth(-6.34, -6.979, p.z)
                * smooth(1.41, 0.756, p.y);
            let spring = smooth(-10.238, -11.179, p.z)
                * smooth(-15.27, -12.886, p.z)
                * smooth(0.327, 1.11, p.x)
                * smooth(3.674, 1.94, p.x)
                * smooth(1.098, 2.4, p.y);
            let cascade = smooth(10.24, 11.87, p.z)
                * smooth(19.46, 16.28, p.z)
                * smooth(3.21, 1.76, p.y)
                * smooth(0.91, 0.32, p.y - crate::hydraulics::grade(p.z))
                * smooth(-0.31, 0.54, n.y);
            let spur = smooth(0.16, -0.47, p.x)
                * smooth(0.33, 0.83, p.y)
                * smooth(1.87, 1.3, p.y)
                * smooth(3.43, 2.1, -p.z)
                * smooth(0.95, 1.51, -p.z);
            let wear = spur
                * smooth(-0.11, 0.36, n.y)
                * smooth(-0.68, 0.43, band + noise(p * 6.92) + 0.38 * noise(p * 2.7));
            // Wind and runoff strip the thinnest soil off convex ridges.
            // New growth survives alongside them in the recessed seams.
            let ledge = spur * smooth(0.67, 1.11, p.y);
            let crest = smooth(0.49, 0.93, n.y + 0.29 * n.x);
            let cleavage = noise(q * v(6.8, 2.71, 2.54)) + 0.33 * band;
            let erosion = smooth(-0.261, 0.31, cleavage + 0.35 * runoff);
            let scar = ledge * crest * erosion;
            let runnel = smooth(0.624, 0.376, (p.z + 1.77).abs())
                * smooth(0.156, 0.032, crate::geology::cleft(p).abs())
                * smooth(1.088, 0.861, p.y)
                * smooth(0.42, 0.76, p.y);
            // Organic matter settles in the blocked joint, absorbing light
            // in the shallow interstices below its leaf litter.
            vert.tint[0] = (vert.tint[0] as f32 * (1. - 0.619 * runnel)) as u8;
            // The stranded block has split along a steep plane facing
            // the flow. Abrasion keeps this face and the base bare, with
            // moss surviving on the landward shoulder.
            let block = p - v(2.394, 0.123, 6.513);
            let washed = smooth(0.587, 0.453, block.length());
            let outward = v(-0.74, 0.604, -0.296).normalize();
            let plane = block.dot(outward) - 0.201 - 0.017 * noise(p * 10.4);
            let scrape = washed
                * (0.031
                    + 0.288 * smooth(0.293, 0.112, p.y)
                    + 0.287 * smooth(-0.047, 0.083, plane + 0.093 * band)
                    + 0.126 * exposed);
            let damp =
                washed * smooth(0.416, 0.153, p.y + 0.094 * band) * smooth(0.18, -0.031, block.z);
            vert.tint[0] = (vert.tint[0] as f32 * (1. - 0.649 * damp - 0.148 * washed)) as u8;
            let crest = smooth(1.63, 2.31, p.z)
                * smooth(3.21, 2.84, p.z)
                * smooth(-0.41, 0.44, p.x)
                * smooth(1.946, 1.446, p.x);
            let grit = crest
                * smooth(0.43, 0.82, n.y + 0.32 * band)
                * smooth(0.216, 0.649, 0.41 + 0.287 * runoff + 0.51 * band);
            // Moisture persists on the sloping flanks of the blocks
            // that split the upper shore. Scour exposes the edge facing
            // the flow, while humus collects in the transverse joint.
            let r = p.x + 0.109 * (p.z - 2.45);
            let seam =
                p.z + 0.287 * (r - 1.17) - 2.201 - 0.146 * (r - 0.598) - 0.16 * (p.y - 0.616)
                    + band * 0.037;
            let fissure = crest * smooth(1.447, 0.984, p.x) * smooth(0.147, 0.046, seam.abs());
            let flank = crest
                * smooth(0.171, 0.573, p.y)
                * smooth(-0.41, 0.46, 0.28 * n.y - n.x - 0.53 * n.z + runoff);
            let crown = crest * smooth(0.949, 0.541, p.x) * smooth(2.223, 2.472, p.z);
            let seep = seep + 0.451 * flank + 0.43 * fissure;
            // Faster runoff washes the exposed edges of both teeth.
            let outer = p.z - 2.682 + 0.274 * (p.y - 0.71) + 0.062 * (p.x - 0.54);
            let inner = p.z - 2.308 + 0.272 * (p.y - 0.817) - 0.113 * (p.x - 1.65);
            let joint = mix(outer, inner, smooth(0.82, 1.403, p.x));
            let broken = joint + 0.112 * band + 0.067 * runoff;
            let abrasion = smooth(0.103, 0.017, broken.abs())
                * smooth(0.479, 0.817, p.y)
                * smooth(0.24, 0.68, n.y)
                * smooth(0.02, 0.42, p.x)
                * smooth(2.217, 1.878, p.x);
            let water = smooth(1.476, 1.871, p.z)
                * smooth(2.593, 2.231, p.z)
                * smooth(1.514, 0.944, p.x)
                * smooth(0.329, 0.782, p.y);
            let damp = smooth(0.459, 0.193, p.y) * crest;
            let shade =
                (1. - 0.493 * fissure) * (1. - 0.019 * crown - 0.32 * damp) * (1. - 0.101 * water);
            vert.tint[0] = (vert.tint[0] as f32 * shade) as u8;
            let bluff = crate::geology::bluff(p);
            let damp_edge = smooth(-1.06, -1.781, p.x)
                * smooth(-2.7, -2.16, p.z)
                * smooth(-0.49, -1.621, p.z)
                * smooth(0.91, 1.51, p.y)
                * smooth(3.811, 2.788, p.y);
            let buttress = bench
                * smooth(0.61, 1.56, p.y)
                * smooth(2.98, 2.186, p.y)
                * smooth(-4.112, -4.834, p.z);
            let growth = (0.345
                + 0.251 * n.y
                + moisture
                + near_water * 0.147
                + seep * (0.187 + 0.21 * runoff)
                + bench * (0.227 + 0.212 * band + 0.174 * runoff)
                + cove * (0.186 + 0.119 * runoff + 0.147 * smooth(1.46, 1.14, p.y))
                - wash * (0.461 - 0.18 * runoff)
                + scree * (0.283 + 0.183 * runoff)
                + damp_edge * (0.196 + 0.261 * runoff + 0.18 * band)
                - bluff * (0.271 + 0.21 * runoff)
                + buttress * (0.221 + 0.153 * runoff)
                - 0.491 * exposure * exposed * (1. - 0.68 * scree.max(0.88 * spur))
                - 0.164 * wear
                + 0.096 * spur
                + 0.172 * ledge * smooth(-0.893, -0.422, p.x) * (0.74 + 0.44 * runoff)
                - (0.164 + 0.182 * smooth(-0.491, -1.143, p.x)) * scar
                - 0.416 * runnel
                + crest * 0.071
                - 0.281 * grit
                + crown * (0.089 + 0.19 * runoff)
                - (0.446 - 0.279 * smooth(0.8, 1.41, p.x)) * abrasion
                + water * (0.026 + 0.101 * band)
                + seepage * (0.333 + 0.21 * runoff + 0.113 * band)
                + spring * (0.357 + 0.248 * runoff + 0.144 * band)
                + cascade * (0.31 + 0.137 * band)
                + 0.161 * washed * smooth(0.13, 0.321, p.y + 0.071 * band)
                - scrape
                - terrace * (0.067 + exposed * 0.125))
                .clamp(0., 1.)
                * smooth(-0.047, 0.213, p.y);
            let joints = crate::joints::evaluate(p, n);
            let open = if joints.cut > 0.029 {
                // In thin stone, leave a web between opposite faces.
                let inside = self.dist(p - n * (joints.cut + 0.043));
                smooth(0.014, -0.109, inside)
            } else {
                1.
            };
            let loss = 1. - 0.831 * joints.shade * open;
            let growth = (growth * (1. - 0.611 * joints.shade) + 0.137 * joints.seam)
                * smooth(-0.027, 0.024, p.y);
            vert.tint[0] = (vert.tint[0] as f32 * loss) as u8;
            let cushion = crate::cushion::colony(p, n, growth, band, joints.seam);
            vert.tint[0] = (vert.tint[0] as f32 * cushion.light) as u8;
            let corner = smooth(-0.02, 0.43, band) * smooth(0.62, 0.36, band);
            // Softer material recedes between the harder dipping beds.
            // Keep the irregular lip rounded at the ends of each seam.
            let cleft = if bluff > 0. {
                let dip = p.y + 0.167 * p.x - 0.094 * p.z + 0.043 * noise(p * 2.35);
                let h = (dip * 3.411 + 0.64 + 0.143 * band).rem_euclid(1.);
                let split = smooth(0.32, 0.076, h.min(1. - h));
                (0.014 + band * 0.024 - 0.058 * split) * bluff
            } else {
                0.
            };
            let relief = 0.032 * band + cleft - 0.031 * fissure
                + ledge * (0.012 * cleavage + 0.019 * noise(p * 10.67))
                + terrace * (corner * 0.036 + 0.026 * noise(q * 8.21) - 0.014)
                + 0.016 * noise(p * 9.73)
                + 0.011 * noise(p * 18.77);
            let cleave = washed * plane.max(0.) * 0.81;
            let relief = relief * (1. - 0.38 * joints.scale) + joints.lip - open * joints.cut;
            let skirt = (n * n.y - V::Y) * cushion.droop;
            vert.p = (p + n * limit(relief + cushion.thickness, curves) - outward * cleave + skirt)
                .to_array();
            vert.tint[1] = (cushion.moisture * 255.) as u8;
            vert.uv[1] = (joints.seam * open * 65535.) as u16;
        }
        open_rims(m, &rest);
        drop(rest);
        let mut normals = vec![V::ZERO; m.verts.len()];
        for &tri in m.idx.as_chunks::<3>().0 {
            let [a, b, c] = tri.map(|i| m.verts[i as usize].pos());
            let mut n = (b - a).cross(c - a).normalize_or_zero();
            if n.dot(m.verts[tri[0] as usize].norm()) < 0. {
                n = -n;
            }
            for i in tri {
                normals[i as usize] += n;
            }
        }
        for (vert, n) in m.verts.iter_mut().zip(normals) {
            let t = v(vert.tint[0] as f32 / 255., vert.tint[1] as f32 / 255., 1.);
            let n = vert
                .norm()
                .lerp(n.normalize_or_zero(), 0.74)
                .normalize_or(V::Y);
            let joint = vert.uv[1] as f32 / 65535.;
            *vert = Vertex::new(vert.pos(), n, t, STONE, 0., 0., joint * joint);
        }
    }
}
