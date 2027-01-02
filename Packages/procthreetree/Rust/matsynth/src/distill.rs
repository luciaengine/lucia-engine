// SPDX-License-Identifier: MPL-2.0
//! Distill scans into `.mstat` profiles: the statistics of a surface, without its pictures.
//!
//! A height, a normal and a roughness map go in. About a kilobyte of numbers comes out, with the
//! source and license on top, for [`crate::holo_fit`] to aim at. No pixel of the scan is kept.
//!
//! [`crate::micro_stats`] measures what MapSynth grows: square `f32` tiles whose maps agree texel
//! for texel. Scans need not be square and their maps can differ in size, so this module measures
//! rectangles, in `f64`. `tests/distill.rs` holds the two together.
//!
//! `mapsynth distill --help` lists the flags; [`batch::Job`] is the same thing for a library. It
//! halves maps until no side is longer than 256 texels, and most of the numbers depend on that.
//! [`measure`] takes maps as they are.
//!
//! It was ported from a Python tool, `scripts/distill_datasets.py`, last there in commit 8b407c5,
//! and gives the same numbers except where that was wrong. Make its profiles again if
//! - the maps were not square: their height, too, was taken to be `size_m`;
//! - there was no height map: heights rebuilt from normals had the wrong sign along y, and were too
//!   low on maps with a side longer than 64 texels or so;
//! - the height map had gaps (NaN or infinity), which counted as 0 metres, or slopes of more than
//!   20, where [`crate::micro_stats`] stops;
//! - the roughness map had gaps, which counted as 0.5, or numbers outside 0 to 1, which were only
//!   cut off after the map was halved. If more than a tenth are above 2, it is refused now;
//! - a RAW file was longer than its width and height say, or a CSV file held a list of points or
//!   the numbers of its columns or rows: such files were measured, and are refused now, but for
//!   small tables;
//! - a CSV file had empty cells or `#N/A` between its numbers: they were skipped, and what follows
//!   moved up. They are gaps now;
//! - the roughness map was a picture in colours, such as an `_arm` file: that is refused now, too;
//! - the height or roughness map was a PNG of 16-bit grey with alpha, as some of Poly Haven's are:
//!   it was read with 8 bits;
//! - the height or roughness map was a grey PNG or TIFF of 16 or 32-bit whole numbers, none above
//!   255: it was taken for an 8-bit map saved with more bits, and came out 257 times as high. If it
//!   was one, keep the profile: such a map now has to be multiplied by 257 first;
//! - the normal map was a DirectX one, or lay next to one in a folder, where the DirectX one was
//!   picked: it was read as if it were OpenGL;
//! - the normal map was an sRGB-encoded JPEG: there may have been no warning to pass
//!   `--linearize-normal`;
//! - the normal map was linear and came from a batch with that flag: it became steep. A warning
//!   says so now;
//! - the normal map had gaps and was read with that flag: they became steep walls;
//! - the normal map held floats from 0 to 255: it became steep, and is refused now;
//! - the height map was a picture in colours, or the normal map leaned as a whole: a warning says
//!   so now;
//! - they came from a folder and the material's own name holds a map's word, as in
//!   `japanese_zelkova_bark` (`_z`) or `green_rough_planks`: other pictures were taken for maps;
//! - they came from a folder with several files for one map: a `rock_height.png` was taken before a
//!   `rock_height.tif`. The files not used are named now;
//! - they came from a manifest with keys it does not know, such as `roughness` for `rough`, or with
//!   `size_m` or the like beside `entries`: these were ignored, and are refused now;
//! - two names in a batch made the same file: only the last was kept;
//! - the patch was less than 0.1 mm wide: `size_m` was rounded to whole micrometres.
//!
//! In folders, the word for a map has to stand alone now: `rock_heightA.csv` is no longer found.
//!
//! Every map is taken to repeat. If one does not, the step from edge to edge counts as a slope.
//! Rough ground hides it, but the kurtosis of a smooth or tilted scan goes up many times over.

use std::f64::consts::{PI, TAU};

pub mod batch;
// For `src/bin/mapsynth.rs` alone.
#[doc(hidden)]
pub mod cli;
pub mod demo;
mod json;
pub mod read;

