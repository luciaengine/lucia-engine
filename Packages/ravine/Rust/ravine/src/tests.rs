use super::{
    camera::{Camera, Stem},
    geology::{Stone, bed},
    hydraulics::IMPACT,
    math::*,
};
use std::sync::LazyLock;

pub(crate) static WORLD: LazyLock<Stone> = LazyLock::new(Stone::new);

#[test]
fn free_jet_reaches_the_plunge_pool() {
    use crate::hydraulics::{BRINK, jet_at};
    let (origin, v0, born) = jet_at(BRINK.y);
    assert!(origin.distance(BRINK) < 1e-5 && born < 1e-5);
    for i in 0..=50 {
        let (p, velocity, age) = jet_at(BRINK.y * (1. - i as f32 / 50.));
        let dv = -V::Y * 9.81 * age;
        assert!(p.distance(origin + age * (v0 + dv * 0.5)) < 1e-5);
        assert!(velocity.distance(v0 + dv) < 1e-5);
    }
    let (foot, _, _) = jet_at(0.);
    assert!(foot.distance(IMPACT) < 0.03);
}

#[test]
fn roots_choose_nearest_surface_on_either_side() {
    use crate::mesh::{Mesh, STONE, Vertex};
    let mut m = Mesh::default();
    let n = v(0.39, 0.78, -0.47).normalize();
    let u = n.any_orthonormal_vector() * 0.116;
    let w = n.cross(u);
    let center = v(1.5, 2., -3.001);
    for (i, t) in [0., 0.081].into_iter().enumerate() {
        let p = center + n * t;
        for corner in [p - u - w, p + u - w, p + w] {
            let k = m.push(Vertex::plain(corner, n, V::ONE, STONE));
            m.idx.push(k);
        }
        if i == 1 {
            m.idx[3..].reverse();
        }
    }
    let surface = crate::support::Support::new(&m);
    for (start, end) in [(-0.011, 0.), (0.018, 0.), (0.053, 0.081), (0.14, 0.081)] {
        let a = center + u * 0.2;
        let hit = surface.probe(&m, a + n * start, n).unwrap();
        assert!(hit.distance(a + n * end) < 1e-5);
        let (_, normal) = surface.surface(&m, a + n * start, n, 0.14).unwrap();
        assert!(normal.dot(n) > 0.999);
        let (nearest, _) = surface.nearest(&m, a + n * start, 0.14).unwrap();
        assert!(nearest.distance(hit) < 1e-5);
    }
    assert!(surface.probe(&m, center + u * 1.1, n).is_none());
}

#[test]
fn drop_finds_first_ledge_and_distributes_volume() {
    use crate::mesh::{Mesh, STONE, Vertex};
    let mut m = Mesh::default();
    for y in [0.83, 0.41] {
        let p = v(0., y, -4.);
        for corner in [p + 0.11 * V::Z, p - 0.11 * V::Z, p + 0.13 * V::X] {
            let id = m.push(Vertex::plain(corner, V::Y, V::ONE, STONE));
            m.idx.push(id);
        }
    }
    let support = crate::support::Support::new(&m);
    let origin = v(0., 1.33, -4.);
    let velocity = v(0.16, -0.5, 0.);
    let hit = support.landing(&m, origin, velocity, 0.6).unwrap();
    let contact = origin + velocity * hit.time - V::Y * (4.905 * hit.time * hit.time);
    assert!((contact.y - 0.83).abs() < 2e-6);
    assert!(hit.weights.iter().all(|w| *w > 0.));
    assert!((hit.weights.iter().sum::<f32>() - 1.).abs() < 1e-6);
    let point: V = hit
        .vertices
        .into_iter()
        .zip(hit.weights)
        .map(|(i, w)| m.verts[i as usize].pos() * w)
        .sum();
    assert!(contact.distance(point) < 1e-6);
    assert!(support.landing(&m, origin, -V::X, 0.6).is_none());
    assert!(
        support
            .landing(&m, origin, velocity, hit.time - 0.00001)
            .is_none()
    );
}

