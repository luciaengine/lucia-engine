mod bed;
use crate::{
    geology::{Stone, bed_normal, channel},
    math::*,
    mesh::*,
};
pub use bed::Gravel;
use glam::Quat;

pub const PEBBLE: u8 = 9;

pub const WIDTH: u32 = 1280;
pub const HEIGHT: u32 = 4096;
const DENSITY: f32 = 112.;

// Contact with the alluvium is stored in river coordinates. The footprint
// of each stone follows both its long axis and the local slope. It remains
// visible through the water, where screen-space occlusion cannot reach.
pub struct Alluvium(pub Vec<u8>, Vec<Clast>);
impl Default for Alluvium {
    fn default() -> Self {
        Self(vec![255; WIDTH as usize * HEIGHT as usize], Vec::new())
    }
}
impl Alluvium {
    fn exposed(&self, p: V) -> f32 {
        let x = (p.x * DENSITY + WIDTH as f32 * 0.5).clamp(0., (WIDTH - 1) as f32) as usize;
        let z = ((p.z + 25.) * DENSITY).clamp(0., (HEIGHT - 1) as f32) as usize;
        self.0[x + z * WIDTH as usize] as f32 / 255.
    }

    pub fn contact(&mut self, a: V, b: V, r: f32, opacity: f32) {
        let u = a.with_y(0.);
        let axis = b.with_y(0.) - u;
        let inv = 1. / axis.length_squared().max(1e-8);
        let origin = v(-(WIDTH as f32) * 0.5 / DENSITY, 0., -25.);
        let penumbra = r * 2.7 + 0.009;
        let low = ((u.min(b.with_y(0.)) - origin - penumbra) * DENSITY)
            .max(V::ZERO)
            .as_uvec3();
        let high = ((u.max(b.with_y(0.)) - origin + penumbra) * DENSITY)
            .ceil()
            .as_uvec3();
        for j in low.z..high.z.min(HEIGHT) {
            for i in low.x..high.x.min(WIDTH) {
                let p = origin + v(i as f32 + 0.5, 0., j as f32 + 0.5) / DENSITY;
                let t = ((p - u).dot(axis) * inv).clamp(0., 1.);
                let shadow = opacity * smooth(penumbra, 0.42 * r, p.distance(u + axis * t));
                let id = (i + j * WIDTH) as usize;
                self.0[id] = self.0[id].min(((1. - shadow) * 255.) as u8);
            }
        }
    }
    fn press(&mut self, pos: V, axis: Quat, size: V) {
        let r = size.x.max(size.z);
        let x = pos.x * DENSITY + WIDTH as f32 * 0.5;
        let z = (pos.z + 25.) * DENSITY;
        let pad = 1.94 * r * DENSITY + 1.;
        let u = (axis * V::X).with_y(0.).normalize_or(V::X);
        let v = V::Y.cross(u);
        let sx = 1. / (size.x * DENSITY).max(0.7);
        let sz = 1. / (size.z * DENSITY).max(0.7);
        for j in (z - pad).max(0.) as usize..((z + pad) as usize).min(HEIGHT as usize) {
            for i in (x - pad).max(0.) as usize..((x + pad) as usize).min(WIDTH as usize) {
                let d = V::new(i as f32 + 0.5 - x, 0., j as f32 + 0.5 - z);
                let dist = ((u.dot(d) * sx).powi(2) + (v.dot(d) * sz).powi(2)).sqrt();
                let occlusion =
                    (1. - 0.71 * smooth(1.38, 0.64, dist) - 0.25 * smooth(1.91, 0.74, dist))
                        .max(0.18);
                let id = i + j * WIDTH as usize;
                self.0[id] = self.0[id].min((occlusion * 255.) as u8);
            }
        }
    }
}

// A loose stone obscures some of the sky seen by its neighbours.
// Integrate this once over the actual vertices. Use a rotated ellipsoid
// as the occluder so a thin shale flake casts a much shorter shadow
// than a rounded cobble. There is no view-dependent contact halo.
struct Clast {
    pos: V,
    radius: f32,
    inverse: glam::Mat3,
    vertices: std::ops::Range<usize>,
}