/// License tags a profile may carry. Anything else is refused.
pub const LICENSES: [&str; 9] = [
    "CC0",
    "CC-BY-4.0",
    "CC-BY-3.0",
    "MIT",
    "MPL-2.0",
    "Apache-2.0",
    "BSD-3-Clause",
    "Public-Domain",
    ACADEMIC,
];
/// The tag for data that is free for research only. Its profiles carry a warning.
pub const ACADEMIC: &str = "Academic-NonCommercial-Warn";

/// Heights the Minkowski functionals are taken at, as in [`crate::micro_stats`].
const THRESHOLDS: [f64; 5] = [0.15, 0.30, 0.50, 0.70, 0.85];
/// Least normal `z` when a normal is turned into a slope, so that walls stay finite.
const MIN_NZ: f64 = 0.05;
/// Straight up: what a broken normal becomes.
const UP: [f64; 3] = [0.0, 0.0, 1.0];

/// The license tag as [`LICENSES`] spells it, or why it is refused.
pub fn license(tag: &str) -> Result<&'static str, String> {
    let tag = tag.trim();
    LICENSES.into_iter().find(|l| *l == tag).ok_or_else(|| {
        format!(
            "Unsupported or proprietary license tag '{tag}'. Allowed tags: {}",
            LICENSES.join(", ")
        )
    })
}

/// A rectangular map that wraps around, rows top to bottom.
#[derive(Debug, Clone, PartialEq)]
pub struct Grid<T> {
    /// Width in texels.
    pub w: usize,
    /// Height in texels.
    pub h: usize,
    /// Row-major values.
    pub d: Vec<T>,
}

impl<T: Copy> Grid<T> {
    /// Whether it holds as many values as its sides say, and any at all.
    fn sound(&self) -> bool {
        !self.d.is_empty() && self.w.checked_mul(self.h) == Some(self.d.len())
    }
    /// Value with wrap-around.
    fn at(&self, x: i64, y: i64) -> T {
        let (x, y) = (x.rem_euclid(self.w as i64), y.rem_euclid(self.h as i64));
        self.d[y as usize * self.w + x as usize]
    }
    /// Change every value.
    fn map<U>(self, f: impl Fn(T) -> U) -> Grid<U> {
        Grid { w: self.w, h: self.h, d: self.d.into_iter().map(f).collect() }
    }
    /// Half the size: `mix` makes each new texel from the four it covers.
    fn half(&self, mix: impl Fn([T; 4]) -> T) -> Grid<T> {
        let (w, h) = (self.w / 2, self.h / 2);
        let mut d = Vec::with_capacity(w * h);
        for y in 0..h {
            for x in 0..w {
                let i = 2 * y * self.w + 2 * x;
                let below = i + self.w;
                d.push(mix([self.d[i], self.d[i + 1], self.d[below], self.d[below + 1]]));
            }
        }
        Grid { w, h, d }
    }
    /// Halved until no side is longer than `max` texels (0: left as it is).
    fn fit(self, max: usize, mix: impl Fn([T; 4]) -> T) -> Grid<T> {
        let mut g = self;
        while max > 0 && g.w.max(g.h) > max && g.w >= 2 && g.h >= 2 {
            g = g.half(&mix);
        }
        g
    }
}

impl Grid<f64> {
    /// Bilinear sample at texel coordinates (wraps).
    fn sample(&self, x: f64, y: f64) -> f64 {
        let (x0, y0) = (x.floor(), y.floor());
        let (fx, fy) = (x - x0, y - y0);
        let (x0, y0) = (x0 as i64, y0 as i64);
        let a = self.at(x0, y0) + (self.at(x0 + 1, y0) - self.at(x0, y0)) * fx;
        let b = self.at(x0, y0 + 1) + (self.at(x0 + 1, y0 + 1) - self.at(x0, y0 + 1)) * fx;
        a + (b - a) * fy
    }
}

/// Mean of those of four values that are known. Where none is, the gap stays.
fn mean4(four: [f64; 4]) -> f64 {
    let (mut total, mut count) = (0.0, 0.0);
    for v in four.into_iter().filter(|v| v.is_finite()) {
        total += v;
        count += 1.0;
    }
    total / count
}

/// The normal between four.
fn mean4_normal([a, b, c, d]: [[f64; 3]; 4]) -> [f64; 3] {
    let [x, y, z] = [0, 1, 2].map(|i| a[i] + b[i] + c[i] + d[i]);
    unit([x, y, z.max(1e-4)])
}

