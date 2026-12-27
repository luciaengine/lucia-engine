use crate::{math::*, mesh::*};

// Cross-sections of the old channel, before weathering. z, left and right
// cliff toes, elevation of each rim, edge of the inner sandbar.
const CHANNEL: &[[f32; 6]] = &[
    [-32., -3., 1., 10., 12., 3.],
    [-26., -3., 0.6, 8., 10., 4.],
    [-23., -2.8, 1.3, 6.2, 9., 4.],
    [-19., -3.6, 3.8, 6.4, 8., 4.],
    [-16., -4.1, 5.1, 7.8, 6., 2.8],
    [-13., -4., 4.7, 7.5, 6.8, 1.621],
    [-10., -3., 4.5, 6., 5., 1.736],
    [-8., -2.1, 4.2, 5.8, 5.1, 2.04],
    [-6., -1.6, 4.6, 6.7, 5.8, 2.85],
    [-4., -2.7, 4.8, 6.8, 6.7, 3.15],
    [-2., -3., 5., 7.1, 7.1, 2.95],
    [0., -3.6, 4.9, 8., 8., 1.98],
    [2., -3., 4.7, 6.4, 7., 1.49],
    [4., -2.6, 4.1, 6., 6., 1.617],
    [6., -1.5, 4.2, 6.6, 5.2, 1.593],
    [8., -2.29, 3.9, 6.8, 5.8, 0.972],
    [10., -3.09, 2.4, 7.16, 6.1, 1.05],
    [12., -3.82, 2.01, 7.91, 7.8, 1.35],
    [15., -3.59, 2.24, 8.43, 7.1, 1.8],
    [18., -2.38, 2.01, 8., 9., 1.7],
    [24., -0.8, 0.5, 12., 12., 1.],
];

pub fn channel(z: f32) -> [f32; 5] {
    let i = CHANNEL
        .partition_point(|p| p[0] < z)
        .clamp(1, CHANNEL.len() - 1);
    let (a, b) = (CHANNEL[i - 1], CHANNEL[i]);
    let t = ((z - a[0]) / (b[0] - a[0])).clamp(0., 1.);
    std::array::from_fn(|i| mix(a[i + 1], b[i + 1], mix(t, t * t * (3. - 2. * t), 0.52)))
}
pub fn bed(x: f32, z: f32) -> f32 {
    let shore = channel(z)[4];
    let p = v(x, 0., z);
    let s = x - shore - 0.18 + 0.21 * noise(p * 1.4) + 0.06 * noise(p * 3.);
    // Flow separation behind the pier leaves an asymmetric tongue of
    // fine sediment. Keep the deeper thalweg beneath it undisturbed.
    let lee = smooth(-14.76, -10.709, z) * smooth(-7.09, -10.442, z);
    let s = s + 0.548 * lee * smooth(-1.68, -0.72, s) * smooth(1.7, 0.28, s);
    let fan = smooth(-11.68, -10.11, z) * smooth(-7.914, -8.97, z);
    let s = s + 0.279 * fan * smooth(-1.09, -0.55, s) * smooth(1.41, 0.317, s);
    // The main current turns at the bridge, washing a crescent out of
    // the outer bank. Keep the cliff foot and the deep channel in place.
    let scour = smooth(-10.22, -8.13, z) * smooth(-3.05, -4.14, z);
    let sweep = 0.194
        + 0.233 * smooth(-8.321, -7.58, z)
        + 0.126 * smooth(-7.212, -5.84, z)
        + 0.079 * noise(p * 0.75);
    let s = s - scour * sweep * smooth(-1.64, 0.07, s) * smooth(2.46, 0.74, s);
    // A mobile sandy margin over two older benches of harder alluvium.
    // The width of each varies with the bend, opening the central swim lane.
    let fan = noise(p * 0.63);
    let toe = s + 0.27 * fan;
    // On the sheltered side of the bridge the last flood left a steep
    // berm. The finer sand above the waterline fans into the grotto.
    let bar = smooth(-11.48, -9.41, z) * smooth(-3.89, -6.812, z);
    let shelter = smooth(-12.38, -10.73, z) * smooth(-5.319, -7.993, z);
    let berm = bar
        * (0.201 * smooth(-0.174, 0.872, s) * smooth(3.24, 1.81, s)
            - 0.168 * smooth(-0.088, -0.73, s) * smooth(-1.83, -0.87, s));
    // The last gravel bed projects beyond the bend. Its coarse load
    // flattens the submerged profile beside the roots.
    let swash = smooth(-7.08, -5.749, z)
        * smooth(-3.57, -4.68, z)
        * smooth(-1.57, -0.821, s)
        * smooth(-0.109, -0.657, s);
    // At the next bend the wake of a fallen block holds a small spit.
    // The upstream side has a narrow channel scoured into the sand.
    let tail = smooth(3.21, 4.87, z) * smooth(6.51, 5.09, z);
    let head = smooth(5.491, 7.36, z) * smooth(9.09, 7.54, z);
    let head = head * (1. - 0.95 * smooth(5.84, 6.427, z) * smooth(7.268, 6.92, z));
    let ridge = (-0.006 * tail - 0.149 * head) * smooth(-1.08, -0.241, s) * smooth(2.01, 0.314, s);
    let bank = s * 0.153
        + 0.083 * smooth(0., 2., s)
        + berm * (1. - 0.713 * shelter)
        + 0.117 * swash
        + ridge
        - 0.77 * smooth(-0.31, -1.32, s)
        - 1.68 * smooth(-0.95, -2.29, toe);
    let ripple = 0.079 * noise(p * v(2.3, 1., 1.15)) + 0.043 * noise(p * 4.4);
    let bedrock = -2.96 + 0.44 * noise(p * 0.55) + 0.29 * noise(p * 0.2) + smooth(-1.6, -4., x);
    let bottom = bank.max(bedrock) + smooth(-0.32, -1.47, s) * ripple;
    let downstream = if z > 7.2 {
        let ledges = crate::hydraulics::grade(z + 0.29 * fan + 0.083 * x);
        let plunge = 0.56 * smooth(11.072, 8.698, z);
        // Finer gravel accumulates as the water fans out at the toe.
        let apron =
            smooth(9.23, 10.77, z) * smooth(12.783, 11.842, z) * smooth(2.07, 0.46, x.abs());
        let bank = 0.32 * smooth(1.02, 2.15, x.abs());
        let bedrock = ledges - 0.321 - plunge
            + bank
            + 0.149 * apron
            + 0.121 * noise(p)
            + 0.089 * noise(p * 2.7);
        let r = (x - crate::hydraulics::thalweg(z)).abs();
        let trough = ledges - 0.296 + 0.121 * apron + 0.041 * fan + 0.47 * smooth(0., 0.88, r);
        mix(bottom, bedrock.min(trough), smooth(7.2, 9.81, z))
    } else {
        bottom
    };
    let ground = downstream + 0.045 * noise(p * 1.9) + 0.015 * noise(p * 6.5);
    // Two projecting spurs face one another at the head of the bend. The
    // deepest part of the current weaves around the tip of each spur.
    let west = ((x + 1.26) * 0.61).powi(2) + ((z + 2.01) * 1.17).powi(2);
    let east = ((x - 1.11) * 0.83).powi(2) + ((z - 2.24) * 1.32).powi(2);
    let apron = west.min(east) + 0.146 * fan + 0.079 * noise(p * 2.9);
    // Fine material is flushed from the steep flanks first. Expose
    // the dipping beds below without lowering the upper shelf.
    let apron = if (0.32..2.82).contains(&apron) {
        let current = noise(p * v(1.7, 1., 2.83));
        let joint = (x + 0.26 * z + current * 0.193).abs();
        let channel = smooth(0.32, 0.091, joint);
        let chips = noise(p * 5.61);
        let eroded = 0.183 + 0.194 * current + 0.083 * chips + 0.134 * channel;
        apron + eroded * smooth(0.32, 0.98, apron) * smooth(2.82, 1.81, apron)
    } else {
        apron
    };
    let shelf = -0.203 - 0.21 * apron - 2.24 * smooth(0.56, 2.49, apron);
    let ground = ground.max(shelf + 0.066 * noise(p * 2.));
    if x < -0.38 && (0.89..7.44).contains(&z) {
        // A pocket out of the main current traps the sand that washes
        // off the scree. Its cut edge falls away into the main channel.
        let ridge = 2.987 - 0.289 * (z - 2.17) - 0.117 * fan;
        let shore = x + ridge + 0.07 * noise(p * 2.7);
        let edge = (shore - 0.017).max(0.) * 0.69;
        let radius = (edge * edge + ((z - 4.109) * 0.239).powi(2)).sqrt();
        let sand = -0.088 - 0.361 * radius - 3.318 * smooth(0.284, 0.739, radius)
            + 0.038 * noise(p * 5.04)
            + 0.057 * fan;
        // Backwash below the projecting ledge carries the finer fraction
        // out through the notch. A thin layer remains over the bedrock.
        let sweep = smooth(2.93, 3.819, z)
            * smooth(6.39, 5.017, z)
            * smooth(-0.74, -1.457, x)
            * smooth(-0.529, -0.207, sand);
        let sluice = 0.163 + 0.067 * noise(p * v(4.17, 1., 1.94)) + 0.031 * fan;
        ground.max(sand - sweep * sluice)
    } else {
        ground
    }
}
pub fn bed_normal(x: f32, z: f32) -> V {
    let h = 0.034;
    v(
        bed(x - h, z) - bed(x + h, z),
        2. * h,
        bed(x, z - h) - bed(x, z + h),
    )
    .normalize()
}
const SOIL_X: u32 = 274;
const SOIL_Z: u32 = 725;

#[derive(Clone, Copy)]
pub struct Soil(u32);
impl Soil {
    // Invert the nonuniform sampling grid, then interpolate on the same
    // diagonal as the triangles. A seed or a loose chip may be smaller
    // than the approximation error of the sampled terrain.
    pub fn height(self, m: &Mesh, x: f32, z: f32) -> f32 {
        let u = (x / 15. + 0.5).clamp(0., 1.) * SOIL_X as f32;
        let t = (z + 2.) * 2. / (22. + (484. + 24. * (z + 2.).abs()).sqrt());
        let v = (0.5 + 0.5 * t).clamp(0., 1.) * SOIL_Z as f32;
        let i = (u as u32).min(SOIL_X - 1);
        let j = (v as u32).min(SOIL_Z - 1);
        let stride = SOIL_X + 1;
        let k = self.0 + j * stride + i;
        let at = |i: u32| m.verts[i as usize].pos();
        let a = at(k);
        let c = at(k + stride + 1);
        let s = u - i as f32;
        let t = ((z - a.z) / (c.z - a.z)).clamp(0., 1.);
        let b = at(k + if s > t { 1 } else { stride });
        a.y * (1. - s.max(t)) + c.y * s.min(t) + b.y * (s - t).abs()
    }
}
pub fn soil(m: &mut Mesh) -> Soil {
    let (nx, nz) = (SOIL_X, SOIL_Z);
    let b = m.base();
    for j in 0..=nz {
        let t = 2. * (j as f32 / nz as f32) - 1.;
        let z = 22. * t + 6. * t * t.abs() - 2.;
        for i in 0..=nx {
            let x = (i as f32 / nx as f32 - 0.5) * 15.;
            let p = v(x, bed(x, z), z);
            m.push(Vertex::plain(p, bed_normal(x, z), V::ONE, SOIL));
            if i < nx && j < nz {
                m.strip(b + i + j * (nx + 1), nx + 1);
            }
        }
    }
    Soil(b)
}