fn contacts(rocks: &[Clast], mesh: &mut Mesh) {
    const RANGE: f32 = 2.38;
    let cell = |p: V| ((p.x * 6.).floor() as i32, (p.z * 6.).floor() as i32);
    let mut grid = std::collections::BTreeMap::new();
    for (i, rock) in rocks.iter().enumerate() {
        let reach = RANGE * rock.radius;
        let (x0, z0) = cell(rock.pos - reach);
        let (x1, z1) = cell(rock.pos + reach);
        for z in z0..=z1 {
            for x in x0..=x1 {
                grid.entry((x, z)).or_insert_with(Vec::new).push(i);
            }
        }
    }
    for (i, receiver) in rocks.iter().enumerate() {
        let mut last = None;
        let mut neighbours: &[usize] = &[];
        for vertex in &mut mesh.verts[receiver.vertices.clone()] {
            let p = vertex.pos();
            let c = cell(p);
            if last != Some(c) {
                neighbours = grid.get(&c).map_or(&[], Vec::as_slice);
                last = Some(c);
            }
            let n = vertex.norm();
            let mut obscured = 0.;
            for &j in neighbours {
                if i == j {
                    continue;
                }
                let rock = &rocks[j];
                let d = rock.pos - p;
                let d2 = d.length_squared();
                if d2 > (RANGE * rock.radius).powi(2) {
                    continue;
                }
                let local = (rock.inverse * d).length();
                if local >= RANGE {
                    continue;
                }
                let cosine = n.dot(d) / d2.max(1e-9).sqrt();
                // Sine of its angular radius. Fade to zero as the
                // last point of the rock goes below the local horizon.
                let aperture = local.max(1.).recip();
                let horizon = smooth(-aperture, 0.69, cosine);
                let width = smooth(RANGE, 0.87, local) * aperture;
                obscured += 0.852 * horizon * width;
            }
            vertex.uv[1] = ((1. - (-obscured).exp()).min(0.74) * 65535.) as u16;
        }
    }
}

#[test]
fn rock_contacts_follow_the_visible_hemisphere() {
    let mut m = Mesh::default();
    for (p, n) in [(V::X, V::X), (V::X, -V::X), (V::Y, V::Y), (V::X, V::Y)] {
        m.push(Vertex::plain(p * 0.1, n, V::ONE, PEBBLE));
    }
    let mut pile = vec![Clast {
        pos: V::ZERO,
        radius: 0.1,
        inverse: glam::Mat3::IDENTITY * 10.,
        vertices: 0..4,
    }];
    contacts(&pile, &mut m);
    assert!(m.verts.iter().all(|v| v.uv[1] == 0));
    pile.push(Clast {
        pos: V::X * 0.2,
        radius: 0.1,
        inverse: glam::Mat3::IDENTITY * 10.,
        vertices: 4..4,
    });
    contacts(&pile, &mut m);
    assert!(m.verts[0].uv[1] > 30000 && m.verts[0].uv[1] > m.verts[3].uv[1]);
    assert!(m.verts[3].uv[1] > 0);
    assert_eq!(m.verts[1].uv[1], 0);
    assert_eq!(m.verts[2].uv[1], 0);
    pile[1].inverse.x_axis *= 4.;
    contacts(&pile, &mut m);
    assert!(m.verts.iter().all(|v| v.uv[1] == 0));
}