/// The vector at length 1, or [`UP`] if it has no direction.
fn unit(v: [f64; 3]) -> [f64; 3] {
    let l = (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]).sqrt();
    if l < 1e-8 || !l.is_finite() { UP } else { v.map(|c| c / l) }
}

/// Slope along x and y of the surface a normal stands on.
fn slope([x, y, z]: [f64; 3]) -> (f64, f64) {
    let inv = 1.0 / z.max(MIN_NZ);
    (-x * inv, -y * inv)
}

/// A sum that carries its rounding errors along (Neumaier). Python's `sum` does so since 3.12, and
/// profiles should match those made before this was Rust to the last digit.
fn sum(values: impl IntoIterator<Item = f64>) -> f64 {
    let (mut total, mut lost) = (0.0f64, 0.0f64);
    for v in values {
        let t = total + v;
        lost += if total.abs() >= v.abs() { (total - t) + v } else { (v - t) + total };
        total = t;
    }
    if lost.is_finite() { total + lost } else { total }
}

/// Minkowski functionals of the part of a surface at or above one height.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct Level {
    /// That height, from 0 (lowest texel) to 1 (highest).
    pub threshold: f64,
    /// Share of the texels, gaps left out.
    pub area: f64,
    /// Steps from a texel inside to one outside, divided by the square root of all texels.
    pub perimeter: f64,
    /// Pieces minus holes. A piece that reaches round the map counts 0, so a full map with one hole
    /// has -1.
    pub euler: f64,
}

/// What is kept of a scan: its statistics and where it came from. The numbers mean the same as in
/// [`crate::holo::MicroStats`].
#[derive(Debug, Clone, PartialEq)]
pub struct Profile {
    /// Material or sample, spelled so that it can name a file.
    pub name: String,
    /// Width of the patch in metres.
    pub size_m: f64,
    /// Mean steepness.
    pub slope_mean: f64,
    /// Spread of the signed slopes along x and y, taken together.
    pub slope_std: f64,
    /// Their skewness.
    pub slope_skew: f64,
    /// Their raw kurtosis (3 = Gaussian, 0 = flat).
    pub slope_kurtosis: f64,
    /// Which way the surface leans: 16 directions, weighted by how much.
    pub azimuth_hist: [f64; 16],
    /// How far it leans: 8 steps from level to upright.
    pub tilt_hist: [f64; 8],
    /// Heights that 1/16, 3/16 ... 15/16 of the surface lies below, 0 to 1.
    pub relief_quantiles: [f64; 8],
    /// Area, outline and connectedness at five heights.
    pub minkowski: [Level; 5],
    /// Variance of the slopes at full size and at a half, a quarter and an eighth of it.
    pub octave_slope_var: [f64; 4],
    /// Mean roughness.
    pub rough_mean: f64,
    /// Spread of the roughness.
    pub rough_std: f64,
    /// Where the maps came from: a DOI, a dataset, a URL.
    pub source: String,
    /// License tag, one of [`LICENSES`].
    pub license: String,
    /// How the numbers were made, if not straight from the maps.
    pub notes: Vec<String>,
    /// What looks wrong with the maps.
    pub warnings: Vec<String>,
}

impl Profile {
    /// As `.mstat 1` text, provenance first. [`crate::micro_stats::from_mstat`] reads it back.
    pub fn to_mstat(&self) -> String {
        let mut lines = Vec::new();
        let mut comment = |key: &str, text: &str| {
            let words: Vec<&str> = text.split_whitespace().collect();
            lines.push(format!("# {key}: {}", words.join(" ")));
        };
        if !self.source.is_empty() {
            comment("source", &self.source);
        }
        if !self.license.is_empty() {
            comment("license", &self.license);
        }
        if self.license == ACADEMIC {
            comment(
                "warning",
                "academic/non-commercial source; stats only, do not bundle raw assets",
            );
        }
        for w in &self.warnings {
            comment("warning", w);
        }
        for n in &self.notes {
            comment("note", n);
        }

        let row = |key: &str, vals: &[f64]| {
            vals.iter().fold(key.to_string(), |line, &v| line + " " + &fixed(v))
        };
        let slope = [self.slope_mean, self.slope_std, self.slope_skew, self.slope_kurtosis];
        lines.push("mstat 1".into());
        lines.push(format!("name {}", safe_name(&self.name)));
        lines.push(format!("size_m {}", metres(self.size_m)));
        lines.push(row("slope", &slope));
        lines.push(row("rough", &[self.rough_mean, self.rough_std]));
        lines.push(row("azimuth", &self.azimuth_hist));
        lines.push(row("tilt", &self.tilt_hist));
        lines.push(row("relief", &self.relief_quantiles));
        lines.push(row("octaves", &self.octave_slope_var));
        for m in &self.minkowski {
            lines.push(row(&format!("mink {:.2}", m.threshold), &[m.area, m.perimeter, m.euler]));
        }
        lines.join("\n") + "\n"
    }
}

