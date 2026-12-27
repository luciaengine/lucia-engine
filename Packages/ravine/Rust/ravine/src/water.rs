use crate::{
    hydraulics::{AXIAL_SPEED, BRINK, FLIGHT_TIME, IMPACT, WIDTH_AT_LIP, feeder_axis},
    math::*,
    mesh::*,
};

// Join two rows of unequal density in order of their edge midpoints.
// The front advances along the closer edge and fans across the wider
// one. Each edge participates once, including at a change of spacing.
fn connect(m: &mut Mesh, mut a: u32, mut b: u32) {
    let end_a = b - 1;
    let end_b = m.base() - 1;
    if end_a - a == end_b - b {
        for i in a..end_a {
            m.strip(i, b - a);
        }
        return;
    }
    let middle = |i: u32| m.verts[i as usize].p[0] + m.verts[i as usize + 1].p[0];
    while a != end_a || b != end_b {
        if b == end_b || a != end_a && middle(a) < middle(b) {
            m.idx.extend([a, a + 1, b]);
            a += 1;
        } else {
            m.idx.extend([a, b + 1, b]);
            b += 1;
        }
    }
}

pub fn surfaces() -> Mesh {
    let mut m = Mesh::sized(3_862_000, 7_724_000);
    // A continuous grid has matching edges where the sample spacing
    // changes. Concentrate rows near the lip and the two rapid trains.
    let mut z: f32 = -26.;
    let mut previous = None;
    let mut elevated = false;
    loop {
        // A grazing ray from a submerged camera can meet the underside
        // of a breaking crest only a few centimetres away. Resolve its
        // silhouette at ~4 mm in the highly displaced part of the bore.
        // Only the rising part of the stream can be seen in the
        // reflected view. Start its index buffer just below the apron.
        if z >= 7.24 && !elevated {
            m.reduce(0, &[]);
            elevated = true;
        }
        let cols = if z < -20.48 {
            1440
        } else if z < 7.43 {
            528
        } else {
            336
        };
        let row = m.base();
        let spring = (3.81..7.14).contains(&z.abs());
        let grade = crate::hydraulics::grade(z);
        let mut last_x = -6.;
        for i in 0..=cols {
            let u = i as f32 / cols as f32 * 2. - 1.;
            let x = (4.19 + 1.81 * u.powi(4)) * u;
            // Concentrate the same rows over the bore at the foot of the
            // falls. The expanded outer quads are buried in the banks.
            // Widen the fine section downstream to cover drops from
            // the overhang and their millimetre-scale impact cavities.
            let spread = smooth(-22.51, -21.79, z);
            let center = mix(-1.68, -0.96, spread);
            let edge = if u < 0. { 6. + center } else { 6. - center };
            let span = mix(2.42, 3.08, spread);
            let basin = center + u * (span + (edge - span) * u.powi(10));
            let x = mix(x, basin, smooth(-18.13, -20.47, z));
            // Resolve the small cavities below the two groundwater
            // seeps at a spacing comparable to the wave field.
            if spring && (-2.203..-1.11).contains(&x) {
                for j in 1..5 {
                    let col = mix(last_x, x, j as f32 * 0.2);
                    m.push(Vertex::plain(v(col, grade, z), V::Y, V::ZERO, 0));
                }
            }
            m.push(Vertex::plain(v(x, grade, z), V::Y, V::ZERO, 0));
            last_x = x;
        }
        if let Some(last) = previous {
            connect(&mut m, last, row);
        }
        if z >= 21.326 {
            break;
        }
        let step = if z < -24.3 {
            0.016
        } else if z < -20.48 || spring {
            0.004
        } else if z < -18.1 {
            // The fan of rows bends towards the impact point here.
            0.0098
        } else if z < 7.43 {
            // Keep at least ten edges along the shortest meshed wave
            // in the pool. At the surface the camera can be only a
            // few centimetres from a trough.
            0.016
        } else {
            0.023
        };
        z += step;
        previous = Some(row);
    }
    m
}

pub fn curtain() -> Mesh {
    let mut m = Mesh::default();
    cataract(&mut m, 0);
    m
}