const STEP: f32 = 0.15;

// A dry escarpment above the little talus slope. Its fractured
// upper beds shed rain quickly. The water gathers at the foot.
pub fn bluff(p: V) -> f32 {
    smooth(-1.14, -1.743, p.x)
        * smooth(-1.912, -2.336, p.z)
        * smooth(-3.832, -3.165, p.z)
        * smooth(1.579, 2.163, p.y)
        * smooth(4.241, 3.121, p.y)
}

// Signed elevation above the underside of the resistant bed. The
// underlying permeable vein feeds the seeps on both sides of the bend.
pub fn limestone_bed(p: V) -> f32 {
    p.y - 1.312 - 0.103 * (p.x + 2.247)
        + (0.061 - 0.024 * p.z.signum()) * (5.666 - p.z.abs())
        + 0.073 * noise(p * 1.37)
        + 0.027 * noise(p * 4.67)
}
const MIN: V = V::new(-12., -3.9, -31.5);
const NX: usize = 161;
const NY: usize = 125;
const NZ: usize = 375;
const S: [usize; 3] = [1, NX, NX * NY];

pub struct Stone {
    grid: Vec<f32>,
}
// Offset from the fracture draining the pair of low capstones.
pub fn cleft(p: V) -> f32 {
    p.x + 0.906 - 0.389 * (p.z + 1.737) + 0.211 * (p.y - 1.)
}
fn index(x: usize, y: usize, z: usize) -> usize {
    x + NX * (y + NY * z)
}
fn point(x: usize, y: usize, z: usize) -> V {
    MIN + STEP * v(x as f32, y as f32, z as f32)
}