/// Six decimals. What is not a number, or as good as zero, is written as zero.
fn fixed(v: f64) -> String {
    let v = if v.is_finite() && v.abs() >= 1e-12 { v } else { 0.0 };
    format!("{v:.6}")
}

/// Metres to six decimals. What a microscope sees can be too small for that and is written in full.
fn metres(v: f64) -> String {
    if v < 1e-4 { v.to_string() } else { fixed(v) }
}

/// A name fit for a file: runs of anything but letters, digits, `.`, `-` and `_` become one `_`.
fn safe_name(name: &str) -> String {
    let mut safe = String::with_capacity(name.len());
    let mut gap = false;
    for c in name.chars() {
        let ok = c.is_ascii_alphanumeric() || "_.-".contains(c);
        if ok {
            safe.push(c);
        } else if !gap {
            safe.push('_');
        }
        gap = !ok;
    }
    match safe.trim_matches('_') {
        "" => "unnamed".into(),
        s => s.into(),
    }
}

/// Measure a patch `size_m` metres wide. It takes a height map (metres), a normal map (OpenGL,
/// unit vectors) or both. Without the first, heights are rebuilt from the normals. Without a
/// roughness map (0 to 1), roughness is guessed from the slopes. Gaps (NaN and infinity) in heights
/// and roughness are left out. Notes say so. Source and license are left empty.
pub fn measure(
    name: &str,
    size_m: f64,
    height: Option<&Grid<f64>>,
    normal: Option<&Grid<[f64; 3]>>,
    rough: Option<&Grid<f64>>,
) -> Result<Profile, String> {
    if !size_m.is_finite() || size_m <= 0.0 {
        return Err(format!("size_m must be finite and positive, got {size_m}"));
    }
    if ![height, rough].into_iter().flatten().all(Grid::sound) || !normal.is_none_or(Grid::sound) {
        return Err("a map is empty, or its width and height do not match its data".into());
    }

    // Texels are square, to the last digit: a slope of 45 degrees lies on the edge of two
    // directions.
    let texel = |w: usize| size_m / w as f64;
    let normal = normal.map(|g| g.clone().map(unit));
    let mut notes = Vec::new();
    // Without a normal map, normals come from the heights.
    let (height, lean) = match (height, &normal) {
        (Some(h), _) => {
            notes.extend(gaps("height", h));
            let (gx, gy) = slopes(h, [texel(h.w); 2]);
            if gx.is_empty() {
                return Err("the height map has too many gaps to measure a slope".into());
            }
            let lean = gx.iter().zip(&gy).map(|(x, y)| unit([-x, -y, 1.0])).collect();
            (h.clone(), lean)
        }
        (None, Some(n)) => {
            notes.push("height reconstructed via periodic Poisson integration from normals".into());
            (rebuild(n, texel(n.w)), n.d.clone())
        }
        (None, None) => return Err("a height map or a normal map is needed".into()),
    };

    let (gx, gy): (Vec<f64>, Vec<f64>) = lean.iter().map(|&n| slope(n)).unzip();
    let [slope_mean, slope_std, slope_skew, slope_kurtosis] = moments(&gx, &gy);
    let (azimuth_hist, tilt_hist) = directions(normal.map_or(lean, |n| n.d).into_iter());
    let octave_slope_var = octaves(&height, size_m)
        .ok_or("the height map has too many gaps to measure slopes once it is halved")?;
    let (relief_quantiles, minkowski) = match normalized(&height) {
        Some(n) => (quantiles(&n.d), THRESHOLDS.map(|t| minkowski(&n, t))),
        None => {
            let flat = |threshold| Level { threshold, area: 0.0, perimeter: 0.0, euler: 0.0 };
            ([0.0; 8], THRESHOLDS.map(flat))
        }
    };
    if minkowski.iter().any(|m| m.euler.is_nan()) {
        return Err("the height map has too many gaps to measure an outline".into());
    }
    let (rough_mean, rough_std) = match rough {
        Some(r) => {
            notes.extend(gaps("roughness", r));
            let r = roughness(r.clone())?;
            let known = || r.d.iter().copied().filter(|v| v.is_finite());
            let n = known().count() as f64;
            if n == 0.0 {
                return Err("the roughness map is nothing but gaps".into());
            }
            let mean = sum(known()) / n;
            (mean, (sum(known().map(|v| (v - mean) * (v - mean))) / n).sqrt())
        }
        None => {
            notes.push("no roughness map: roughness guessed from the slopes".into());
            ((0.15 + 0.55 * slope_mean.min(1.0)).clamp(0.05, 0.95), 0.0)
        }
    };

    Ok(Profile {
        name: safe_name(name),
        size_m,
        slope_mean,
        slope_std,
        slope_skew,
        slope_kurtosis,
        azimuth_hist,
        tilt_hist,
        relief_quantiles,
        minkowski,
        octave_slope_var,
        rough_mean,
        rough_std,
        source: String::new(),
        license: String::new(),
        notes,
        warnings: Vec::new(),
    })
}