#[test]
fn drop_contacts_vertical_face_before_reaching_water() {
    use crate::mesh::{Mesh, STONE, Vertex};
    let mut m = Mesh::default();
    let p = v(0., 0.75, 0.);
    for corner in [
        p + 0.11 * V::Z - 0.094 * V::Y,
        p - 0.11 * V::Z - 0.094 * V::Y,
        p + 0.086 * V::Y,
    ] {
        let id = m.push(Vertex::plain(corner, V::X, V::ONE, STONE));
        m.idx.push(id);
    }
    let s = crate::support::Support::new(&m);
    let origin = p + v(0.02, 0.062, 0.);
    let hit = s.landing(&m, origin, v(-0.2, -0.1, 0.), 0.4).unwrap();
    assert!((hit.time - 0.1).abs() < 1e-6);
    assert!(s.landing(&m, origin, -V::Y, 0.42).is_none());
}

#[test]
fn floating_litter_responds_to_the_wake_and_stays_in_water() {
    let mut drift = crate::drift::Drift::new(&WORLD);
    let mut c = Camera::default();
    let start = drift.update(&WORLD, &c, 0., 0.);
    let (id, center) = start
        .iter()
        .enumerate()
        .find_map(|(i, leaf)| {
            let p = leaf.pos().with_y(0.);
            (WORLD.dist(p) > 0.81 && bed(p.x, p.z) < -1.).then_some((i, p))
        })
        .unwrap();
    c.eye = center - V::X * 0.114;
    c.velocity = V::X;
    for frame in 1..=1800 {
        let dt = 1. / 30.;
        let leaves = drift.update(&WORLD, &c, frame as f32 * dt, dt);
        if frame == 12 {
            assert!(leaves[id].pos().x > center.x + 0.085);
        }
        if frame % 29 == 0 {
            c.eye = leaves[(frame * 19) % leaves.len()].pos().with_y(0.);
            c.velocity = dir(frame as f32) * 2.8;
        }
        for leaf in leaves {
            let p = leaf.pos().with_y(0.);
            assert!(
                p.is_finite() && WORLD.dist(p) > 0. && bed(p.x, p.z) < 0.,
                "{p}"
            );
        }
    }
}

#[test]
fn debris_sits_on_rendered_sand() {
    let mut m = crate::mesh::Mesh::default();
    let soil = crate::geology::soil(&mut m);
    for &[a, b, c] in m.idx.as_chunks::<3>().0.iter().step_by(113) {
        let [a, b, c] = [a, b, c].map(|i| m.verts[i as usize].pos());
        let p = a * 0.263 + b * 0.221 + c * 0.516;
        let error = (soil.height(&m, p.x, p.z) - p.y).abs();
        assert!(error < 0.00004, "vertical gap {error} at {p}");
    }
}

