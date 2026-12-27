//! A lost lateral leaves a collar of bark and an oval patch of exposed
//! wood. Older wounds close over the cut, leaving only a dark recess.
use super::*;

pub(super) struct Scar {
    core: V,
    tip: V,
    radius: f32,
    age: f32,
    tint: V,
    phase: f32,
}
impl Timber {
    pub fn wounds(&mut self, stone: &Stone) {
        let mut rng = Rng(SEED + 97197);
        let mut used = std::collections::HashSet::new();
        let mut staged = vec![];
        for span in &self.spans {
            let p = span.start;
            if p.y > 11.52
                || p.y < 0.24
                || span.r < 0.048
                || p.x.abs() > 6.2
                || p.z > 11.71
                || p.z < -26.32
            {
                continue;
            }
            let length = span.start.distance(span.end);
            let density = 0.81 + 0.47 * noise(p * 1.737);
            if rng.unit() > density * length {
                continue;
            }
            let core = span.start.lerp(span.end, rng.unit());
            if !used.insert((core * 1.94).round().as_ivec3()) {
                continue;
            }
            let phase = rng.angle();
            let radial = span.side * phase.cos() + span.axis.cross(span.side) * phase.sin();
            let axis =
                (radial + span.axis * rng.range(0.019, 0.857) + V::Y * rng.range(-0.19, 0.27))
                    .normalize_or(radial);
            let age = rng.range(0.11, 0.989);
            let radius = span.r * rng.range(0.177, 0.423);
            let reach = span.r * 1.089 / axis.dot(radial).max(0.47);
            let tip = core + axis * (reach + radius * (0.949 + 1.521 * (1. - age).powi(3)));
            if stone.dist(tip) < radius || tip.y < 0.084 {
                continue;
            }
            let c = span.tint * rng.range(0.72, 1.289);
            staged.push(Scar {
                core,
                tip,
                tint: c,
                radius,
                phase,
                age,
            });
        }
        // Merge the foot into the cambium before building the finer
        // wound lip. The lip penetrates the resulting swollen knot.
        for scar in &staged {
            let axis = (scar.tip - scar.core).normalize();
            let r = scar.radius;
            let root = scar.core.lerp(scar.tip, 0.36);
            let heel = scar.tip - axis * (r * 1.61);
            self.grow(&[root, heel], r * 1.64, r * 0.839, scar.tint);
        }
        self.scars = staged;
    }
}
impl Scar {
    pub(super) fn append(&self, m: &mut Mesh) {
        let axis = (self.tip - self.core).normalize();
        let u = axis.any_orthonormal_vector();
        let v = axis.cross(u);
        let r = self.radius;
        let old = self.age;
        let mouth = 0.863 - 0.58 * old;
        let phase = self.phase;
        // Outside, over the rolling perimeter, then down into the scar.
        let profile: [(f32, f32, f32); 10] = [
            (1.43, -1.52, 0.29),
            (1.21, -1.078, 0.21),
            (1.071, -0.79, 0.1),
            (1.015, -0.55, -0.016),
            (1.089, -0.382, 0.08),
            (1.069, -0.198, 0.316),
            (0.945, -0.052, 0.811),
            (mix(0.913, mouth, 0.631), 0.012, 1.61),
            (mouth + 0.039, -0.027, 2.13),
            (mouth, -0.152, 2.712),
        ];
        let count = (12. + r * 272.).min(37.) as u32;
        let mut rim = vec![];
        let mut base = m.base();
        for (i, (width, h, a)) in profile.into_iter().enumerate() {
            let row = m.base();
            for j in 0..count {
                let s = j as f32 / count as f32;
                let phi = s * TAU;
                let out = u * phi.cos() + v * phi.sin();
                let bulge = 0.137 * (2. * phi + phase).cos()
                    + 0.049 * (5. * phi + phase).sin()
                    + 0.032 * (11. * phi - phase).sin();
                let tear = 0.123 * (3. * phi + phase).cos() + 0.076 * (9. * phi + phase).sin();
                let height = h + 0.258 * phi.cos() + (1. - old) * tear;
                let p = self.tip + out * ((1. + bulge) * r * width) + axis * (height * r);
                let n = (out * a.cos() + axis * a.sin()).normalize_or(out);
                let tint = self.tint * (0.938 + 0.326 * bulge) * if i == 9 { 0.36 } else { 1. };
                m.push(Vertex::new(
                    p,
                    n,
                    tint,
                    CAMBIUM,
                    s,
                    (phase + r * (h + 2.01) * 3.) / 32.,
                    r,
                ));
                if i > 0 {
                    let k = (j + 1) % count;
                    m.quad(base + j, base + k, row + k, row + j);
                }
                if i == 9 {
                    rim.push(p);
                }
            }
            base = row;
        }
        let heart = self.tip - axis * (r * (0.27 + 0.416 * old)) + u * (r * mouth * 0.159);
        let wood = V::new(0.332, 0.176, 0.063).lerp(V::new(0.038, 0.018, 0.006), old);
        let end = (axis - u * 0.258).normalize();
        for (i, t) in [1., 0.877, 0.671, 0.372, 0.147].into_iter().enumerate() {
            let row = m.base();
            for j in 0..count {
                let phi = j as f32 * TAU / count as f32;
                let out = u * phi.cos() + v * phi.sin();
                let q = heart.lerp(rim[j as usize], t) - axis * (0.223 * r * t * (1. - t));
                let n = (end - out * (old * 0.68 * t)).normalize();
                let tone = wood * (0.23 + 0.77 * (1. - 0.834 * t.powi(9))) * (1. - old * (1. - t));
                m.push(Vertex::new(
                    q,
                    n,
                    tone,
                    WOUND,
                    0.5 + 0.5 * t * phi.cos(),
                    0.5 + 0.5 * t * phi.sin(),
                    r,
                ));
                if i > 0 {
                    let k = (j + 1) % count;
                    m.quad(base + j, base + k, row + k, row + j);
                }
            }
            base = row;
        }
        let mid = m.push(Vertex::new(
            heart,
            end,
            wood * (1. - old),
            WOUND,
            0.5,
            0.5,
            r,
        ));
        for j in 0..count {
            m.idx.extend([base + j, base + (j + 1) % count, mid]);
        }
    }
}