/// How much of a map is missing, if anything is.
fn gaps(map: &str, g: &Grid<f64>) -> Option<String> {
    let n = g.d.iter().filter(|v| !v.is_finite()).count();
    (n > 0).then(|| format!("{n} of {} texels of the {map} map are gaps, left out", g.d.len()))
}

/// Roughness from 0 to 1: what lies outside is cut off, but a map with more than a tenth of it
/// above 2 is refused. Gaps stay.
fn roughness(g: Grid<f64>) -> Result<Grid<f64>, String> {
    let known = || g.d.iter().filter(|v| v.is_finite());
    // Not above 1: a white map can end up there when it is resized.
    if 10 * known().filter(|v| **v > 2.0).count() > known().count() {
        return Err("roughness goes from 0 to 1, but more than a tenth of this map is above 2: \
                    divide it by the number that stands for 1, such as 100, 255 or 65535"
            .into());
    }
    Ok(g.map(|v| if v.is_finite() { v.clamp(0.0, 1.0) } else { v }))
}

/// By how many degrees the ground under a normal map climbs from edge to edge. If it repeats, what
/// goes up comes down again, unless the map does not show every wall, as between shingles. `slope`
/// cuts steep walls short, and level siding would seem to climb.
fn climb(normals: &Grid<[f64; 3]>) -> f64 {
    let [x, y] = [0, 1].map(|i| sum(normals.d.iter().map(|n| n[i] / n[2].max(0.01))));
    (x.hypot(y) / normals.d.len() as f64).atan().to_degrees()
}

/// Whether a normal map leans as a whole: by more than a degree, with a quarter of all its leaning
/// to one side. Level siding does that, too, as unit normals make little of its short steep sides.
/// So the ground has to `climb` as well: by more than a degree, and by a third as much as the map
/// leans, as 8 bits cannot tell steep sides from steeper ones.
fn leaning(normals: &Grid<[f64; 3]>, climb: f64) -> Option<String> {
    let [x, y, z] = [0, 1, 2].map(|i| sum(normals.d.iter().map(|n| n[i])));
    let all = sum(normals.d.iter().map(|[x, y, _]| x.hypot(*y)));
    let degrees = x.hypot(y).atan2(z).to_degrees();
    let climbs = climb > (degrees / 3.0).max(1.0);
    (degrees > 1.0 && climbs && x.hypot(y) > 0.25 * all).then(|| {
        format!(
            "by {degrees:.1} degrees as a whole; unless the surface leans as much, directions are \
             off"
        )
    })
}

