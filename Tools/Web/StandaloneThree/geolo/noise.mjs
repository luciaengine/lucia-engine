// Adapted from GeoloJS, Max Liebscher 2026 (MIT), revision d38f4ffe. See THIRD_PARTY_NOTICES.md.
const clamp = (v, a, b) => Math.max(a, Math.min(b, v));
const mix = (a, b, t) => a + (b - a) * t;

export const smin = (a, b, k) => {
  if (k <= 0) return Math.min(a, b);
  const h = clamp(0.5 + 0.5 * (b - a) / k, 0, 1);
  return mix(b, a, h) - k * h * (1 - h);
};
export const smax = (a, b, k) => -smin(-a, -b, k);
export { clamp, mix };

// ---------------------------------------------------------------------------
// Deterministic noise (integer hash, no Math.sin lattice).

// Preserve the upstream signed lattice for V9 plans. The rock generator
// remaps signed integers to [0,1) before centring the octave sum at zero.
export function createRockNoise(seed) { return noiseLattice(seed, .5); }

function noiseLattice(seed, offset) {
  const S = (Math.floor(seed) || 1) >>> 0;
  function hash3i(x, y, z) {
    let h = (x * 374761393 + y * 668265263 + z * 2147483647 + S * 144665) >>> 0;
    h = Math.imul(h ^ (h >>> 13), 1274126177) >>> 0;
    h ^= h >>> 16;
    return h / 4294967296 + offset;
  }
  const fade = t => t * t * (3 - 2 * t);
  function value3(x, y, z) {
    const ix = Math.floor(x), iy = Math.floor(y), iz = Math.floor(z);
    const fx = fade(x - ix), fy = fade(y - iy), fz = fade(z - iz);
    const jx=ix+1,jy=iy+1,jz=iz+1;
    return mix(
      mix(mix(hash3i(ix,iy,iz),hash3i(jx,iy,iz),fx),mix(hash3i(ix,jy,iz),hash3i(jx,jy,iz),fx),fy),
      mix(mix(hash3i(ix,iy,jz),hash3i(jx,iy,jz),fx),mix(hash3i(ix,jy,jz),hash3i(jx,jy,jz),fx),fy),
      fz
    );
  }
  const value2 = (x, z) => value3(x, 77.7, z);
  function fbm3(x, y, z, octaves = 4, lacunarity = 2.03, gain = 0.5) {
    let sum = 0, amp = 0.5, fx = x, fy = y, fz = z, norm = 0;
    for (let o = 0; o < octaves; o += 1) {
      sum += (value3(fx, fy, fz) - 0.5) * 2 * amp;
      norm += amp; amp *= gain;
      fx = fx * lacunarity + 13.1; fy = fy * lacunarity + 7.7; fz = fz * lacunarity + 3.9;
    }
    return sum / norm;
  }
  const fbm2 = (x, z, octaves = 4) => fbm3(x, 31.7, z, octaves);
  // Worley: F1/F2 and cell value for blocks and joints.
  function worley2(x, z) {
    const ix = Math.floor(x), iz = Math.floor(z);
    let f1 = 1e9, f2 = 1e9, id = 0;
    for (let dz = -1; dz <= 1; dz += 1) for (let dx = -1; dx <= 1; dx += 1) {
      const cx = ix + dx, cz = iz + dz;
      const px = cx + hash3i(cx, 11, cz), pz = cz + hash3i(cx, 47, cz);
      const d = Math.hypot(px - x, pz - z);
      if (d < f1) { f2 = f1; f1 = d; id = hash3i(cx, 91, cz); } else if (d < f2) f2 = d;
    }
    return { f1, f2, id };
  }
  function worley3(x, y, z) {
    const ix = Math.floor(x), iy = Math.floor(y), iz = Math.floor(z);
    let f1 = 1e9, f2 = 1e9, id = 0;
    for (let dz = -1; dz <= 1; dz += 1) for (let dy = -1; dy <= 1; dy += 1) for (let dx = -1; dx <= 1; dx += 1) {
      const cx = ix + dx, cy = iy + dy, cz = iz + dz;
      const px = cx + hash3i(cx, cy, cz), py = cy + hash3i(cx + 7, cy, cz), pz = cz + hash3i(cx, cy, cz + 7);
      const ddx = px - x, ddy = py - y, ddz = pz - z;
      const d = Math.sqrt(ddx * ddx + ddy * ddy + ddz * ddz);
      if (d < f1) { f2 = f1; f1 = d; id = hash3i(cx + 3, cy + 5, cz + 9); } else if (d < f2) f2 = d;
    }
    return { f1, f2, id };
  }
  const random = (() => {
    let state = ((S * 2654435761) >>> 0) || 1;
    return () => {
      state ^= state << 13; state >>>= 0;
      state ^= state >>> 17;
      state ^= state << 5; state >>>= 0;
      return state / 4294967296;
    };
  })();
  return { hash3i, value3, value2, fbm3, fbm2, worley2, worley3, random };
}
export function stream(seed,id,channel) {
  let s=2166136261
  for(const c of JSON.stringify([seed,id,channel])) s=Math.imul(s^c.charCodeAt(0),16777619)
  return () => {
    s=(s+0x6d2b79f5)|0
    let t=Math.imul(s^(s>>>15),1|s)
    t^=t+Math.imul(t^(t>>>7),61|t)
    return ((t^(t>>>14))>>>0)/4294967296
  }
}
