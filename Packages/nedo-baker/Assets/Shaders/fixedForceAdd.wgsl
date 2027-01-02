// NeDO.cpp / Apache-2.0. Two vec4<u32> per vertex, positive and negative.
// Separate signs make both the sum and overflow detection independent of order.
// The first w stores a touched-component mask plus an error bit.
fn atomic_add_vec3(vid: u32, g: vec3<f32>) {
  let base = vid * 8u;
  var mask = 0u;
  for (var k = 0u; k < 3u; k++) {
    if (g[k] == 0.0) { continue; }
    mask |= 1u << k;
    let scaled = round(abs(g[k]) * 65536.0);
    if (!(scaled < 4294967296.0)) {
      mask |= 8u;
      continue;
    }
    let addend = u32(scaled);
    let slot = base + k + select(0u, 4u, g[k] < 0.0);
    let prior = atomicAdd(&gradU32[slot], addend);
    if (prior > 0xffffffffu - addend) { mask |= 8u; }
  }
  if (mask != 0u) { atomicOr(&gradU32[base + 3u], mask); }
}