impl Stone {
    pub fn new() -> Self {
        let mut world = Self {
            grid: vec![0.; NX * NY * NZ],
        };
        // Carve the main channel and leave a narrow karst bridge on its east side.
        for iz in 0..NZ {
            let z = MIN.z + iz as f32 * STEP;
            let [l, r, lh, rh, _] = channel(z);
            for iy in 0..NY {
                let y = MIN.y + iy as f32 * STEP;
                let recess = (y * 0.17).max(0.) + 0.17 * (y * 2.3 + z * 0.85).sin();
                let slope = 0.38 * (y * 0.71 - z * 0.45).cos() + 0.55 * (y * 0.37 + z * 0.55).sin();
                let outcrop = (z + 12.6).abs() - 1.53 - smooth(2., 6., y) * 1.3;
                for ix in 0..NX {
                    let x = MIN.x + ix as f32 * STEP;
                    let left = (x - l - recess
                        + slope * 0.58
                        + 0.57 * smooth(3., 6., y) * smooth(1., 5., z))
                    .max(y - lh + (x - l) * 0.63);
                    let right = (r - x + recess + slope * 0.65).max(y - rh - (x - r) * 0.76);
                    let bridge = (0.54 - x + y.max(0.) * 0.29)
                        .max(outcrop)
                        .max(y - 4.75 - 0.42 * x);
                    let mut east = smin(right, bridge, 0.7);
                    let tunnel = v((x - 2.65 + 0.11 * (z + 12.6)) * 1.49, (y - 0.13) * 1.21, 0.)
                        .length()
                        - 1.57;
                    east = east.max(-tunnel);
                    let grotto =
                        v((x - 5.08) * 0.59, (y - 0.26) * 1.23, (z + 8.45) * 1.05).length() - 1.53;
                    let hollow =
                        v((x - 5.15) * 0.6, (y - 0.12) * 1.28, (z - 7.9) * 1.03).length() - 1.43;
                    east = east.max(-grotto.min(hollow));
                    let lip = (-z - 24.65 + 0.28 * x).max(0.);
                    let head = (z + 24.65 - 0.28 * x)
                        .max(y - 4.66 - lip * 0.11)
                        .min(z + 29.8);
                    // The ridge dips into a saddle above the rising
                    // torrent. Joints running across the ridge break
                    // up the skyline behind its first tier of crowns.
                    let saddle = smooth(3.84, 0.41, (x + 0.46 + 0.17 * (z - 21.)).abs());
                    let crest = 12.77 - 4.374 * saddle - 0.36 * x + 0.21 * (x * 3.4 + z).sin();
                    let tail =
                        (21. - z + 0.36 * saddle + 0.13 * (x * 2.7 + y).sin()).max(y - crest);
                    world.grid[index(ix, iy, iz)] = smin(left, east, 0.5).min(head).min(tail);
                }
            }
        }
        let mut rng = Rng(SEED);
        // Accumulation of fractured blocks along both banks.
        for _ in 0..290 {
            let z = rng.range(-27., 22.);
            let [l, r, lh, rh, _] = channel(z);
            let (x, h, sign) = if rng.unit() < 0.5 {
                (l, lh, -1.)
            } else {
                (r, rh, 1.)
            };
            let y = rng.range(-1.8, h + 1.6);
            let size = rng.range(0.43, 1.57);
            let p = v(x + sign * (y.max(0.) * 0.21 + size * 0.56), y, z);
            if sign > 0. && y < 2.1 && ((z + 8.4).abs() < 2. || (z - 8.).abs() < 2.) {
                continue;
            }
            world.block(
                p,
                v(
                    size,
                    size * rng.range(0.46, 1.4),
                    size * rng.range(0.63, 1.66),
                ),
                rng.range(-0.4, 0.4),
            );
        }
        for (center, size, tilt) in [
            (v(-1.46, 0.16, -2.18), v(0.62, 0.85, 0.87), -0.39),
            (v(-1.18, 0.35, -1.66), v(0.414, 0.69, 0.54), 0.37),
            (v(-0.51, 0.267, -2.09), v(0.52, 0.921, 0.63), -0.29),
            (v(-0.24, 0.24, -1.74), v(0.37, 0.62, 0.46), 0.37),
            (v(0.079, 0.08, -1.81), v(0.32, 0.48, 0.51), 0.51),
            (v(-2.06, 0.45, -2.84), v(0.95, 0.67, 1.08), -0.48),
            (v(-2.7, 1.8, -4.1), v(0.78, 1.6, 1.33), -0.27),
            (v(-2.88, 2.75, -4.9), v(1., 0.89, 1.62), 0.23),
            (v(-2.12, 0.77, -6.), v(0.68, 1.51, 0.94), 0.1),
            (v(0.75, -0.07, 1.84), v(0.49, 0.69, 0.52), 0.31),
            (v(1.73, 0.142, 2.28), v(0.493, 0.746, 0.613), 0.24),
            (v(1.681, 0.723, 2.376), v(0.362, 0.401, 0.326), -0.459),
            (v(0.29, -0.11, 2.11), v(0.39, 0.59, 0.45), 0.24),
            (v(0.41, 0.104, 2.32), v(0.46, 0.527, 0.48), -0.42),
            (v(0.641, 0.36, 2.531), v(0.484, 0.436, 0.417), -0.467),
            (v(0.564, 0.426, 2.741), v(0.491, 0.509, 0.369), -0.184),
            (v(0.791, 0.514, 2.46), v(0.322, 0.369, 0.409), 0.531),
            (v(0.61, -0.68, 2.45), v(0.67, 0.62, 0.68), 0.27),
            (v(-0.57, -0.73, -1.92), v(0.81, 0.69, 0.76), -0.19),
            (v(-1.92, -0.68, -2.61), v(1.13, 0.63, 0.98), 0.28),
            (v(4.29, 1.18, -8.92), v(1.21, 1.96, 1.53), 0.17),
            (v(4.44, 2.52, -8.18), v(1.39, 1.42, 1.61), -0.18),
            (v(5.61, 1.72, -7.2), v(1.48, 2.12, 1.19), 0.29),
            (v(4.18, 1.38, 8.25), v(1.34, 2.12, 1.55), -0.08),
            (v(3.88, 2.61, 8.53), v(1.61, 1.68, 1.81), -0.15),
            (v(2.84, 0.05, -6.23), v(0.36, 0.34, 0.45), 0.37),
            (v(0.986, -0.146, -9.86), v(0.477, 0.515, 0.61), -0.276),
            (v(1.23, -0.17, -10.54), v(0.72, 0.43, 0.8), -0.28),
            (v(0.89, -0.23, -11.24), v(0.66, 0.76, 0.94), -0.29),
            (v(1.05, 0.25, -11.85), v(0.47, 0.81, 0.7), -0.17),
            (v(0.69, -0.12, -11.71), v(0.54, 0.66, 0.67), 0.36),
            (v(3.88, 0.11, -9.43), v(0.62, 0.65, 0.84), 0.41),
            (v(3.98, 0.61, -9.76), v(0.54, 0.49, 0.81), -0.4),
            (v(2.84, 0.018, -6.31), v(0.43, 0.29, 0.31), -0.13),
            (v(2.121, -0.036, 5.893), v(0.303, 0.29, 0.421), 0.583),
            // The outside of the bend is buttressed by a leaning spur.
            (v(1.934, 0.052, 10.193), v(0.879, 0.638, 0.71), -0.34),
            (v(1.38, -0.239, 9.721), v(0.534, 0.509, 0.64), -0.31),
            (v(1.562, 0.107, 9.891), v(0.573, 0.289, 0.607), -0.409),
            (v(2.412, 1.767, 11.181), v(1.061, 2.105, 0.987), 0.208),
            (v(1.564, 1.072, 11.962), v(0.72, 1.527, 0.89), 0.44),
            (v(1.23, 0.67, 11.14), v(0.483, 0.973, 0.638), 0.61),
            (v(1.027, 0.183, 11.209), v(0.477, 0.513, 0.816), 0.425),
            (v(1.624, -0.148, 9.037), v(0.526, 0.482, 0.578), 0.3),
            // Partially buried slabs deflect the current at each step.
            (v(-1.696, 0.137, 12.49), v(0.796, 0.508, 0.936), 0.553),
            (v(-2.561, 0.242, 11.38), v(0.623, 0.437, 0.803), 0.61),
            (v(-1.391, -0.043, 12.171), v(0.433, 0.286, 0.567), 0.411),
            (v(0.577, 0.034, 12.382), v(0.308, 0.215, 0.411), 0.18),
            (v(1.23, 0.21, 13.73), v(0.72, 0.47, 0.82), -0.4),
            (v(-0.746, 0.491, 14.616), v(0.575, 0.423, 0.644), 0.246),
            (v(1.77, 0.81, 15.98), v(0.87, 0.6, 1.01), 0.28),
            (v(1.083, 1.097, 17.66), v(0.881, 0.593, 1.14), -0.245),
            (v(0.621, 0.915, 16.88), v(0.575, 0.3, 0.67), -0.18),
            (v(-1.23, 1.267, 18.5), v(0.84, 0.62, 0.87), 0.42),
            (v(0.52, 1.313, 19.045), v(0.624, 0.338, 0.599), 0.24),
            (v(-0.565, 1.43, 19.35), v(0.633, 0.482, 0.486), 0.45),
            // Fractured lintel over the spring feeding the head of the run.
            (v(-1.32, 2.71, 19.86), v(0.962, 1.536, 1.526), -0.29),
            (v(1.37, 2.28, 19.64), v(0.814, 1.241, 1.36), 0.4),
            (v(0.217, 2.72, 20.146), v(1.489, 1.083, 1.196), -0.237),
            (v(-0.323, 3.641, 20.53), v(1.492, 0.881, 1.109), 0.13),
        ] {
            world.block(center, size, tilt);
        }
        // The outer bend exposes the roots of the two strangler figs.
        // Cut the weathered notches after joint blocks are deposited.
        let mut row = vec![0.; NX];
        for z in 0..NZ {
            for y in 0..NY {
                let p = point(0, y, z);
                let f = smooth(2.8, 5.2, p.z.abs()) * smooth(10.2, 6.8, p.z.abs());
                let west = f * (0.39 + 0.93 * smooth(0., 3.2, p.y) + 0.16 * (p.y * 4.85).cos());
                let east = f * (0.14 + 0.61 * smooth(0.7, 3.8, p.y));
                let start = index(0, y, z);
                row.copy_from_slice(&world.grid[start..start + NX]);
                for x in 0..NX {
                    let xx = point(x, y, z).x;
                    let shift = if xx < 0. {
                        west * smooth(0., -1.6, xx)
                    } else {
                        -east * smooth(0., 2.2, xx)
                    };
                    let a = (x as f32 + shift / STEP).clamp(0., NX as f32 - 1.01);
                    let d = mix(row[a as usize], row[a as usize + 1], a.fract());
                    let grotto = v(
                        (xx - 5.32) * 0.41,
                        (p.y - 0.12) * 1.22,
                        (p.z.abs() - 8.41 - (xx - 5.32) * 0.87) * 0.87,
                    )
                    .length()
                        - 1.38;
                    world.grid[start + x] = if xx > 2.1 { d.max(-grotto) } else { d };
                }
            }
        }
        world.submerged_shelves();
        world.bridge_talus();
        // A talus apron where the bank has slumped into the channel.
        // Project boulder groups into the bed and leave the swim lane open.
        let mut rubble = Rng(SEED + 7123);
        for j in 0..82 {
            let z = rubble.range(-22.85, 8.7);
            let edge = channel(z);
            let x = if j % 3 == 0 {
                edge[0] + rubble.range(0.12, 1.3)
            } else {
                edge[4] - rubble.range(1.05, 2.38)
            };
            let y = bed(x, z);
            if y > -0.79 || noise(v(x, 0., z) * 0.82) < -0.29 {
                continue;
            }
            let radius = rubble.range(0.19, 0.55);
            for k in 0..3 {
                let size = if k == 0 {
                    radius
                } else {
                    radius * rubble.range(0.42, 0.86)
                };
                let mut p = v(x, y, z) + rubble.dir() * radius * k as f32 * 0.86;
                p.y = bed(p.x, p.z) - size * 0.24;
                if p.y > -0.58 {
                    continue;
                }
                let aspect = v(
                    rubble.range(0.75, 1.26),
                    rubble.range(0.48, 1.1),
                    rubble.range(0.95, 1.86),
                );
                let tilt = rubble.range(-0.62, 0.34);
                if p.x > -1.32 && p.x < 0.44 && p.y > -2.35 {
                    continue;
                }
                world.block(p, aspect * size, tilt);
            }
        }
        // Low shelves cast into the central channel behind the arch.
        for (center, size, tilt) in [
            (v(-1.91, -1.06, -6.69), v(0.57, 0.71, 1.18), 0.19),
            (v(-1.92, -1.67, -7.03), v(0.79, 0.56, 0.92), -0.18),
            (v(-2.39, -1.11, -9.41), v(0.95, 0.26, 1.32), -0.16),
            (v(-2.68, -1.44, -17.5), v(1.08, 0.48, 1.66), 0.17),
            (v(1.14, -1.45, -16.3), v(0.47, 0.68, 1.15), -0.39),
            (v(0.79, -1.96, -16.7), v(0.58, 0.47, 0.75), 0.21),
        ] {
            world.block(center, size, tilt);
        }
        // Freshly cut stone weathers in bands, with erosion at the waterline.
        for z in 0..NZ {
            for y in 0..NY {
                for x in 0..NX {
                    let i = index(x, y, z);
                    let d = world.grid[i];
                    if d.abs() > 1.35 {
                        continue;
                    }
                    let p = point(x, y, z);
                    let q = v(
                        p.x + 0.24 * p.z,
                        p.y + 0.12 * p.x - 0.09 * p.z,
                        p.z - 0.19 * p.x,
                    );
                    let a = noise(q * v(0.76, 1.32, 0.72));
                    let b = noise(q * v(1.4, 3.8, 1.7) + V::splat(a * 0.36));
                    let c = noise(p * 4.85);
                    let groove = (q.y * 2.48 + a * 0.45 + c * 0.06).fract().abs();
                    let strength = mix(0.41, 1., smooth(0.6, 3.5, p.y.max(p.x.abs() - 1.6)));
                    world.grid[i] += strength
                        * (0.39 * a
                            + 0.19 * b
                            + 0.116 * c
                            + 0.134 * smooth(0.19, 0., groove.min(1. - groove))
                            + 0.105 * smooth(0.48, 0., p.y.abs()))
                        * smooth(1.35, 0.66, d.abs());
                }
            }
        }
        // A former high-water channel went all the way through the bridge.
        // Cut the last deposits away too, leaving clearance over the sand.
        for iz in 89..151 {
            for iy in 17..48 {
                for ix in 84..113 {
                    let i = index(ix, iy, iz);
                    let p = point(ix, iy, iz);
                    let height = p.y.max(0.);
                    let dz = p.z + 12.6;
                    let lip = 0.14 * noise(p * v(1.7, 2.4, 1.56)) + 0.097 * noise(p * 4.8);
                    let left = 0.641 + 0.759 * height - 0.069 * dz + 0.047 * (3.4 * height).sin();
                    let right = 3.88 - 0.31 * height + 0.024 * dz;
                    // Opposing joints meet along an inclined bed. The
                    // softer lower band has been eaten away more deeply.
                    let rock = (p.x - left).min(right - p.x);
                    let apex = 2.236 - 0.126 * dz;
                    let crown = 1.934 - 0.586 * (apex - p.x).max(0.) - 0.412 * (p.x - apex).max(0.);
                    let vault = crown + 0.089 * (1.71 * dz).cos() - p.y;
                    let arch = smin(rock, vault, 0.22) + lip;
                    let length = 2.926 - (p.z + 12.39).abs();
                    world.grid[i] = world.grid[i].max(arch.min(length));
                }
            }
        }
        // The current grazes the upstream face of the bridge at an
        // angle. Leave the harder footing submerged in the old channel.
        for iz in 121..144 {
            for iy in 26..47 {
                for ix in 77..95 {
                    let p = point(ix, iy, iz);
                    let outer = 0.097 + 0.557 * p.y - p.x
                        + 0.091 * noise(p * 2.88)
                        + 0.047 * noise(p * 6.92)
                        + 0.027 * (p.z + 11.);
                    let slab = outer.min(p.z + 13.16).min(2.71 - p.y).min(p.y + 0.07);
                    let i = index(ix, iy, iz);
                    world.grid[i] = world.grid[i].max(slab);
                }
            }
        }
        world.block(v(0.784, -0.942, -13.642), v(0.52, 1.083, 0.84), 0.237);
        world.block(v(0.898, -0.194, -13.799), v(0.38, 0.756, 0.533), -0.207);
        world.block(v(1.019, 0.347, -13.828), v(0.363, 0.571, 0.446), 0.307);
        world.block(v(1.118, 0.78, -13.832), v(0.342, 0.691, 0.481), 0.238);
        world.bridge_foot();
        world.open_grotto();
        world.cut_falls();
        world.plunge_bank();
        world.plunge_joint();
        world.scree();
        world.capstones();
        world.saddle();
        world.fig_shelf();
        world.western_joint();
        world.western_cove();
        world.water_pockets();
        world.rapid_bank();
        // Cut the active bed last so a new landslide cannot dam the torrent.
        for iz in 266..351 {
            let z = point(0, 0, iz).z;
            let level = crate::hydraulics::grade(z);
            let axis = crate::hydraulics::thalweg(z);
            for iy in 17..64 {
                for ix in 65..102 {
                    let p = point(ix, iy, iz);
                    let h = p.y - level;
                    let aperture = smooth(11.87, 12.37, z) * smooth(13.48, 12.96, z);
                    let bend = smooth(12.621, 13.987, z) * smooth(15.91, 14.55, z);
                    let mouth = smooth(17.37, 18.43, z) * smooth(19.63, 18.67, z);
                    let fan = smooth(8.92, 10.816, z) * smooth(14.03, 12.41, z);
                    let width = 0.68
                        + 0.257 * fan
                        + 0.17 * h
                        + 0.142 * noise(p * 1.63)
                        + 0.061 * noise(p * 4.85)
                        + aperture * 0.134
                        - bend * 0.082
                        + 0.116 * mouth;
                    // The spring emerges from a dipping bedding plane.
                    // Small fractures persist where the channel rounds
                    // the outer lip under the overhang.
                    let roof = mix(
                        3.41,
                        0.391 + 0.223 * (p.x - axis) + 0.104 * noise(p * 3.47),
                        smooth(18.17, 19.281, z + 0.257 * p.x),
                    );
                    let gap = (width - (p.x - axis).abs())
                        .min(h + 0.37)
                        .min(roof - h)
                        .min(z - 8.94)
                        .min(20.79 - z);
                    let i = index(ix, iy, iz);
                    world.grid[i] = world.grid[i].max(gap);
                }
            }
        }
        // A submerged sill splits the lowest tongue of the current.
        // It breaks the surface only during the lower part of the surge.
        world.block(v(-0.297, -0.191, 12.717), v(0.241, 0.231, 0.29), 0.378);
        world.block(v(-0.37, -0.159, 12.83), v(0.231, 0.22, 0.23), -0.111);
        world.block(v(-1.191, 0.032, 12.486), v(0.361, 0.279, 0.543), 0.426);
        world.block(v(-0.707, 0.552, 14.647), v(0.578, 0.371, 0.545), 0.243);
        world.block(v(-0.458, 0.403, 14.491), v(0.314, 0.293, 0.373), 0.291);
        world.block(v(1.021, 0.812, 16.56), v(0.723, 0.578, 0.78), -0.362);
        world.block(v(0.806, 0.619, 15.634), v(0.498, 0.358, 0.536), 0.17);
        world.block(v(0.927, 0.107, 11.183), v(0.386, 0.373, 0.651), 0.48);
        // An older rockfall parts the current before the first riffle.
        world.block(v(-0.739, 1.099, 17.909), v(0.579, 0.302, 0.793), 0.264);
        world.block(v(-0.508, 0.953, 17.551), v(0.31, 0.184, 0.389), 0.212);
        world.block(v(0.732, 1.324, 18.827), v(0.388, 0.384, 0.457), 0.391);
        world.block(v(0.846, 1.831, 19.768), v(0.441, 0.853, 0.88), 0.327);
        // Fractured pieces of the overhang break the flow into two
        // narrow tongues as it emerges from the spring.
        world.block(v(-0.403, 1.266, 18.622), v(0.209, 0.248, 0.291), -0.317);
        world.block(v(-0.43, 1.171, 18.406), v(0.174, 0.179, 0.267), 0.293);
        world.block(v(0.173, 0.991, 18.092), v(0.187, 0.169, 0.224), 0.411);
        world.block(v(-0.676, 1.336, 17.808), v(0.231, 0.289, 0.254), 0.462);
        world.block(v(0.694, 0.992, 17.295), v(0.286, 0.286, 0.321), 0.368);
        world.block(v(0.911, 0.495, 14.789), v(0.321, 0.224, 0.372), -0.21);
        world.prune();
        world
    }

