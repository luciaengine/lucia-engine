//! Square, tileable (wrap-around) scalar fields and the operations the growth sims need.

/// Run `f(y, row)` for every row of an `n`-wide buffer on all cores.
pub fn par_rows<T: Send>(data: &mut [T], n: usize, f: impl Fn(usize, &mut [T]) + Sync) {
    let threads = std::thread::available_parallelism().map(|c| c.get()).unwrap_or(4);
    let rows = data.len() / n;
    let per = rows.div_ceil(threads).max(1);
    std::thread::scope(|s| {
        for (ci, chunk) in data.chunks_mut(per * n).enumerate() {
            let f = &f;
            s.spawn(move || {
                for (ri, row) in chunk.chunks_mut(n).enumerate() {
                    f(ci * per + ri, row);
                }
            });
        }
    });
}

/// An `n x n` tileable field of f32.
#[derive(Debug, Clone)]
pub struct Field {
    /// Side length in texels.
    pub n: usize,
    /// Row-major values.
    pub d: Vec<f32>,
}

impl Field {
    /// Field filled with `v`.
    pub fn new(n: usize, v: f32) -> Self {
        Field { n, d: vec![v; n * n] }
    }
    /// Field from a per-texel function (parallel). `f(x, y)` gets texel coords.
    pub fn from_fn(n: usize, f: impl Fn(usize, usize) -> f32 + Sync) -> Self {
        let mut d = vec![0.0; n * n];
        par_rows(&mut d, n, |y, row| {
            for (x, v) in row.iter_mut().enumerate() {
                *v = f(x, y);
            }
        });
        Field { n, d }
    }
    /// Value with wrap-around.
    #[inline]
    pub fn at(&self, x: i32, y: i32) -> f32 {
        let n = self.n as i32;
        self.d[(y.rem_euclid(n) * n + x.rem_euclid(n)) as usize]
    }
    /// Mutable texel with wrap-around.
    #[inline]
    pub fn at_mut(&mut self, x: i32, y: i32) -> &mut f32 {
        let n = self.n as i32;
        &mut self.d[(y.rem_euclid(n) * n + x.rem_euclid(n)) as usize]
    }
    /// Bilinear sample at texel coordinates (wraps).
    pub fn sample(&self, x: f32, y: f32) -> f32 {
        let x0 = x.floor();
        let y0 = y.floor();
        let fx = x - x0;
        let fy = y - y0;
        let (x0, y0) = (x0 as i32, y0 as i32);
        let a = self.at(x0, y0) + (self.at(x0 + 1, y0) - self.at(x0, y0)) * fx;
        let b = self.at(x0, y0 + 1) + (self.at(x0 + 1, y0 + 1) - self.at(x0, y0 + 1)) * fx;
        a + (b - a) * fy
    }
    /// Separable box blur of radius r, applied `passes` times (3 passes ~ Gaussian).
    ///
    /// Uses an O(1)-per-texel `f64` sliding window with a single ping-pong scratch
    /// buffer and tiled transposes (`H^passes`, transpose, `H^passes`, transpose —
    /// exact because torus convolutions commute), avoiding `O(r)` taps, `rem_euclid`,
    /// strided column cache misses, and repeated field clones.
    pub fn blur(&self, r: usize, passes: usize) -> Field {
        let n = self.n;
        debug_assert_eq!(self.d.len(), n * n);
        if n <= 1 || r == 0 || passes == 0 {
            return self.clone();
        }
        let mut cur = self.d.clone();
        let mut tmp = vec![0.0f32; n * n];
        for _ in 0..passes {
            blur_rows_h(&cur, &mut tmp, n, r);
            std::mem::swap(&mut cur, &mut tmp);
        }
        transpose_tiled(&cur, &mut tmp, n);
        std::mem::swap(&mut cur, &mut tmp);
        for _ in 0..passes {
            blur_rows_h(&cur, &mut tmp, n, r);
            std::mem::swap(&mut cur, &mut tmp);
        }
        transpose_tiled(&cur, &mut tmp, n);
        std::mem::swap(&mut cur, &mut tmp);
        Field { n, d: cur }
    }
    /// Min and max value.
    pub fn range(&self) -> (f32, f32) {
        self.d.iter().fold((f32::MAX, f32::MIN), |(a, b), &v| (a.min(v), b.max(v)))
    }
    /// Mean value.
    pub fn mean(&self) -> f32 {
        self.d.iter().sum::<f32>() / self.d.len() as f32
    }
    /// Rescaled copy in [0, 1].
    pub fn normalized(&self) -> Field {
        let (lo, hi) = self.range();
        let s = 1.0 / (hi - lo).max(1e-12);
        Field { n: self.n, d: self.d.iter().map(|v| (v - lo) * s).collect() }
    }
    /// Map every value.
    pub fn map(&self, f: impl Fn(f32) -> f32 + Sync) -> Field {
        Field { n: self.n, d: self.d.iter().map(|&v| f(v)).collect() }
    }
    /// Combine two fields texel by texel.
    pub fn zip(&self, o: &Field, f: impl Fn(f32, f32) -> f32) -> Field {
        Field { n: self.n, d: self.d.iter().zip(&o.d).map(|(&a, &b)| f(a, b)).collect() }
    }
    /// Box-downsampled copy at half resolution (keeps tiling).
    pub fn half(&self) -> Field {
        let m = self.n / 2;
        Field::from_fn(m, |x, y| {
            let (x, y) = (2 * x as i32, 2 * y as i32);
            0.25 * (self.at(x, y) + self.at(x + 1, y) + self.at(x, y + 1) + self.at(x + 1, y + 1))
        })
    }
    /// Cavity (local height minus blurred height): positive on bumps, negative in pits.
    pub fn cavity(&self, r: usize) -> Field {
        let b = self.blur(r, 2);
        self.zip(&b, |a, b| a - b)
    }
}

