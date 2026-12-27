//! Open joints in the limestone. The beds and both sets of cross-joints
//! are defined throughout the volume. A joint continues over the lip of
//! a ledge, down the face, and into the rock below the water.
use crate::math::*;

#[derive(Clone, Copy, Default)]
pub(super) struct Joint {
    pub cut: f32,
    pub lip: f32,
    pub shade: f32,
    pub seam: f32,
    pub scale: f32,
}

// Within the gorge the highest hydraulic gradients are across the
// flanks. Beds along the pool floor are worn smooth by bed load.
pub(super) fn exposure(p: V) -> f32 {
    let edge = smooth(6.31, 4.81, p.x.abs())
        * smooth(9.74, 6.32, p.y)
        * smooth(-3.29, -1.98, p.y)
        * smooth(10., 6.21, p.z)
        * smooth(-26.48, -23.54, p.z);
    if edge == 0. {
        return 0.;
    }
    let flanks = smooth(0.33, 1.56, p.x.abs()) + 0.58 * smooth(1.7, 3.8, p.y);
    let lip = smooth(-20.84, -23.89, p.z) * smooth(2.84, 0.82, (p.x + 1.57).abs());
    let channel = smooth(-1.83, -0.062, p.y) * smooth(1.38, 0., p.y);
    let sill = smooth(1.6, 0.3, p.y) * smooth(4.62, 2.1, p.z.abs());
    let gorge = smooth(-7.3, -10.51, p.z) * smooth(-25.3, -21.5, p.z);
    let base = (0.61 + 0.44 * gorge + 0.24 * smooth(1.31, 3.81, p.y)).min(1.);
    edge * base * flanks.min(1.) * (1. - 0.547 * lip) * (1. - 0.405 * channel) * (1. - 0.656 * sill)
}

#[derive(Clone, Copy)]
struct Plane {
    offset: f32,
    openness: f32,
    bevel: f32,
    normal: V,
}

fn family(q: V, normal: V, spacing: f32, salt: u32) -> Plane {
    let f = q.dot(normal) / spacing;
    let k = f.floor();
    let mut rng = Rng((k as i32 as u32)
        .wrapping_mul(0x9e3779b9)
        .wrapping_add(salt));
    // Randomise spacing, retaining the identity of the interval across
    // both adjacent beds. Neither member can stray past the other.
    let a = f - k - rng.range(-0.299, 0.299);
    let b = f - k - 1. - rng.range(-0.299, 0.299);
    let nearest = a.abs() < b.abs();
    if nearest {
        rng.0 = rng.0.wrapping_sub(0x9e3779b9);
    }
    Plane {
        offset: if nearest { a * spacing } else { b * spacing },
        openness: rng.range(-0.28, 0.28),
        bevel: rng.range(-0.29, 0.29),
        normal,
    }
}

fn planes(p: V) -> [Plane; 3] {
    // Broad folds bend a whole group of layers. On the scale of a
    // single block, offsets between the two fracture sets vary slowly.
    let warp = v(
        noise(p * 0.51),
        noise(p * 0.32 + V::X * 7.9),
        noise(p * 0.38 + V::Z * 5.8),
    );
    let out = p + warp * v(0.281, 0.217, 0.293);
    [
        family(out, v(-0.147, 0.978, 0.166), 0.823, SEED + 3901),
        family(out, v(0.319, -0.282, 0.913), 1.467, SEED + 5410),
        family(out, v(-0.666, -0.413, 0.623), 1.119, SEED + 1290),
    ]
}

pub(super) fn near_plane(p: V, width: f32) -> bool {
    planes(p).iter().any(|f| f.offset.abs() < width)
}

// Linear interpolation on tetrahedra leaves a sharp ridge where the
// gradient changes. Rotate and shear the two faults independently, then
// erode the weaker of the two faces. This gives a planar break even at
// a grazing angle under the lip of a thick bed.
fn facet(point: V) -> f32 {
    let ijk = point.floor();
    let [x, y, z] = (point - ijk).to_array();
    let mut f = [(x, V::X), (y, V::Y), (z, V::Z)];
    if f[0].0 < f[1].0 {
        f.swap(0, 1);
    }
    if f[1].0 < f[2].0 {
        f.swap(1, 2);
    }
    if f[0].0 < f[1].0 {
        f.swap(0, 1);
    }
    let [(a, u), (b, w), (c, _)] = f;
    let sample = |q: V| {
        let [x, y, z] = q.as_ivec3().to_array();
        let k = (x as u32).wrapping_mul(733219)
            ^ (y as u32).wrapping_mul(1310761)
            ^ (z as u32).wrapping_mul(982451653);
        2. * Rng(SEED ^ k).unit() - 1.
    };
    (1. - a) * sample(ijk)
        + (a - b) * sample(ijk + u)
        + (b - c) * sample(ijk + u + w)
        + c * sample(ijk + V::ONE)
}

