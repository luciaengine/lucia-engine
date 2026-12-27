//! Light litter in the recirculating layer at the surface. The horizontal
//! motion persists between frames. The water shader supplies the heave.
use crate::{
    camera::Camera,
    geology::{Stone, bed, bed_normal},
    math::*,
    mesh::{LITTER, Vertex},
};

pub const COUNT: usize = 192;
const WHOLE_LEAVES: usize = 56;
const COLS: usize = 64;
const ROWS: usize = 256;
const SLOTS: usize = COLS * ROWS;
const PREFIX: usize = COUNT * std::mem::size_of::<Vertex>() / 4;
// The largest leaf, including its petiole and a surrounding contact
// strip, is narrower than two cells. It touches at most 3x3 bins.
pub const SURFACE_BYTES: usize = 4 * (PREFIX + SLOTS + 2 * COUNT * 9);

/// Keep the draw instances and the water shader's lookup together, so
/// their positions agree even when the simulation advances during a draw.
pub fn contact_sheet(leaves: &[Vertex]) -> Vec<u32> {
    let mut sheet = Vec::with_capacity(SURFACE_BYTES / 4);
    sheet.extend_from_slice(bytemuck::cast_slice(leaves));
    sheet.resize(PREFIX + SLOTS, 0);
    for (id, leaf) in leaves.iter().enumerate() {
        let p = leaf.pos();
        let r = 0.724 * p.y + 0.031;
        let lo = ((p + v(4., 0., 24.) - V::splat(r)) * 8.).floor().as_uvec3();
        let hi = ((p + v(4., 0., 24.) + V::splat(r)) * 8.).floor().as_uvec3();
        for z in lo.z as usize..=(hi.z as usize).min(ROWS - 1) {
            for x in lo.x as usize..=(hi.x as usize).min(COLS - 1) {
                let cell = PREFIX + x + COLS * z;
                let prev = sheet[cell];
                sheet[cell] = ((sheet.len() - PREFIX - SLOTS) / 2 + 1) as u32;
                sheet.extend_from_slice(&[id as u32, prev]);
            }
        }
    }
    debug_assert!(sheet.len() * 4 <= SURFACE_BYTES);
    sheet
}

struct Leaf {
    p: V,
    velocity: V,
    angle: f32,
    size: f32,
    turn: f32,
    tint: V,
    curl: f32,
    width: f32,
}
// Support radius of the blade's horizontal ellipse along a separating
// direction. Rounded lobes can slip over one another slightly.
fn reach(leaf: &Leaf, n: V) -> f32 {
    let across = 0.105 + 0.177 * leaf.width;
    let along = n.dot(dir(leaf.angle));
    leaf.size * (across * across + (0.236 - across * across) * along * along).sqrt()
}

fn separate(blades: &mut [Leaf], dt: f32) {
    for i in 1..blades.len() {
        let (prev, rest) = blades.split_at_mut(i);
        let b = &mut rest[0];
        for a in prev {
            let d = b.p - a.p;
            let cap = (a.size + b.size) * 0.50;
            if d.length_squared() >= cap * cap {
                continue;
            }
            let n = d.normalize_or(V::X);
            let overlap = reach(a, n) + reach(b, n) - d.length();
            if overlap <= 0. {
                continue;
            }
            // Surface drag damps the separation. The mass of water
            // entrained by each leaf scales with its wetted area.
            let closing = (a.velocity - b.velocity).dot(n);
            let kick = (closing + 8. * overlap).max(0.) * (1. - (-31. * dt).exp());
            let mass = |l: &Leaf| l.size * l.size * (0.105 + 0.177 * l.width);
            let f = mass(a) / (mass(a) + mass(b));
            a.velocity -= n * (kick * (1. - f));
            b.velocity += n * (kick * f);
        }
    }
}

#[test]
fn wet_edges_in_contact_sheet() {
    let stone = Stone::new();
    let mut drift = Drift::new(&stone);
    let leaves = drift.update(&stone, &Camera::default(), 0., 0.);
    let sheet = contact_sheet(leaves);
    assert_eq!(&sheet[..PREFIX], bytemuck::cast_slice::<_, u32>(leaves));
    for (id, leaf) in leaves.iter().enumerate() {
        let p = leaf.pos();
        let span = p.y * 0.722 + 0.030;
        for a in 0..34 {
            let test = (p + dir(a as f32 * 0.1848) * span + v(4., 0., 24.)) * 8.;
            let mut link = sheet[PREFIX + test.x as usize + COLS * test.z as usize];
            let mut seen = 0;
            while link != 0 {
                let idx = PREFIX + SLOTS + (link as usize - 1) * 2;
                seen += usize::from(sheet[idx] == id as u32);
                assert!(sheet[idx + 1] < link);
                link = sheet[idx + 1];
            }
            assert_eq!(seen, 1, "leaf {id} at {p}");
        }
    }
}