/// Applies a tileable 1D box blur of radius `r` along every row (`O(1)` per texel for any `r`).
fn blur_rows_h(src: &[f32], dst: &mut [f32], n: usize, r: usize) {
    let win = 2usize * r + 1;
    let full = win / n;
    let rem = win % n;
    let start = (n - (r % n)) % n;
    let inv_w = 1.0 / (win as f64);
    let run_row = |y: usize, out: &mut [f32]| {
        let row = &src[y * n..(y + 1) * n];
        let base = if full > 0 {
            let total: f64 = row.iter().map(|&v| v as f64).sum();
            (full as f64) * total
        } else {
            0.0
        };
        if rem == 0 {
            let v = (base * inv_w) as f32;
            out.fill(v);
            return;
        }
        let mut s = 0.0f64;
        let mut idx = start;
        for _ in 0..rem {
            s += row[idx] as f64;
            idx += 1;
            if idx == n {
                idx = 0;
            }
        }
        let mut out_i = start;
        let mut in_i = idx;
        for dst_v in out.iter_mut() {
            *dst_v = ((base + s) * inv_w) as f32;
            s += row[in_i] as f64 - row[out_i] as f64;
            out_i += 1;
            if out_i == n {
                out_i = 0;
            }
            in_i += 1;
            if in_i == n {
                in_i = 0;
            }
        }
    };
    if n * n < 65_536 {
        for (y, out) in dst.chunks_exact_mut(n).enumerate() {
            run_row(y, out);
        }
    } else {
        par_rows(dst, n, run_row);
    }
}

