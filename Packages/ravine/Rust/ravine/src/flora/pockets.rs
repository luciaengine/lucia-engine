//! Colonies on the return faces of the gorge. Select sites on the
//! displaced surface by area. Open joints trap soil, exposed moving
//! water scours the foot of the wall, and larger rosettes crowd out
//! the smaller ones. Each colony has its own random sequence.
use super::*;

#[derive(Clone, Copy)]
struct Site {
    p: V,
    normal: V,
    spread: f32,
    moisture: f32,
    seed: u32,
}

// Outcrops beside the wide sandbanks get little spray. The confined
// reach above the arch stays damp even between rain showers.
fn shelter(p: V) -> f32 {
    let reach = smooth(-6.42, -10.71, p.z) * smooth(-24.47, -20.71, p.z);
    let far_bank = smooth(2.26, 3.8, p.x.abs()) * smooth(8.33, 4., p.z.abs());
    let within = smooth(5.74, 4.12, p.x.abs()) * smooth(6.88, 4.62, p.y);
    let edge = smooth(0.083, 0.603, p.y) * smooth(0.697, 1.31, p.x.abs());
    let spray = smooth(1.09, 2.44, (p.x + 1.6).abs()) * smooth(-19.33, -22.33, p.z);
    within * edge * reach.max(0.59 * far_bank).max(0.47 * spray)
}

