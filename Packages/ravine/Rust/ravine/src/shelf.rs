//! Cross-sections and dispersion of the upper pool.
//!
//! Approximate the water wave dispersion relation around two wave
//! numbers. In each band the local PDE has omega² = a k² + b. Matching
//! both the value and the derivative preserves the speed of the crests
//! and the slower speed of the envelope. As depth tends to zero this
//! reduces to the shallow water equation with a = g h and b = 0.
use crate::{
    geology::{Stone, bed},
    math::*,
};

pub const SHAPE: [u32; 2] = [288, 576];
const SCALE: f32 = 48.;
const FREQUENCIES: [f32; 2] = [14.1, 25.8];

#[derive(Default, Debug, Clone, Copy, bytemuck::Pod, bytemuck::Zeroable)]
#[repr(C)]
pub struct ShelfCell {
    // Shared east and north fluxes. A dry neighbour gives a solid
    // reflecting face, whereas a sandy bank shallows continuously.
    pub east: [f32; 2],
    pub north: [f32; 2],
    pub restoring: [f32; 2],
    pub drag: [f32; 2],
    pub source: [f32; 4],
}

fn dispersion(k: f32, h: f32) -> (f32, f32) {
    let c = 7.25e-5 * k * k;
    let u = (k * h).tanh();
    let w2 = (9.81 + c) * k * u;
    let slope = ((9.81 + 3. * c) * u + (9.81 + c) * k * h * (1. - u * u)) / (2. * k);
    let a = slope.min(w2 / (k * k));
    (a, (w2 - a * k * k).max(0.))
}

fn depth(rock: &Stone, x: f32, z: f32) -> f32 {
    // Beyond 36 cm the correction to the group speed is below 0.1%.
    // Trace vertically to distinguish a deep pool next to a sheer wall
    // from a sloping shelf a few centimetres below the surface.
    let mut limit = (-bed(x, z)).clamp(0., 0.36);
    let mut h = 0.;
    for _ in 0..18 {
        if h >= limit {
            break;
        }
        let gap = rock.dist(v(x, -h, z));
        if gap <= 0.002 {
            limit = h;
            break;
        }
        h += (0.74 * gap).max(0.007);
    }
    limit
}

pub fn shelf(rock: &Stone) -> Vec<ShelfCell> {
    let [nx, nz] = SHAPE.map(|n| n as usize);
    let mut cells = vec![ShelfCell::default(); nx * nz];
    let mut speed = vec![[0.; 2]; nx * nz];
    for j in 1..nz - 1 {
        for i in 1..nx - 1 {
            let x = (i as f32 + 0.5) / SCALE - 3.25;
            let z = (j as f32 + 0.5) / SCALE - 2.;
            let h = depth(rock, x, z);
            if h < 0.003 {
                continue;
            }
            let at = j * nx + i;
            let cell = &mut cells[at];
            let side = i.min(nx - i - 1) as f32;
            let end = j.min(nz - j - 1) as f32;
            let sponge = smooth(32., 0., side).max(smooth(52., 0., end));
            let bottom = smooth(0.111, 0.008, h);
            for (l, k) in FREQUENCIES.into_iter().enumerate() {
                let (a, b) = dispersion(k, h);
                speed[at][l] = a;
                cell.restoring[l] = b;
                let rate = 0.053 + 0.016 * l as f32 + 1.77 * bottom + 21. * sponge * sponge;
                cell.drag[l] = (-rate / 60.).exp();
            }
            // Pressure from two curved fronts where the rapids flatten
            // out. Phase varies along each front with the arrival time.
            if z > 7.93 {
                let d = x + 0.352;
                let e = x - 0.61;
                let left = (z - 8.716 - 0.283 * d * d - 0.047 * d) / 0.056;
                let right = (z - 8.46 - 0.337 * e * e + 0.125 * e) / 0.043;
                cell.source = [
                    1.11 * (-0.5 * left * left - 1.77 * d * d).exp(),
                    0.92 * (-0.5 * right * right - 2.71 * e * e).exp(),
                    0.59 * (4.8 * d).sin() + 0.24 * (9.6 * d).cos(),
                    0.64 * (6.3 * e).sin() + 0.41 * (13.9 * e).cos(),
                ];
            }
        }
    }
    for i in nx..cells.len() - nx {
        let face = |d: usize| {
            std::array::from_fn(|b| {
                let l = speed[i][b];
                let r = speed[i + d][b];
                SCALE * SCALE * (2. * l * r) / (l + r).max(1e-8)
            })
        };
        cells[i].east = face(1);
        cells[i].north = face(nx);
    }
    cells
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn wave_packets_match_the_local_dispersion_curve() {
        for h in [0.003, 0.008, 0.03, 0.082, 0.133, 0.278, 0.36] {
            for k in FREQUENCIES {
                let (a, b) = dispersion(k, h);
                let omega = |r: f32| ((9.81 * r + 7.25e-5 * r * r * r) * (r * h).tanh()).sqrt();
                let w = (a * k * k + b).sqrt();
                let group = (omega(k + 0.02) - omega(k - 0.02)) / 0.04;
                assert!((w / omega(k) - 1.).abs() < 1e-5);
                assert!(((a * k / w) / group - 1.).abs() < 0.006);
                // Maximum angular frequency of the five point stencil
                // must lie inside the stable interval of leapfrog.
                assert!(8. * SCALE * SCALE * a + b < 4. * 60. * 60.);
            }
        }
    }

    #[test]
    fn dry_boulders_reflect_and_the_central_cut_stays_open() {
        let map = shelf(&Stone::new());
        let w = SHAPE[0] as usize;
        let mut wet = 0;
        let mut drive = [0.; 2];
        for (i, c) in map.iter().enumerate() {
            if c.drag[0] == 0. {
                for b in 0..2 {
                    assert_eq!(c.east[b] + c.north[b], 0.);
                    if i > 0 {
                        assert_eq!(map[i - 1].east[b], 0.)
                    }
                    if i >= w {
                        assert_eq!(map[i - w].north[b], 0.)
                    }
                }
            } else {
                wet += 1;
                for (b, d) in drive.iter_mut().enumerate() {
                    *d += c.source[b];
                    assert!((0.6..1.).contains(&c.drag[b]));
                    assert!(c.restoring[b] >= 0.);
                    assert!(c.east[b] >= 0. && c.north[b] >= 0.);
                }
            }
        }
        let index =
            |x: f32, z: f32| ((z + 2.) * SCALE) as usize * w + ((x + 3.25) * SCALE) as usize;
        assert_eq!(map[index(0.759, 2.77)].drag[0], 0.);
        for z in 0..91 {
            assert!(map[index(-0.541, 0.1 * z as f32)].north[0] > 0.);
        }
        assert!(drive[0] > 100. && drive[1] > 100.);
        assert!(wet > map.len() / 3);
    }
}