/// Cache-blocked 16x16 transpose (`dst[x * n + y] = src[y * n + x]`), safe and L1-friendly.
fn transpose_tiled(src: &[f32], dst: &mut [f32], n: usize) {
    const T: usize = 16;
    let run_band = |band_x: usize, dst_band: &mut [f32]| {
        let x0 = band_x * T;
        let x1 = (x0 + T).min(n);
        let mut y0 = 0;
        while y0 < n {
            let y1 = (y0 + T).min(n);
            for y in y0..y1 {
                let srow = &src[y * n..y * n + n];
                for x in x0..x1 {
                    dst_band[(x - x0) * n + y] = srow[x];
                }
            }
            y0 += T;
        }
    };
    if n * n < 65_536 {
        let mut x0 = 0;
        let mut band = 0;
        while x0 < n {
            let x1 = (x0 + T).min(n);
            run_band(band, &mut dst[x0 * n..x1 * n]);
            x0 += T;
            band += 1;
        }
    } else {
        let threads = std::thread::available_parallelism().map(|c| c.get()).unwrap_or(4);
        let bands = n.div_ceil(T);
        let per = bands.div_ceil(threads).max(1);
        std::thread::scope(|s| {
            let mut rest = dst;
            let mut b0 = 0;
            while b0 < bands {
                let b1 = (b0 + per).min(bands);
                let rows = ((b1 * T).min(n)) - b0 * T;
                let (chunk, next) = rest.split_at_mut(rows * n);
                rest = next;
                s.spawn(move || {
                    for b in b0..b1 {
                        let x0 = b * T;
                        let x1 = (x0 + T).min(n);
                        let local0 = x0 - b0 * T;
                        let local1 = x1 - b0 * T;
                        run_band(b, &mut chunk[local0 * n..local1 * n]);
                    }
                });
                b0 = b1;
            }
        });
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn blur_naive(f: &Field, r: usize, passes: usize) -> Field {
        let mut cur = f.clone();
        let n = f.n;
        for _ in 0..passes {
            for horizontal in [true, false] {
                let src = cur.clone();
                par_rows(&mut cur.d, n, |y, row| {
                    let w = (2 * r + 1) as f32;
                    for (x, v) in row.iter_mut().enumerate() {
                        let mut s = 0.0;
                        for k in -(r as i32)..=(r as i32) {
                            s += if horizontal { src.at(x as i32 + k, y as i32) } else { src.at(x as i32, y as i32 + k) };
                        }
                        *v = s / w;
                    }
                });
            }
        }
        cur
    }

    fn make_field(n: usize) -> Field {
        let mut s = 0x9e37_79b9_7f4a_7c15u64;
        let d: Vec<f32> = (0..n * n)
            .map(|_| {
                s = s.wrapping_mul(6364136223846793005).wrapping_add(1442695040888963407);
                ((s >> 33) as f32) / ((1u32 << 31) as f32) - 0.5
            })
            .collect();
        Field { n, d }
    }

    #[test]
    fn blur_matches_naive_across_sizes_radii_and_passes() {
        for &(n, r, passes) in &[
            (1usize, 0usize, 1usize),
            (1, 3, 2),
            (7, 1, 1),
            (7, 3, 2),
            (7, 4, 2),  // 2*r + 1 > n
            (7, 10, 3), // full wrap > 2*n
            (16, 0, 3),
            (16, 1, 0),
            (17, 5, 3), // odd non-tile-multiple size
            (32, 1, 1),
            (32, 8, 3),
            (32, 16, 2),
            (64, 12, 2),
        ] {
            let f = make_field(n);
            let want = blur_naive(&f, r, passes);
            let got = f.blur(r, passes);
            assert_eq!(got.n, want.n);
            let max_err = got
                .d
                .iter()
                .zip(&want.d)
                .map(|(a, b)| (a - b).abs())
                .fold(0.0f32, f32::max);
            assert!(max_err < 2e-6, "n={n} r={r} passes={passes}: max_err={max_err}");
            if passes > 0 {
                let dm = (got.mean() - f.mean()).abs();
                assert!(dm < 1e-5, "n={n} r={r} passes={passes}: mean drift={dm}");
            }
        }
    }

    #[test]
    #[ignore]
    fn bench_field_blur() {
        for &(n, r, passes, pairs) in &[
            (256usize, 1usize, 2usize, 12usize),
            (256, 10, 2, 10),
            (512, 12, 2, 6),
            (512, 24, 2, 4),
            (1024, 24, 3, 2),
        ] {
            let f = make_field(n);
            let mut old_v = Vec::with_capacity(pairs);
            let mut new_v = Vec::with_capacity(pairs);
            // Warmup + verify parity on first call.
            let w0 = blur_naive(&f, r, passes);
            let g0 = f.blur(r, passes);
            let err = g0.d.iter().zip(&w0.d).map(|(a, b)| (a - b).abs()).fold(0.0f32, f32::max);
            assert!(err < 2e-6, "err={err}");
            for p in 0..pairs {
                let order = if p & 1 == 0 { [true, false] } else { [false, true] };
                for old in order {
                    let t0 = std::time::Instant::now();
                    let res = if old { blur_naive(&f, r, passes) } else { f.blur(r, passes) };
                    std::hint::black_box(&res.d);
                    let ms = t0.elapsed().as_secs_f64() * 1e3;
                    if old { old_v.push(ms); } else { new_v.push(ms); }
                }
            }
            old_v.sort_by(|a, b| a.partial_cmp(b).unwrap());
            new_v.sort_by(|a, b| a.partial_cmp(b).unwrap());
            let (omin, nmin) = (old_v[0], new_v[0]);
            let (omed, nmed) = (old_v[pairs / 2], new_v[pairs / 2]);
            eprintln!(
                "[blur n={n:4} r={r:2} p={passes}] min: {omin:7.2}ms -> {nmin:6.2}ms ({:6.1}x) | med: {omed:7.2}ms -> {nmed:6.2}ms ({:6.1}x) | err={err:.2e}",
                omin / nmin.max(1e-6),
                omed / nmed.max(1e-6),
            );
        }
    }
}
