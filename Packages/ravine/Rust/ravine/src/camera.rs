mod skin;
use crate::{
    geology::{Stone, bed, bed_normal},
    math::*,
};

const RADIUS: f32 = 0.21;
const MIN: V = V::new(-3.13, -3.50, -23.56);
const MAX: V = V::new(4.23, 6.15, 5.60);

/// Short capsules follow the spline of a stem, or the long axis of a cobble.
#[derive(Clone, Copy)]
pub struct Stem {
    pub a: V,
    pub b: V,
    pub radius: f32,
}

#[derive(Clone)]
pub struct Camera {
    cliffs: skin::Skin,
    pub stems: Vec<Stem>,
    pub eye: V,
    pub yaw: f32,
    pub pitch: f32,
    pub velocity: V,
    pub splash: f32,
    pub wake: V,
    immersed: bool,
}
impl Default for Camera {
    fn default() -> Self {
        Self {
            cliffs: skin::Skin::default(),
            stems: vec![],
            eye: v(0., 1.631, 0.),
            yaw: 0.,
            pitch: 0.101,
            velocity: V::ZERO,
            splash: 99.,
            wake: V::splat(99.),
            immersed: false,
        }
    }
}

fn slide(p: &mut V, velocity: &mut V, n: V, penetration: f32) {
    *p += n * penetration;
    *velocity -= n * velocity.dot(n).min(0.);
}

impl Camera {
    pub fn in_gorge(ground: &mut crate::mesh::Mesh) -> Self {
        Self {
            cliffs: skin::Skin::from_mesh(ground),
            stems: std::mem::take(&mut ground.stems),
            ..Self::default()
        }
    }
    #[cfg(all(feature = "probes", target_arch = "wasm32"))]
    pub fn reset_medium(&mut self) {
        self.immersed = false;
    }
    pub fn look(&mut self, dx: f32, dy: f32) {
        self.yaw += dx;
        self.pitch = (self.pitch - dy).clamp(-1.555, 1.555);
    }
    pub fn front(&self) -> V {
        let (s, c) = self.yaw.sin_cos();
        v(s, 0., -c) * self.pitch.cos() + V::Y * self.pitch.sin()
    }
    pub fn update(&mut self, stone: &Stone, delta: f32, input: V) {
        let dt = delta.clamp(0., 0.1);
        let steps = (dt * 120.).ceil().max(1.);
        let right = v(self.yaw.cos(), 0., self.yaw.sin());
        let wish = (self.front() * input.z + right * input.x + V::Y * input.y).clamp_length_max(1.);
        for _ in 0..steps as usize {
            self.step(stone, dt / steps, wish)
        }
    }
    fn step(&mut self, stone: &Stone, dt: f32, wish: V) {
        let old = self.eye;
        // Integrate an exponentially damped flight controller analytically.
        // Water changes drag and cruising speed, never the chosen altitude.
        let water = smooth(0.13, -0.37, old.y);
        let desired = wish * mix(2.8, 2.08, water);
        let response = mix(10., 8., water);
        let rate = 1. - (-dt * response).exp();
        let mut p = old + desired * dt + (self.velocity - desired) * (rate / response);
        self.velocity = self.velocity.lerp(desired, rate);
        if self.velocity.length_squared() < 1e-8 {
            self.velocity = V::ZERO;
        }
        // A sphere can pass under the arch, slide along a submerged wall or
        // approach a ceiling with the same clearance at every orientation.
        for _ in 0..4 {
            let start = p;
            let d = stone.dist(p);
            if d < RADIUS {
                let normal = stone.normal(p);
                slide(&mut p, &mut self.velocity, normal, (RADIUS - d).min(0.04));
            }
            if let Some(q) = self.cliffs.nearest(p, 0.137) {
                let offset = p - q;
                slide(
                    &mut p,
                    &mut self.velocity,
                    offset.normalize_or(V::Y),
                    0.137 - offset.length(),
                );
            }
            let h = p.y - bed(p.x, p.z);
            if h < 1.15 {
                let n = bed_normal(p.x, p.z);
                let separation = h * n.y;
                if separation < RADIUS {
                    slide(
                        &mut p,
                        &mut self.velocity,
                        n,
                        (RADIUS - separation).min(0.04),
                    );
                }
            }
            for stem in &self.stems {
                let min = RADIUS + stem.radius;
                if (p - stem.a.min(stem.b)).min_element() < -min
                    || (p - stem.a.max(stem.b)).max_element() > min
                {
                    continue;
                }
                let axis = stem.b - stem.a;
                let t = ((p - stem.a).dot(axis) / axis.length_squared().max(1e-8)).clamp(0., 1.);
                let offset = p - (stem.a + t * axis);
                if offset.length_squared() < min * min {
                    slide(
                        &mut p,
                        &mut self.velocity,
                        offset.normalize_or(V::X),
                        min - offset.length(),
                    );
                }
            }
            let bounded = p.clamp(MIN, MAX);
            self.velocity = V::select(bounded.cmpeq(p), self.velocity, V::ZERO);
            p = bounded;
            if p == start {
                break;
            }
        }
        // Narrow pockets between rough surfaces can have opposing constraints.
        if p.y < bed(p.x, p.z) + 0.125
            || stone.dist(p) < 0.114
            || self.cliffs.nearest(p, 0.103).is_some()
        {
            p = old;
            self.velocity = V::ZERO;
        }
        self.eye = p;
        self.splash += dt;
        if p.y < -0.06 {
            self.immersed = true;
        }
        if self.immersed && p.y > 0.06 {
            self.splash = 0.;
            self.immersed = false;
        }
        self.wake.y += dt;
        if p.y.abs() < 0.26 && self.velocity.length() > 0.33 && self.wake.y > 0.54 {
            self.wake = v(p.x, 0., p.z);
        }
    }

    pub fn sync_external(&mut self, eye: V, forward: V, velocity: V, dt: f32) {
        let dir = forward.normalize_or(-V::Z);
        self.eye = eye;
        self.yaw = dir.x.atan2(-dir.z);
        self.pitch = dir.y.clamp(-1.0, 1.0).asin().clamp(-1.555, 1.555);
        self.velocity = velocity;
        let step = dt.clamp(0., 0.1);
        self.splash += step;
        if eye.y < -0.06 {
            self.immersed = true;
        }
        if self.immersed && eye.y > 0.06 {
            self.splash = 0.;
            self.immersed = false;
        }
        self.wake.y += step;
        if eye.y.abs() < 0.26 && self.velocity.length() > 0.33 && self.wake.y > 0.54 {
            self.wake = v(eye.x, 0., eye.z);
        }
    }
}