#[test]
fn gravel_is_closed_even_when_seen_from_below() {
    let mut rng = Rng(SEED);
    let mut alluvium = Alluvium::default();
    for r in [0.006, 0.049, 0.211] {
        let mut mesh = Mesh::sized(1500, 3000);
        let normal = v(0.7, 0.53, -0.307).normalize();
        cobble(&mut alluvium, &mut mesh, &mut rng, V::ZERO, r, normal);
        let mut edges = std::collections::BTreeSet::new();
        for &[a, b, c] in mesh.idx.as_chunks::<3>().0 {
            for edge in [(a, b), (b, c), (c, a)] {
                assert!(edge.0 != edge.1 && edges.insert(edge));
            }
        }
        for &(a, b) in &edges {
            assert!(edges.contains(&(b, a)));
        }
    }
}

fn cobble(cover: &mut Alluvium, mesh: &mut Mesh, rng: &mut Rng, pos: V, s: f32, normal: V) {
    let first = mesh.idx.len();
    let axis = Quat::from_rotation_arc(V::Y, normal) * Quat::from_rotation_y(rng.angle());
    let size = v(1., rng.range(0.268, 0.81), rng.range(0.47, 0.99)) * s;
    cover.press(pos, axis, size);
    if s > 0.105 && pos.z < 6.1 {
        let radius = size.y.max(size.z * 0.86);
        let half = axis * V::X * (size.x - radius);
        mesh.stems.push(crate::camera::Stem {
            a: pos - half,
            b: pos + half,
            radius,
        });
    }
    let variety = rng.unit();
    let warm = v(0.365, 0.269, 0.177);
    let gray = v(0.159, 0.153, 0.144);
    let sediment = gray.lerp(warm, variety.powi(2));
    let shale = v(0.058, 0.071, 0.078).lerp(v(0.412, 0.364, 0.27), smooth(0.14, 0.77, variety));
    let ochre = shale.lerp(v(0.372, 0.141, 0.052), smooth(0.78, 1., variety));
    let c = sediment.lerp(ochre, smooth(-0.15, -0.96, pos.y)) * rng.range(0.48, 1.78);
    let b = mesh.base();
    let (sides, bands) = if s > 0.18 {
        (46, 28)
    } else if s > 0.129 {
        (36, 22)
    } else if s > 0.089 {
        (30, 17)
    } else if s > 0.051 {
        (22, 12)
    } else if s > 0.034 {
        (17, 10)
    } else if s > 0.024 {
        (15, 8)
    } else if s > 0.017 {
        (13, 7)
    } else if s > 0.009 {
        (11, 6)
    } else {
        (9, 5)
    };
    let phase = rng.angle();
    let seed = rng.ball() * 12.;
    let joint = seed.normalize_or(V::X);
    let cleave = mix(0.64, 1.08, phase / TAU);
    let angular = 0.58 - noise(seed) * 0.42;
    let shear = noise(seed * 3.28) * 0.31;
    let weathering = smooth(0.026, 0.149, s);
    let split = v(-joint.z, joint.x, joint.y);
    let plane = 0.819 + 0.249 * noise(seed * 2.98);
    let phase_id = (phase * (127. / TAU)).round() / 128.;
    for i in 0..bands {
        let t = i as f32 / (bands - 1) as f32;
        let angle = mix(-0.98, TAU * 0.25, t);
        let y = angle.sin();
        let width = angle.cos().max(0.).powf(0.84);
        let apex = i == bands - 1;
        for j in 0..if apex { 1 } else { sides } {
            let d = dir(j as f32 * TAU / sides as f32 + phase + t * 0.52);
            let unit = V::Y * y + d * width;
            let h = noise(seed + unit * 1.67);
            let worn = 1. + h * 0.178 + 0.059 * noise(seed + unit * 3.1);
            // Sand rounds the corners of a jointed block. Part of each
            // fracture plane survives on recently deposited material.
            let facet = (unit * unit).length().sqrt();
            let r = worn / mix(1., facet, angular);
            let micro = (0.34 - angular * 0.23) * h;
            let flat = (cleave + micro) / unit.dot(joint).max(0.41);
            let mut cut = smin(r, flat, 0.11);
            if weathering > 0. {
                // A second weathered fracture truncates one end. Let
                // small chips survive where the planes intersect.
                let grain = noise(seed + unit * 5.82);
                let nick = noise(2.71 * seed + unit * 9.15);
                let pitch = unit.dot(split);
                let bare = (plane + 0.058 * grain) / pitch.max(0.38);
                let chips = 0.056 * grain + 0.032 * nick - 0.081 * smooth(0.372, 0.68, nick);
                cut = mix(cut, smin(cut, bare, 0.104) + chips, weathering);
            }
            let q = (unit + V::X * (unit.y * shear)) * cut * size;
            let n = (axis * ((unit - V::Y * (unit.x * shear)) / size)).normalize_or(normal);
            let layer = smooth(0.18, 0.031, (unit.dot(joint) + 0.3 + 0.19 * h).abs());
            let mineral = c.lerp(
                v(0.41, 0.36, 0.29),
                layer * smooth(0.54, 0.9, variety) * 0.63,
            );
            mesh.push(Vertex::new(
                pos + axis * q,
                n,
                mineral * (0.23 + smooth(0.16, 0.71, t) * 0.87 + h * 0.194),
                PEBBLE,
                phase_id,
                0.,
                0.,
            ));
            if apex {
                // A single pole has a well-defined averaged normal.
                let top = b + i * sides;
                for j in 0..sides {
                    mesh.idx
                        .extend([top - sides + j, top - sides + (j + 1) % sides, top]);
                }
            } else if i > 0 {
                let a = b + i * sides + j;
                let k = b + i * sides + (j + 1) % sides;
                mesh.quad(a - sides, k - sides, k, a);
            }
        }
    }
    // Close the underside. The ring is usually buried, but a stone
    // bridging a fissure can also be seen from below.
    let pole = mesh.base();
    mesh.push(Vertex::new(
        pos - normal * size.y,
        -normal,
        c * 0.204,
        PEBBLE,
        phase_id,
        0.,
        0.,
    ));
    for j in 0..sides {
        mesh.idx.extend([b + (j + 1) % sides, b + j, pole]);
    }
    if s > 0.026 {
        let mut normals = [V::ZERO; 46 * 28];
        for &[x, y, z] in mesh.idx[first..].as_chunks::<3>().0 {
            let [origin, second, third] = [x, y, z].map(|i| mesh.verts[i as usize].pos());
            let mut n = (second - origin).cross(third - origin);
            if n.dot(mesh.verts[x as usize].norm()) < 0. {
                n = -n;
            }
            for i in [x, y, z] {
                normals[(i - b) as usize] += n;
            }
        }
        for (i, vert) in mesh.verts[b as usize..].iter_mut().enumerate() {
            let n = vert
                .norm()
                .lerp(normals[i].normalize_or(vert.norm()), 0.79)
                .normalize_or(normal);
            let tint =
                V::from_array([vert.tint[0], vert.tint[1], vert.tint[2]].map(|x| x as f32 / 255.));
            *vert = Vertex::new(vert.pos(), n, tint, PEBBLE, phase_id, 0., 0.);
        }
    }
    cover.1.push(Clast {
        pos,
        radius: s,
        inverse: glam::Mat3::from_diagonal(size.recip()) * glam::Mat3::from_quat(axis.conjugate()),
        vertices: b as usize..mesh.verts.len(),
    });
    if s > 0.042 {
        // Keep the upper dome and silhouette at swimming distance. The
        // lowest ring and the crown are shared with the detailed stone.
        let mut coarse = Vec::with_capacity(168);
        let stride = if s > 0.092 { 3 } else { 2 };
        let top = b + sides * (bands - 1);
        let middle = b + sides * (bands / 2);
        for i in (0..sides).step_by(stride as usize) {
            let j = (i + stride).min(sides) % sides;
            coarse.extend([
                b + i,
                b + j,
                middle + j,
                middle + j,
                middle + i,
                b + i,
                middle + i,
                middle + j,
                top,
            ]);
        }
        mesh.reduce(first, &coarse);
    } else if pos.y > -0.06 && s > 0.013 {
        let mut coarse = [0; 17 * 3];
        let rim = b + sides;
        let top = b + sides * (bands - 1);
        for i in 0..sides {
            let k = 3 * i as usize;
            coarse[k..k + 3].copy_from_slice(&[rim + i, rim + (i + 1) % sides, top]);
        }
        mesh.reduce(first, &coarse[..3 * sides as usize]);
    } else {
        mesh.reduce(first, &[]);
    }
}

