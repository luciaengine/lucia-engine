//! The baked result of a material sim: the same layers a photo scan ships.
use crate::field::{par_rows, Field};
use std::path::Path;

/// One baked PBR material, tileable, `n x n` texels covering `size_m` metres.
#[derive(Debug, Clone)]
pub struct Material {
    /// Side in texels.
    pub n: usize,
    /// Tile size in metres (sets normal strength).
    pub size_m: f32,
    /// Linear-light base colour.
    pub albedo: Vec<[f32; 3]>,
    /// Height in metres.
    pub height: Field,
    /// Perceptual roughness 0..1.
    pub rough: Field,
}

/// sRGB encode one linear channel.
pub fn to_srgb(c: f32) -> f32 {
    let c = c.clamp(0.0, 1.0);
    if c <= 0.003_130_8 { 12.92 * c } else { 1.055 * c.powf(1.0 / 2.4) - 0.055 }
}

/// sRGB decode one channel.
pub fn from_srgb(c: f32) -> f32 {
    if c <= 0.04045 { c / 12.92 } else { ((c + 0.055) / 1.055).powf(2.4) }
}

/// Branchless minimax `atan(x)` for `x >= 0.0` (max abs error < 2e-6 over [0, +inf)).
#[inline(always)]
fn fast_atan_pos(x: f32) -> f32 {
    let swap = x > 1.0;
    let t = if swap { 1.0 / x } else { x };
    let u = t * t;
    let p = t * (0.999_977_26
        + u * (-0.332_623_47
            + u * (0.193_543_46
                + u * (-0.116_432_87 + u * (0.052_653_32 - 0.011_721_20 * u)))));
    if swap { std::f32::consts::FRAC_PI_2 - p } else { p }
}

impl Material {
    /// Tangent-space normals (OpenGL convention: +Y up) from height in metres.
    pub fn normals(&self) -> Vec<[f32; 3]> {
        let n = self.n;
        if n == 0 {
            return Vec::new();
        }
        let two_texel = 2.0 * (self.size_m / n as f32);
        let d = &self.height.d;
        let mut out = vec![[0.0f32; 3]; n * n];
        par_rows(&mut out, n, |y, row| {
            let ym = if y == 0 { n - 1 } else { y - 1 };
            let yp = if y + 1 == n { 0 } else { y + 1 };
            let cur = &d[y * n..][..n];
            let prev = &d[ym * n..][..n];
            let next = &d[yp * n..][..n];
            if n == 1 {
                row[0] = [0.0, 0.0, 1.0];
                return;
            }
            let normal = |dx_h: f32, dy_h: f32| -> [f32; 3] {
                let dx = dx_h / two_texel;
                let dy = dy_h / two_texel;
                let l = (dx * dx + dy * dy + 1.0).sqrt();
                [-dx / l, -dy / l, 1.0 / l]
            };
            row[0] = normal(cur[1] - cur[n - 1], prev[0] - next[0]);
            for x in 1..n - 1 {
                row[x] = normal(cur[x + 1] - cur[x - 1], prev[x] - next[x]);
            }
            row[n - 1] = normal(cur[0] - cur[n - 2], prev[n - 1] - next[n - 1]);
        });
        out
    }