#[test]
fn validate_wgsl() {
    let base = [
        include_str!("../shaders/globals.wgsl"),
        include_str!("../shaders/common.wgsl"),
        include_str!("../shaders/environment.wgsl"),
    ]
    .join("\n");
    for (name, src) in [
        ("cache", include_str!("../shaders/cache.wgsl")),
        ("gusts", include_str!("../shaders/gusts.wgsl")),
        ("eddies", include_str!("../shaders/eddies.wgsl")),
        ("minerals", include_str!("../shaders/minerals.wgsl")),
        ("irradiance", include_str!("../shaders/irradiance.wgsl")),
        ("hydraulics", include_str!("../shaders/hydraulics.wgsl")),
        ("gradients", include_str!("../shaders/gradients.wgsl")),
        ("mip", include_str!("../shaders/mip.wgsl")),
        ("meter", include_str!("../shaders/meter.wgsl")),
        ("wash", include_str!("../shaders/wash.wgsl")),
        ("drops", include_str!("../shaders/drops.wgsl")),
        ("jumps", include_str!("../shaders/jumps.wgsl")),
        ("rings", include_str!("../shaders/rings.wgsl")),
        ("strikes", include_str!("../shaders/strikes.wgsl")),
        ("impulse", include_str!("../shaders/impulse.wgsl")),
        (
            "scene",
            concat!(
                include_str!("../shaders/wind.wgsl"),
                include_str!("../shaders/scene.wgsl"),
                include_str!("../shaders/moss.wgsl")
            ),
        ),
        ("water", include_str!("../shaders/water.wgsl")),
        ("caustics", include_str!("../shaders/caustics.wgsl")),
        ("plunge", include_str!("../shaders/plunge.wgsl")),
        ("shelf", include_str!("../shaders/shelf.wgsl")),
        ("entrain", include_str!("../shaders/entrain.wgsl")),
        ("bubble_light", include_str!("../shaders/bubble_light.wgsl")),
        ("order", include_str!("../shaders/order.wgsl")),
        ("projection", include_str!("../shaders/projection.wgsl")),
        ("opacity", include_str!("../shaders/opacity.wgsl")),
        ("compose", include_str!("../shaders/compose.wgsl")),
        ("post", include_str!("../shaders/post.wgsl")),
    ] {
        let code = if matches!(
            name,
            "scene" | "water" | "compose" | "caustics" | "post" | "jumps"
        ) {
            let sheet = if name == "post" {
                include_str!("../shaders/sheet.wgsl")
            } else if matches!(name, "water" | "compose") {
                concat!(
                    include_str!("../shaders/sheet.wgsl"),
                    "\n",
                    include_str!("../shaders/river.wgsl")
                )
            } else {
                ""
            };
            let spray = if name == "compose" {
                concat!(
                    include_str!("../shaders/gas.wgsl"),
                    "\n",
                    include_str!("../shaders/spray.wgsl"),
                    "\n",
                    include_str!("../shaders/cliff.wgsl")
                )
            } else {
                ""
            };
            let floating = if matches!(name, "scene" | "water" | "compose") {
                include_str!("../shaders/floating.wgsl")
            } else {
                ""
            };
            format!(
                "{base}\n{}\n{floating}\n{sheet}\n{spray}\n{src}",
                include_str!("../shaders/waves.wgsl")
            )
        } else if name == "rings" {
            format!(
                "{base}\n{}\n{}\n{src}",
                include_str!("../shaders/contacts.wgsl"),
                include_str!("../shaders/flight.wgsl")
            )
        } else if name == "strikes" {
            format!(
                "{}\n{}\n{}\n{}\n{src}",
                include_str!("../shaders/globals.wgsl"),
                include_str!("../shaders/common.wgsl"),
                include_str!("../shaders/contacts.wgsl"),
                include_str!("../shaders/cliff.wgsl")
            )
        } else if name == "opacity" {
            format!("{base}\n{}\n{src}", include_str!("../shaders/sheet.wgsl"))
        } else if name == "order" {
            format!("{base}\n{}\n{src}", include_str!("../shaders/gas.wgsl"))
        } else if name == "bubble_light" {
            format!(
                "{base}\n{}\n{}\n{src}",
                include_str!("../shaders/sheet.wgsl"),
                include_str!("../shaders/gas.wgsl")
            )
        } else if matches!(name, "drops" | "entrain") {
            let support = if name == "entrain" {
                include_str!("../shaders/waves.wgsl")
            } else {
                concat!(
                    include_str!("../shaders/waves.wgsl"),
                    "\n",
                    include_str!("../shaders/sheet.wgsl"),
                    "\n",
                    include_str!("../shaders/river.wgsl"),
                    "\n",
                    include_str!("../shaders/contacts.wgsl"),
                    include_str!("../shaders/flight.wgsl")
                )
            };
            format!(
                "{base}\n{support}\n{}\n{src}",
                include_str!("../shaders/gas.wgsl")
            )
        } else if name == "gusts" {
            format!(
                "{}\n{}\n{src}",
                include_str!("../shaders/globals.wgsl"),
                include_str!("../shaders/common.wgsl")
            )
        } else if name == "irradiance" {
            format!("{}\n{src}", include_str!("../shaders/globals.wgsl"))
        } else if name == "plunge" {
            format!("{base}\n{src}")
        } else {
            src.into()
        };
        let module = naga::front::wgsl::parse_str(&code)
            .unwrap_or_else(|e| panic!("{name}: {}", e.emit_to_string(&code)));
        // The cell heads immediately follow the fixed array of leaf instances.
        for (_, ty) in module.types.iter() {
            if ty.name.as_deref() == Some("DriftMap")
                && let naga::TypeInner::Struct { members, .. } = &ty.inner
            {
                assert_eq!(
                    members[1].offset as usize,
                    crate::drift::COUNT * std::mem::size_of::<crate::mesh::Vertex>()
                );
            }
        }
        // Check shared storage records in every writer and reader.
        // A stale stride would also silently change arrayLength().
        for (structure, expected) in [
            ("Bubble", super::hydraulics::BUBBLE_STRIDE),
            ("SprayDrop", super::hydraulics::SPRAY_STRIDE),
            ("SplashFlight", super::contacts::STRIDE),
            ("Flotsam", std::mem::size_of::<super::mesh::Vertex>() as u32),
            (
                "ShelfCell",
                std::mem::size_of::<super::shelf::ShelfCell>() as u32,
            ),
            (
                "FaceNode",
                std::mem::size_of::<super::contacts::Node>() as u32,
            ),
        ] {
            let shared = match structure {
                "Bubble" => matches!(name, "entrain" | "order" | "bubble_light" | "drops"),
                "SplashFlight" => matches!(name, "rings" | "drops" | "strikes"),
                "ShelfCell" => name == "shelf",
                "Flotsam" => matches!(name, "scene" | "compose" | "water"),
                "FaceNode" => name == "strikes",
                _ => matches!(name, "jumps" | "drops"),
            };
            if !shared {
                continue;
            }
            let layout = module.types.iter().find_map(|(_, ty)| match &ty.inner {
                naga::TypeInner::Struct { span, .. } if ty.name.as_deref() == Some(structure) => {
                    Some(*span)
                }
                _ => None,
            });
            assert_eq!(layout, Some(expected), "{name} {structure}");
        }
        naga::valid::Validator::new(
            naga::valid::ValidationFlags::all(),
            naga::valid::Capabilities::default(),
        )
        .validate(&module)
        .unwrap_or_else(|e| panic!("{name}: {}", e.emit_to_string(&code)));
    }
}

