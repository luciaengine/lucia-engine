//! The living bed below the individual shoots. Intersect the damp face
//! with two scales of spreading colonies. Neighbours merge at the foot
//! but grow separate rounded crowns, with a skirt on overhanging lips.
use crate::math::*;

#[derive(Clone, Copy, Debug, Default)]
pub(super) struct Mat {
    pub thickness: f32,
    pub droop: f32,
    pub moisture: f32,
    pub light: f32,
}

fn lobes(q: V) -> f32 {
    let c = q.floor();
    let d = q - c;
    let [x, y, z] = c.as_ivec3().to_array();
    let mut pad = 0.;
    for k in -1..=1 {
        for j in -1..=1 {
            for i in -1..=1 {
                let key = ((x + i) as u32).wrapping_mul(5423711)
                    ^ ((y + j) as u32).wrapping_mul(79192453)
                    ^ ((z + k) as u32).wrapping_mul(276238933);
                let mut rng = Rng(key ^ SEED ^ 0xe3ed);
                let origin = v(i as f32, j as f32, k as f32) + V::splat(0.5) + rng.ball() * 0.376;
                let r = rng.range(0.51, 0.897);
                let height = r * r - d.distance_squared(origin);
                // Blend just the saddle between two colonies. There is
                // no contribution from beyond the immediate neighbours.
                if height > 0. {
                    pad = -smin(-pad, -height, 0.056 * height.min(0.16) * 6.25);
                }
            }
        }
    }
    pad.sqrt()
}

pub(super) fn colony(p: V, n: V, growth: f32, grain: f32, seam: f32) -> Mat {
    let bare = Mat {
        thickness: 0.,
        droop: 0.,
        moisture: growth,
        light: 1.,
    };
    let wet = smooth(0.327, 0.729, growth);
    let extent = smooth(0.072, 0.284, p.y)
        * smooth(8.63, 6.722, p.y)
        * smooth(6.41, 4.87, p.x.abs())
        * smooth(12.81, 10.22, p.z)
        * smooth(-26.22, -23.65, p.z);
    if extent * wet <= 0. {
        return bare;
    }
    let strain = noise(p * 3.921 + V::X * 4.31);
    let folds = noise(p * v(12.714, 7.23, 11.632));
    let warp = v(
        0.611 * strain - 0.579 * grain,
        0.864 * strain + 0.47 * folds,
        0.837 * grain + 0.32 * folds,
    );
    let coarse = lobes(p * v(3.13, 3.83, 3.251) + warp * 0.154);
    let tuft = lobes(p * v(8.76, 8.29, 9.984) + warp * 0.161 + V::Y * 2.52);
    let mound = coarse * 0.71 + tuft * 0.29;
    let damp = smooth(-0.49, 0.63, strain + 0.519 * grain + 0.234 * folds);
    let green = smooth(
        0.276,
        0.756,
        growth + 0.257 * (mound - 0.47) + 0.146 * folds,
    );
    let mat = green * (0.16 + 0.84 * wet) * extent;
    let slope = smooth(-0.949, -0.096, n.y);
    // At flood height, scouring exposes the projecting stone. It
    // leaves compact mats on the crown and longer trailing edges.
    let scour = smooth(3.96, 2.21, p.z.abs()) * smooth(1.81, 1.341, p.y) * smooth(-0.02, 0.49, n.y);
    let full = mat * (0.47 + 0.53 * slope) * (1. - 0.51 * seam) * (1. - 0.683 * scour);
    let crown = (0.021 + 0.112 * mound + 0.024 * tuft + 0.009 * folds) * (0.739 + 0.412 * damp);
    let thickness = full * crown;
    let droop = thickness * (0.274 + 0.234 * tuft) * smooth(0.631, -0.39, n.y);
    let light = 1.
        - mat * (0.081 + 0.292 * smooth(0.603, 0.114, mound + 0.094 * folds)) * (1. - 0.76 * scour);
    let moisture =
        (growth + mat * (0.323 * (mound - 0.39) + 0.113 * damp + 0.089 * folds)).clamp(0., 1.);
    Mat {
        thickness,
        droop,
        moisture,
        light,
    }
}

#[test]
fn crowns_continue_over_cell_boundaries_and_die_back_in_water() {
    let mut rng = Rng(54);
    let mut tallest = 0f32;
    for _ in 0..256 {
        let p = rng.ball() * 4.;
        let q = v(p.x.round(), p.y, p.z);
        assert!((lobes(q + V::X * 0.00001) - lobes(q - V::X * 0.00001)).abs() < 0.009);
        let b = v(p.x, 2., p.z - 13.);
        let c = colony(b, V::X, 0.91, 0., 0.);
        assert!((0.0..0.19).contains(&c.thickness));
        assert!(c.droop >= 0. && c.droop < c.thickness);
        assert!(c.moisture <= 1. && c.light <= 1.);
        tallest = tallest.max(c.thickness);
        assert_eq!(colony(b, V::X, 0.1, 0., 0.).thickness, 0.);
        assert_eq!(colony(b - V::Y * 2.7, V::X, 1., 0., 0.).thickness, 0.);
    }
    assert!(tallest > 0.086);
}