    /// Ambient occlusion estimate from height (horizon-ish, 8 directions, 3 radii).
    pub fn ao(&self) -> Field {
        let n = self.n;
        if n == 0 {
            return Field { n: 0, d: Vec::new() };
        }
        let texel = self.size_m / n as f32;
        let d = &self.height.d;
        let radii = [2.0f32, 6.0, 16.0];
        let inv_r = radii.map(|r| 1.0 / (r * texel));
        let axis_r: [i32; 3] = [2, 6, 16];
        // 4 diagonal directions: constant (ox, oy, w00, w10, w01, w11) per (dir, radius).
        let s = std::f32::consts::FRAC_1_SQRT_2;
        let diag_cs: [(f32, f32); 4] = [(s, s), (-s, s), (-s, -s), (s, -s)];
        let mut diag = [[(0i32, 0i32, 0.0f32, 0.0f32, 0.0f32, 0.0f32); 3]; 4];
        for (di, &(c, sn)) in diag_cs.iter().enumerate() {
            for (ri, &r) in radii.iter().enumerate() {
                let (dx, dy) = (c * r, sn * r);
                let (x0, y0) = (dx.floor(), dy.floor());
                let (fx, fy) = (dx - x0, dy - y0);
                diag[di][ri] = (x0 as i32, y0 as i32, (1.0 - fx) * (1.0 - fy), fx * (1.0 - fy), (1.0 - fx) * fy, fx * fy);
            }
        }
        let ni = n as i32;
        let wrap = |v: i32| v.rem_euclid(ni) as usize;
        let norm_scale = 1.0 / (8.0 * std::f32::consts::FRAC_PI_2);
        let margin = 16usize;

        let mut out = vec![0.0f32; n * n];
        par_rows(&mut out, n, |y, row| {
            let yi = y as i32;
            let cur = &d[y * n..][..n];
            let py2 = &d[wrap(yi + 2) * n..][..n];
            let py6 = &d[wrap(yi + 6) * n..][..n];
            let py16 = &d[wrap(yi + 16) * n..][..n];
            let ny2 = &d[wrap(yi - 2) * n..][..n];
            let ny6 = &d[wrap(yi - 6) * n..][..n];
            let ny16 = &d[wrap(yi - 16) * n..][..n];
            let ax_rows = [[py2, py6, py16], [ny2, ny6, ny16]];

            let mut dg_rows = [[(cur, cur); 3]; 4];
            for di in 0..4 {
                for ri in 0..3 {
                    let oy = diag[di][ri].1;
                    dg_rows[di][ri] = (&d[wrap(yi + oy) * n..][..n], &d[wrap(yi + oy + 1) * n..][..n]);
                }
            }

            let eval_wrap = |x: usize| -> f32 {
                let xi = x as i32;
                let h0 = cur[x];
                let mut occ = 0.0f32;
                for sign in [1, -1] {
                    let mut best = 0.0f32;
                    for ri in 0..3 {
                        let hh = cur[wrap(xi + sign * axis_r[ri])];
                        best = best.max((hh - h0) * inv_r[ri]);
                    }
                    occ += fast_atan_pos(best);
                }
                for side in 0..2 {
                    let mut best = 0.0f32;
                    for ri in 0..3 {
                        let hh = ax_rows[side][ri][x];
                        best = best.max((hh - h0) * inv_r[ri]);
                    }
                    occ += fast_atan_pos(best);
                }
                for di in 0..4 {
                    let mut best = 0.0f32;
                    for ri in 0..3 {
                        let (ox, _, w00, w10, w01, w11) = diag[di][ri];
                        let x0 = wrap(xi + ox);
                        let x1 = if x0 + 1 == n { 0 } else { x0 + 1 };
                        let (r0, r1) = dg_rows[di][ri];
                        let hh = r0[x0] * w00 + r0[x1] * w10 + r1[x0] * w01 + r1[x1] * w11;
                        best = best.max((hh - h0) * inv_r[ri]);
                    }
                    occ += fast_atan_pos(best);
                }
                (1.0 - occ * norm_scale).clamp(0.0, 1.0)
            };

            if n <= margin * 2 {
                for (x, v) in row.iter_mut().enumerate() {
                    *v = eval_wrap(x);
                }
                return;
            }
            for x in 0..margin {
                row[x] = eval_wrap(x);
            }
            for x in n - margin..n {
                row[x] = eval_wrap(x);
            }

            // Pre-sliced interior windows: zero bounds checks, auto-vectorizable across lanes.
            let w = n - 2 * margin;
            let dst = &mut row[margin..n - margin];
            let c0 = &cur[margin..n - margin];
            let px2 = &cur[margin + 2..][..w];
            let px6 = &cur[margin + 6..][..w];
            let px16 = &cur[margin + 16..][..w];
            let nx2 = &cur[margin - 2..][..w];
            let nx6 = &cur[margin - 6..][..w];
            let nx16 = &cur[margin - 16..][..w];
            let py2i = &py2[margin..][..w];
            let py6i = &py6[margin..][..w];
            let py16i = &py16[margin..][..w];
            let ny2i = &ny2[margin..][..w];
            let ny6i = &ny6[margin..][..w];
            let ny16i = &ny16[margin..][..w];
            let slice_d = |di: usize, ri: usize| {
                let s0 = (margin as isize + diag[di][ri].0 as isize) as usize;
                let (r0, r1) = dg_rows[di][ri];
                (&r0[s0..][..w + 1], &r1[s0..][..w + 1])
            };
            let (d00_0, d00_1) = slice_d(0, 0);
            let (d01_0, d01_1) = slice_d(0, 1);
            let (d02_0, d02_1) = slice_d(0, 2);
            let (d10_0, d10_1) = slice_d(1, 0);
            let (d11_0, d11_1) = slice_d(1, 1);
            let (d12_0, d12_1) = slice_d(1, 2);
            let (d20_0, d20_1) = slice_d(2, 0);
            let (d21_0, d21_1) = slice_d(2, 1);
            let (d22_0, d22_1) = slice_d(2, 2);
            let (d30_0, d30_1) = slice_d(3, 0);
            let (d31_0, d31_1) = slice_d(3, 1);
            let (d32_0, d32_1) = slice_d(3, 2);

            let bil = |r0: &[f32], r1: &[f32], i: usize, wt: (i32, i32, f32, f32, f32, f32)| -> f32 {
                r0[i] * wt.2 + r0[i + 1] * wt.3 + r1[i] * wt.4 + r1[i + 1] * wt.5
            };
            let (ir0, ir1, ir2) = (inv_r[0], inv_r[1], inv_r[2]);
            for i in 0..w {
                let h0 = c0[i];
                let mut occ = fast_atan_pos(
                    ((px2[i] - h0) * ir0).max(0.0).max((px6[i] - h0) * ir1).max((px16[i] - h0) * ir2),
                );
                occ += fast_atan_pos(
                    ((nx2[i] - h0) * ir0).max(0.0).max((nx6[i] - h0) * ir1).max((nx16[i] - h0) * ir2),
                );
                occ += fast_atan_pos(
                    ((py2i[i] - h0) * ir0).max(0.0).max((py6i[i] - h0) * ir1).max((py16i[i] - h0) * ir2),
                );
                occ += fast_atan_pos(
                    ((ny2i[i] - h0) * ir0).max(0.0).max((ny6i[i] - h0) * ir1).max((ny16i[i] - h0) * ir2),
                );
                occ += fast_atan_pos(
                    ((bil(d00_0, d00_1, i, diag[0][0]) - h0) * ir0)
                        .max(0.0)
                        .max((bil(d01_0, d01_1, i, diag[0][1]) - h0) * ir1)
                        .max((bil(d02_0, d02_1, i, diag[0][2]) - h0) * ir2),
                );
                occ += fast_atan_pos(
                    ((bil(d10_0, d10_1, i, diag[1][0]) - h0) * ir0)
                        .max(0.0)
                        .max((bil(d11_0, d11_1, i, diag[1][1]) - h0) * ir1)
                        .max((bil(d12_0, d12_1, i, diag[1][2]) - h0) * ir2),
                );
                occ += fast_atan_pos(
                    ((bil(d20_0, d20_1, i, diag[2][0]) - h0) * ir0)
                        .max(0.0)
                        .max((bil(d21_0, d21_1, i, diag[2][1]) - h0) * ir1)
                        .max((bil(d22_0, d22_1, i, diag[2][2]) - h0) * ir2),
                );
                occ += fast_atan_pos(
                    ((bil(d30_0, d30_1, i, diag[3][0]) - h0) * ir0)
                        .max(0.0)
                        .max((bil(d31_0, d31_1, i, diag[3][1]) - h0) * ir1)
                        .max((bil(d32_0, d32_1, i, diag[3][2]) - h0) * ir2),
                );
                dst[i] = (1.0 - occ * norm_scale).clamp(0.0, 1.0);
            }
        });
        Field { n, d: out }
    }