pub fn sediment(
    stone: &Stone,
    m: &mut Mesh,
    soil: crate::geology::Soil,
    support: &crate::support::Support,
    mut cover: Alluvium,
) -> Alluvium {
    let mut river = Rng(SEED + 7303);
    let mut beach = Rng(SEED + 42147);
    for cluster in 0..1780 {
        let under = cluster < 782;
        let rng = if under { &mut river } else { &mut beach };
        let z = rng.range(-23.7, 12.41);
        let margin = channel(z)[4];
        let x = if under {
            rng.range(-3., margin - 0.61)
        } else {
            margin + rng.range(-0.69, 2.44)
        };
        let p = v(x, soil.height(m, x, z), z);
        if stone.dist(p) < -0.17 || (p.x > 0.6 && p.y > 0. && noise(p * 1.6) < -0.38) {
            continue;
        }
        let s = if under {
            0.046 + 0.29 * rng.unit().powi(2)
        } else {
            0.015 + 0.142 * rng.unit().powi(6)
        };
        let count = if under { 7 } else { 14 };
        for j in 0..count {
            let r = if j == 0 { s } else { s * rng.range(0.1, 0.43) };
            let offset = if j == 0 {
                V::ZERO
            } else {
                rng.dir() * rng.range(0.71, 4.7) * s
            };
            let mut q = p + offset;
            q.y = soil.height(m, q.x, q.z);
            let n = bed_normal(q.x, q.z);
            if n.y < 0.727 || stone.dist(q) < 0. {
                continue;
            }
            // Large loose fragments roll off the cut bank. Those that
            // lodge in hollows tend to be buried on their uphill side.
            let r = if under {
                r * mix(0.23, 1., smooth(0.72, 0.94, n.y))
            } else {
                // Fine sand advancing down the point bar buries most
                // of the coarser fragments below its active surface.
                let bar = smooth(-11.31, -9.48, q.z)
                    * smooth(-3.87, -5.07, q.z)
                    * smooth(-0.133, 0.046, q.y)
                    * smooth(0.618, 0.326, q.y);
                let spit = smooth(3.49, 4.63, q.z)
                    * smooth(8.39, 7.07, q.z)
                    * smooth(-0.157, -0.01, q.y)
                    * smooth(0.39, 0.213, q.y);
                r * (1. - 0.788 * bar - 0.741 * spit)
            };
            cobble(
                &mut cover,
                m,
                rng,
                q - n
                    * r
                    * if under {
                        0.166 + 0.47 * (1. - n.y)
                    } else {
                        0.085
                    },
                r,
                n,
            );
        }
    }
    let mut rng = Rng(SEED + 1987);
    for (x, z, r) in [
        (3.3, -4.33, 0.128),
        (3.36, -4.57, 0.128),
        (2.14, 2.8, 0.17),
        (1.531, 3.482, 0.193),
        (1.35, 6.6, 0.123),
        (0.96, -11.24, 0.29),
    ] {
        cobble(
            &mut cover,
            m,
            &mut rng,
            v(x, soil.height(m, x, z), z),
            r,
            bed_normal(x, z),
        );
    }
    // At the toe of the sandbank the largest clasts lodge against
    // the roots. Below them the flattest slabs show through in the wash.
    let mut group = Rng(SEED + 1308);
    for (x, z, r) in [
        (3.389, -5.931, 0.146),
        (3.219, -5.518, 0.162),
        (3.724, -5.921, 0.044),
        (3.861, -4.927, 0.147),
        (3.122, -5.547, 0.11),
        (3.648, -4.686, 0.171),
        (3.318, -5.232, 0.119),
        (3.887, -4.594, 0.116),
        (3.697, -5.279, 0.063),
        (3.745, -5.194, 0.083),
        (3.87, -5.193, 0.071),
        (3.987, -5.11, 0.156),
        (3.532, -4.346, 0.196),
        (3.296, -4.751, 0.186),
        (3.151, -5.17, 0.139),
        (1.636, 4.153, 0.218),
        (1.948, 4.089, 0.141),
        (1.848, 3.931, 0.083),
        (2.12, 4.416, 0.093),
    ] {
        let n = bed_normal(x, z);
        let p = v(x, soil.height(m, x, z), z);
        cobble(&mut cover, m, &mut group, p - n * r * 0.087, r, n);
    }
    // Gravel accumulates just inside the high-water mark.
    for _ in 0..5700 {
        let z = rng.range(-21.7, 9.84);
        let x = channel(z)[4] + rng.range(-0.37, 1.31);
        let p = v(x, soil.height(m, x, z), z);
        if stone.dist(p) < 0. || noise(p * 1.31) + 0.44 * noise(p * 6.2) < -0.02 {
            continue;
        }
        let fine = smooth(-11.4, -9.6, z) * smooth(-3.82, -5.49, z);
        let size = 0.005 + rng.unit().powi(3) * (0.031 - 0.017 * fine);
        let n = bed_normal(x, z);
        if n.y > 0.708 {
            cobble(&mut cover, m, &mut rng, p - n * size * 0.061, size, n);
        }
    }
    // Riffles winnow out the finer sediment. Gravel bars form in the
    // lee of larger clasts and in elongated seams along the current.
    let mut bars = Rng(SEED + 11187);
    for _ in 0..2900 {
        let z = bars.range(-23.69, 6.65);
        let x = bars.range(-3.1, 2.4);
        let p = v(x, soil.height(m, x, z), z);
        let patch = noise(p * v(1.43, 0.33, 0.69)) + 0.55 * noise(p * 4.);
        if p.y > -0.23 || stone.dist(p) < -0.08 || patch < -0.29 {
            continue;
        }
        let drift = bars.dir();
        let size = bars.range(0.027, 0.083);
        let count = (17. + patch * 14.) as usize;
        for _ in 0..count {
            let mut q = p + drift * bars.range(-0.15, 0.23) + bars.dir() * bars.range(0., 0.21);
            q.y = soil.height(m, q.x, q.z);
            let n = bed_normal(q.x, q.z);
            if q.y > -0.16 || n.y < 0.792 || stone.dist(q) < 0. {
                continue;
            }
            let r = (0.012 + bars.unit().powi(3) * size) * n.y;
            cobble(&mut cover, m, &mut bars, q - n * r * 0.197, r, n);
        }
    }
    // The heavier fragments strand together on the inside of a bend.
    // Narrow streaks of dark gravel record the previous water levels.
    let mut drift = Rng(SEED + 93012);
    for (x, z, rx, rz, k) in [
        (2.19, 4.92, 0.82, 1.35, 0.12),
        (2.14, 3.98, 0.64, 1.11, 0.071),
        (3.77, -4.06, 0.62, 0.97, 0.151),
        (3., -6.02, 0.65, 0.78, 0.055),
        (2.64, -8.16, 0.69, 1.17, 0.054),
        (1.86, -9.21, 0.41, 0.62, 0.082),
    ] {
        for _ in 0..633 {
            let d = drift.dir() * drift.unit().sqrt();
            let (x, z) = (x + d.x * rx, z + d.z * rz);
            let p = v(x, soil.height(m, x, z), z);
            let drift_line = smooth(0.083, 0., (p.y - 0.123 - 0.091 * noise(p * 2.7)).abs());
            if stone.dist(p) < 0.014 || p.y < -0.084 || drift.unit() > 0.062 + 0.78 * drift_line {
                continue;
            }
            let n = bed_normal(x, z);
            let size = 0.0058 + drift.unit().powi(3) * k * 0.43;
            cobble(&mut cover, m, &mut drift, p - n * size * 0.23, size, n);
        }
    }
    // At low water the return flow threads between the stones. It
    // flushes out the fines and leaves a sinuous gravel strand just
    // above the edge of the wash.
    let mut return_flow = Rng(SEED + 99234);
    for _ in 0..4630 {
        let z = return_flow.range(3.43, 6.51);
        let x = return_flow.range(1.34, 2.528);
        let p = v(x, soil.height(m, x, z), z);
        let current = 0.052 + 0.026 * noise(p * 2.18);
        let band = smooth(0.06, 0.008, (p.y - current).abs());
        let wash = smooth(0.013, 0.63, x - 1.11) * smooth(6.517, 5.69, z);
        let seam = smooth(-0.67, 0.11, noise(p * 3.3) + 0.28 * noise(p * 13.3));
        if return_flow.unit() > band * wash * seam || stone.dist(p) < 0.013 {
            continue;
        }
        let n = bed_normal(x, z);
        let r = 0.0043 + 0.019 * return_flow.unit().powi(2);
        cobble(&mut cover, m, &mut return_flow, p - n * r * 0.21, r, n);
    }
    // At higher discharge, small chips settle behind the stranded
    // block. The larger ones strand first at the head of the bar.
    let mut lag = Rng(SEED + 677851);
    let mut chips: Vec<(V, f32)> = Vec::new();
    for _ in 0..3634 {
        let z = lag.range(4.09, 6.318);
        let x = lag.range(1.76, 2.921);
        let p = v(x, soil.height(m, x, z), z);
        let line = 0.151 + 0.036 * noise(p * 4.93);
        let band = smooth(0.103, 0.013, (p.y - line).abs());
        let head = smooth(4.039, 5.42, z) * smooth(6.377, 5.96, z);
        let cluster = smooth(-0.49, 0.11, noise(p * 4.14) + 0.26 * noise(p * 12.57));
        if lag.unit() > band * (0.214 + 0.771 * head) * cluster || stone.dist(p) < 0.031 {
            continue;
        }
        let r = 0.0039 + (0.011 + 0.013 * head) * lag.unit().powi(3);
        if chips
            .iter()
            .any(|&(q, s)| p.distance_squared(q) < (r + s).powi(2))
        {
            continue;
        }
        chips.push((p, r));
        let n = bed_normal(x, z);
        cobble(&mut cover, m, &mut lag, p - n * r * 0.093, r, n);
    }
    // The cleft between two horns catches coarse gravel in floods.
    // Two rounded cobbles bridge the narrowest part. Fill the space
    // around them in order of size, on the displaced rock surface.
    let mut jam = Rng(SEED + 4058);
    let mut clasts = Vec::new();
    for j in 0..739 {
        let (x, z, r, lift) = match j {
            0 => (1.033, 2.767, 0.132, 0.536),
            1 => (1.409, 2.892, 0.101, 0.462),
            _ => {
                let x = drift.range(0.809, 1.473);
                let z = drift.range(2.208, 3.248);
                let size = 0.009 + 0.071 * (1. - j as f32 / 739.).powi(5);
                (x, z, size * drift.range(0.56, 1.15), 0.106)
            }
        };
        let mut p = v(x, 1.317, z);
        for _ in 0..26 {
            let d = stone.dist(p);
            if d < 0.004 {
                break;
            }
            p.y -= (d * 0.68).min(0.093);
        }
        let n = stone.normal(p);
        if p.y > 0.613 || p.y < 0.256 || n.y < 0.611 || stone.dist(p) > 0.012 {
            continue;
        }
        let Some(q) = support.probe(m, p, V::Y) else {
            continue;
        };
        let place = q + n * r * lift;
        if clasts
            .iter()
            .any(|&(point, size)| place.distance(point) < 0.878 * (r + size))
        {
            continue;
        }
        clasts.push((place, r));
        cobble(&mut cover, m, &mut jam, place, r, n);
        support.shelter(m, q, q, r * 1.71 + 0.002, 0.49);
    }
    // The fissure in the capstone acts as a sieve during floods.
    for _ in 0..133 {
        let z = drift.range(-2.237, -1.34);
        let across = drift.range(-0.116, 0.116);
        if let Some(q) = support.cleft(m, z, across) {
            let n = stone.normal(q).normalize_or(V::Y);
            if q.y < 0.7 || q.y > 1.038 || n.y < 0.346 {
                continue;
            }
            let r = 0.004 + 0.022 * drift.unit().powi(3);
            cobble(&mut cover, m, &mut drift, q - n * r * 0.19, r, n);
            support.shelter(m, q, q, r * 1.74 + 0.014, 0.48);
        }
    }
    // Sand and very small gravel are resolved in the surface shader.
    // Wakes behind the larger cobbles collect fragments large enough
    // to break the silhouette even when viewed along the bed.
    let mut shingle = Rng(SEED + 73369);
    for _ in 0..14300 {
        let z = shingle.range(-23.6, 6.6);
        let x = shingle.range(-3.1, 2.4);
        let p = v(x, soil.height(m, x, z), z);
        if p.y > -0.07 || stone.dist(p) < -0.043 || bed_normal(x, z).y < 0.815 {
            continue;
        }
        let current = noise(p * v(1.43, 0.33, 0.69)) + 0.55 * noise(p * 4.);
        let sorting = smooth(-0.49, 0.32, current);
        let drift = shingle.dir() * v(0.13, 0., 0.197);
        let count = (2. + sorting * 4.9) as usize;
        for _ in 0..count {
            let mut q =
                p + drift * shingle.range(-0.76, 1.) + shingle.dir() * shingle.range(0., 0.074);
            q.y = soil.height(m, q.x, q.z);
            let n = bed_normal(q.x, q.z);
            let opening = cover.exposed(q);
            if q.y > -0.033 || n.y < 0.791 || opening < 0.433 || stone.dist(q) < 0. {
                continue;
            }
            let radius = 0.0042 + shingle.unit().powi(2) * mix(0.0047, 0.0105, sorting);
            let burial = shingle.range(-0.067, 0.21);
            cobble(
                &mut cover,
                m,
                &mut shingle,
                q - n * radius * burial,
                radius,
                n,
            );
        }
    }
    contacts(&std::mem::take(&mut cover.1), m);
    cover
}