#[test]
fn plunge_and_channel_cover_the_entire_bed() {
    let mut m = surfaces();
    m.finish();
    assert!(!m.proxy.is_empty());
    assert!(m.idx.ends_with(&m.proxy));
    // Include the complete strip that straddles the reflection cutoff.
    let z = |i: u32| m.verts[i as usize].p[2];
    let near = z(m.proxy[0]);
    assert!(near < 7.24 && z(m.proxy[2]) >= 7.24);
    assert!(m.proxy.iter().all(|&i| z(i) >= near));
    let first = m.verts.first().unwrap().pos();
    let last = m.verts.last().unwrap().pos();
    let expected = f64::from(last.x - first.x) * (f64::from(last.z) - f64::from(first.z));
    let mut area = 0.;
    for tri in m.idx.as_chunks::<3>().0 {
        let [a, b, c] = tri.map(|i| m.verts[i as usize].pos().as_dvec3());
        let signed = (c - a).cross(b - a).y;
        assert!(signed > 0., "degenerate or reversed water triangle at {a}");
        if a.x.abs() < 2.8 && (-18.0..7.3).contains(&a.z) {
            // Prevent a long diagonal from flattening the capillary
            // waves at transitions between the grids around the seeps.
            for edge in [b - a, c - a, c - b] {
                assert!(edge.length() < 0.031, "long edge {edge} at {a}");
            }
        }
        area += 0.5 * signed;
    }
    assert!((area - expected).abs() < 0.0001, "{area} vs {expected}");
}

/// Subdivide the launch profile through its depth. Streamlines at the
/// bed are slower and detach below the faster flow at the free surface.
/// The renderer integrates their contributions to optical thickness.
pub fn filaments() -> Mesh {
    let mut m = Mesh::default();
    for sheet in 1..=6 {
        cataract(&mut m, sheet);
    }
    ligaments(&mut m);
    ejections(&mut m);
    m
}
// Reuse the simulated vertices for reflections and the refracted
// window. Keep both ends, even for irregular strides. The circumferential
// direction of a tube joins the first vertex of its own ring.
fn silhouette(indices: &mut Vec<u32>, base: u32, columns: u32, rows: u32, closed: bool) {
    let width = columns + u32::from(!closed);
    let stride = if closed { 2 } else { 3 };
    for j in (0..rows).step_by(3) {
        let q = base + width * j;
        let r = base + width * (j + 3).min(rows);
        for i in (0..columns).step_by(stride) {
            let k = (i + stride as u32).min(columns) % width;
            indices.extend([q + i, q + k, r + k, r + k, r + i, q + i]);
        }
    }
}

// A rebounding sheet forms a fan which curls over and then breaks into
// spray. Keep adjacent points in each event on the same material grid.
fn ejections(m: &mut Mesh) {
    let start = m.idx.len();
    let mut outline = Vec::new();
    const ACROSS: u32 = 127;
    const ROWS: u32 = 52;
    for k in 0..127 {
        let side = dir(k as f32 * 2.3999631);
        let origin = IMPACT + side * 0.317;
        let code = v(0., 0., (k as f32 + 0.5) / 255.);
        let base = m.base();
        for j in 0..=ROWS {
            for i in 0..=ACROSS {
                let u = i as f32 / ACROSS as f32;
                let t = j as f32 / ROWS as f32;
                m.push(Vertex::new(origin, side, code, FALL, u, t, 0.));
                if i < ACROSS && j < ROWS {
                    m.strip(base + i + (ACROSS + 1) * j, ACROSS + 1);
                }
            }
        }
        silhouette(&mut outline, base, ACROSS, ROWS, false);
        // The free rim takes material from the stretched fan. Give
        // it its own curved surface so we see the thickness and
        // pinching-off from the side as well as from the front.
        const SIDES: u32 = 9;
        const SECTIONS: u32 = 255;
        let code = v(0., 1., code.z);
        let lip = m.base();
        for i in 0..=SECTIONS {
            let base = m.base();
            let u = i as f32 / SECTIONS as f32;
            for j in 0..SIDES {
                let f = j as f32 / SIDES as f32;
                m.push(Vertex::new(origin, dir(TAU * f), code, FALL, u, f, 0.));
                if i < SECTIONS {
                    let a = base + j;
                    let b = base + (j + 1) % SIDES;
                    m.quad(a, b, b + SIDES, a + SIDES);
                }
            }
        }
        silhouette(&mut outline, lip, SIDES, SECTIONS, true);
        // Reserve space for the local crests of the capillary wave.
        // The rim solver assigns one droplet to each eligible crest.
        for n in 0..32 {
            detached(m, origin, code.z, n, &mut outline);
        }
    }
    m.reduce(start, &outline);
}