fn advance(c: &mut Camera, keys: V, n: usize) {
    for _ in 0..n {
        let prev = c.eye;
        c.update(&WORLD, 1. / 60., keys);
        let p = c.eye;
        assert!(p.is_finite() && c.front().is_normalized());
        assert!((-23.56..=5.6).contains(&p.z) && (-3.13..=4.23).contains(&p.x));
        assert!(p.y >= bed(p.x, p.z) + 0.124, "below sediment at {p}");
        assert!(WORLD.dist(p) > 0.11, "inside stone at {p}");
        assert!(p.y <= 6.15);
        assert!(p.distance(prev) < 0.3, "jump from {prev} to {p}");
    }
}

#[test]
fn flight_through_the_west_undercut() {
    let mut c = player();
    c.eye = v(-1.477, 0.237, -18.385);
    c.yaw = -1.051;
    c.pitch = 0.045;
    advance(&mut c, V::Z * 0.92, 45);
    advance(&mut c, v(0., 0.84, 0.04), 12);
    assert!(
        c.eye.x < -2.731 && (0.03..0.61).contains(&c.eye.y),
        "roof {}",
        c.eye
    );
    for _ in 0..18 {
        c.look(0., 0.012);
        advance(&mut c, v(0., -1., -0.06), 1);
    }
    assert!(c.eye.y < -0.133, "submerged beneath the shelf {}", c.eye);
    for _ in 0..36 {
        c.look(0., -0.004);
        advance(&mut c, v(0., -0.08, -0.981), 1);
    }
    advance(&mut c, v(0., 1., -0.38), 24);
    assert!(c.eye.x > -2.14 && c.eye.y > 0.17, "resurfaced {}", c.eye);
}