    // At the outer bend, blocks have tumbled off the old wall onto
    // a submerged bench. This bank receives less direct current.
    fn rapid_bank(&mut self) {
        for (center, size, tilt) in [
            (v(-2.87, 0.22, 10.22), v(0.661, 0.826, 0.637), 0.29),
            (v(-2.946, 0.37, 11.878), v(0.782, 0.934, 1.022), 0.467),
            (v(-2.548, 0.408, 12.266), v(0.72, 0.538, 0.864), 0.31),
            (v(-2.092, 0.248, 12.716), v(0.673, 0.642, 0.852), 0.49),
            (v(-2.873, 0.919, 13.368), v(0.931, 1.041, 0.882), 0.468),
            (v(-2.939, 1.35, 14.574), v(0.891, 1.021, 1.196), 0.23),
            (v(-2.211, 0.83, 13.84), v(0.564, 0.438, 0.861), 0.31),
            (v(-1.921, 0.382, 14.976), v(0.581, 0.421, 0.566), 0.413),
            (v(-2.16, 0.914, 15.875), v(0.808, 0.977, 1.42), 0.376),
            (v(-2.679, 1.983, 16.633), v(1.091, 1.547, 0.834), 0.48),
            (v(-1.579, 0.883, 16.509), v(0.687, 0.634, 1.01), 0.127),
        ] {
            self.block(center, size, tilt);
        }
    }

    fn open_grotto(&mut self) {
        // A pocket scoured in the self-supporting ledge continues around
        // the front of the pier, under the harder cap of the bridge.
        for iz in 141..176 {
            for iy in 22..43 {
                for ix in 99..136 {
                    let p = point(ix, iy, iz);
                    let d = p - v(4.596, 0.559, -8.119);
                    let foot = d.x + 0.33 * d.y;
                    let mouth = d.z - 0.69 * d.x;
                    let opening = v(foot * 0.731, d.y * 1.11, mouth * 0.661).length();
                    let rf = 0.085 * noise(p * 2.73) + 0.132 * noise(p * 1.441);
                    let grotto = (1.014 - opening).min(1.59 - p.y + 0.073 * mouth) + rf;
                    let undercut = v(
                        (p.x - 3.64) * 1.97,
                        (p.y - 0.858) * 3.79,
                        (p.z + 7.61) * 1.06,
                    )
                    .length();
                    let ledge = 0.407 + 0.138 * noise(p * 5.5) - undercut;
                    let i = index(ix, iy, iz);
                    self.grid[i] = self.grid[i].max(grotto.max(ledge * 0.37));
                }
            }
        }
        // At the head of the gravel bar, the same soluble band opens
        // into a lower, narrower cave above an older beach deposit.
        for iz in 246..281 {
            for iy in 24..39 {
                for ix in 99..127 {
                    let p = point(ix, iy, iz);
                    let run = p.z - 7.68;
                    let width = p.x - 4.26 - 0.628 * run;
                    let rise = p.y - 0.735 + 0.082 * run + 0.139 * width;
                    let rim = v(width * 1.41, rise * 1.526, run * 0.481);
                    let chips = 0.078 * noise(p * 3.1) + 0.041 * noise(p * 7.8);
                    let vault = (1.097 - rim.length()).min(0.532 - rise * 0.76);
                    let wall = 0.701 - width.abs() - 0.37 * (rise - 0.18).max(0.);
                    let i = index(ix, iy, iz);
                    self.grid[i] = self.grid[i].max(vault.min(wall) + chips);
                }
            }
        }
        // The last buttress stands at the end of the flood channel.
        // Fine roots reach around its toe and out onto the sand.
        self.block(v(4.413, 1.021, -6.638), v(0.31801, 0.646, 0.472), 0.296);
        self.block(v(4.328, 0.507, -6.795), v(0.431, 0.439, 0.504), -0.293);
        self.block(v(4.347, 0.327, -6.492), v(0.453, 0.267, 0.444), 0.178);
        // Slabs at the far exit follow the inclination of the pier.
        self.block(v(3.359, 0.594, -15.98), v(0.291, 1.101, 0.73), 0.296);
        self.block(v(3.362, 1.456, -15.632), v(0.256, 0.615, 0.61), 0.192);
        self.block(v(3.054, 0.134, -15.27), v(0.269, 0.286, 0.403), -0.368);
    }

    fn water_pockets(&mut self) {
        // A bed of porous limestone between two harder layers. Scour
        // at the old flood level leaves a tilted ledge and cavities
        // following a similar joint direction into the back of the rock.
        self.block(v(2.968, 0.49, -8.203), v(0.38, 0.39, 0.449), 0.397);
        self.block(v(3.065, 0.773, -7.962), v(0.431, 0.293, 0.426), 0.291);
        self.block(v(3.144, 1.094, -7.781), v(0.548, 0.48, 0.613), 0.306);
        for iz in 151..172 {
            for iy in 24..38 {
                for ix in 93..108 {
                    let i = index(ix, iy, iz);
                    let p = point(ix, iy, iz);
                    let height = p.y + 0.11 * (p.x - 3.);
                    let ridge = 0.029 * noise(p * 6.8) + 0.061 * noise(p * 2.35);
                    let wall = (p.z + 7.435) + (p.x - 3.1) * 0.068 + ridge;
                    let joint = 0.072 - (height - 1.526).abs();
                    let plane = (wall + 0.136)
                        .min(joint)
                        .max(wall.min(0.417 - (height - 1.251).abs()))
                        .min(0.724 - (p.x - 3.06).abs());
                    let pocket = |x: f32, y: f32, r: f32| {
                        let u = wall + 0.311;
                        let hole = v(p.x - x + 0.331 * u, height - y - 0.032 * u, 0.248 * u);
                        r - hole.length().max(hole.abs().max_element() * 1.091)
                            + 0.024 * noise(p * 8.74)
                    };
                    let cut = pocket(3.184, 1.272, 0.171).max(pocket(3.522, 1.239, 0.143));
                    let recess = (wall + 0.539 - 0.306 * height)
                        .min(1.129 - height)
                        .min(0.961 - (p.x - 3.171).abs())
                        .min(height + 0.12)
                        .min(-6.274 - p.z);
                    self.grid[i] = self.grid[i].max(plane.max(cut).max(recess));
                }
            }
        }
        // A cleaved fragment from the same layer lies on its side in
        // the adjacent sand, clear of the undercut wall.
        let b = v(2.754, bed(2.754, -7.405) + 0.043, -7.405);
        self.block(b, v(0.383, 0.226, 0.244), -0.613);
        self.block(b + v(0.137, 0.119, -0.08), v(0.212, 0.164, 0.219), -0.36);
        self.block(b + v(-0.217, -0.047, 0.074), v(0.162, 0.178, 0.153), -0.347);
    }

    // A hard, dipping bed ties the pier to the river floor. The front
    // fracture is near-vertical. The river-facing joint climbs steeply
    // into the overhang and bears the most direct sunlight.
    fn bridge_foot(&mut self) {
        for iz in 108..149 {
            for iy in 17..49 {
                for ix in 77..99 {
                    let p = point(ix, iy, iz);
                    let i = index(ix, iy, iz);
                    let chip = 0.088 * noise(p * 2.83) + 0.041 * noise(p * 6.79);
                    let z = p.z + 11.424;
                    let bed = p.y + 0.317 * p.x + 0.18 * z + 0.49 * chip;
                    let fault = (0.117 - (bed - 0.843).abs()).max(0.073 - (bed - 1.571).abs());
                    let crack = smooth(-0.027, 0.125, fault);
                    let toe = smooth(0.914, 0.164, bed);
                    let side = p.x - 0.139 - 0.488 * p.y + 0.129 * z + 0.46 * chip;
                    let water = 0.094 * smooth(0.338, 0.041, p.y.abs());
                    let foot = (-side + water + 0.09 * crack).max(side - 0.523 - 0.16 * toe);
                    let reach = (z - 0.756 + 0.179 * side + 0.103 * crack)
                        .max(-z - 1.91)
                        .max(-0.918 - p.y)
                        .max(p.y - 2.14);
                    let core = -smin(-foot, -reach, 0.096) + chip;
                    let face = z - 0.683 + 0.237 * side + 0.128 * crack + chip;
                    let frontage = (2.261 - p.x).min(2.612 - p.y).min(p.y - 0.427);
                    let inward = 0.366 * crack - 0.179 - side;
                    let shape = smin(self.grid[i], core, 0.13);
                    self.grid[i] = shape.max(face.max(inward).min(frontage));
                }
            }
        }
        self.block(v(0.655, -0.43, -11.176), v(0.564, 0.917, 0.672), 0.341);
        self.block(v(0.71, 0.054, -10.536), v(0.411, 0.419, 0.441), -0.476);
    }