// The unit surface is stored in the packed normal. Share the vertices
// at both poles so the refracted and reflected sides always meet.
fn detached(m: &mut Mesh, origin: V, event: f32, slot: u32, outline: &mut Vec<u32>) {
    const LAT: u32 = 8;
    const LON: u32 = 12;
    let tag = v(0., 0.25, event);
    let vertex = |n| Vertex::new(origin, n, tag, FALL, slot as f32 / 31., 0., 0.);
    let pole = m.push(vertex(V::Y));
    let base = m.base();
    for j in 1..LAT {
        let (s, c) = (std::f32::consts::PI * j as f32 / LAT as f32).sin_cos();
        for i in 0..LON {
            let normal = dir(TAU * i as f32 / LON as f32) * s + V::Y * c;
            m.push(vertex(normal));
        }
    }
    let foot = m.push(vertex(-V::Y));
    let equator = base + (LAT / 2 - 1) * LON;
    for i in (0..LON).step_by(3) {
        let a = equator + i;
        let b = equator + (i + 3) % LON;
        outline.extend([pole, b, a, a, b, foot]);
    }
    for i in 0..LON {
        let mut a = base + i;
        let mut b = base + (i + 1) % LON;
        m.idx.extend([pole, b, a]);
        for _ in 2..LAT {
            m.quad(a, b, b + LON, a + LON);
            a += LON;
            b += LON;
        }
        m.idx.extend([a, b, foot]);
    }
}

#[test]
fn drop_surface_is_closed_and_oriented() {
    let mut m = Mesh::default();
    let mut outline = Vec::new();
    detached(&mut m, IMPACT, 0., 31, &mut outline);
    assert_eq!(outline.len(), 24);
    for idx in [&m.idx, &outline] {
        let mut balance = std::collections::BTreeMap::new();
        let mut vertices = std::collections::BTreeSet::new();
        for &[a, b, c] in idx.as_chunks::<3>().0 {
            vertices.extend([a, b, c]);
            let [p, q, r] = [a, b, c].map(|i| m.verts[i as usize].norm());
            assert!(p.dot((q - p).cross(r - p)) > 0.);
            for (i, j) in [(a, b), (b, c), (c, a)] {
                *balance.entry((i.min(j), i.max(j))).or_insert(0i32) += if i < j { 1 } else { -1 };
            }
        }
        assert!(balance.values().all(|n| *n == 0));
        assert_eq!(vertices.len() + idx.len() / 3, balance.len() + 2);
    }
}

// Small, nearly round streams peel off the free surface as it stretches.
// Each ring stores a local frame around the trajectory. The vertex shader
// transports it along with the water and adjusts its radius as flux changes.
fn ligaments(m: &mut Mesh) {
    let mut rng = Rng(SEED + 73920);
    let start = m.idx.len();
    const SIDES: u32 = 7;
    const RINGS: u32 = 616;
    let mut outline = Vec::new();
    const THREADS: u32 = 57;
    for k in 0..THREADS {
        let u = (k as f32 + rng.unit()) / THREADS as f32;
        let x = u - 0.5;
        let phase = rng.unit();
        let radius = 0.0048 + 0.011 * rng.unit().powi(2);
        let tilt = rng.range(-0.175, 0.135);
        let speed = AXIAL_SPEED + rng.range(-0.33, 0.28);
        let drop = rng.range(-0.184, 0.018);
        let angle = rng.angle();
        let first = m.base();
        for j in 0..=RINGS {
            // Increase ring density toward the pool. Constant time
            // increments would stretch the last facets to five cm.
            let f = j as f32 / RINGS as f32;
            // Continue through the moving waterline for the full swell.
            let t = (FLIGHT_TIME + 0.079) * f * (1.42 - 0.42 * f);
            let p = v(
                BRINK.x + WIDTH_AT_LIP * x + tilt * t,
                BRINK.y - t * (0.21 + 4.905 * t) + drop,
                BRINK.z + speed * t,
            );
            let base = m.base();
            for i in 0..SIDES {
                let n = dir(angle + TAU * i as f32 / SIDES as f32);
                m.push(Vertex::new(
                    p,
                    n,
                    v(1., phase, radius * 50.),
                    FALL,
                    u,
                    (t + 3.) / 4.1,
                    0.,
                ));
                if j < RINGS {
                    let a = base + i;
                    let b = base + (i + 1) % SIDES;
                    m.quad(a, b, b + SIDES, a + SIDES);
                }
            }
        }
        silhouette(&mut outline, first, SIDES, RINGS, true);
    }
    m.reduce(start, &outline);
}

// Material coordinates on the jet are transverse position and flight time.
// Negative times follow the bed to the sill. The flow accelerates in free
// fall, so a disturbance at the lip stretches naturally as it travels down.
const CROSSINGS: usize = 7;
const FLIGHT: f32 = FLIGHT_TIME + 0.086;
const BIAS: f32 = 0.491;

fn resolution(sheet: u8) -> (u32, u32, u32) {
    match sheet {
        0 => (194, 406, 488),
        1..=4 => (148, 4, 362),
        _ => (174, 4, 426),
    }
}

// Keep enough rings at the foot that even the fastest streams move
// only 1–2 cm between samples. Time is quadratic in the ring index.
fn flight(f: f32) -> f32 {
    FLIGHT * f * (1. + BIAS * (1. - f))
}