// Trace short columns above the sediment and the debris resting on it.
// The lower probe supplies contact darkening, the upper one sees shallow
// overhangs. Pebble footprints are independent and can overlap this field.
pub fn occlude(stone: &Stone, ground: &mut Mesh, leaves: &mut [Mesh]) {
    for (layer, foliage) in
        std::iter::once((ground, false)).chain(leaves.iter_mut().map(|m| (m, true)))
    {
        for vert in &mut layer.verts {
            let kind = vert.tint[3];
            if if foliage {
                kind & 7 != LITTER
            } else {
                kind != SOIL && kind != PEBBLE && kind != ROOT
            } {
                continue;
            }
            let p = vert.pos();
            let gap = stone.dist(p);
            if gap < 0.63 {
                let near = gap.min(stone.dist(p + V::Y * 0.058) + 0.011);
                let far = stone.dist(p + V::Y * 0.207);
                let local = 0.46 + 0.54 * smooth(-0.027, 0.116, near);
                let sky = 0.78 + 0.22 * smooth(-0.068, 0.365, far);
                let ao = local * sky;
                if kind == SOIL {
                    vert.tint[0] = (255. * ao) as u8;
                } else {
                    for component in &mut vert.tint[0..3] {
                        *component = (*component as f32 * (0.14 + 0.86 * ao * ao)) as u8;
                    }
                }
            }
        }
    }
}