fn fracture_face(p: V, seam: f32, shear: f32, weather: f32, chip: f32) -> f32 {
    let bedding = v(
        p.x - 0.252 * p.z,
        p.y + 0.177 * p.z - 0.133 * p.x,
        p.z + 0.263 * p.x,
    );
    let cross = v(
        p.z - 0.317 * p.y,
        p.x + 0.381 * p.y,
        p.y - 0.374 * p.x + 0.216 * p.z,
    );
    let a = facet(bedding * v(2.347, 4.421, 2.214) + V::Y * (0.092 * shear));
    let b = facet(cross * v(3.181, 3.682, 4.74) + V::X * (0.146 * weather));
    let front = 0.36 * (a + b) + 0.784 * a.min(b + 0.118) + 0.135;
    let crease = (1. - (a - b + 0.184).abs() * 3.92).max(0.);
    let rift = facet(cross * v(6.181, 5.118, 9.174) + V::Z * (0.041 * chip));
    let slip = smooth(-0.15, 0.82, shear + 0.315 * weather);
    (0.068 * front.clamp(-1.32, 1.) - 0.054 * slip * crease + 0.026 * rift) * (1. - 0.661 * seam)
}

pub(super) fn evaluate(p: V, n: V) -> Joint {
    let scale = exposure(p);
    if scale < 0.001 {
        return Joint::default();
    }
    let mut out = Joint {
        scale,
        ..Default::default()
    };
    let joint = planes(p);
    let faults = noise(p * 2.18);
    let grain = noise(p * 7.81);
    let chip = noise(p * 17.64);
    let pressure = noise(p * v(0.517, 0.872, 0.537) + v(-13.1, 7.41, 4.2));
    let step = 0.045 * faults + 0.013 * grain + 0.0048 * chip;
    let aperture = noise(p * 0.678 + V::X * 2.35);
    // Bedding varies in resistance to solution erosion. Stressed beds
    // crack across the grain. In a weaker layer a fracture fans out,
    // narrows or ends as its neighbour opens.
    let weather = noise(p * 1.438 + V::Y * 3.1);
    let mut deepest = 0_f32;
    let mut toe = 0_f32;
    let mut area = 0_f32;
    let mut scarp = 0.;
    let secondary = 0.29 * pressure + 0.69 * faults + 0.39 * weather;
    let fault_stress = smooth(-0.49, 0.59, secondary);
    for (i, f) in joint.iter().enumerate() {
        let across = 1. - n.dot(f.normal).powi(2);
        let standing = smooth(0.061, 0.53, across);
        let axis = match i {
            0 => 0.419 * aperture - 0.296 * weather - 0.354 * pressure + 0.163,
            1 => 0.37 * weather - 0.191 * faults + 0.498 * pressure + 0.075,
            _ => 0.389 * faults - 0.334 * aperture - 0.429 * pressure - 0.059,
        };
        let open = smooth(-0.417, 0.471, f.openness + axis);
        let a = standing * (0.041 + 0.959 * open);
        let d = f.offset
            + match i {
                0 => step + pressure * 0.024,
                1 => -step + 0.026 * weather + 0.105 * (fault_stress - 0.5),
                _ => step * 1.173 - 0.018 * weather,
            };
        let chipped = 0.87 * grain + 0.323 * chip + 0.42 * faults;
        let width = (0.019 + 0.037 * open) * (1. + f.bevel * d.signum() + 0.26 * chipped);
        let v = d.abs() / width;
        let core = smooth(1.14, 0.177, v);
        let bevel = smooth(2.62, 0.64, v);
        let local = a * (0.581 * core + 0.419 * bevel);
        let depth = (0.126 + 0.1 * open) * (1. + 0.134 * weather + 0.106 * grain);
        deepest = deepest.max(local * depth);
        toe = toe.max(bevel * a);
        area = area.max(core * standing * open);

        // A step between blocks breaks up the silhouette in profile.
        // On the softer side follow an angular spall face back into
        // the wider groove, leaving a harder overhanging lip opposite.
        let side = if i == 0 { -d } else { d * f.bevel.signum() };
        let chip_width = (0.273 + 0.088 * weather - 0.077 * chipped).max(0.103);
        let face = (1. - side.abs() / chip_width).clamp(0., 1.);
        let shelf = smooth(-0.034, 0.034, side) * face;
        scarp += standing * open * (0.018 * face - 0.089 * shelf);
    }
    out.cut = scale * deepest;
    out.seam = scale * toe;
    let breakage = fracture_face(p, toe, faults, weather, chip);
    out.lip = scale
        * ((scarp + 0.018 * weather + 0.011 * faults + 0.004 * grain) * (1. - toe) + breakage);
    out.shade = scale * (0.244 * toe + 0.627 * area);
    out
}
