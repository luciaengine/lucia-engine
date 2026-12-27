//! Deposition of waterfall spray, groundwater seepage and gravity-driven
//! runoff over the triangulated cliff. Solve the steady supply once, then advect small
//! ripples and shed individual drops from the resulting drainage lines.
use crate::{
    geology::Stone,
    hydraulics::{BRINK, IMPACT, jet_at},
    math::*,
    mesh::Mesh,
    support::{Landing, Support},
};

#[derive(Clone, Copy, bytemuck::Pod, bytemuck::Zeroable)]
#[repr(C)]
pub struct Drip {
    pub source: [f32; 3],
    pub supply: f32,
    pub velocity: [f32; 3],
    pub flight: f32,
}

// Trace a detached drop to the next ledge (or the pool). Discard
// short trajectories hidden within a crevice. The per-site flow will
// set both the interval between drops and their release diameter.
fn detach(
    surface: &Support,
    mesh: &Mesh,
    p: V,
    n: V,
    release: f32,
) -> Option<(Drip, Option<Landing>)> {
    if p.y < 0.121 || release < 0.00039 || n.y > -0.32 {
        return None;
    }
    let supply = release / (release + 0.00218);
    let source = p + 0.0071 * n;
    let speed = 0.038 + 0.189 * supply;
    let velocity = v(n.x * speed, -0.009 - 0.134 * supply, n.z * speed);
    let arrival = (velocity.y + (velocity.y * velocity.y + 19.62 * source.y).sqrt()) / 9.81;
    let contact = surface.landing(mesh, source, velocity, arrival);
    let flight = contact.as_ref().map_or(arrival, |s| s.time);
    if flight < 0.149 {
        return None;
    }
    Some((
        Drip {
            source: source.to_array(),
            supply,
            velocity: velocity.to_array(),
            flight,
        },
        contact,
    ))
}

#[derive(Clone, Copy, Default)]
struct Edge {
    other: usize,
    slope: f32,
    length: f32,
}

#[derive(Clone, Copy, Default)]
struct Patch {
    area: f32,
    water: f32,
    steepest: [Edge; 2],
}

impl Patch {
    fn connect(&mut self, other: usize, delta: V) {
        if delta.y >= -0.00001
            || self
                .steepest
                .iter()
                .any(|e| e.slope > 0. && e.other == other)
        {
            return;
        }
        let length = delta.length();
        let slope = -delta.y / length;
        let edge = Edge {
            other,
            slope,
            length,
        };
        if slope > self.steepest[0].slope {
            self.steepest[1] = self.steepest[0];
            self.steepest[0] = edge;
        } else if slope > self.steepest[1].slope {
            self.steepest[1] = edge;
        }
    }
}

// Two sources wet the amphitheatre. The sheet sheds fine spray at
// the same elevation, the impact throws heavier drops back up.
fn deposition(rock: &Stone, p: V, n: V) -> f32 {
    if p.z > -10. {
        return seep(p);
    }
    let (axis, _, age) = jet_at(p.y);
    let incoming = |q: V, falloff: f32| {
        let ray = q - p;
        let reach = ray.length();
        let angle = n.dot(ray / reach.max(0.001));
        if angle < -0.21 {
            return 0.;
        }
        let mut visible = 1.;
        for i in [0.09, 0.22, 0.4, 0.63, 0.81] {
            let d = rock.dist(p + n * 0.049 + ray * i);
            visible *= smooth(-0.141, 0.033, d);
        }
        visible * (angle + 0.21) * (-reach * falloff).exp()
    };
    let sheet = incoming(axis + V::Y * 0.41, 1.08) * (0.71 + 0.89 * age) * smooth(5.42, 4.61, p.y);
    let splash = incoming(IMPACT + V::Y * 0.19, 0.69) * smooth(3.76, 0.31, p.y) * 2.1;
    let lip = smooth(4.09, 4.83, p.y) * smooth(0.96, 0.44, (p - BRINK).length());
    (sheet + splash + lip).clamp(0., 1.)
}

// Water in the porous bed emerges where the limestone meets the
// impermeable layer below. The horizontal range of each seep varies
// with the fractures in the rock. A little water wicks up above it.
fn seep(p: V) -> f32 {
    let d = crate::geology::limestone_bed(p);
    let edge = smooth(3.43, 4.31, p.z.abs())
        * smooth(7.7, 6.09, p.z.abs())
        * smooth(-3.04, -2.54, p.x)
        * smooth(-0.67, -1.29, p.x);
    let cracks = noise(p * v(4.53, 1.15, 3.72)) + 0.61 * noise(p * 1.73);
    let permeability = smooth(-0.66, 0.57, cracks);
    let source = smooth(0.223, 0.038, d) * smooth(-0.493, -0.212, d);
    let fringe = smooth(0.36, -0.311, d) * smooth(-1.61, -0.97, d);
    let aquifer = (0.019 + 0.409 * permeability) * source;
    edge * (aquifer + fringe * (0.041 + 0.11 * permeability))
}