    fn bridge_talus(&mut self) {
        // Slabs at the toe of the bridge follow the same pair of joint
        // directions. Their submerged side braces the narrow pier.
        for (center, size, tilt) in [
            (v(1.04, -0.41, -11.08), v(0.91, 0.76, 1.51), 0.38),
            (v(0.88, 0.37, -11.45), v(0.57, 0.78, 0.77), 0.54),
            (v(1.39, 1.34, -11.57), v(0.58, 0.98, 0.76), 0.46),
            (v(1.74, 1.88, -11.66), v(0.64, 0.85, 0.91), 0.64),
            (v(1.36, -0.11, -10.65), v(0.57, 0.53, 0.71), -0.37),
            (v(3.92, 0.19, -11.21), v(0.87, 0.76, 0.98), -0.44),
            (v(3.97, 1.39, -11.1), v(0.44, 0.82, 0.73), 0.41),
            (v(4.21, 1.04, -10.49), v(0.61, 0.62, 0.83), -0.14),
            (v(3.59, 0.14, -15.92), v(0.53, 1.134, 1.18), 0.4),
            (v(3.302, -0.13, -15.81), v(0.58, 0.609, 0.71), 0.24),
            (v(3.48, 0.057, -15.09), v(0.52, 0.48, 0.65), 0.13),
            (v(3.52, 1.06, -15.71), v(0.455, 0.83, 0.866), 0.25),
            (v(3.98, 1.72, -15.34), v(0.76, 0.7, 0.98), 0.55),
            (v(3.73, 0.62, -8.67), v(0.61, 0.91, 0.76), 0.27),
            (v(3.759, 1.911, -8.557), v(0.68, 0.806, 0.908), -0.035),
            (v(3.45, 0.459, -8.49), v(0.687, 0.497, 0.88), 0.45),
            (v(3.536, 1.01, -8.111), v(0.608, 0.412, 0.536), -0.07),
            (v(3.326, 0.53, -8.218), v(0.495, 0.514, 0.409), 0.164),
            (v(3.54, 1.437, -8.129), v(0.601, 0.317, 0.499), 0.14),
            (v(3.587, 1.451, -8.757), v(0.51, 0.506, 0.91), 0.222),
            (v(3.23, 0.41, -9.19), v(0.71, 0.39, 0.61), 0.23),
        ] {
            self.block(center, size, tilt);
        }
    }

    // The ledge continues around the bend, intersected twice by the
    // river. Dissolution of a softer band leaves an overhang. Water
    // splits the cap along oblique joints and rounds the exposed foot.
    fn fig_shelf(&mut self) {
        self.block(v(-2.28, 2.67, -5.467), v(0.469, 0.648, 0.56), -0.278);
        self.block(v(-2.003, 2.569, -5.482), v(0.436, 0.265, 0.587), 0.196);
        self.block(v(-2.341, 2.514, 5.872), v(0.597, 0.784, 0.802), 0.174);
        self.block(v(-2.143, 2.687, 5.361), v(0.461, 0.368, 0.527), -0.207);
        for iz in (151..190).chain(230..270) {
            for iy in 17..51 {
                for ix in 55..78 {
                    let p = point(ix, iy, iz);
                    let i = index(ix, iy, iz);
                    let dir = p.z.signum();
                    let inset = if p.z > 0. { 0.146 } else { 0. };
                    let q = v(p.x + 2.247 + inset, p.y - 1.312, 5.666 - p.z.abs());
                    let flute = noise(p * v(4.33, 1.3, 3.17));
                    let rough = noise(p * 4.67);
                    let warp = noise(p * 1.37);
                    let chip = rough * 0.044;
                    let plane = limestone_bed(p);
                    let split = q.x - (0.352 - 0.079 * dir) * q.z + 0.15 * plane;
                    let fissure = 0.137 * smooth(0.171, 0., (split - 0.122 + chip).abs());
                    let front = q.z + (0.358 + 0.041 * dir) * q.x - 1.331;
                    let side = q.x + 0.076 * q.z - 0.659;
                    let corner = (0.571 * q.z + 0.751 * q.x - 0.817).max(q.x - 0.52 * q.z - 0.985);
                    let footprint = front
                        .max(side)
                        .max(corner)
                        .max(-q.z - 1.302)
                        .max(-q.x - 0.698)
                        + 0.093 * warp
                        + 0.052 * flute
                        + chip;
                    let plate =
                        (footprint + fissure + plane * 0.034).max((plane - 0.511).abs() - 0.524);
                    let joint = 0.194
                        * smooth(
                            0.217,
                            0.,
                            (q.z - 0.271 - 0.747 * q.x + 0.639 * q.y + chip).abs(),
                        );
                    let foot = (footprint + 0.164 - 0.097 * q.z + 0.046 * plane + joint)
                        .max((plane + 0.989 - 0.069 * q.x + 0.047 * q.z).abs() - 0.804);
                    let core = (footprint + 0.374 + 0.073 * flute + 0.042 * plane)
                        .max((plane + 0.238).abs() - 1.429);
                    let ledge = smin(plate, smin(foot, core, 0.118), 0.083);
                    // The run of the river has also worn back the bedrock
                    // underneath the projecting strata.
                    let lip = smooth(0.245, -0.184, plane) * smooth(-0.49, -0.26, plane);
                    let abrasion = (side + 0.087 + 0.379 * lip + 0.071 * warp + chip)
                        .min(1.139 - plane)
                        .min(1.489 + plane)
                        .min(2.22 + q.z)
                        .min(1.651 - q.z);
                    self.grid[i] = smin(self.grid[i].max(abrasion), ledge, 0.113);
                }
            }
        }
    }

    // Tributary fracture in the west wall. An old talus cone reaches
    // up into the notch below the resistant beds on the upstream side.
    fn western_joint(&mut self) {
        for iz in 175..204 {
            for iy in 19..55 {
                for ix in 55..76 {
                    let p = point(ix, iy, iz);
                    let i = index(ix, iy, iz);
                    let q = p - v(-2.01, 2.4, -2.81);
                    let chips = noise(p * 5.415) * 0.064;
                    let fault = q.z + q.x * 0.52 - q.y * 0.217 + noise(p * 1.516) * 0.129 + chips;
                    let bed = q.y + 0.17 * q.x - 0.127 * q.z + 0.049 * noise(p * 2.35);
                    let bands = smooth(-0.032, 0.154, (bed + 0.082).abs())
                        * smooth(-0.003, 0.149, (bed - 0.21).abs());
                    let rise = (q.x - 0.024 - bed * 0.148 + 0.123 * noise(p * 1.46) + chips
                        - 0.153 * bands)
                        .max(-fault - 0.38)
                        .max(fault - 0.52)
                        .max(-q.x - 0.85)
                        .max((bed - 0.273).abs() - 0.624);
                    let cone = q.x
                        + 0.51 * q.y
                        + 0.144
                        + 0.62 * (q.z - 0.41 + 0.06 * q.y).abs()
                        + 0.113 * noise(p * 1.21)
                        + chips;
                    let talus = cone
                        .max(q.y + 0.71 - chips)
                        .max(-q.y - 2.54)
                        .max(q.x - 0.65 + chips)
                        .max(-q.x - 0.76)
                        .max((q.z - 0.372).abs() - 0.869);
                    let joint = (0.32 - (fault + 0.637).abs())
                        .min(q.x + 0.52)
                        .min(1.11 - (bed + 0.421).abs());
                    // This block has broken along two almost vertical
                    // fractures. A weak seam divides the exposed face
                    // into two inclined ledges and a more massive cap.
                    let face = (q.x + 0.816 * q.z - 0.382) * 0.775;
                    let flank = q.x - 0.263 - 0.11 * q.z;
                    let cut = (-q.z - 0.09 + 0.38 * q.x).max(q.z - 0.539);
                    let flake = face.max(flank).max(cut).max(-q.x - 0.469)
                        + 0.72 * chips
                        + 0.034 * noise(p * 2.841);
                    let cap = (flake - 0.019).max((bed - 0.237).abs() - 0.241);
                    let lip = (flake + 0.037 + 0.039 * q.x).max((bed + 0.183).abs() - 0.093);
                    let toe = (flake + 0.124 + 0.047 * q.z).max((bed + 0.412).abs() - 0.081);
                    let ledge = smin(cap, smin(lip, toe, 0.041), 0.032);
                    let corner = smin(self.grid[i].max(joint), rise, 0.081);
                    let corner = smin(corner, ledge, 0.061);
                    self.grid[i] = smin(corner, talus, 0.121);
                }
            }
        }
    }

