// Slate and schist: tilted plates broken off at different depths, joints across them and a ragged top, standing along a line.
// The surface is open at the back and below, where it meets a slope or a wall.
import {TIERS} from './formations/shell.js'

const fr = (x) => x - Math.floor(x);

// Hash and value noise of one seed
function randomness(seed) {
const h1 = (a, b = 0, c = 0) => fr(Math.sin(a * 127.1 + b * 311.7 + c * 74.7 + seed * 12.9898) * 43758.5453);
function noise(x, y) {
  const i = Math.floor(x), j = Math.floor(y), u = x - i, v = y - j, f = u * u * (3 - 2 * u), g = v * v * (3 - 2 * v);
  return (h1(i, j) * (1 - f) + h1(i + 1, j) * f) * (1 - g) + (h1(i, j + 1) * (1 - f) + h1(i + 1, j + 1) * f) * g;
}
return { h1, noise };
}

const dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2], unit = (a) => { const l = Math.hypot(...a); return a.map((v) => v / l); };

// How far the end of plate k stands out at place w along the bed, 0 to 1: bundles of plates share their depth, joints cut single ones
const reach = (h1, noise, k, w, joint) => {
  const cell = Math.floor(w / ((0.35 + h1(k, 2) * 1.1) * joint) + h1(k, 3) * 7);
  return 0.62 * noise(k * 0.27 + 40, Math.floor(w / (0.9 * joint) + h1(Math.floor(k / 5), 8) * 3) * 0.7 + (w / joint) * 0.12) + 0.38 * h1(k, cell, 4);
};