pub fn drain(rock: &Stone, surface: &Support, mesh: &mut Mesh) {
    let mut ids = vec![usize::MAX; mesh.verts.len()];
    let mut order = Vec::new();
    for (i, a) in mesh.verts.iter().enumerate() {
        let p = a.pos();
        let falls = p.z < -19.1 && p.z > -28.35 && (p.x - IMPACT.x).abs() < 4.25 && p.y < 5.68;
        let bench = (3.1..8.1).contains(&p.z.abs()) && (-3.46..-0.46).contains(&p.x) && p.y < 2.32;
        if (falls || bench) && p.y > -0.12 {
            ids[i] = order.len();
            order.push(i);
        }
    }
    let mut patches = vec![Patch::default(); order.len()];
    for &[a, b, c] in mesh.idx.as_chunks::<3>().0 {
        let tri = [a as usize, b as usize, c as usize];
        let local = tri.map(|i| ids[i]);
        if local.contains(&usize::MAX) {
            continue;
        }
        let x = tri.map(|i| mesh.verts[i].pos());
        let area = (x[1] - x[0]).cross(x[2] - x[0]).length() / 6.;
        for j in 0..3 {
            let patch = &mut patches[local[j]];
            patch.area += area;
            for k in [(j + 1) % 3, (j + 2) % 3] {
                patch.connect(local[k], x[k] - x[j]);
            }
        }
    }
    // Positive head loss along each directed edge gives a natural
    // integration order, without iterating or diffusing across a gap.
    order.sort_unstable_by(|&a, &b| mesh.verts[b].p[1].total_cmp(&mesh.verts[a].p[1]));
    for i in order {
        let a = &mut mesh.verts[i];
        let point = a.pos();
        let n = a.norm();
        let node = patches[ids[i]];
        let spray = deposition(rock, point, n);
        let wet = node.water + spray * node.area;
        let width = node.area.sqrt().max(0.01);
        let discharge = wet / width;
        let film = discharge / (0.052 + discharge);
        a.uv = [(spray.sqrt() * 65535.) as u16, (film * 65535.) as u16];
        let [first, next] = node.steepest;
        // Water leaves an inverted face and wicks into moss. On a
        // convexity most flow takes the steepest downhill direction.
        let retained = if first.slope > 0. {
            smooth(-0.89, -0.41, n.y)
        } else {
            0.
        };
        // The slow seep can wick into the underside of the overhang.
        // A smaller fraction actually separates than in the spray zone.
        let yield_fraction = if point.z > -10. { 0.586 } else { 1. };
        let moss = a.tint[1] as f32 / 255.;
        // The established mat slows runoff. The water that stays here
        // supports new growth, except where spray or a concentrated
        // rivulet strips the surface faster than it can take hold.
        if point.z < -19.1 && point.y > 0. {
            let fringe = smooth(3.21, 1.18, point.distance(IMPACT));
            let damp = smooth(0.026, 0.51, film + 0.61 * spray);
            let torrent = smooth(0.41, 0.82, film) * smooth(0.29, 0.68, spray);
            let intertidal = smooth(0.057, 0.39, point.y);
            let growth =
                moss + fringe * (damp * 0.19 - 0.351 * torrent - 0.172 * (1. - intertidal));
            a.tint[1] = (growth * 255.) as u8;
        }
        let release = wet * (1. - retained) * yield_fraction;
        if let Some((drip, landing)) = detach(surface, mesh, point, n, release) {
            mesh.seepage.push(drip);
            if let Some(contact) = landing {
                #[cfg(test)]
                {
                    let hit: V = contact
                        .vertices
                        .into_iter()
                        .zip(contact.weights)
                        .map(|(i, w)| mesh.verts[i as usize].pos() * w)
                        .sum();
                    let t = drip.flight;
                    let end = V::from_array(drip.source) + t * V::from_array(drip.velocity)
                        - V::Y * (4.905 * t * t);
                    assert!(hit.distance(end) < 2e-5, "miss at {end} instead of {hit}");
                }
                // Wet the receiving stone. Its lower elevation places it
                // later in the same drainage sweep.
                for (id, part) in contact.vertices.into_iter().zip(contact.weights) {
                    if let Some(receiver) = patches.get_mut(ids[id as usize]) {
                        receiver.water += release * part;
                    }
                }
            }
        }
        if retained == 0. {
            continue;
        }
        let share = next.slope.powi(6) / (first.slope.powi(6) + next.slope.powi(6));
        for (edge, part) in [(first, 1. - share), (next, share)] {
            if part > 0. {
                let absorption = (-edge.length * (1.46 + 3.89 * moss)).exp();
                patches[edge.other].water += wet * retained * part * absorption;
            }
        }
    }
    // Keep the fall's drip sequence stable as other springs develop.
    mesh.seepage.sort_by_key(|s| s.source[2] > -10.);
}

#[test]
fn runoff_selects_distinct_downhill_routes() {
    let mut node = Patch::default();
    for (i, q) in [
        (0, V::Y),
        (1, v(1., -0.5, 0.)),
        (2, v(0., -0.6, 0.51)),
        (3, -V::Y),
        (3, -V::Y),
        (4, V::X),
    ] {
        node.connect(i, q);
    }
    assert_eq!(node.steepest.map(|e| e.other), [3, 2]);
}