    /// Write `<stem>_diff`, `_nor_gl`, `_rough`, `_disp` PNGs (Poly Haven naming).
    pub fn write(&self, dir: &Path, stem: &str) -> std::io::Result<()> {
        std::fs::create_dir_all(dir)?;
        let n = self.n as u32;
        let diff = image::RgbImage::from_fn(n, n, |x, y| {
            let c = self.albedo[(y * n + x) as usize];
            image::Rgb([0, 1, 2].map(|i| (to_srgb(c[i]) * 255.0 + 0.5) as u8))
        });
        let nor = self.normals();
        let nimg = image::RgbImage::from_fn(n, n, |x, y| {
            let v = nor[(y * n + x) as usize];
            image::Rgb([0, 1, 2].map(|i| ((v[i] * 0.5 + 0.5) * 255.0 + 0.5) as u8))
        });
        let rough = image::GrayImage::from_fn(n, n, |x, y| image::Luma([(self.rough.d[(y * n + x) as usize].clamp(0.0, 1.0) * 255.0 + 0.5) as u8]));
        let hn = self.height.normalized();
        let disp = image::ImageBuffer::<image::Luma<u16>, Vec<u16>>::from_fn(n, n, |x, y| image::Luma([(hn.d[(y * n + x) as usize] * 65535.0) as u16]));
        let k = if n >= 1000 { format!("{}k", n / 1024) } else { format!("{n}") };
        let err = |e: image::ImageError| std::io::Error::other(e.to_string());
        diff.save(dir.join(format!("{stem}_diff_{k}.png"))).map_err(err)?;
        nimg.save(dir.join(format!("{stem}_nor_gl_{k}.png"))).map_err(err)?;
        rough.save(dir.join(format!("{stem}_rough_{k}.png"))).map_err(err)?;
        disp.save(dir.join(format!("{stem}_disp_{k}.png"))).map_err(err)?;
        Ok(())
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn normals_ref(m: &Material) -> Vec<[f32; 3]> {
        let n = m.n;
        let texel = m.size_m / n as f32;
        let h = &m.height;
        let mut out = vec![[0.0f32; 3]; n * n];
        par_rows(&mut out, n, |y, row| {
            for (x, o) in row.iter_mut().enumerate() {
                let (xi, yi) = (x as i32, y as i32);
                let dx = (h.at(xi + 1, yi) - h.at(xi - 1, yi)) / (2.0 * texel);
                let dy = (h.at(xi, yi - 1) - h.at(xi, yi + 1)) / (2.0 * texel);
                let l = (dx * dx + dy * dy + 1.0).sqrt();
                *o = [-dx / l, -dy / l, 1.0 / l];
            }
        });
        out
    }

    fn ao_ref(m: &Material) -> Field {
        let n = m.n;
        let texel = m.size_m / n as f32;
        let h = &m.height;
        Field::from_fn(n, |x, y| {
            let h0 = h.at(x as i32, y as i32);
            let mut occ = 0.0;
            for k in 0..8 {
                let a = k as f32 * std::f32::consts::TAU / 8.0;
                let (c, s) = (a.cos(), a.sin());
                let mut best: f32 = 0.0;
                for r in [2.0f32, 6.0, 16.0] {
                    let hh = h.sample(x as f32 + c * r, y as f32 + s * r);
                    best = best.max((hh - h0) / (r * texel));
                }
                occ += best.atan() / std::f32::consts::FRAC_PI_2;
            }
            (1.0 - occ / 8.0).clamp(0.0, 1.0)
        })
    }

    fn sample_mat(n: usize) -> Material {
        let nf = n as f32;
        let h = Field::from_fn(n, |x, y| {
            let (u, v) = (x as f32 / nf * std::f32::consts::TAU, y as f32 / nf * std::f32::consts::TAU);
            0.03 * (u * 3.0).sin() * (v * 2.0).cos() + 0.015 * ((u * 7.0 + v * 5.0).sin())
        });
        Material { n, size_m: 1.5, albedo: Vec::new(), height: h, rough: Field::new(1, 0.5) }
    }

    #[test]
    fn ao_and_normals_match_reference() {
        for n in [1, 16, 32, 33, 96] {
            let m = sample_mat(n);
            let nr = normals_ref(&m);
            let nf = m.normals();
            assert_eq!(nr, nf, "n={n} normals must be bit-exact");

            let ar = ao_ref(&m);
            let af = m.ao();
            let max_a = ar.d.iter().zip(&af.d).map(|(a, b)| (a - b).abs()).fold(0.0f32, f32::max);
            assert!(max_a < 1e-5, "n={n} ao max_diff={max_a}");
        }
    }

    #[test]
    #[ignore]
    fn bench_material_ao_and_normals() {
        use std::hint::black_box;
        use std::time::Instant;
        let m = sample_mat(1024);
        let (mut ar_ms, mut af_ms, mut nr_ms, mut nf_ms) = (f64::MAX, f64::MAX, f64::MAX, f64::MAX);
        for _ in 0..5 {
            let t = Instant::now();
            black_box(ao_ref(&m));
            ar_ms = ar_ms.min(t.elapsed().as_secs_f64() * 1e3);
            let t = Instant::now();
            black_box(m.ao());
            af_ms = af_ms.min(t.elapsed().as_secs_f64() * 1e3);

            let t = Instant::now();
            black_box(normals_ref(&m));
            nr_ms = nr_ms.min(t.elapsed().as_secs_f64() * 1e3);
            let t = Instant::now();
            black_box(m.normals());
            nf_ms = nf_ms.min(t.elapsed().as_secs_f64() * 1e3);
        }
        println!(
            "ao (1024^2): {ar_ms:.2} ms -> {af_ms:.2} ms ({:.2}x) | normals (1024^2): {nr_ms:.2} ms -> {nf_ms:.2} ms ({:.2}x)",
            ar_ms / af_ms,
            nr_ms / nf_ms
        );
    }
}