/// Slopes along x and y in metres per metre, but for texels beside a gap. Rows run down but y
/// points up, as in OpenGL normal maps. A side of two texels has only a forward difference, a side
/// of one no slope.
fn slopes(g: &Grid<f64>, texel: [f64; 2]) -> (Vec<f64>, Vec<f64>) {
    let scale = |n: usize, texel: f64| if n == 2 { 1.0 / texel } else { 0.5 / texel };
    let (w, h, d) = (g.w, g.h, &g.d);
    let (sx, sy) = (scale(w, texel[0]), scale(h, texel[1]));
    let (mut gx, mut gy) = (Vec::with_capacity(d.len()), Vec::with_capacity(d.len()));
    for y in 0..h {
        let row = y * w;
        let below = (y + 1) % h * w;
        let above = if h >= 3 { (y + h - 1) % h * w } else { row };
        for x in 0..w {
            let left = if w >= 3 { (x + w - 1) % w } else { x };
            let along = (d[row + (x + 1) % w] - d[row + left]) * sx;
            let up = (d[above + x] - d[below + x]) * sy;
            if along.is_finite() && up.is_finite() {
                gx.push(along);
                gy.push(up);
            }
        }
    }
    (gx, gy)
}

/// Heights that fit a normal map: Poisson's equation on a map that wraps around.
fn rebuild(normals: &Grid<[f64; 3]>, texel: f64) -> Grid<f64> {
    // Each leaves a tenth of the error.
    const ROUNDS: usize = 10;
    let (w, h) = (normals.w, normals.h);
    let (gx, gy): (Vec<f64>, Vec<f64>) = normals
        .d
        .iter()
        .map(|&n| {
            let (x, y) = slope(n);
            (x.clamp(-8.0, 8.0), y.clamp(-8.0, 8.0))
        })
        .unzip();

    // Rows run down, but y points up in the normals.
    let mut bend = Vec::with_capacity(gx.len());
    for y in 0..h {
        let (above, below) = sides(y, h);
        for x in 0..w {
            let (left, right) = sides(x, w);
            let xx = gx[y * w + right] - gx[y * w + left];
            let yy = gy[above * w + x] - gy[below * w + x];
            bend.push((xx + yy) / (2.0 * texel));
        }
    }

    let bend = Grid { w, h, d: bend };
    let mut z = Grid { w, h, d: vec![0.0; w * h] };
    for _ in 0..ROUNDS {
        settle(&mut z, &bend, [texel; 2]);
    }
    z
}

/// The texels on either side of one in a row that wraps around.
fn sides(i: usize, n: usize) -> (usize, usize) {
    (if i > 0 { i - 1 } else { n - 1 }, if i + 1 < n { i + 1 } else { 0 })
}

/// Bring heights closer to the bend they should have (multigrid). Sweeps soon settle what is a few
/// texels wide. Whatever is wider is no more than that on a map of half the size, or half of that.
fn settle(z: &mut Grid<f64>, bend: &Grid<f64>, texel: [f64; 2]) {
    let (w, h) = (z.w, z.h);
    // Along a side of one texel there are no neighbours.
    let per = [(w, texel[0]), (h, texel[1])].map(|(n, t)| if n > 1 { 1.0 / (t * t) } else { 0.0 });
    let all = 2.0 * (per[0] + per[1]);
    let sweep = |z: &mut Grid<f64>, times: usize| {
        for _ in 0..times {
            visit(z, bend, per, |z, lack| *z -= lack / all);
        }
    };
    if w.max(h) < 8 {
        return sweep(z, 16);
    }
    sweep(z, 2);
    let mut lacks = Vec::with_capacity(w * h);
    visit(z, bend, per, |_, lack| lacks.push(lack));
    let lacks = halve(&Grid { w, h, d: lacks });
    // An odd side halves unevenly, which can leave a mean. No surface bends one way all over.
    let mean = sum(lacks.d.iter().copied()) / lacks.d.len() as f64;
    let lacks = lacks.map(|v| v - mean);
    let (sx, sy) = (lacks.w as f64 / w as f64, lacks.h as f64 / h as f64);
    let mut wide = Grid { w: lacks.w, h: lacks.h, d: vec![0.0; lacks.d.len()] };
    settle(&mut wide, &lacks, [texel[0] / sx, texel[1] / sy]);
    for y in 0..h {
        for x in 0..w {
            z.d[y * w + x] += wide.sample((x as f64 + 0.5) * sx - 0.5, (y as f64 + 0.5) * sy - 0.5);
        }
    }
    sweep(z, 2);
}

