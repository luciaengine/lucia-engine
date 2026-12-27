use crate::{
    camera::Camera,
    hydraulics::{WIDTH_AT_LIP, jet_at},
    math::*,
    mesh::Vertex,
};
use glam::{Vec2, vec2};

/// Capillary drops on the outside of a flat protective port. Coordinates
/// and radii are fractions of the port height. Larger beads overcome
/// contact-angle hysteresis and drain. Smaller ones stay pinned.
#[derive(Clone, Copy)]
struct Bead {
    pos: Vec2,
    vel: Vec2,
    r: f32,
    loss: f32,
    phase: f32,
}

impl Bead {
    fn join(&mut self, other: Self) {
        let volume = self.r.powi(3) + other.r.powi(3);
        let t = other.r.powi(3) / volume;
        self.pos = self.pos.lerp(other.pos, t);
        self.vel = self.vel.lerp(other.vel, t);
        self.loss = mix(self.loss, other.loss, t);
        self.r = volume.cbrt();
    }
}

pub const LIMIT: usize = 340;
pub struct Port {
    drops: Vec<Bead>,
    previous: f32,
    deposit: f32,
    clock: f32,
    rng: Rng,
    pub inlet: [f32; 4],
    pub drain: f32,
}

impl Default for Port {
    fn default() -> Self {
        Self {
            drops: Vec::with_capacity(LIMIT),
            previous: 99.,
            deposit: 0.,
            clock: 0.,
            rng: Rng(SEED + 678),
            inlet: [0.; 4],
            drain: 0.,
        }
    }
}

impl Port {
    fn scatter(&mut self, aspect: f32, depth: f32, count: usize) {
        for _ in 0..count.min(LIMIT - self.drops.len()) {
            let r = 0.0024 + depth * self.rng.unit().powi(5);
            let pos = vec2(
                self.rng.range(-0.49, 0.49) * aspect,
                self.rng.range(-0.57, 0.5),
            );
            let life = self.rng.range(0.61, 2.4) + r * 81.;
            let phase = self.rng.angle();
            let vel = vec2(self.rng.range(-0.043, 0.043), self.rng.range(0.1, 0.74))
                * smooth(0.008, 0.028, r);
            self.drops.push(Bead {
                pos,
                vel,
                r,
                loss: r * r / life,
                phase,
            });
        }
    }

    fn step(&mut self, dt: f32, gravity: f32) {
        self.clock += dt;
        for d in &mut self.drops {
            d.r = (d.r * d.r - dt * d.loss).max(0.).sqrt();
            let pin = 0.014 + 0.0029 * (d.pos.y * 39. + d.phase).cos();
            let mobile = smooth(pin * 0.78, pin * 1.7, d.r * gravity.sqrt());
            let slip = mobile * gravity * (0.39 + 14. * d.r);
            let drift = 0.064 * (d.phase + 19. * d.pos.y + self.clock * 3.1).sin();
            let force = vec2(slip * drift, slip);
            d.vel = d.vel.lerp(force, 1. - (-dt * 12.7).exp());
            d.pos += d.vel * dt;
        }
        self.drops
            .retain(|d| d.r > 0.0016 && d.pos.y < 0.56 + 2.7 * d.r);
        let mut i = 0;
        while i < self.drops.len() {
            let mut j = i + 1;
            while j < self.drops.len() {
                let a = self.drops[i];
                let b = self.drops[j];
                if a.pos.distance_squared(b.pos) < (a.r + b.r).powi(2) * 0.82 {
                    self.drops[i].join(b);
                    self.drops.swap_remove(j);
                } else {
                    j += 1
                }
            }
            i += 1;
        }
    }

