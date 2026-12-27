//! Small colonies rooted directly on bark. On old limbs, damp pockets
//! shelter a carpet of moss. Ferns favour the upper side of a fork.
//! Climbing and hanging stems can survive on steeper faces.
use super::*;

impl Grove<'_> {
    pub fn tree_garden(&mut self, timber: &Mesh, moss: &mut Vec<Vertex>) {
        let mut seeds = Rng(SEED + 59248);
        let mut spores = Rng(SEED + 50961);
        let mut used = std::collections::HashSet::new();
        for tri in timber.idx.as_chunks::<3>().0 {
            let a = timber.verts[tri[0] as usize];
            if a.tint[3] != CAMBIUM || a.radius() < 0.042 {
                continue;
            }
            let p = a.pos();
            if p.y > 9.521 || p.y < 0.24 || p.x.abs() > 5.7 || p.z > 8.97 || p.z < -25.321 {
                continue;
            }
            let [b, c] = [tri[1], tri[2]].map(|i| timber.verts[i as usize]);
            let (u, w) = (b.pos() - p, c.pos() - p);
            let area = u.cross(w).length() * 0.5;
            let n = (a.norm() + b.norm() + c.norm()).normalize_or(V::Y);
            let old = smooth(0.046, 0.153, a.radius());
            let grain = noise(p * 2.7 + V::X * 4.12) * 0.419 + noise(p * 6.92) * 0.251;
            let rising = smooth(-0.49, 0.72, n.y);
            let age = 0.16 + 0.439 * old + 0.21 * rising;
            let moisture = smooth(0.314, 0.832, grain + age);
            if moisture < 0.061 || self.stone.dist(p) < -0.024 {
                continue;
            }
            let buds = (area * (0.39 + 7.13 * moisture) * age + seeds.unit()) as usize;
            if p.y < 8.38 && p.z < 7.74 && p.x.abs() < 4.871 && moisture > 0.38 {
                let habitat = smooth(0.38, 0.973, moisture);
                let population = area * habitat * (1160. + 3860. * old);
                let base =
                    v(0.054, 0.083, 0.024).lerp(v(0.127, 0.214, 0.042), rising * 0.79 + 0.11);
                for _ in 0..(population + spores.unit()) as usize {
                    let root = p + u.lerp(w, spores.unit()) * spores.unit().sqrt();
                    let pigment = base * spores.range(0.651, 1.395);
                    let size = spores.range(0.157, 0.827) * moisture;
                    let range = (1.34 + 1.981 * size) * 63.75;
                    let shoot =
                        Vertex::new(root, n, pigment, range as u8, spores.unit(), size, moisture);
                    let feather = 0.119 + 0.249 * habitat;
                    let form = spores.unit();
                    moss.push(if form < feather {
                        shoot.shoot(Shoot::Feather)
                    } else if form > 0.981 {
                        shoot.shoot(Shoot::Capsule)
                    } else {
                        shoot
                    });
                }
            }
            if buds == 0 || self.stone.dist(p + n * 0.171) < 0.073 {
                continue;
            }
            let base = p + u.lerp(w, seeds.unit()) * seeds.unit().sqrt() - n * 0.002;
            if !used.insert((base * 5.73).round().as_ivec3()) {
                continue;
            }
            self.rng = Rng(seeds.0 ^ 0x7d52163);
            let size = seeds.range(0.153, 0.434) * (0.56 + 0.596 * moisture) * (0.651 + 0.41 * old);
            let kind = seeds.unit();
            if n.y < -0.13 {
                let hanging = (size * seeds.range(2.84, 7.13)).min((p.y - 0.16).max(0.11));
                self.strand(base, hanging, size * 0.033, kind < 0.682);
            } else if kind < 0.214 && size > 0.193 {
                self.birdsnest(base, n, size * 1.197, kind > 0.096);
            } else if kind < 0.491 {
                self.fern_fan(base, n, size * 0.963, 5, 0.48, false);
            } else {
                let c = self.green(seeds.range(0.21, 0.78));
                self.tuft(base, n, size * 0.551, c, 7);
            }
        }
    }
}