pub struct Drift {
    litter: Vec<Leaf>,
    instances: Vec<Vertex>,
}

fn wet(p: V, rock: &Stone, radius: f32) -> bool {
    rock.dist(p) > radius && bed(p.x, p.z) < -0.02 - 0.24 * radius
}

impl Drift {
    pub fn new(rock: &Stone) -> Self {
        let mut rng = Rng(SEED + 873);
        let mut litter = Vec::with_capacity(COUNT);
        for i in 0..COUNT {
            let size = if i < WHOLE_LEAVES {
                rng.range(0.046, 0.126)
            } else {
                rng.range(0.006, 0.031)
            };
            let mut p = v(0., 0., -7.);
            for _ in 0..32 {
                let q = v(rng.range(-2.51, 2.38), 0., rng.range(-21.11, 7.36));
                if wet(q, rock, size * 0.721) {
                    p = q;
                    break;
                }
            }
            let bark = v(0.107, 0.045, 0.007);
            let pigment = match i % 6 {
                0 | 3 => v(0.693, 0.303, 0.024),
                1 if i < WHOLE_LEAVES => v(0.31, 0.415, 0.054),
                _ => v(0.33, 0.21, 0.063),
            };
            let age = rng.unit();
            let tint = bark.lerp(pigment, if i < WHOLE_LEAVES { age } else { age * age });
            litter.push(Leaf {
                p,
                velocity: V::ZERO,
                angle: rng.angle(),
                size,
                turn: rng.range(-0.26, 0.26),
                tint,
                curl: rng.unit(),
                width: rng.unit(),
            });
        }
        Self {
            litter,
            instances: Vec::with_capacity(COUNT),
        }
    }

    pub fn update(&mut self, rock: &Stone, c: &Camera, time: f32, dt: f32) -> &[Vertex] {
        self.instances.clear();
        if dt > 0. {
            separate(&mut self.litter, dt);
        }
        let rate = 1. - (-dt * 5.2).exp();
        for (i, leaf) in self.litter.iter_mut().enumerate() {
            let p = leaf.p;
            // Curl of a stream function in the horizontal plane. The fast
            // core of each inlet feeds a slower return along either bank.
            let (a, b) = (p.x * 1.72 + 0.29 * (p.z * 0.87 + time * 0.11).sin()).sin_cos();
            let (u, w) = (p.z * 1.27 - time * 0.061).sin_cos();
            let wind = v((time * 0.097).cos(), 0., (time * 0.13).sin());
            let flow = v(-0.042 * a * w, 0., 0.062 * b * u) + wind * 0.014;
            let plume = smooth(-15., -22., p.z) * 0.23;
            let out = v(p.x + 1.68, 0., p.z + 23.47).normalize_or(V::Z);
            let current = flow + out * plume - V::Z * (0.21 * smooth(3.2, 7.76, p.z));
            let d = p - c.eye;
            // The wake comes from the portion of the housing in water.
            // Hovering above a leaf must not blow it off the surface.
            let speed = c.velocity.length();
            let wash = smooth(0.171, 0.038, c.eye.y.abs()) * smooth(0.72, 0.04, d.length());
            let lens = 0.067 + 0.49 * leaf.size;
            let housing = smooth(lens + 0.053, lens * 0.68, d.length());
            let push = wash * speed.min(2.4) + housing * 0.68;
            let radial = d.with_y(0.).normalize_or(V::X);
            let wake = radial * push + c.velocity.with_y(0.) * push * 0.21;
            leaf.velocity = leaf.velocity.lerp(current + wake, rate);
            let q = p + leaf.velocity * dt;
            let r = 0.721 * leaf.size;
            if wet(q, rock, r) && q.z < 7.68 && q.z > -21.8 {
                leaf.p = q;
            } else {
                let normal = if q.z >= 7.68 {
                    -V::Z
                } else if q.z <= -21.8 {
                    V::Z
                } else if rock.dist(q) < r {
                    rock.normal(q)
                } else {
                    bed_normal(q.x, q.z)
                };
                let n = normal.with_y(0.).normalize_or(V::X);
                leaf.velocity -= n * (1.41 * n.dot(leaf.velocity).min(0.));
                leaf.velocity += n * (dt * 0.75);
            }
            leaf.angle += dt * (leaf.turn * 0.16 - 0.125 * a * u + 0.39 * push);
            let tint = LITTER | ((i as u8 & 31) << 3);
            self.instances.push(Vertex::new(
                leaf.p.with_y(leaf.size),
                dir(leaf.angle),
                leaf.tint,
                tint,
                leaf.width,
                leaf.curl,
                0.,
            ));
        }
        &self.instances
    }
}
