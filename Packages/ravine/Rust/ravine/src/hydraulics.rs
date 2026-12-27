// The last stretch of the outside bend is a boulder cascade. The grade
// describes the old bed, before deposition of individual blocks.
use crate::{
    geology::{Stone, bed},
    math::*,
};
pub const WIDTH: u32 = 112;
pub const RAPIDS: u32 = 208;
pub const LENGTH: u32 = RAPIDS + 64;
pub const POOL: u32 = 256;
/// Store both surface grids in x,z order. Keep the 16 m downstream
/// reach in rows so it fits beside the capillary wave grid.
pub const FROTH: [u32; 2] = [384, 768];
pub const BASIN: [u32; 3] = [64, 40, 60];
/// Position and age, velocity and equivalent radius, deformation and
/// rate, previous position and frame number. Check the packed layout
/// against the compiled Bubble in gas.wgsl.
pub const BUBBLE_STRIDE: u32 = 4 * 16;
pub const SPRAY_STRIDE: u32 = 3 * 16;
pub const BRINK: V = V::new(-1.944, 4.769, -25.17);
pub const WIDTH_AT_LIP: f32 = 1.014;
pub const AXIAL_SPEED: f32 = 1.79;
pub const FLIGHT_TIME: f32 = 0.956;
pub const IMPACT: V = V::new(-1.586, 0., -23.612);

/// Mean free jet at the height of the camera. The two solved cross
/// sections give the horizontal drift. Vertical speed follows gravity.
pub fn jet_at(height: f32) -> (V, V, f32) {
    let descent = (0.21_f32.powi(2) + 2. * 9.81 * (BRINK.y - height).max(0.)).sqrt();
    let age = (descent - 0.21).max(0.) / 9.81;
    let mut center = BRINK.lerp(IMPACT, age / FLIGHT_TIME);
    center.y = height;
    let mut velocity = (IMPACT - BRINK) / FLIGHT_TIME;
    velocity.y = -descent;
    (center, velocity, age)
}

/// The rock shelf deflects the end of the stream across the notch.
/// The same path is used by the bed, the carved banks and the liquid.
pub fn feeder_axis(s: f32) -> f32 {
    let s = s.max(0.);
    mix(BRINK.x, -1.26, smooth(0., 2.8, s)) - 0.312 * s * smooth(1.37, 0., s)
}

/// Open volume for the descending jet and its return circulation.
/// Cell centres and domain origin are shared with gas.wgsl.
pub fn cavity(rock: &Stone) -> Vec<u8> {
    let [nx, ny, nz] = BASIN;
    let mut volume = vec![0; (nx * ny * nz) as usize];
    for z in 0..nz {
        for x in 0..nx {
            let a = (x as f32 + 0.5) / 16. - 3.75;
            let b = (z as f32 + 0.5) / 16. - 25.;
            let floor = bed(a, b);
            for y in 0..ny {
                let h = (y as f32 + 0.5) / 16. - 2.5;
                let d = rock.dist(v(a, h, b)).min(h - floor);
                let k = x + nx * (y + ny * z);
                volume[k as usize] = (smooth(-0.02, 0.038, d) * 255.) as u8;
            }
        }
    }
    volume
}

/// Permeability of the shoreline around the plunge pool. Use the same
/// zero set as the collision field so waves also reflect under overhangs.
pub fn shoreline(rock: &Stone) -> Vec<u8> {
    wet_cells(rock, [POOL, POOL], 40.)
}

pub fn foam_banks(rock: &Stone) -> Vec<u8> {
    wet_cells(rock, FROTH, 48.)
}

fn wet_cells(rock: &Stone, [w, h]: [u32; 2], scale: f32) -> Vec<u8> {
    let mut mask = Vec::with_capacity((w * h) as usize);
    for j in 0..h {
        for i in 0..w {
            let x = (i as f32 + 0.5) / scale - 4.25;
            let z = (j as f32 + 0.5) / scale - 25.75;
            let d = rock.dist(v(x, 0., z)).min(-bed(x, z));
            mask.push((255. * smooth(-0.027, 0.041, d)) as u8);
        }
    }
    mask
}

pub fn feeder_grade(s: f32) -> f32 {
    // The inflow is shallow and nearly level, then drops over a short
    // step and steepens at the brink. Negative s continues in free fall.
    BRINK.y + 0.21 / AXIAL_SPEED * s - 0.089 * (s - 0.412).max(0.) + 0.198 * smooth(1.9, 2.84, s)
}

pub fn grade(z: f32) -> f32 {
    // Three shallow riffles are divided by quieter, deeper reaches. The
    // lowermost has a submerged apron that carries the foam into the pool.
    0.028 * (z - 10.77).max(0.)
        + 0.341 * smooth(11.869, 12.852, z)
        + 0.258 * smooth(14.566, 15.351, z)
        + 0.285 * smooth(16.04, 17.311, z)
        + 0.322 * smooth(17.91, 19.05, z)
}
pub fn thalweg(z: f32) -> f32 {
    -0.248 + 0.598 * smooth(12.71, 14.23, z) + 0.077 * (z * 2.45 - 1.42).sin()
        - 0.513 * smooth(14.79, 16.01, z)
        + 0.525 * smooth(16.97, 17.894, z)
        - 0.392 * smooth(18.01, 19.43, z)
}

pub fn bathymetry(rock: &Stone) -> Vec<[f32; 2]> {
    let mut terrain = Vec::with_capacity((WIDTH * LENGTH) as usize);
    for j in 0..RAPIDS {
        let z = 7. + (j as f32 + 0.5) / 16.;
        let level = grade(z);
        for i in 0..WIDTH {
            let x = (i as f32 + 0.5) / 16. - 3.5;
            let mut bottom = bed(x, z);
            // Rasterize the upstream-facing steps and boulders into the
            // solver grid. Do not count high overhangs as obstructions.
            for k in 0..43 {
                let ceiling = mix(1.324, 0.213, smooth(17.67, 18.59, z));
                let y = level + ceiling - k as f32 * 0.056;
                if y <= bottom {
                    break;
                }
                let gap = rock.dist(v(x, y, z));
                if gap < 0. {
                    bottom = y - gap.clamp(-0.056, 0.);
                    break;
                }
            }
            if !(1..WIDTH - 1).contains(&i) {
                bottom = level + 1.39;
            }
            terrain.push([bottom, level]);
        }
    }
    // The second reach is the feeder stream. Its longitudinal axis is
    // reversed in world space so the upstream boundary is again at +y.
    // Keep a pair of ghost rows past the brink for the free outflow.
    for j in RAPIDS..LENGTH {
        let s = ((j - RAPIDS) as f32 - 1.5) / 16.;
        let z = BRINK.z - s;
        let level = feeder_grade(s);
        let bend = smooth(0., 2.8, s);
        for i in 0..WIDTH {
            let x = (i as f32 + 0.5) / 16. - 5.;
            let across = x - feeder_axis(s);
            let r = across.abs() / (0.578 + 0.244 * bend);
            let mut bottom = level - 0.33 + 0.077 * r * r + 0.81 * smooth(0.94, 1.25, r);
            // The spring is a roofed opening. Only the toe of the rock
            // can block this reach, not the overhanging shelf above it.
            for k in 0..16 {
                let y = level + 0.146 - k as f32 * 0.048;
                if y <= bottom {
                    break;
                }
                let gap = rock.dist(v(x, y, z));
                if gap < 0. {
                    bottom = y - gap.clamp(-0.048, 0.);
                    break;
                }
            }
            terrain.push([bottom, level]);
        }
    }
    terrain
}