// Works in plan axes: x and y on the ground, z up. The open side lies to the right of the path.
function build({ path, foot, top, out, sheer, grid, thick, beds, rough, joint, seed }) {
  const { h1, noise } = randomness(seed);
  const N = unit(beds), across = Math.hypot(N[0], N[1]), strike = across > 1e-6 ? [N[1] / across, -N[0] / across, 0] : [1, 0, 0], at = [0];
  for (let i = 1; i < path.length; i++) at.push(at[i - 1] + Math.hypot(path[i][0] - path[i - 1][0], path[i][1] - path[i - 1][1]));
  const L = at.at(-1), m = Math.max(3, Math.round(L / grid)), dir = path.slice(1).map((p, i) => { const l = at[i + 1] - at[i]; return [(p[0] - path[i][0]) / l, (p[1] - path[i][1]) / l]; });
  const columns = [];
  const columnCount=Math.max(3,Math.round(at.at(-1)/grid));
  if(!Number.isSafeInteger(columnCount)||columnCount>4096)throw RangeError('path and step must produce at most 4096 columns');
  for (let i = 0; i <= m; i++) {
    const s = (i / m) * L; let k = 0; while (k < dir.length - 1 && at[k + 1] < s) k++;
    const f = s - at[k], x = path[k][0] + dir[k][0] * f, y = path[k][1] + dir[k][1] * f;
    // directions of neighbouring pieces run into each other, so that corners are not torn open
    let u = dir[k]; const near = Math.min(0.9, (at[k + 1] - at[k]) / 2), e = at[k + 1] - s;
    if (e < near && dir[k + 1]) { const g = 0.5 * (1 - e / near); u = [u[0] * (1 - g) + dir[k + 1][0] * g, u[1] * (1 - g) + dir[k + 1][1] * g]; } else if (f < near && k) { const g = 0.5 * (1 - f / near); u = [u[0] * (1 - g) + dir[k - 1][0] * g, u[1] * (1 - g) + dir[k - 1][1] * g]; }
    const l = Math.hypot(...u), n = [u[1] / l, -u[0] / l], end = Math.min(1, (Math.min(s, L - s) + 0.02) / Math.min(0.9, L * 0.3)) ** 0.6; // both ends run into the wall
    columns.push({ x, y, n, end, out: out(s) * end, z0: foot(s, x, y, n), z1: top(s, x, y) });
  }
  // Every column is cut where the bedding planes pass, with two points per plane: the end of the lower plate and the start of the upper one
  const dip = [strike[1] * N[2] - strike[2] * N[1], strike[2] * N[0] - strike[0] * N[2], strike[0] * N[1] - strike[1] * N[0]], T = thick;
  const lift = (c) => c.x * N[0] + c.y * N[1] + (noise(c.x * 0.4 + 9, c.y * 0.4) - 0.5) * 0.9, plane = (k) => T * (k + (h1(k, 21) - 0.5) * 0.75);
  let low = Infinity, high = -Infinity;
  for (const c of columns) { c.z1 = c.z0 + Math.max(0.15, (c.z1 - c.z0) * (0.62 + 0.38 * c.end) * (0.86 + 0.28 * noise(c.x * 0.9, c.y * 0.9 + 5))); c.b = lift(c); c.z1 = Math.max(c.z0 + 0.15, c.z1 + (h1(Math.floor((c.b + c.z1 * N[2]) / T / 2), 31) - 0.5) * Math.min(0.5, 0.3 * (c.z1 - c.z0))); low = Math.min(low, c.b + c.z0 * N[2]); high = Math.max(high, c.b + c.z1 * N[2]); }
  const k0 = Math.floor(low / T) - 1, k1 = Math.ceil(high / T) + 1, back = [0, 0.18, 0.45, 0.85, 1.35], ledges = [], cracks = [], pos = [];
  const intervals=k1-k0;
  if(!Number.isSafeInteger(k0)||!Number.isSafeInteger(k1)||intervals>4096)throw RangeError('foot and top must span at most 4096 plate intervals');
  if(m*intervals>1000000)throw RangeError('path and plate schedule must stay within 1000000 column/plate intersections');
  const point = (c, z, k, tip) => {
    const t = (z - c.z0) / (c.z1 - c.z0), lean = c.out * (sheer ? 1 - 0.3 * t * t : 1 - 0.62 * t ** 1.5), w = c.x * dip[0] + c.y * dip[1] + z * dip[2] + 0.6 * (c.x * strike[0] + c.y * strike[1]);
    const d = lean + (reach(h1, noise, k, w, joint) - 0.5 + tip * 0.14) * rough * 1.5 * c.end; return [c.x + c.n[0] * d, c.y + c.n[1] * d, z, d];
  };
  const net = columns.map((c, i) => {
    const line = [], cut = (k) => Math.max(c.z0, Math.min(c.z1, (plane(k) - c.b) / N[2]));
    let top = null;
    for (let k = k0; k < k1; k++) {
      const a = cut(k), e = cut(k + 1), q = point(c, a, k, 0), r = point(c, e, k, 1); line.push(q, r);
      if (e >= c.z1 && !top) top = r;
      if (e - a > 0.06 && a > c.z0 + 0.2 && i % 2) cracks.push([...point(c, a, k, 0).slice(0, 3), c.n, i]);
    }
    const shelf = back.map((o, j) => { const d = (top ?? line.at(-1))[3] - o, z = c.z1 - (j ? 0.02 + 0.05 * j ** 1.6 - noise(c.x * 2 + j, c.y * 2) * 0.16 : 0); return [c.x + c.n[0] * d, c.y + c.n[1] * d, z]; });
    ledges.push([...shelf[1], c.n, i], [...shelf[2], c.n, i]);
    return [line, shelf];
  });
  const plates = [], quad = (a, b, c, d, plate) => { // skips what the foot and the top cut away
    if (Math.abs(a[2] - d[2]) + Math.abs(b[2] - c[2]) < 1e-4 && Math.hypot(a[0] - d[0], a[1] - d[1]) + Math.hypot(b[0] - c[0], b[1] - c[1]) < 1e-4) return;
    pos.push(a[0], a[1], a[2], b[0], b[1], b[2], c[0], c[1], c[2], a[0], a[1], a[2], c[0], c[1], c[2], d[0], d[1], d[2]); plates.push(plate);
  };
  for (let i = 0; i < m; i++) {
    const [A, sa] = net[i], [B, sb] = net[i + 1], ca = columns[i], cb = columns[i + 1];
    for (let j = 0; j + 1 < A.length; j++) {
      const flat = (z, L) => L[j][2] === z && L[j + 1][2] === z; // whole strip below the foot or above the top
      if ((flat(ca.z0, A) && flat(cb.z0, B)) || (flat(ca.z1, A) && flat(cb.z1, B))) continue;
      quad(A[j], B[j], B[j + 1], A[j + 1], k0 + (j >> 1));
    }
    for (let j = 0; j + 1 < sa.length; j++) quad(sa[j], sb[j], sb[j + 1], sa[j + 1], Math.floor((ca.b + ca.z1 * N[2]) / T));
  }
  return { pos, plates, ledges, cracks, h1 };
}