#[derive(Clone, Copy, bytemuck::Pod, bytemuck::Zeroable)]
#[repr(C)]
pub struct Parcel {
    pub vertex: Vertex,
    measure: f32,
}

/// Integrate in inlet-width × time coordinates. Each sample represents
/// two adjacent vertices and one portion of the incoming water column.
/// The differential dt/df is recovered from the stored flight time, so
/// denser tessellation near the pool cannot create extra liquid or shade.
pub fn parcels<'a>(curtain: &'a Mesh, jets: &'a Mesh) -> impl Iterator<Item = Parcel> + 'a {
    const LIP: u16 = (65535. * 3. / 4.1) as u16;
    curtain
        .verts
        .iter()
        .chain(&jets.verts)
        .copied()
        .filter(|a| a.tint[0] == 255 && a.tint[2] == 0 && a.uv[1] >= LIP)
        // Odd row widths put alternating samples on a checkerboard.
        .step_by(2)
        .map(|vertex| {
            let sheet = (vertex.tint[1] as f32 * 6. / 255.).round() as u8;
            let (cols, _, rows) = resolution(sheet);
            let time = (vertex.uv[1] as f32 * (4.1 / 65535.) - 3.) / FLIGHT;
            let derivative = ((1. + BIAS).powi(2) - 4. * BIAS * time).sqrt();
            let dt = FLIGHT * derivative / rows as f32;
            let dx = WIDTH_AT_LIP / cols as f32;
            let along = if vertex.uv[1] == LIP || time > 0.9998 {
                0.5
            } else {
                1.
            };
            let across = if matches!(vertex.uv[0], 0 | 65535) {
                0.5
            } else {
                1.
            };
            let measure = dx * dt * 2. * along * across / CROSSINGS as f32;
            Parcel { vertex, measure }
        })
}

fn cataract(m: &mut Mesh, sheet: u8) {
    let (cols, upper, lower) = resolution(sheet);
    let base = m.base();
    let start = m.idx.len();
    for j in 0..=upper + lower {
        let t = if j < upper {
            -2.95 * (1. - j as f32 / upper as f32) * if sheet == 0 { 1. } else { 0.016 }
        } else {
            flight((j - upper) as f32 / lower as f32)
        };
        let age = t.max(0.);
        let upstream = -AXIAL_SPEED * t;
        let bend = smooth(0., 2.8, upstream);
        let depth = match sheet {
            1 => -0.91,
            2 => -0.47,
            3 => -0.11,
            4 => 0.21,
            5 => 0.56,
            _ => 0.92,
        };
        for i in 0..=cols {
            let u = i as f32 / cols as f32;
            let x = 2. * u - 1.;
            let speed = AXIAL_SPEED;
            let width = 0.5 * WIDTH_AT_LIP + 0.47 * bend + 0.154 * smooth(0., 0.4, upstream);
            // Store the nominal path for spatial culling. foldSheet adds
            // the measured, time-varying momentum and the shear through
            // the column to both the mesh and the shedding droplets.
            let p = v(
                feeder_axis(upstream) + x * width,
                crate::hydraulics::feeder_grade(upstream) - 4.905 * age * age,
                BRINK.z + speed * t,
            );
            let n = v(0., speed, 0.21 + 9.81 * age).normalize();
            m.push(Vertex::new(
                p,
                n,
                v(1., f32::from(sheet) / 6., 0.),
                FALL,
                u,
                (t + 3.) / 4.1,
                if sheet == 0 { 0. } else { (1. - depth) * 0.5 },
            ));
            if i < cols && j < upper + lower {
                m.strip(base + i + j * (cols + 1), cols + 1);
            }
        }
    }
    {
        // The reflection and the view through the surface from below
        // keep all the streams, sampled in their material coordinates.
        let mut outline = Vec::new();
        silhouette(&mut outline, base, cols, upper + lower, false);
        m.reduce(start, &outline);
    }
}

#[cfg(test)]
#[test]
fn flight_quadrature_conserves_discharge() {
    let curtain = curtain();
    let jets = filaments();
    let mut total = 0.;
    let mut moment = 0.;
    for parcel in parcels(&curtain, &jets) {
        let t = parcel.vertex.uv[1] as f64 * (4.1 / 65535.) - 3.;
        let w = parcel.measure as f64;
        assert!(w > 0.);
        total += w;
        moment += t * w;
    }
    let whole = f64::from(WIDTH_AT_LIP * FLIGHT);
    assert!((total - whole).abs() < 0.0001, "{total} vs {whole}");
    assert!((moment / total - 0.5 * f64::from(FLIGHT)).abs() < 0.0001);
}