/// Go over the heights one by one, with the bend that each still lacks.
fn visit(z: &mut Grid<f64>, bend: &Grid<f64>, per: [f64; 2], mut act: impl FnMut(&mut f64, f64)) {
    let (w, h, d) = (z.w, z.h, &mut z.d);
    for y in 0..h {
        let (above, below) = sides(y, h);
        let (row, above, below) = (y * w, above * w, below * w);
        for x in 0..w {
            let (left, right) = sides(x, w);
            let twice = 2.0 * d[row + x];
            let xx = (d[row + left] + d[row + right] - twice) * per[0];
            let yy = (d[above + x] + d[below + x] - twice) * per[1];
            act(&mut d[row + x], bend.d[row + x] - xx - yy);
        }
    }
}

/// Mean steepness, then spread, skewness and raw kurtosis of the slopes along both axes together.
fn moments(gx: &[f64], gy: &[f64]) -> [f64; 4] {
    let steep = sum(gx.iter().zip(gy).map(|(x, y)| x.hypot(*y))) / gx.len() as f64;
    let count = (2 * gx.len()) as f64;
    let mean = (sum(gx.iter().copied()) + sum(gy.iter().copied())) / count;
    let (mut m2, mut m3, mut m4) = (0.0, 0.0, 0.0);
    for s in gx.iter().chain(gy) {
        let d = s - mean;
        let d2 = d * d;
        m2 += d2;
        m3 += d2 * d;
        m4 += d2 * d2;
    }
    m2 /= count;
    m3 /= count;
    m4 /= count;
    if m2 <= 1e-18 {
        return [0.0; 4];
    }
    let std = m2.sqrt();
    [steep, std, m3 / (std * m2), m4 / (m2 * m2)]
}

/// Which way (16 directions) and how far (8 steps) unit normals lean.
fn directions(normals: impl Iterator<Item = [f64; 3]>) -> ([f64; 16], [f64; 8]) {
    let (mut azimuth, mut tilt) = ([0.0; 16], [0.0; 8]);
    let (mut weight, mut count) = (0.0, 0usize);
    for [x, y, z] in normals {
        count += 1;
        let t = z.clamp(0.0, 1.0).acos();
        tilt[((t * (2.0 / PI) * 8.0) as usize).min(7)] += 1.0;
        // Level texels point nowhere, so each counts by how far it leans.
        let lean = t.sin();
        if lean > 1e-8 {
            let a = y.atan2(x);
            let a = if a < 0.0 { a + TAU } else { a };
            azimuth[(a * (1.0 / TAU) * 16.0) as usize % 16] += lean;
            weight += lean;
        }
    }
    let azimuth = if weight < 1e-12 { [1.0 / 16.0; 16] } else { azimuth.map(|v: f64| v / weight) };
    (azimuth, tilt.map(|v: f64| v / count as f64))
}

/// Heights from 0 (lowest) to 1 (highest), or nothing if the surface is flat.
fn normalized(g: &Grid<f64>) -> Option<Grid<f64>> {
    let known = || g.d.iter().copied().filter(|v| v.is_finite());
    let lo = known().fold(f64::INFINITY, f64::min);
    let hi = known().fold(f64::NEG_INFINITY, f64::max);
    let scale = 1.0 / (hi - lo);
    (hi - lo > 1e-12).then(|| g.clone().map(|v| (v - lo) * scale))
}

/// Eight evenly spaced quantiles of the known values, from 1/16 to 15/16.
fn quantiles(values: &[f64]) -> [f64; 8] {
    let mut s: Vec<f64> = values.iter().copied().filter(|v| v.is_finite()).collect();
    s.sort_unstable_by(f64::total_cmp);
    let last = s.len() - 1;
    std::array::from_fn(|i| {
        let at = ((i as f64 + 0.5) / 8.0) * last as f64;
        let lo = at as usize;
        let f = at - lo as f64;
        s[lo] * (1.0 - f) + s[(lo + 1).min(last)] * f
    })
}