#[test]
fn plunge_shelf() {
    let mut c = player();
    c.eye = v(-1.69, 0.284, -22.11);
    advance(&mut c, -V::X, 37);
    advance(&mut c, V::ZERO, 24);
    assert!(c.eye.x < -2.91, "approach below the ledge {}", c.eye);
    advance(&mut c, V::Y, 35);
    assert!((0.39..1.34).contains(&c.eye.y), "ceiling {}", c.eye);
    advance(&mut c, -V::Y, 49);
    assert!(c.eye.y < -0.02, "submerged against the wall {}", c.eye);
    advance(&mut c, V::X, 46);
    advance(&mut c, V::Y, 69);
    assert!(
        c.eye.x > -2.26 && c.eye.y > 1.31,
        "leave the recess {}",
        c.eye
    );
}

#[test]
fn fly_dive_hover_and_return() {
    let mut c = player();
    let start = c.eye;
    advance(&mut c, V::ZERO, 60);
    assert_eq!(c.eye, start);
    advance(&mut c, V::Z, 145);
    assert!(c.eye.z < -6. && c.eye.y > 2.1, "follow pitch {}", c.eye);
    c.look(0., 1.2);
    advance(&mut c, V::Z, 106);
    assert!(c.eye.y < -1., "dive by looking down {}", c.eye);
    advance(&mut c, V::ZERO, 100);
    let at_depth = c.eye;
    advance(&mut c, V::ZERO, 180);
    assert_eq!(c.eye, at_depth);
    advance(&mut c, V::Y, 95);
    assert!(c.eye.y > 1. && c.splash < 2.);
    advance(&mut c, -V::Y, 90);
    assert!(c.eye.y < -0.5);
    advance(&mut c, V::Y, 240);
    assert!(c.eye.y > 5.9, "free flight {}", c.eye);
    advance(&mut c, V::ZERO, 60);
    assert_eq!(c.velocity, V::ZERO);
    advance(&mut c, -V::Y, 35);
    assert!(c.eye.y < 5.);
}

#[test]
fn surge_mask_follows_the_banks() {
    let shore = crate::hydraulics::shoreline(&WORLD);
    let n = crate::hydraulics::POOL as usize;
    assert_eq!(shore.len(), n * n);
    assert!(shore.contains(&0));
    for (i, &permeability) in shore.iter().enumerate() {
        let x = ((i % n) as f32 + 0.5) / 40. - 4.25;
        let z = ((i / n) as f32 + 0.5) / 40. - 25.75;
        let clearance = WORLD.dist(v(x, 0., z)).min(-bed(x, z));
        if clearance < -0.035 {
            assert_eq!(permeability, 0);
        } else if clearance > 0.047 {
            assert_eq!(permeability, 255);
        }
        if (x - IMPACT.x).abs() < 0.38 && (z - IMPACT.z).abs() < 0.209 {
            assert_eq!(permeability, 255, "impact blocked at {x},{z}");
        }
    }
}

#[test]
fn foam_follows_the_open_channel_downstream() {
    use crate::hydraulics::{FROTH, foam_banks};
    let mask = foam_banks(&WORLD);
    let [width, height] = FROTH.map(|v| v as usize);
    assert_eq!(mask.len(), width * height);
    let start = ((IMPACT.z + 25.75) * 48.) as usize;
    for i in start..height {
        let z = (i as f32 + 0.5) / 48. - 25.75;
        let mut open = 0;
        for j in 0..width {
            let x = (j as f32 + 0.5) / 48. - 4.25;
            let permeable = mask[i * width + j];
            let clearance = WORLD.dist(v(x, 0., z)).min(-bed(x, z));
            if clearance < -0.035 {
                assert_eq!(permeable, 0);
            } else if clearance > 0.047 {
                assert_eq!(permeable, 255);
                open += 1;
            }
        }
        assert!(open > 12, "foam blocked at z = {z}");
    }
}