    // At the inner corner of the cove the bank turns under an old
    // fracture. Several blocks have slipped down toward the pool. The
    // sloping top of each catches litter above the high water mark.
    fn western_cove(&mut self) {
        for iz in 221..266 {
            for iy in 15..48 {
                for ix in 49..78 {
                    let p = point(ix, iy, iz);
                    let i = index(ix, iy, iz);
                    let q = p - v(-2.63, 0., 4.18);
                    let stone = noise(p * 1.739) * 0.103 + noise(p * 4.838) * 0.052;
                    let bed = p.y - 0.23 * q.z + 0.067 * q.x - stone;
                    let scarp = (2.186 + 0.359 * q.z + 0.076 * q.x - bed)
                        .min(1.295 + bed)
                        .min(1.86 + q.z);
                    let recession = (q.x + 0.853 + stone - 1.27 * q.z.max(-0.2) - 0.237 * bed)
                        .min(scarp)
                        .min(1.52 - q.z);
                    let scour = (p.x + 2.004 + 0.207 * stone + noise(p * 1.573) * 0.083)
                        .min(0.796 - bed - 0.386 * q.z)
                        .min(p.y + 0.572)
                        .min(3.127 - q.z)
                        .min(1.73 + q.z);
                    let wall = self.grid[i].max(recession).max(scour);
                    // A long diagonal split separates the foot from a
                    // projecting ridge above it.
                    let along = 0.493 - q.z;
                    let ridge = 0.341 * q.x + 0.693 * p.y - 0.927 * along;
                    let flank = q.x + 0.543 * along - 0.163 * p.y + 0.291 * stone;
                    let joint =
                        0.237 * smooth(0.223, 0., (along - 0.557 + 0.261 * p.y + stone).abs());
                    let toe = (flank - 0.342 + joint)
                        .max(ridge - 0.295)
                        .max(-along - 0.098)
                        .max(along - 1.932)
                        .max(-p.y - 0.871)
                        .max(p.y + 0.21 * along - 0.819)
                        .max(-q.x - 1.14)
                        + stone;
                    let slope = (flank - 0.437 + 0.48 * joint)
                        .max(ridge - 0.154)
                        .max(-along + 0.051)
                        .max(along - 1.904)
                        .max((p.y - 1.164 + 0.209 * q.x).abs() - 0.694)
                        .max(-q.x - 1.19)
                        + 1.37 * stone;
                    self.grid[i] = smin(wall, smin(toe, slope, 0.071), 0.108);
                }
            }
        }
        self.block(v(-2.817, 2.534, 3.422), v(0.63, 0.354, 0.394), -0.164);
        self.block(v(-2.846, 2.856, 3.521), v(0.674, 0.482, 0.674), -0.131);
        self.block(v(-2.871, 2.024, 3.218), v(0.514, 0.308, 0.51), 0.176);
        self.block(v(-3.015, 0.13, 3.291), v(0.442, 0.294, 0.385), 0.351);
        self.block(v(-2.187, 0.402, 5.495), v(0.389, 0.497, 0.606), -0.216);
        self.block(v(-2.369, 0.893, 5.844), v(0.61, 0.274, 0.736), 0.174);
        // The channel has scoured the sand off the seaward face of the
        // deposit, exposing fractured blocks beneath its much flatter top.
        for iz in 221..264 {
            for iy in 3..29 {
                for ix in 55..80 {
                    let p = point(ix, iy, iz);
                    let i = index(ix, iy, iz);
                    let q = p - v(-1.348, -0.342, 4.653);
                    let layer = -p.y + 0.167 * p.z + 0.091 * noise(p * 1.943);
                    let band = (layer * 1.157).rem_euclid(1.);
                    let joints = smooth(0.27, 0.008, band.min(1. - band));
                    let face = q.x - 0.223 * q.z
                        + 0.147 * q.y
                        + 0.141 * noise(p * v(1.73, 2.13, 1.96))
                        + 0.067 * noise(p * 4.391);
                    let edge = (face + 0.189 * joints + 0.129 * band)
                        .max(q.x + 0.107 * q.z - 0.338)
                        .max(q.x + 0.686 * q.z - 0.777)
                        .max(q.x - 0.84 * q.z - 0.934);
                    let cap = q.y + 0.055 * noise(p * 2.82) + 0.29 * (q.z.abs() - 0.437).max(0.);
                    let block = edge
                        .max(cap)
                        .max(-q.x - 1.522)
                        .max(-q.y - 2.837)
                        .max(q.z.abs() - 1.966);
                    self.grid[i] = smin(self.grid[i], block, 0.096);
                }
            }
        }
        for (center, size, tilt) in [
            (v(-1.528, -0.607, 4.273), v(0.469, 0.338, 0.536), 0.211),
            (v(-1.321, -0.961, 5.022), v(0.336, 0.253, 0.461), -0.264),
            (v(-1.277, -2.017, 4.276), v(0.27, 0.677, 0.571), 0.28),
            (v(-1.852, -1.518, 3.786), v(0.547, 0.503, 0.394), -0.181),
            (v(-1.349, -2.367, 5.284), v(0.618, 0.686, 0.715), -0.377),
        ] {
            self.block(center, size, tilt);
        }
    }

    // Two rounded slabs divided along an inclined joint. Water and
    // erosion remove the corners more quickly than the exposed faces.
    fn capstones(&mut self) {
        for iz in 190..206 {
            for iy in 27..40 {
                for ix in 65..86 {
                    let p = point(ix, iy, iz);
                    let i = index(ix, iy, iz);
                    let q = p - v(-0.438, 0.574, -1.969);
                    let warp = noise(p * 5.31) * 0.064 + noise(p * 10.4) * 0.021;
                    let tilt = q.y + 0.046 * q.x + 0.216 * q.z;
                    let local = v(q.x + 0.15 * q.y, tilt, q.z + 0.13 * q.x);
                    let crown = local / v(0.563, 0.599, 0.599);
                    let cap =
                        (crown.length().max(crown.abs().max_element() * 1.064) - 1.) * 0.43 + warp;
                    let slab = (tilt - 0.582 + warp)
                        .max(local.x.abs() - 0.577)
                        .max(local.z.abs() - 0.77);
                    let edge = 0.69 - local.x.abs().max(local.z.abs() * 0.81);
                    let level = self.grid[i].max((tilt - 0.601 + warp).min(edge));
                    let r = p - v(-1.244, 0.682, -1.654);
                    let hull = v(
                        r.x - 0.18 * r.y,
                        r.y - 0.04 * r.x + 0.37 * r.z,
                        r.z + 0.045 * r.y,
                    ) / v(0.451, 0.454, 0.473);
                    let west = (hull.length().max(hull.abs().max_element() * 1.041) - 1.) * 0.431
                        - 0.71 * warp;
                    let value = smin(smin(level, cap.max(slab), 0.075), west, 0.036);
                    // This joint drains toward the river. Both lips flare
                    // into the upper surface, above a bed of trapped grit.
                    let f = (cleft(p) + 0.71 * warp).abs();
                    let width = 0.103 + 0.212 * (p.y - 0.96);
                    let cut = (width - f)
                        .min(p.y - 0.819 + 0.131 * (p.z + 1.77) + warp)
                        .min(0.629 - (p.z + 1.77).abs());
                    self.grid[i] = value.max(cut);
                }
            }
        }
    }

    // A transverse crack separates the low step at the front of the
    // outcrop from two harder teeth. The central joint traps cobbles
    // when the river falls after a flood.
    fn saddle(&mut self) {
        for iz in 216..239 {
            for iy in 22..39 {
                for ix in 77..99 {
                    let p = point(ix, iy, iz);
                    let i = index(ix, iy, iz);
                    let braid = noise(p * v(4.36, 1.77, 3.64));
                    let chip = 0.041 * braid + 0.022 * noise(p * 9.97);
                    let r = p.x + 0.109 * (p.z - 2.45) + 0.026 * braid;
                    let a = p.z + 0.287 * (r - 1.17);
                    let west = r - 1.77;
                    let dip = a - 2.501;
                    let left = (1.147 - 0.911 * west.abs() - 0.714 * dip.abs())
                        .min(0.991 - 0.121 * west - 0.269 * dip);
                    let east = r - 0.598;
                    let dip = a - 2.562;
                    let right = (1.091 - 0.793 * east.abs() - 0.834 * dip.abs())
                        .min(0.879 + 0.257 * east - 0.149 * dip)
                        .min(0.906 - 0.594 * east + 0.282 * dip);
                    let toe = (1.017 - 0.601 * (r - 0.797).abs() - 0.649 * (a - 1.905).abs())
                        .min(0.887 - 0.108 * (r - 0.756) + 0.163 * (a - 1.937));
                    // A vein of softer material between the slabs was
                    // washed out of the lip, leaving a dipping joint.
                    let seam = a - 2.201 - 0.146 * east + chip - 0.16 * (p.y - 0.616);
                    let cut = 0.194 * smooth(0.178, 0.027, seam.abs());
                    let floor = 0.475 + 0.037 * braid - 0.129 * (a - 2.73).abs();
                    let top = left.max(right.max(toe) - cut).max(floor) + chip;
                    let end = (0.979 - (p.z - 2.365).abs()).min(1.199 - (r - 1.119).abs());
                    self.grid[i] = self.grid[i].max((p.y - top).min(end));
                }
            }
        }
    }

    fn scree(&mut self) {
        // Fragments below the eroded joint line, left by the last flood.
        for (x, z, r, tilt) in [
            (2.203, 6.438, 0.186, -0.571),
            (2.523, 6.541, 0.18, 0.37),
            (1.212, -10.048, 0.264, 0.375),
            (1.534, -10.441, 0.185, -0.26),
            (1.15, -9.84, 0.266, 0.26),
            (3.36, -10.28, 0.31, -0.36),
            (3.77, -9.99, 0.225, 0.62),
            (3.22, -9.91, 0.21, -0.41),
        ] {
            let p = v(x, bed(x, z) - 0.02, z);
            self.block(p, v(1., 0.93, 0.97) * r, tilt);
        }
        // Two larger blocks straddle the submerged shelf. The footing
        // follows the low side of the bank and the cleaved cap sits at
        // the high-water mark, above the finer sand that accumulated later.
        for (center, size, tilt) in [
            (v(1.057, -0.452, -9.714), v(0.322, 0.603, 0.457), 0.41),
            (v(2.394, 0.123, 6.513), v(0.339, 0.207, 0.24), -0.586),
            (v(2.466, 0.226, 6.537), v(0.192, 0.199, 0.198), -0.417),
            (v(1.18, 0.047, 2.784), v(0.613, 0.368, 0.48), 0.27),
            (v(1.067, 0.191, 2.888), v(0.504, 0.398, 0.426), -0.437),
            (v(0.913, 0.459, 1.994), v(0.392, 0.539, 0.422), 0.063),
            (v(1.181, 0.202, 2.099), v(0.362, 0.427, 0.448), -0.487),
            (v(1.26, 0.186, 2.17), v(0.497, 0.341, 0.536), 0.422),
            (v(1.134, 0.104, -9.883), v(0.303, 0.245, 0.398), 0.512),
            (v(0.973, 0.106, -9.851), v(0.182, 0.202, 0.274), -0.47),
            (v(1.25, 0.098, -9.86), v(0.18, 0.144, 0.329), 0.38),
            (v(0.819, 0.007, -9.74), v(0.148, 0.127, 0.169), -0.383),
        ] {
            self.block(center, size, tilt);
        }
        // Dissolution along the softer joint bands leaves pockets and
        // undercuts in the pillars which continue beneath the waterline.
        let mut rng = Rng(SEED + 1677);
        for &(x, z, rx, rz) in &[
            (3.63, -8.6, 0.96, 1.08),
            (0.96, -11.63, 0.81, 1.4),
            (-2.39, -5.7, 0.7, 1.62),
            (-2.41, 6.37, 0.7, 1.36),
        ] {
            for _ in 0..110 {
                let center = v(
                    x + rng.range(-rx, rx),
                    rng.range(-0.25, 2.38),
                    z + rng.range(-rz, rz),
                );
                let d = self.dist(center);
                if d.abs() > 0.241 {
                    continue;
                }
                let p = center + self.normal(center) * (0.071 - d);
                let s = rng.range(0.108, 0.256);
                let size = v(1., rng.range(0.48, 1.01), 1.) * s;
                let idx = ((p - MIN) / STEP).round().as_uvec3();
                for iz in idx.z - 3..=idx.z + 3 {
                    for iy in idx.y - 3..=idx.y + 3 {
                        for ix in idx.x - 3..=idx.x + 3 {
                            let id = index(ix as usize, iy as usize, iz as usize);
                            let q = point(ix as usize, iy as usize, iz as usize) - p;
                            let cave = 1. - (q / size).length() + 0.26 * noise(q * 8.);
                            self.grid[id] = self.grid[id].max(cave * s * 0.83);
                        }
                    }
                }
            }
        }
    }