/// Minkowski functionals of the texels at or above `threshold`, on a map that wraps around.
/// Texels that touch at a corner belong together: each 2x2 window adds a quarter for one texel
/// inside, takes a quarter for three, and takes a half for two on a diagonal. If there are gaps,
/// the rest stands for them, and if no window is without one, the outcome is NaN.
fn minkowski(g: &Grid<f64>, threshold: f64) -> Level {
    let inside: Vec<Option<bool>> =
        g.d.iter().map(|v| v.is_finite().then_some(*v >= threshold)).collect();
    // Pairs of known texels along x and along y, and those with an edge between them.
    let (mut pairs, mut edges) = ([0i64; 2], [0i64; 2]);
    // Windows of known texels, and what they add up to.
    let (mut windows, mut quarters) = (0i64, 0i64);
    for y in 0..g.h {
        let (row, below) = (y * g.w, (y + 1) % g.h * g.w);
        for x in 0..g.w {
            let right = (x + 1) % g.w;
            let [a, b, c, d] = [row + x, row + right, below + x, below + right].map(|i| inside[i]);
            for (axis, pair) in [a.zip(b), a.zip(c)].into_iter().enumerate() {
                pairs[axis] += i64::from(pair.is_some());
                edges[axis] += i64::from(pair.is_some_and(|(a, b)| a != b));
            }
            let (Some(a), Some(b), Some(c), Some(d)) = (a, b, c, d) else { continue };
            windows += 1;
            quarters += match [a, b, c, d].into_iter().filter(|v| *v).count() {
                1 => 1,
                3 => -1,
                2 if a == d => -2,
                _ => 0,
            };
        }
    }
    let total = inside.len() as f64;
    let known = || inside.iter().flatten();
    let steps = |axis: usize| edges[axis] as f64 * (total / pairs[axis] as f64);
    Level {
        threshold,
        area: known().filter(|v| **v).count() as f64 / known().count() as f64,
        perimeter: (steps(0) + steps(1)) / total.sqrt(),
        euler: quarters as f64 / 4.0 * (total / windows as f64),
    }
}

/// Variance of the slopes at full size and at three halvings, as far as there are any, or nothing
/// if gaps hide all slopes at one of these sizes.
fn octaves(height: &Grid<f64>, size_m: f64) -> Option<[f64; 4]> {
    let mut out = [0.0; 4];
    let mut g = height.clone();
    let size = [size_m, size_m * (g.h as f64 / g.w as f64)];
    for v in &mut out {
        if g.w < 2 || g.h < 2 {
            break;
        }
        // Where an odd side does not halve evenly, texels are no longer quite square.
        let (gx, gy) = slopes(&g, [size[0] / g.w as f64, size[1] / g.h as f64]);
        if gx.is_empty() {
            return None;
        }
        let count = (2 * gx.len()) as f64;
        let mean = (sum(gx.iter().copied()) + sum(gy.iter().copied())) / count;
        let square = sum(gx.iter().zip(&gy).map(|(x, y)| x * x + y * y)) / count;
        *v = (square - mean * mean).max(0.0);
        g = halve(&g);
    }
    Some(out)
}

/// Half the size of a map that wraps around. The texels of an odd side do not pair up, so there
/// the new ones are spread evenly and sampled between the old. Of gaps, the known texels take the
/// place, and where there are none, the gap stays.
fn halve(g: &Grid<f64>) -> Grid<f64> {
    if g.w.is_multiple_of(2) && g.h.is_multiple_of(2) {
        return g.half(mean4);
    }
    let (w, h) = ((g.w / 2).max(1), (g.h / 2).max(1));
    let (sx, sy) = (g.w as f64 / w as f64, g.h as f64 / h as f64);
    // What is known, and how much of it.
    let filled = g.clone().map(|v| if v.is_finite() { v } else { 0.0 });
    let known = g.clone().map(|v| f64::from(v.is_finite()));
    let mut d = Vec::with_capacity(w * h);
    for y in 0..h {
        let cy = (y as f64 + 0.5) * sy - 0.5;
        for x in 0..w {
            let cx = (x as f64 + 0.5) * sx - 0.5;
            let four = |g: &Grid<f64>| {
                mean4([
                    g.sample(cx - 0.5, cy - 0.5),
                    g.sample(cx + 0.5, cy - 0.5),
                    g.sample(cx - 0.5, cy + 0.5),
                    g.sample(cx + 0.5, cy + 0.5),
                ])
            };
            d.push(four(&filled) / four(&known));
        }
    }
    Grid { w, h, d }
}