#[test]
fn entrainment_mask_follows_submerged_stone() {
    let mask = crate::hydraulics::cavity(&WORLD);
    let [nx, ny, nz] = crate::hydraulics::BASIN.map(|n| n as usize);
    assert_eq!(mask.len(), nx * ny * nz);
    assert!(mask.contains(&0));
    for (i, &fraction) in mask.iter().enumerate() {
        let x = (i % nx) as f32 / 16. - 3.71875;
        let y = (i / nx % ny) as f32 / 16. - 2.46875;
        let z = (i / (nx * ny)) as f32 / 16. - 24.96875;
        let gap = WORLD.dist(v(x, y, z)).min(y - bed(x, z));
        if gap < -0.024 {
            assert_eq!(fraction, 0);
        }
        if gap > 0.045 {
            assert_eq!(fraction, 255);
        }
        if (x - IMPACT.x).abs() < 0.37 && (z - IMPACT.z).abs() < 0.171 && y > -0.83 {
            assert_eq!(fraction, 255, "blocked jet at {x},{y},{z}");
        }
    }
}

#[test]
fn submerged_channel() {
    let b = crate::hydraulics::bathymetry(&WORLD);
    let width = crate::hydraulics::WIDTH as usize;
    let (main, feeder) = b.split_at(width * crate::hydraulics::RAPIDS as usize);
    for channel in [main, feeder] {
        check_channel(channel, width);
    }
}

fn check_channel(b: &[[f32; 2]], width: usize) {
    for (i, cross_section) in b.chunks(width).enumerate() {
        let wet = cross_section
            .iter()
            .filter(|[h, level]| level - h > 0.045)
            .count();
        assert!(wet > 3, "blocked flow at section {i}, {wet}");
    }
    let mut reached = vec![false; b.len()];
    let mut front: Vec<_> = (1..width - 1).collect();
    while let Some(i) = front.pop() {
        if i >= b.len() || reached[i] {
            continue;
        }
        let [bottom, level] = b[i];
        if bottom + 0.045 >= level {
            continue;
        }
        reached[i] = true;
        if i >= width {
            front.push(i - width);
        }
        front.extend([i - 1, i + 1, i + width]);
    }
    assert!(reached[b.len() - width..].iter().any(|&active| active));
}

#[test]
fn swim_between_outcrops() {
    let mut c = player();
    advance(&mut c, -V::Y, 79);
    assert!(c.eye.y < -0.8, "dive from spawn {}", c.eye);
    c.look(-1.57, 0.096);
    advance(&mut c, V::Z, 38);
    c.look(-1.57, 0.);
    advance(&mut c, V::Z, 119);
    assert!(
        c.eye.z > 3.1 && c.eye.y < -0.6,
        "swim toward rapids {}",
        c.eye
    );
}

#[test]
fn bounded_reverse_and_strafing() {
    let mut c = player();
    c.look(TAU * 0.5, 0.);
    advance(&mut c, V::Z, 240);
    assert!((c.eye.z - 5.6).abs() < 0.01);
    advance(&mut c, V::X, 120);
    advance(&mut c, -V::X, 240);
    advance(&mut c, -V::Z, 270);
    assert!(c.eye.z < 4.);
}

#[test]
fn trunk_collision() {
    let mut c = Camera::default();
    c.stems.push(Stem {
        a: v(0.7, 0., 0.),
        b: v(0.7, 2., 0.),
        radius: 0.12,
    });
    advance(&mut c, V::X, 90);
    assert!(c.eye.x > 0.25 && c.eye.x < 0.4);
}

