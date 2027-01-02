// NeDO Web Sim 0.7.0 / Apache-2.0. See NOTICE.
// Shared by nnEncodeF16 and nnUpdateF16. The 8x16 workgroup covers 32
// vertices x 96 channels. Each thread accumulates two rows x 12 channels.
// Stage the complete input once (6 KiB). All vertex pairs reuse the same
// read-only weight rows, so no weight copies or barriers inside the K loop.
var<workgroup> sA: array<vec4<f16>, 768>;

struct M2x12H {
  a0: vec4<f16>, b0: vec4<f16>, c0: vec4<f16>,
  a1: vec4<f16>, b1: vec4<f16>, c1: vec4<f16>,
}

fn accumulate_row(acc: M2x12H, x: f16, y: f16, off: u32) -> M2x12H {
  let a = weights[off];
  let b = weights[off + 1u];
  let c = weights[off + 2u];
  return M2x12H(
    fma(vec4<f16>(x), a, acc.a0), fma(vec4<f16>(x), b, acc.b0), fma(vec4<f16>(x), c, acc.c0),
    fma(vec4<f16>(y), a, acc.a1), fma(vec4<f16>(y), b, acc.b1), fma(vec4<f16>(y), c, acc.c1)
  );
}

fn gemm_96x96(
  tx: u32, ty: u32, wVecBase: u32, inp: M2x12H,
  bA: vec4<f16>, bB: vec4<f16>, bC: vec4<f16>,
) -> M2x12H {
  let row = ty * 48u;
  let col = tx * 3u;
  let pos = row + col;
  sA[pos] = inp.a0;       sA[pos + 1u] = inp.b0;  sA[pos + 2u] = inp.c0;
  sA[pos + 24u] = inp.a1; sA[pos + 25u] = inp.b1; sA[pos + 26u] = inp.c1;
  workgroupBarrier();

  // Unroll eight inputs at a time, keeping the original FMA order.
  var acc = M2x12H(bA, bB, bC, bA, bB, bC);
  for (var k = 0u; k < 24u; k += 2u) {
    let off = wVecBase + k * 96u + col;
    let x = sA[row + k];
    let y = sA[row + 24u + k];
    acc = accumulate_row(acc, x.x, y.x, off);
    acc = accumulate_row(acc, x.y, y.y, off + 24u);
    acc = accumulate_row(acc, x.z, y.z, off + 48u);
    acc = accumulate_row(acc, x.w, y.w, off + 72u);
    let u = sA[row + k + 1u];
    let v = sA[row + 25u + k];
    acc = accumulate_row(acc, u.x, v.x, off + 96u);
    acc = accumulate_row(acc, u.y, v.y, off + 120u);
    acc = accumulate_row(acc, u.z, v.z, off + 144u);
    acc = accumulate_row(acc, u.w, v.w, off + 168u);
  }
  // All readers must finish before the next layer overwrites sA.
  workgroupBarrier();
  return acc;
}