    pub fn update(&mut self, c: &Camera, aspect: f32, dt: f32, verts: &mut Vec<Vertex>) {
        verts.clear();
        let emergence = c.splash < self.previous;
        self.previous = c.splash;
        if c.eye.y < -0.02 {
            self.drops.clear();
            self.deposit = 0.;
            self.drain = 0.;
            self.inlet = [0.; 4];
            return;
        }
        if emergence {
            self.scatter(aspect, 0.029, (102. * aspect) as usize);
        }
        // Wind-driven spray reaches the lens in the impact zone and
        // close to the descending curtain, including during free flight.
        let (core, velocity, age) = jet_at(c.eye.y);
        let radius = 0.85 + 0.79 * age;
        let rate = smooth(radius, 0.22, core.distance(c.eye)) * smooth(4.78, 4.32, c.eye.y);
        // The entire incident stream can wash over the port, even when
        // looking away. A direct hit delivers a larger flux. Resolve the
        // relative velocity in the tangent plane of the camera glass.
        let incoming = (velocity - c.velocity).normalize_or(-V::Y);
        let right = v(c.yaw.cos(), 0., c.yaw.sin());
        let forward = c.front();
        let down = right.cross(forward) * -1.;
        let impact = (-incoming.dot(forward)).max(0.);
        let wet = smooth(0.66 * WIDTH_AT_LIP, 0.256, (c.eye.x - core.x).abs())
            * smooth(0.384, 0.059, (c.eye.z - core.z).abs())
            * smooth(0., 0.22, c.eye.y)
            * rate;
        let flux = wet * (0.39 + 0.61 * impact);
        self.inlet = [incoming.dot(right), incoming.dot(down), flux, c.pitch.cos()];
        self.drain = if flux > 0.012 {
            1.8
        } else {
            (self.drain - dt).max(0.)
        };
        self.deposit += dt * (rate * 21. + flux * 59.);
        if self.deposit >= 1. {
            self.scatter(aspect, 0.012 + 0.017 * flux, self.deposit as usize);
            self.deposit = self.deposit.fract();
        }
        if self.drops.is_empty() {
            return;
        }
        let n = (dt * 90.).ceil().max(1.);
        for _ in 0..n as i32 {
            self.step(dt / n, c.pitch.cos());
        }
        for d in &self.drops {
            let angle = d.phase + self.clock * 1.08;
            let squash = (d.vel.y * 0.81).clamp(0., 1.);
            let shape = v(angle.sin(), angle.cos(), squash);
            let p = v(d.pos.x, d.pos.y, d.r);
            for (x, y) in [(0., 0.), (1., 0.), (0., 1.), (0., 1.), (1., 0.), (1., 1.)] {
                verts.push(Vertex::new(p, shape, V::ZERO, 0, x, y, 0.))
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::hydraulics::IMPACT;
    #[test]
    fn coalescence_preserves_volume() {
        let mut a = Bead {
            pos: Vec2::ZERO,
            vel: Vec2::ZERO,
            r: 0.013,
            phase: 0.,
            loss: 0.,
        };
        let b = Bead {
            r: 0.018,
            pos: Vec2::Y,
            vel: Vec2::X,
            ..a
        };
        let total = a.r.powi(3) + b.r.powi(3);
        a.join(b);
        assert!((a.r.powi(3) / total - 1.).abs() < 1e-5);
        assert!(a.pos.y > 0.5 && (a.vel.x - a.pos.y).abs() < 0.00001);
    }
    #[test]
    fn spray_incidence_and_drainage() {
        let mut port = Port::default();
        let mut camera = Camera::default();
        let mut vertices = vec![];
        let dt = 1. / 60.;
        camera.eye = IMPACT + V::Y * 0.71;
        camera.pitch = 1.36;
        port.update(&camera, 1.77, dt, &mut vertices);
        let catch = port.inlet[2];
        assert!(catch > 0.67 && port.drain > 1.);
        camera.pitch = -1.36;
        port.update(&camera, 1.77, dt, &mut vertices);
        assert!(port.inlet[2] < 0.51 * catch);
        camera.eye.z += 2.;
        port.update(&camera, 1.77, dt, &mut vertices);
        assert_eq!(port.inlet[2], 0.);
        assert!(port.drain > 1.);
        for _ in 0..120 {
            port.update(&camera, 1.77, dt, &mut vertices);
        }
        assert_eq!(port.drain, 0.);
        camera.eye = IMPACT + V::Y * 0.53;
        port.update(&camera, 1.77, dt, &mut vertices);
        assert!(port.drain > 0.);
        camera.eye.y = -0.13;
        port.update(&camera, 1.77, dt, &mut vertices);
        assert_eq!(port.drain, 0.);
        assert!(vertices.is_empty());
    }

    #[test]
    fn the_port_clears_after_emergence() {
        let mut port = Port::default();
        let mut camera = Camera::default();
        let mut v = vec![];
        port.update(&camera, 1.77, 1. / 60., &mut v);
        assert!(v.is_empty());
        for i in 0..600 {
            camera.splash = i as f32 / 60.;
            port.update(&camera, 1.77, 1. / 60., &mut v);
            assert!(v.len() <= 6 * LIMIT);
            if i == 0 {
                assert!(!v.is_empty());
            }
        }
        assert!(v.is_empty());
    }
}