#[test]
fn movement_is_stable_across_frame_rates() {
    for hz in [20, 30, 60, 120] {
        let mut c = player();
        // The controller accelerates to 2.8 m/s with a 0.1 s time
        // constant. After three seconds the transient has decayed.
        let expected = c.eye + c.front() * (2.8 * (3. - 0.1));
        for _ in 0..hz * 3 {
            c.update(&WORLD, 1. / hz as f32, V::Z);
        }
        assert!(c.eye.distance(expected) < 0.003, "rate {hz} eye {}", c.eye);
        c.look(2., -19.);
        assert!(c.pitch < 1.57 && c.front().is_finite());
    }
}

static GORGE: LazyLock<Camera> = LazyLock::new(|| {
    // With no browser repaint the generator completes on the first poll.
    use std::task::{Context, Poll, Waker};
    let mut scene = std::pin::pin!(super::generate(&WORLD, async |_, _| {}));
    let Poll::Ready(([mut rocks, mut timber], mut vegetation, cover)) =
        scene.as_mut().poll(&mut Context::from_waker(Waker::noop()))
    else {
        panic!("unexpected yield during generation");
    };
    let shelter = super::shelter::survey(&WORLD, &timber);
    assert_eq!(
        shelter.len(),
        super::shelter::SIZE.into_iter().product::<u32>() as usize
    );
    assert!(shelter.iter().any(|a| a[2] > 170 && a[0] > 150));
    assert!(shelter.iter().any(|a| a[3] > 238 && a[1] > 204));
    assert!(shelter.iter().all(|a| a[0] != 0 || a[3] == 0));
    super::contacts::validate_cliff(&rocks);
    assert!(rocks.seepage.len() > 200);
    let mut landings = [[0; 2]; 3];
    for drop in &rocks.seepage {
        let origin = V::from_array(drop.source);
        let speed = V::from_array(drop.velocity);
        assert!(origin.is_finite() && speed.is_finite() && speed.y < 0.);
        assert!((0.14..1.).contains(&drop.supply));
        assert!((0.149..1.1).contains(&drop.flight));
        let t = drop.flight;
        let end = origin + speed * t - V::Y * (0.5 * 9.81 * t * t);
        let pool = end.y.abs() < 0.00001;
        let region = usize::from(origin.z > -10.) + usize::from(origin.z > 0.);
        landings[region][usize::from(pool)] += 1;
        assert!(end.y >= -0.00001 && end.y < origin.y - 0.1);
        // The camera's scalar field bounds the displaced rock. The
        // triangle intersection itself is verified in the mesh pass.
        assert!(pool || WORLD.dist(end) <= 0.21, "detached landing {end}");
    }
    assert!(landings.iter().flatten().all(|n| *n > 0));
    let roots = &vegetation[1].shoots;
    assert!(!roots.is_empty() && vegetation[0].shoots.is_empty());
    for form in [
        crate::mesh::Shoot::Whorl,
        crate::mesh::Shoot::Feather,
        crate::mesh::Shoot::Capsule,
    ] {
        assert!(roots.iter().any(|v| v.form() == form));
    }
    assert!(roots.iter().all(|v| v.pos().is_finite()
        && v.norm().length_squared() > 0.91
        && (1..=233).contains(&v.tint[3])));
    assert!(std::mem::size_of_val(roots.as_slice()) < 256 * 1024 * 1024);
    assert!(cover.0.contains(&255) && cover.0.iter().any(|&a| a < 100));
    // Both submerged growth forms must stay beneath the interface.
    // A band with no rooted foliage on one side would expose the
    // smooth backing of the banks between the two populated reaches.
    let mut shelves = [[[false; 2]; 2]; 5];
    for leaf in &vegetation[2].verts {
        if leaf.tint[3] & 7 != crate::mesh::RIBBON {
            continue;
        }
        let p = leaf.pos();
        assert!(p.y < 0., "aquatic plant emerged at {p}");
        assert!(leaf.norm().length_squared() > 0.87, "missing normal at {p}");
        if p.z > -22. && p.z < 3. && leaf.uv[1] == 0 {
            let zone = ((p.z + 22.) / 5.) as usize;
            let east = usize::from(p.x > -0.5);
            let shape = usize::from(leaf.tint[3] & 128 != 0);
            shelves[zone][east][shape] = true;
        }
    }
    assert!(shelves.iter().flatten().flatten().all(|&b| b));
    let mut water = crate::water::surfaces();
    let mut falls = crate::water::curtain();
    let mut spray = crate::water::filaments();
    for mesh in [&mut rocks, &mut timber, &mut water, &mut falls, &mut spray]
        .into_iter()
        .chain(&mut vegetation)
    {
        mesh.finish();
        let stride = std::mem::size_of::<crate::mesh::Vertex>();
        eprintln!(
            "{} verts / {} tris / {} silhouette tris",
            mesh.base(),
            mesh.idx.len() / 3,
            mesh.proxy.len() / 3
        );
        assert!(mesh.verts.len() * stride < 256 * 1024 * 1024);
        let mut end = 0;
        let mut outline = 0;
        for part in &mesh.parts {
            assert!(part.full.start >= end && part.outline.start >= outline);
            assert!(part.root < mesh.base());
            end = part.full.end;
            outline = part.outline.end;
        }
        assert!(end as usize <= mesh.idx.len() && outline as usize <= mesh.proxy.len());
        assert!(mesh.verts.iter().all(|v| v.pos().is_finite()));
        assert!(!mesh.idx.is_empty());
        if mesh.proxy.is_empty() {
            assert!(
                mesh.verts
                    .iter()
                    .all(|v| matches!(v.tint[3] & 7, crate::mesh::RIBBON | crate::mesh::LITTER))
            );
        }
        for index in [&mesh.idx, &mesh.proxy] {
            assert!(std::mem::size_of_val(index.as_slice()) <= 256 * 1024 * 1024);
            assert_eq!(index.len() % 3, 0);
            assert!(index.iter().all(|&id| id < mesh.base()));
        }
    }
    let grid = crate::lighting::voxelize(&WORLD, [&rocks, &timber], &vegetation);
    assert_eq!(
        grid.len(),
        crate::lighting::SIZE.iter().product::<u32>() as usize
    );
    assert!(grid.iter().any(|v| v[3] == 255));
    assert!(grid.iter().any(|v| v[3] == 0));
    assert!(grid.iter().any(|v| v[3] > 0 && v[1] / 2 > v[0]));
    Camera::in_gorge(&mut rocks)
});