const DETAIL = { near: [0.16, 0.13], mid: [0.3, 0.24], far: [0.6, 0.48] };
const number = (v) => typeof v === 'function' || Number.isFinite(v);
const call = (v, name) => (...a) => { const r = typeof v === 'function' ? v(...a) : v; if (!Number.isFinite(r) || !Number.isFinite(Math.fround(r))) throw new RangeError(name + ' must return a finite Float32 value'); return r; };
// Grey, violet grey and brown grey beds
const TINTS = [[0.150, 0.150, 0.158], [0.160, 0.132, 0.140], [0.185, 0.160, 0.128], [0.115, 0.118, 0.125]];

// path runs in XZ, the open side lies to its right seen from above. foot and top are heights, out is how far the rock
// stands out from the path. Each may be a number or a function of the distance s along the path; foot and top also get x and z.
export function slateFace({ path, foot = 0, top = 2, out = 0.8, sheer = false, dip = [0.35, 0.86, 0.25], rough = 0.4, joint = 1, lod = 'near', step, plate, seed = 42, id = 'slate' } = {}) {
  if (!Array.isArray(path) || path.length < 2 || !path.every((p) => p?.length === 2 && p.every(Number.isFinite))) throw new RangeError('A slate face needs a path of XZ points');
  if (path.some((p, i) => i && Math.hypot(p[0] - path[i - 1][0], p[1] - path[i - 1][1]) < 1e-6)) throw new RangeError('Repeated point in the path');
  if (!TIERS.includes(lod)) throw new RangeError('Unknown tier ' + lod);
  if (![foot, top, out].every(number)) throw new RangeError('foot, top and out are numbers or functions');
  if (dip?.length !== 3 || !dip.every(Number.isFinite) || !(dip[1] / Math.hypot(...dip) >= 0.2)) throw new RangeError('dip is the upward normal of the bedding');
  if (!(rough >= 0 && rough <= 1) || !Number.isFinite(seed)) throw new RangeError('Invalid roughness or seed');
  const grid = step ?? DETAIL[lod][0], thick = plate ?? DETAIL[lod][1];
  if (![grid, thick, joint].every((v) => Number.isFinite(v) && v > 0)) throw new RangeError('step, plate and joint must be finite and positive');
  const f = call(foot, 'foot'), t = call(top, 'top'), o = call(out, 'out');
  const raw = build({
    path: path.map(([x, z]) => [x, -z]), sheer, grid, thick, rough, joint, seed, beds: [dip[0], -dip[2], dip[1]],
    foot: (s, x, y, n) => f(s, x, -y, [n[0], -n[1]]), top: (s, x, y) => t(s, x, -y), out: o,
  });
  const n = raw.pos.length, positions = new Float32Array(n), normals = new Float32Array(n), colors = new Float32Array(n);
  for (let i = 0; i < n; i += 3) { positions[i] = raw.pos[i]; positions[i + 1] = raw.pos[i + 2]; positions[i + 2] = -raw.pos[i + 1]; }
  if(!positions.every(Number.isFinite))throw RangeError('foot, top and out must produce finite Float32 geometry');
  for (let i = 0; i < n; i += 9) { // three corners of its own per face keep the broken edges sharp
    const [a, b, c] = [0, 3, 6].map((k) => positions.subarray(i + k, i + k + 3)), u = [b[0] - a[0], b[1] - a[1], b[2] - a[2]], v = [c[0] - a[0], c[1] - a[1], c[2] - a[2]];
    const m = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]], l = Math.hypot(...m) || 1;
    const k = raw.plates[Math.floor(i / 18)], tint = TINTS[Math.floor(raw.h1(Math.floor(k * thick / 0.5), 51) * TINTS.length)], g = 0.8 + 0.4 * raw.h1(k, 52);
    for (let j = 0; j < 9; j++) { normals[i + j] = m[j % 3] / l; colors[i + j] = tint[j % 3] * g; }
  }
  const spot = ([x, y, z, q]) => ({ position: [x, z, -y], normal: [q[0], 0, -q[1]] });
  const min = [Infinity, Infinity, Infinity], max = [-Infinity, -Infinity, -Infinity];
  for (let i = 0; i < n; i++) { min[i % 3] = Math.min(min[i % 3], positions[i]); max[i % 3] = Math.max(max[i % 3], positions[i]); }
  return {
    id, lod, seed, positions, normals, colors, indices: Uint32Array.from({ length: n / 3 }, (_, i) => i), triangles: n / 9, bounds: { min, max },
    ledges: raw.ledges.map(spot), cracks: raw.cracks.map(spot),
  };
}
