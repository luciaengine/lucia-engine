// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. See https://mozilla.org/MPL/2.0/.
//
// Tile adapter for xirtus/Matsynth's point-based snow model.
use matsynth::field::{Field, par_rows};
use matsynth::material::Material;
use matsynth::rng::Rng;
use matsynth::snow::{At, look};

pub const PRESETS: [(&str, fn() -> At); 5] = [
    ("snow_powder", At::powder),
    ("snow_groomed", At::groomed),
    ("snow_windpack", At::windpack),
    ("snow_slush", At::slush),
    ("ice", At::ice),
];

const SIZE: f32 = 0.5;

// Crossfade into the adjacent copy over the last quarter of each axis.
// Both the sample position and the blend slope match across the seam.
fn samples(t: f32) -> [(f32, f32); 2] {
    let u = (4.0 * t - 3.0).clamp(0.0, 1.0);
    let w = u * u * (3.0 - 2.0 * u);
    [(t * SIZE, 1.0 - w), ((t - 1.0) * SIZE, w)]
}

#[derive(Default, Clone, Copy, PartialEq, Debug)]
struct Pixel {
    color: [f32; 3],
    normal: [f32; 3],
    height: f32,
    rough: f32,
}

fn sample(at: At, u: f32, v: f32) -> Pixel {
    let mut pixel = Pixel::default();
    for (x, wx) in samples(u) {
        for (z, wz) in samples(v) {
            let w = wx * wz;
            if w == 0.0 {
                continue;
            }
            let s = look(&At { p: [at.p[0] + x, 0.0, at.p[2] + z], ..at });
            for k in 0..3 {
                pixel.color[k] += w * s.albedo[k];
                pixel.normal[k] += w * s.normal[k];
            }
            pixel.height += w * s.height;
            pixel.rough += w * s.rough;
        }
    }
    let [x, y, z] = pixel.normal;
    let length = (x * x + y * y + z * z).sqrt().max(f32::EPSILON);
    pixel.normal = [x / length, -z / length, y / length];
    pixel
}

pub fn bake(name: &str, n: usize, seed: u64) -> Option<(Material, Vec<[f32; 3]>)> {
    let (_, make) = PRESETS.iter().find(|(key, _)| *key == name)?;
    let mut rng = Rng::new(seed);
    let at = At {
        p: [rng.range(-8.0, 8.0), 0.0, rng.range(-8.0, 8.0)],
        px: SIZE / n as f32,
        ..make()
    };
    let mut mat = Material {
        n,
        size_m: SIZE,
        albedo: vec![[0.0; 3]; n * n],
        height: Field::new(n, 0.0),
        rough: Field::new(n, 0.0),
    };
    let mut normals = vec![[0.0; 3]; n * n];
    let mut rows: Vec<_> = mat.albedo.chunks_mut(n)
        .zip(normals.chunks_mut(n))
        .zip(mat.height.d.chunks_mut(n))
        .zip(mat.rough.d.chunks_mut(n))
        .collect();
    par_rows(&mut rows, 1, |y, row| {
        let (((colors, normals), heights), rough) = &mut row[0];
        for x in 0..n {
            let pixel = sample(at, (x as f32 + 0.5) / n as f32, (y as f32 + 0.5) / n as f32);
            colors[x] = pixel.color;
            normals[x] = pixel.normal;
            heights[x] = pixel.height;
            rough[x] = pixel.rough;
        }
    });
    Some((mat, normals))
}

#[test]
fn periodic_edges_match_for_every_finish() {
    for (_, make) in PRESETS {
        for i in 0..32 {
            let t = i as f32 / 32.0;
            assert_eq!(sample(make(), 0.0, t), sample(make(), 1.0, t));
            assert_eq!(sample(make(), t, 0.0), sample(make(), t, 1.0));
        }
    }
}