    fn submerged_shelves(&mut self) {
        // A pair of immersed spurs. The top of each bench is part of
        // the bed, but the tilted slabs exposed on the downstream sides
        // have projecting lips, overhangs and pockets beneath them.
        for (center, size, tilt) in [
            (v(-0.783, -0.971, -2.712), v(0.589, 0.393, 0.541), 0.212),
            (v(-0.139, -0.843, -2.503), v(0.357, 0.361, 0.418), 0.063),
            (v(-0.247, -1.691, -2.573), v(0.519, 0.537, 0.574), -0.24),
            (v(-0.818, -1.836, -2.647), v(0.413, 0.798, 0.551), 0.122),
            (v(-0.236, -2.558, -2.957), v(0.791, 0.562, 0.484), 0.193),
            (v(-0.912, -2.826, -3.124), v(0.563, 0.478, 0.526), 0.27),
            (v(-1.361, -1.986, -1.171), v(0.718, 0.532, 0.398), -0.13),
            (v(-0.754, -1.327, -1.309), v(0.627, 0.436, 0.337), -0.118),
            (v(0.346, -0.892, 2.079), v(0.743, 0.385, 0.725), -0.137),
            (v(0.277, -1.63, 2.493), v(0.731, 0.523, 0.493), 0.091),
            (v(0.017, -2.37, 2.119), v(0.473, 0.628, 0.817), -0.223),
        ] {
            self.block(center, size, tilt);
        }
        // Below the mobile sandbar the old limestone comes to the surface
        // in beds. An eroded joint separates each pair of harder strata.
        for iz in 49..265 {
            let z = point(0, 0, iz).z;
            let shore = channel(z)[4];
            // The outside of a bend is scoured down to the jointed rock.
            // Broken blocks project at the harder seams, with recessed
            // pockets where fine material can settle between them.
            let scour = smooth(0.9, 2.71, shore);
            let bank = shore + 0.34 * noise(v(z * 0.73, 1., 9.)) - 0.24 * scour;
            let head = 0.432 + 0.66 * smooth(-0.65, 0.72, noise(v(z * 0.45, 4., 7.)));
            let crumbled = 0.21 * noise(v(9., 7., z * 1.77));
            let bend = 0.23 * noise(v(7., 4., z * 0.653));
            for iy in 3..26 {
                let y = point(0, iy, iz).y;
                let layer = ((y + z * 0.061 + crumbled * 0.45) * 1.38).rem_euclid(1.);
                let joint = 0.263 * smooth(0.254, 0., layer.min(1. - layer));
                let bench = 0.247 * smooth(0.89, 0.19, layer);
                let face = bank - 0.766 + y * 0.494 + joint - bench;
                let width = smooth(0.46, 1.82, -y);
                for ix in 72..108 {
                    let p = point(ix, iy, iz);
                    let weathering = 0.26 * noise(p * v(1.27, 2.71, 0.88))
                        + 0.12 * noise(p * v(2.81, 5.91, 2.07));
                    let ledge = (face - p.x + width * 0.02 - weathering)
                        .max(0.398 + bend - 0.41 * width + joint - 0.54 * weathering - p.x)
                        .max(y + head - weathering * 0.62)
                        .max(z - 7.3)
                        .max(-23.3 - z);
                    let i = index(ix, iy, iz);
                    self.grid[i] = smin(self.grid[i], ledge, 0.15);
                }
            }
        }
        for (center, size, tilt) in [
            (v(-2.17, -2.4, -6.82), v(0.85, 0.81, 1.08), 0.18),
            (v(-2.54, -2.24, -9.41), v(0.75, 1.11, 1.57), -0.18),
            (v(-2.43, -2.27, -16.88), v(0.72, 1.32, 1.73), 0.11),
            (v(-2.97, -2.24, -17.96), v(1.34, 1.11, 0.95), 0.24),
            (v(-1.96, -2.73, -17.71), v(0.714, 0.631, 0.878), -0.31),
            (v(-2.62, -2.67, -15.86), v(1.06, 0.52, 1.69), 0.36),
            (v(1.36, -2.72, -16.91), v(0.82, 1.38, 1.61), -0.14),
            (v(0.874, -2.52, -16.), v(0.68, 0.72, 1.06), 0.16),
            (v(0.542, -1.96, -8.17), v(0.56, 0.91, 0.77), 0.33),
            (v(0.37, -2.29, -7.94), v(0.48, 0.72, 0.69), -0.31),
            (v(0.78, -2.41, -8.24), v(0.61, 0.658, 0.878), 0.28),
        ] {
            self.block(center, size, tilt);
        }
    }