impl Grove<'_> {
    // Below each hanging garden a second, smaller set of plants
    // colonizes lit gaps in the vertical seams. Their roots stay
    // attached to the wall even underneath an overhanging shelf.
    pub fn crevices(&mut self, triangles: usize) {
        let mut scatter = Rng(SEED + 97361);
        let mut open = Vec::<V>::new();
        for i in 0..triangles {
            let [a, b, c] =
                std::array::from_fn(|j| self.wood.verts[self.wood.idx[3 * i + j] as usize]);
            let p = a.pos();
            if p.y > 5.37 || p.y < 0.24 || p.x.abs() < 1.512 || p.x.abs() > 4.833 {
                continue;
            }
            let edge = b.pos() - p;
            let arm = c.pos() - p;
            let area = edge.cross(arm).length() * 0.5;
            let chance = scatter.unit();
            if chance > area * 19. {
                continue;
            }
            let east =
                smooth(2.269, 3.54, p.x) * smooth(-21.92, -18.48, p.z) * smooth(4.62, 2.1, p.z);
            let west = smooth(-1.671, -2.36, p.x)
                * smooth(-18.82, -14.761, p.z)
                * smooth(-6.363, -9.421, p.z);
            let upper = smooth(-7.431, -10.51, p.z);
            let enough = west.max(east * (0.512 + 0.488 * upper));
            let sun = (a.tint[2] as f32 + b.tint[2] as f32 + c.tint[2] as f32) / 765.;
            let fissure = (a.opening() + b.opening() + c.opening()) * 0.33333;
            let root = smooth(0.002, 0.241, fissure) * smooth(0.989, 0.461, fissure);
            let area_factor = 0.167 + 1.073 * root;
            let n = (a.norm() + b.norm() + c.norm()).normalize_or_zero();
            if n.x * p.x > 0.879 || n == V::ZERO || n.y < -0.721 {
                continue;
            }
            let mist = noise(p * v(1.63, 0.931, 1.22));
            let fertile = smooth(-0.49, 0.76, mist + 0.36 * noise(p * 6.37));
            let rate = 12.12 * sun * (0.376 + 0.794 * fertile) * area_factor * enough;
            if chance > area * rate {
                continue;
            }
            let p = p + edge.lerp(arm, scatter.unit()) * scatter.unit().sqrt();
            if p.y < bed(p.x, p.z) + 0.164 || open.iter().any(|q| q.distance_squared(p) < 0.113) {
                continue;
            }
            let out = v(-p.x.signum(), 0., 0.);
            let axis = (n + out * 0.856 + V::Y * 0.139).normalize_or(n);
            if self.stone.dist(p + axis * 0.342) < 0.046 {
                continue;
            }
            open.push(p);
            self.rng = Rng(scatter.0 ^ 0x301973);
            let vigor = self.rng.range(0.63, 1.3) * (0.793 + 0.421 * fertile);
            let base = p - n * 0.006;
            let kind = self.rng.unit();
            if kind < 0.299 {
                let height = (0.324 + 0.368 * self.rng.unit()) * vigor;
                self.spill(base, n, axis, height);
            } else if kind < 0.61 {
                self.creeper(p, n, 0.377 * vigor, 0.376 + 0.531 * fertile);
            } else if kind < 0.659 && p.y > 0.863 && p.z < -8.67 && n.y > -0.25 {
                self.orchid(base, axis, vigor * 0.208);
            } else {
                let dark = 0.31 + 0.54 * fertile;
                let dye = self.green(dark);
                let height = 0.253 * vigor;
                self.tuft(base, axis, height, dye, 13);
                self.support
                    .shelter(self.wood, p, p + axis * 0.036, 0.032 + height * 0.57, 0.83);
                if n.y > -0.189 && kind > 0.853 {
                    self.spleenwort(base, n, 0.412 * vigor, 6);
                }
            }
        }
    }

    pub fn pockets(&mut self, triangles: usize) {
        let mut scatter = Rng(SEED + 39332);
        let mut sites = Vec::new();
        for tri in &self.wood.idx.as_chunks::<3>().0[..triangles] {
            let [a, b, c] = tri.map(|i| self.wood.verts[i as usize]);
            let p = a.pos();
            let zone = shelter(p);
            if zone == 0. {
                continue;
            }
            let edge = b.pos() - p;
            let arm = c.pos() - p;
            let area = edge.cross(arm).length() * 0.5;
            let seed = scatter.unit();
            if seed > area * zone * 11. {
                continue;
            }
            let n = (a.norm() + b.norm() + c.norm()).normalize_or_zero();
            if n == V::ZERO || n.y < -0.68 {
                continue;
            }
            let p = p + edge.lerp(arm, scatter.unit()) * scatter.unit().sqrt();
            if p.y < bed(p.x, p.z) + 0.05 || n.x * p.x > 3.32 {
                continue;
            }
            let joint = (a.opening() + b.opening() + c.opening()) / 3.;
            let wet = (a.tint[1] as f32 + b.tint[1] as f32 + c.tint[1] as f32) / 765.;
            let free = (a.tint[2] as f32 + b.tint[2] as f32 + c.tint[2] as f32) / 765.;
            let slope = smooth(-0.67, 0.29, n.y);
            let moisture = smooth(0.033, 0.844, wet + 0.29 * joint + 0.19 * n.y);
            let streak = noise(p * v(1.24, 0.581, 1.6) + V::Z * 5.36);
            let soil = smooth(-0.477, 0.59, streak + 0.421 * noise(p * 3.97) + 0.14 * wet);
            let seedbed = 0.36 + 0.82 * moisture + 0.32 * joint;
            let density = 7.76 * (0.223 + 0.777 * soil) * seedbed * slope * free;
            if seed > area * density * zone {
                continue;
            }
            let wall = self.stone.normal(p);
            let axis = (n + wall * 0.594).normalize_or(n);
            if self.stone.dist(p + axis * 0.268) < 0.013 {
                continue;
            }
            let span = scatter.unit();
            let scale = 0.762 + 0.26 * moisture + 0.23 * soil;
            let tall = (0.141 + 0.641 * span.powi(3)) * scale;
            let spread = tall.min(p.y - 0.037).min(0.33 + 0.42 * p.x.abs());
            sites.push(Site {
                p,
                normal: axis,
                spread,
                moisture,
                seed: scatter.0,
            });
        }
        // Separate large epiphytes, but leave enough cracks for smaller
        // colonists to establish themselves at the edges of a fan.
        sites.sort_unstable_by(|a, b| b.spread.total_cmp(&a.spread));
        let mut fans = Vec::<Site>::new();
        for &s in &sites {
            let p = s.p;
            let n = s.normal;
            let west =
                smooth(-1.32, -2.62, p.x) * smooth(-6.73, -10.04, p.z) * smooth(-22.8, -19.8, p.z);
            let east = smooth(2.07, 3.8, p.x) * smooth(-21.8, -18.68, p.z);
            let zone = west.max(east * 0.67);
            if zone < 0.043
                || s.spread < 0.292
                || n.y < -0.417
                || p.x * n.x > 1.3
                || p.y < 0.576
                || p.y > 4.743
            {
                continue;
            }
            let mut rng = Rng(s.seed ^ 0x391385);
            if rng.unit() > zone * 0.773 || self.stone.dist(p + n * 0.439) < 0.124 {
                continue;
            }
            if fans.iter().any(|q| q.p.distance_squared(p) < 0.752 * 0.752) {
                continue;
            }
            fans.push(s);
        }
        let mut used: Vec<Site> = Vec::new();
        for site in sites {
            let Site {
                p,
                normal: n,
                spread: size,
                moisture,
                seed,
            } = site;
            if used.iter().any(|q| {
                (q.normal.dot(n) > 0.21)
                    && (q.p.distance_squared(p) < (0.038 + 0.327 * (size + q.spread)).powi(2))
            }) {
                continue;
            }
            used.push(site);
            self.rng = Rng(seed ^ 0x461103);
            let species = self.rng.unit();
            let crown = p - n * 0.003;
            if species < 0.24 {
                self.creeper(p, n, size, moisture);
            } else if species < 0.397 && size > 0.385 && n.y > -0.269 {
                self.basket(crown, n, size);
            } else if species < 0.728 {
                let drape = self.rng.range(0.213, 0.944) * (1. - smooth(-0.29, 1., n.y) * 0.43);
                let leaves = self.rng.range(4.29, 9.71) as u32;
                self.fern_fan(crown, n, size, leaves, drape, false);
            } else {
                let color = self.green(0.423 + 0.28 * moisture);
                let reach = size * self.rng.range(0.474, 0.879);
                let count = self.rng.range(8., 16.) as u32;
                self.tuft(crown, n, reach, color, count);
                self.support
                    .shelter(self.wood, p, p + n * 0.027, 0.04 + reach * 0.57, 0.724);
            }
        }
        for s in fans {
            self.rng = Rng(s.seed ^ 0x19304);
            let size = (0.39 + 0.863 * s.spread) * self.rng.range(0.81, 1.32);
            let hang = smooth(0.74, -0.29, s.normal.y);
            self.tree_fern(s.p, s.normal, size, hang);
        }
    }
}
