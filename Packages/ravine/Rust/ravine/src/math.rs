pub use glam::{Vec3 as V, vec3 as v};
pub use std::f32::consts::TAU;
pub const SEED: u32 = 371209;

pub fn mix(x: f32, y: f32, t: f32) -> f32 {
    x + (y - x) * t
}
pub fn smooth(a: f32, b: f32, x: f32) -> f32 {
    let t = ((x - a) / (b - a)).clamp(0., 1.);
    t * t * (3. - 2. * t)
}

fn hash(mut h: u32) -> u32 {
    h ^= h >> 16;
    h = h.wrapping_mul(0x7feb352d);
    h ^= h >> 15;
    h = h.wrapping_mul(0x846ca68b);
    h ^ (h >> 16)
}

pub struct Rng(pub u32);
impl Rng {
    pub fn unit(&mut self) -> f32 {
        self.0 = self.0.wrapping_add(0x9e3779b9);
        (hash(self.0) >> 8) as f32 * (1. / 16777216.)
    }
    pub fn range(&mut self, a: f32, b: f32) -> f32 {
        mix(a, b, self.unit())
    }
    pub fn angle(&mut self) -> f32 {
        self.unit() * TAU
    }
    pub fn dir(&mut self) -> V {
        dir(self.angle())
    }
    pub fn ball(&mut self) -> V {
        v(self.unit(), self.unit(), self.unit()) * 2. - V::ONE
    }
}
pub fn dir(a: f32) -> V {
    v(a.cos(), 0., a.sin())
}

pub fn noise(p: V) -> f32 {
    let i = p.floor();
    let f = p - i;
    let u = f * f * (V::splat(3.) - 2. * f);
    let [x, y, z] = i.as_ivec3().to_array();
    let h = (x as u32)
        .wrapping_mul(1597334677)
        .wrapping_add((y as u32).wrapping_mul(3812015801))
        .wrapping_add((z as u32).wrapping_mul(2798796415));
    let corner = |a: u32| (hash(a ^ SEED) as i32 as f32) * (1. / 2147483648.);
    let line = |a: u32| mix(corner(a), corner(a.wrapping_add(1597334677)), u.x);
    let layer = |a: u32| mix(line(a), line(a.wrapping_add(3812015801)), u.y);
    mix(layer(h), layer(h.wrapping_add(2798796415)), u.z)
}
pub fn smin(a: f32, b: f32, k: f32) -> f32 {
    a.min(b) - (k - (a - b).abs()).max(0.).powi(2) * (0.25 / k)
}
