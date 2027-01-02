// SPDX-License-Identifier: MPL-2.0
//! Made-up surfaces with known shapes, for `mapsynth distill --self-demo` and the tests.
use super::*;
use crate::holo::{hash3, unit_f32};

/// A surface that repeats.
#[derive(Debug, Clone, Copy)]
pub struct Surface {
    /// Its name.
    pub name: &'static str,
    /// Width of one repeat in metres.
    pub size_m: f64,
    /// Height in metres and roughness at a point of the unit square.
    at: fn(f64, f64) -> (f64, f64),
}

/// The surfaces, in the order they are printed.
pub const SURFACES: [Surface; 4] = [
    Surface { name: "sine", size_m: 0.05, at: sine },
    Surface { name: "faceted_crystal", size_m: 0.01, at: faceted_crystal },
    Surface { name: "cracked_clay", size_m: 0.25, at: cracked_clay },
    Surface { name: "weave_grid", size_m: 0.02, at: weave_grid },
];

impl Surface {
    /// Its height and roughness maps at `n x n`.
    pub fn maps(&self, n: usize) -> (Grid<f64>, Grid<f64>) {
        let at = |i: usize| (self.at)((i % n) as f64 / n as f64, (i / n) as f64 / n as f64);
        let (height, rough) = (0..n * n).map(at).unzip();
        (Grid { w: n, h: n, d: height }, Grid { w: n, h: n, d: rough })
    }
}

/// An egg box, two bumps to a side.
fn sine(u: f64, v: f64) -> (f64, f64) {
    let wave = |t: f64| 2.0 * PI * 2.0 * t;
    (0.0025 * (wave(u).sin() + wave(v).sin()), 0.35 + 0.05 * wave(u).cos())
}

/// Flat plates at five heights with sheer steps between them.
fn faceted_crystal(u: f64, v: f64) -> (f64, f64) {
    let (_, _, plate) = voronoi(u, v, 6, 17);
    (0.0018 * (f64::from(plate % 5) / 4.0), 0.06 + 0.04 * f64::from(plate % 3))
}

/// Curled plates with one connected net of deep cracks between them.
fn cracked_clay(u: f64, v: f64) -> (f64, f64) {
    let (nearest, second, plate) = voronoi(u, v, 7, 42);
    let edge = second - nearest;
    if edge < 0.09 {
        return (-0.012, 0.88);
    }
    let cup = 0.0012 * ((edge - 0.09) * 3.0).min(1.0);
    let tilt = (f64::from(plate & 15) / 15.0 - 0.5) * 0.001;
    (0.003 + cup + tilt, 0.62 + 0.08 * f64::from((plate >> 4) & 3) / 3.0)
}

/// Plain weave, eight threads to a side, the warp thicker than the weft.
fn weave_grid(u: f64, v: f64) -> (f64, f64) {
    let (x, y) = (u * 8.0, v * 8.0);
    let (sx, sy) = ((PI * (x - x.floor())).sin(), (PI * (y - y.floor())).sin());
    let (warp, weft) = (sx.max(0.0).powf(0.75), sy.max(0.0).powf(0.75));
    let over = (x.floor() + y.floor()) % 2.0 == 0.0;
    let height = if over {
        (0.0014 * warp * (0.55 + 0.45 * sy)).max(0.0005 * weft)
    } else {
        (0.0006 * warp).max(0.0011 * weft * (0.55 + 0.45 * sx))
    };
    (height, 0.72 + 0.14 * (1.0 - warp.max(weft)))
}

/// Distance to the nearest and to the second nearest of `cells x cells` jittered points that
/// repeat, and the hash of the nearest.
fn voronoi(u: f64, v: f64, cells: i32, seed: i32) -> (f64, f64, u32) {
    let (x, y) = (u * f64::from(cells), v * f64::from(cells));
    let (mut nearest, mut second, mut hash) = (1e9, 1e9, 0);
    for dy in -1..=1 {
        for dx in -1..=1 {
            let (ix, iy) = (x.floor() as i32 + dx, y.floor() as i32 + dy);
            let cell = |seed| hash3(ix.rem_euclid(cells), iy.rem_euclid(cells), seed);
            let jitter = |seed| f64::from(unit_f32(cell(seed)));
            let px = f64::from(ix) + jitter(seed) - x;
            let py = f64::from(iy) + jitter(seed + 101) - y;
            let d = px.hypot(py);
            if d < nearest {
                (nearest, second, hash) = (d, nearest, cell(seed + 307));
            } else if d < second {
                second = d;
            }
        }
    }
    (nearest, second, hash)
}