fn player() -> Camera {
    GORGE.clone()
}

#[test]
fn mesh_indices_and_playable_corridor() {
    let mut c = player();
    advance(&mut c, V::Z, 800);
    assert!(c.eye.z < -21., "straight route {}", c.eye);
    advance(&mut c, -V::Z, 860);
    assert!(c.eye.z > -4., "return to the outcrop {}", c.eye);
}

#[test]
fn beach_and_arch() {
    let mut c = player();
    c.look(0., 0.115);
    advance(&mut c, V::Z, 158);
    advance(&mut c, V::X, 68);
    advance(&mut c, V::ZERO, 48);
    assert!(c.eye.y > 1.3 && c.eye.x > 2.42);
    advance(&mut c, V::Z, 185);
    assert!(c.eye.z < -13.6, "through arch {}", c.eye);
    advance(&mut c, -V::X, 54);
    assert!(c.eye.x < 2.1, "return toward pool {}", c.eye);
}

#[test]
fn randomized_flights() {
    let mut rng = Rng(SEED + 22);
    for _ in 0..10 {
        let mut c = player();
        for _ in 0..57 {
            c.look(rng.range(-1.56, 1.56), rng.range(-0.74, 0.74));
            advance(&mut c, v(rng.range(-0.6, 0.6), rng.range(-1., 1.), 1.), 48);
        }
    }
}