    // Undercutting can sever a few voxels from the wall. Search from
    // lower corners, stopping immediately on reaching a substantial mass
    // or a footing. Only fully detached chips above the bed are removed.
    fn prune(&mut self) {
        let mut group = Vec::with_capacity(65);
        for z in 1..NZ - 1 {
            for y in 1..NY - 1 {
                'sample: for x in 1..NX - 1 {
                    let i = index(x, y, z);
                    if self.grid[i] >= 0. || S.iter().any(|d| self.grid[i - d] < 0.) {
                        continue;
                    }
                    group.clear();
                    group.push(i);
                    let mut j = 0;
                    while j < group.len() {
                        let k = group[j];
                        let (x, y, z) = (k % NX, k / NX % NY, k / S[2]);
                        if x == 0
                            || x == NX - 1
                            || y == 0
                            || y == NY - 1
                            || z == 0
                            || z == NZ - 1
                            || group.len() >= 64
                        {
                            continue 'sample;
                        }
                        for stride in S {
                            for l in [k - stride, k + stride] {
                                if self.grid[l] < 0. && !group.contains(&l) {
                                    group.push(l);
                                }
                            }
                        }
                        j += 1;
                    }
                    // The upper corner of an inclined boulder can be a
                    // local minimum too. Keep the entire connected piece
                    // if any of its lower faces is supported by sediment.
                    if group.iter().any(|&k| {
                        if self.grid[k - NX] < 0. {
                            return false;
                        }
                        let p = point(k % NX, k / NX % NY, k / S[2]);
                        bed(p.x, p.z) + 0.085 > p.y
                    }) {
                        continue;
                    }
                    for &k in &group {
                        self.grid[k] = 0.061 - self.grid[k];
                    }
                }
            }
        }
    }

    // Coarser grit from the plunge pool grinds a slot into the
    // weaker bed on the outside of the bend. Its centre rises into
    // the backwash and dips as the current rejoins the channel.
    fn plunge_bank(&mut self) {
        // A more resistant layer survives above the old flood line.
        // The soft bed beneath it is scoured along the outside bend.
        for (center, size, tilt) in [
            (v(-3.336, 1.132, -19.14), v(0.633, 0.527, 1.089), 0.212),
            (v(-3.453, 0.842, -18.439), v(0.429, 0.432, 0.883), -0.186),
            (v(-3.357, 1.218, -20.347), v(0.591, 0.616, 0.912), -0.281),
            (v(-3.127, 1.047, -20.787), v(0.449, 0.332, 0.768), 0.062),
            (v(-2.872, 1.126, -21.227), v(0.398, 0.339, 0.617), 0.223),
        ] {
            self.block(center, size, tilt);
        }
        for iz in 34..88 {
            for iy in 15..41 {
                for ix in 45..74 {
                    let p = point(ix, iy, iz);
                    let i = index(ix, iy, iz);
                    let z = p.z + 22.423;
                    let level = 0.261 - 0.082 * z + 0.067 * (2.31 * z).sin();
                    let q = v(p.x + 2.514, p.y - level, z);
                    let coarse = noise(p * v(1.46, 3.128, 1.674));
                    let chip = 0.117 * coarse + 0.062 * noise(p * 5.61);
                    let recess = 1. - (q / v(1.308, 0.911, 2.371)).length();
                    let edge = (1.666 - (q.z - 0.284).abs() * 0.686)
                        .min(0.624 - (q.y - 0.017).abs())
                        .min(q.x + 0.919 + 0.13 * q.z);
                    let scour = -smin(-recess, -edge, 0.129) + chip;
                    self.grid[i] = -smin(-self.grid[i], -scour, 0.091);
                }
            }
        }
        for iz in 63..103 {
            for iy in 17..40 {
                for ix in 45..72 {
                    let p = point(ix, iy, iz);
                    let q = p - v(-3.43, 0.108, -19.367);
                    let face = q.x - 0.22 * q.z;
                    let bed = q.y + 0.06 * q.z + 0.153 * q.x;
                    let void = 1. - (v(face, bed, q.z) / v(0.823, 0.647, 2.185)).length();
                    let seam = (0.387 - bed.abs()).min(1.63 - q.z.abs()).min(0.56 + face);
                    let cut = -smin(-void * 0.66, -seam, 0.161);
                    let pits = 0.18 * noise(p * v(1.8, 3.8, 1.41)) + 0.084 * noise(p * 5.26);
                    let i = index(ix, iy, iz);
                    self.grid[i] = -smin(-self.grid[i], -cut - pits, 0.164);
                }
            }
        }
    }

    // At the toe opposite the undercut the jet exposes a bedding plane.
    // The soft band retreats furthest near the middle of the impact.
    fn plunge_joint(&mut self) {
        for iz in 39..62 {
            for iy in 19..38 {
                for ix in 68..86 {
                    let p = point(ix, iy, iz);
                    let q = p - v(-0.034, 0.391, -24.081);
                    let face = -0.816 * q.x + 0.578 * q.z;
                    let along = 0.578 * q.x + 0.816 * q.z;
                    let bedding = q.y - 0.284 * along + 0.083 * face;
                    let chips = 0.077 * noise(p * v(2.34, 3.63, 2.82)) + 0.054 * noise(p * 5.41);
                    let reach = (0.59 - (along - 0.074).abs())
                        .min(0.57 - q.y.abs())
                        .min(1.13 - face);
                    let ledge = 0.163 - (bedding + 0.019 + 0.48 * chips).abs();
                    let breakage = 0.098 - (along + q.y * 0.32 - 0.204).abs();
                    let fault = -smin(-ledge, -breakage, 0.061);
                    let flat = face - 0.709 + 0.143 * along;
                    let seam = -smin(-flat, -smin(fault, face - 0.464, 0.122), 0.094);
                    let i = index(ix, iy, iz);
                    let notch = smin(reach, seam + chips, 0.076);
                    self.grid[i] = -smin(-self.grid[i], -notch, 0.067);
                }
            }
        }
    }

    // Below the sill, abrasion hollows out a dark recess. Above it the
    // exposed sill constricts the feeder stream into a roughly metre-wide jet.
    fn cut_falls(&mut self) {
        for (center, size, tilt) in [
            (v(-0.41, 3.34, -24.91), v(0.73, 1.41, 0.67), 0.11),
            (v(-0.74, 4.65, -25.42), v(0.44, 0.32, 0.6), 0.17),
            (v(-0.28, 4.94, -26.18), v(0.68, 0.56, 1.15), -0.3),
            (v(-2.66, 4.52, -25.61), v(0.69, 0.59, 0.88), -0.31),
            (v(-2.54, 4.99, -27.13), v(0.71, 0.53, 1.34), 0.26),
            (v(-2.63, 2.86, -25.11), v(0.42, 0.26, 0.79), -0.23),
            (v(-2.71, 1.31, -24.51), v(0.4, 1.63, 0.77), 0.23),
            (v(-0.04, 0.32, -24.18), v(0.76, 0.64, 0.7), -0.29),
            (v(0.28, 1.21, -24.64), v(0.77, 0.64, 0.63), 0.31),
            (v(0.52, 1.66, -24.82), v(0.63, 0.33, 1.04), 0.03),
            (v(0.77, 2.78, -24.54), v(0.87, 0.71, 1.36), -0.18),
        ] {
            self.block(center, size, tilt);
        }
        for iz in 5..62 {
            for iy in 15..76 {
                for ix in 52..95 {
                    let i = index(ix, iy, iz);
                    let p = point(ix, iy, iz);
                    let q = v(p.x + 1.69, p.y - 1.42, p.z + 24.62);
                    let stone = noise(p * v(1.7, 3.8, 1.3)) * 0.11 + noise(p * 6.67) * 0.052;
                    let upstream = crate::hydraulics::BRINK.z - p.z;
                    let bend = smooth(0., 2.8, upstream);
                    let cliff = self.grid[i]
                        + stone * smooth(-22.3, -24., p.z) * smooth(0.87, 0.27, self.grid[i].abs());
                    let recess = 1. - (q / v(1.41, 2.52, 1.06)).length() + stone;
                    let side = (p.x - crate::hydraulics::feeder_axis(upstream)).abs();
                    let lip =
                        p.y - crate::hydraulics::feeder_grade(upstream) + 0.295 + stone * 0.68;
                    let channel = 0.574 + bend * 0.256 - side + (p.y - 4.7) * 0.28 + stone * 0.76;
                    let carve = lip.min(channel).min(6.6 - p.y).min(4.44 - upstream);
                    let edge = (p.z + 25.09 + 0.21 * (4.4 - p.y).max(0.) + stone)
                        .min(0.71 - side + stone)
                        .min(p.y - 0.68)
                        .min(4.73 - p.y);
                    self.grid[i] = cliff.max(recess).max(carve).max(edge);
                }
            }
        }
        // Exposed boulders split and rejoin the incoming current.
        for (center, size, tilt) in [
            (v(-1.27, 4.742, -27.75), v(0.232, 0.48, 0.348), 0.364),
            (v(-1.38, 4.587, -27.59), v(0.263, 0.249, 0.305), -0.344),
            (v(-1.59, 4.513, -27.34), v(0.134, 0.278, 0.294), 0.36),
            (v(-1.21, 4.531, -26.794), v(0.178, 0.29, 0.238), -0.33),
            (v(-2.368, 4.622, -26.26), v(0.223, 0.391, 0.41), -0.36),
            (v(-1.342, 4.47, -25.71), v(0.167, 0.449, 0.24), 0.05),
            (v(-1.23, 4.576, -25.214), v(0.223, 0.313, 0.372), 0.132),
            // A submerged spur under the lip parts the high-velocity
            // core. Its upper face is sampled by the outflow gauge.
            (v(-2.049, 4.298, -25.27), v(0.147, 0.294, 0.311), 0.15),
            (v(-2.651, 4.49, -25.178), v(0.22, 0.237, 0.32), -0.129),
            (v(0.236, 5.03, -27.37), v(0.679, 0.807, 0.79), -0.21),
            (v(-0.027, 4.748, -25.194), v(0.276, 0.219, 0.331), -0.51),
            (v(-2.857, 5.01, -28.15), v(0.624, 0.867, 0.635), 0.48),
            (v(-2.261, 5.21, -28.237), v(0.261, 0.356, 0.317), 0.43),
            (v(-0.239, 5.25, -28.46), v(0.219, 0.49, 0.413), -0.24),
            // A spring emerges from a fracture under the rear wall.
            (v(-0.49, 5.47, -29.044), v(0.413, 0.742, 0.604), 0.179),
            (v(-2.127, 5.36, -28.662), v(0.449, 0.728, 0.526), -0.07),
            (v(-1.79, 5.825, -29.43), v(1.165, 0.526, 0.893), -0.142),
            (v(-0.648, 5.924, -29.063), v(1.02, 0.64, 0.447), 0.095),
            (v(-1.765, 5.65, -28.649), v(0.672, 0.268, 0.547), -0.265),
            (v(-1.57, 4.78, -28.66), v(0.161, 0.481, 0.257), 0.41),
            (v(-0.87, 4.981, -28.86), v(0.2, 0.253, 0.329), 0.19),
            (v(-1.13, 5.22, -30.25), v(1.62, 0.98, 0.69), 0.13),
            (v(-1.62, 6.69, -29.886), v(1.47, 0.76, 0.679), 0.22),
        ] {
            self.block(center, size, tilt);
        }
        // Erode a throat through the root of the overhang. Its floor is
        // continuous with the channel, so the spring also has an open path
        // in the height field sampled by the shallow-water solver.
        for iz in 5..24 {
            for iy in 51..69 {
                for ix in 61..82 {
                    let p = point(ix, iy, iz);
                    let s = crate::hydraulics::BRINK.z - p.z;
                    let y = crate::hydraulics::feeder_grade(s);
                    let x = p.x + 1.26 + 0.068 * (s * 3.1).sin();
                    let floor = p.y - y + 0.364 - 0.14 * x * x;
                    let roof = y + 0.316 - p.y - 0.108 * x * x;
                    let walls = 0.82 - x.abs();
                    let opening = floor.min(roof).min(walls).min(4.31 - s).min(s - 2.919)
                        + 0.044 * noise(p * 6.37);
                    let i = index(ix, iy, iz);
                    self.grid[i] = self.grid[i].max(opening);
                }
            }
        }
    }
    fn block(&mut self, c: V, size: V, tilt: f32) {
        let ext = size + V::splat(1.);
        let min = ((c - ext - MIN) / STEP).floor().max(V::ZERO).as_uvec3();
        let max = ((c + ext - MIN) / STEP)
            .ceil()
            .min(v(NX as f32, NY as f32, NZ as f32))
            .as_uvec3();
        for z in min.z..max.z {
            for y in min.y..max.y {
                for x in min.x..max.x {
                    let i = index(x as usize, y as usize, z as usize);
                    let p = point(x as usize, y as usize, z as usize) - c;
                    let q = v(
                        p.x - p.y * tilt,
                        p.y + p.x * tilt + p.z * tilt * 0.48,
                        p.z + p.x * 0.23,
                    ) / size;
                    let d = q
                        .abs()
                        .max_element()
                        .max(q.length() * 0.8)
                        .max((q.x - q.z + q.y * 0.3).abs() * 0.63);
                    self.grid[i] = smin(self.grid[i], (d - 1.) * size.min_element(), 0.13);
                }
            }
        }
    }
    pub fn dist(&self, p: V) -> f32 {
        let s = ((p - MIN) / STEP).clamp(
            V::ZERO,
            v(NX as f32 - 1.01, NY as f32 - 1.01, NZ as f32 - 1.01),
        );
        let f = s - s.floor();
        let i = index(s.x as usize, s.y as usize, s.z as usize);
        let x = |i: usize| mix(self.grid[i], self.grid[i + 1], f.x);
        let y = |i| mix(x(i), x(i + NX), f.y);
        mix(y(i), y(i + S[2]), f.z)
    }
    pub fn normal(&self, p: V) -> V {
        let d = |axis: V| self.dist(p + axis * 0.08) - self.dist(p - axis * 0.08);
        v(d(V::X), d(V::Y), d(V::Z)).normalize_or_zero()
    }

    // Surface nets. Retain the scalar field for camera sweeps and root placement.
    pub fn mesh(&self, m: &mut Mesh) {
        let mut cell = vec![0u32; 2 * S[2]];
        let offsets = [0, 1, NX, NX + 1, S[2], S[2] + 1, S[2] + NX, S[2] + NX + 1];
        for z in 0..NZ - 1 {
            for y in 0..NY - 1 {
                for x in 0..NX - 1 {
                    let i = index(x, y, z);
                    let a = self.grid[i] < 0.;
                    if offsets[1..].iter().all(|&j| (self.grid[i + j] < 0.) == a) {
                        continue;
                    }
                    let mut center = V::ZERO;
                    let mut count = 0.;
                    for (j, &offset) in offsets.iter().enumerate() {
                        let d = self.grid[i + offset];
                        for axis in 0..3 {
                            if j & (1 << axis) != 0 {
                                continue;
                            }
                            let e = self.grid[i + offset + S[axis]];
                            if (d < 0.) == (e < 0.) {
                                continue;
                            }
                            let mut p = v((j & 1) as f32, ((j >> 1) & 1) as f32, (j >> 2) as f32);
                            p[axis] = d / (d - e);
                            center += p;
                            count += 1.;
                        }
                    }
                    let p = point(x, y, z) + (center / count) * STEP;
                    let n = self.normal(p);
                    let mut occ = 0.;
                    for h in [0.2, 0.44, 0.89, 1.72] {
                        occ += (1. - self.dist(p + n * h) / h).clamp(0., 1.);
                    }
                    let light = (1. - 0.192 * occ).max(0.2);
                    let id = m.push(Vertex::plain(p, n, V::splat(light), STONE));
                    let l = cell.len();
                    cell[i % l] = id;
                    if x * y * z == 0 {
                        continue;
                    }
                    for axis in 0..3 {
                        if (self.grid[i + S[axis]] < 0.) == a {
                            continue;
                        }
                        let u = S[(axis + 1) % 3];
                        let w = S[(axis + 2) % 3];
                        let (b, c, d) =
                            (cell[(i - u) % l], cell[(i - u - w) % l], cell[(i - w) % l]);
                        if a {
                            m.quad(id, b, c, d)
                        } else {
                            m.quad(id, d, c, b)
                        }
                    }
                }
            }
        }
    }
}

#[test]
fn a_supported_corner_anchors_the_entire_fragment() {
    let mut field = Stone {
        grid: vec![1.; NX * NY * NZ],
    };
    let point_on_bank = point(104, 0, 162);
    let base = ((bed(point_on_bank.x, point_on_bank.z) - MIN.y) / STEP).floor() as usize;
    let toe = index(104, base, 162);
    // Both samples have a lower face above the sand. The first is
    // attached by its other end. The second is entirely in the air.
    let fragment = [
        toe,
        toe + NX,
        toe + NX * 2,
        toe + NX * 2 - 1,
        toe + NX * 2 - 2,
    ];
    let lift = NX * 16;
    for i in fragment {
        field.grid[i] = -0.08;
        field.grid[i + lift] = -0.08;
    }
    field.prune();
    for i in fragment {
        assert!(field.grid[i] < 0.);
        assert!(field.grid[i + lift] > 0.);
    }
}
