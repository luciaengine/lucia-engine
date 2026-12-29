// Adapted from github.com/xikhar/shadeland (MIT, Copyright 2026 Shikhar). See ../../Licenses/LICENSE.txt.
import { InstanceStream, Mesh, setState } from '../core/gl.js';
import { hash2, lerp, noise2, rng, TAU } from '../core/math.js';
import { HERO } from '../world/hero.js';

// Beach finds: shells, snails, starfish, pebbles, coconuts, driftwood, shell grit, and crumbs under two centimetres for
// whoever kneels down. Each is drawn as a painter would: soft cast shadow, hair-thin contour, then the object in three
// values, whose own markings (ribs, cords, veins, fibres) hold finer ones that appear as the eye comes closer.

/** Pixels per metre at a world point, or 0 when the ball of radius `r` around it is out of view. */
export function pixelsPerMetre({ generateAssets, camera: { eye, fwd, right, up, tanHalf, aspect, near }, targets }, x, y, z, r) {
  if (generateAssets) return 80;
  x -= eye[0];
  y -= eye[1];
  z -= eye[2];
  const ahead = x * fwd[0] + y * fwd[1] + z * fwd[2], tanX = tanHalf * aspect;
  if (ahead < near - r) return 0;
  if (Math.abs(x * right[0] + z * right[2]) - ahead * tanX > r * Math.hypot(1, tanX)) return 0;
  if (Math.abs(x * up[0] + y * up[1] + z * up[2]) - ahead * tanHalf > r * Math.hypot(1, tanHalf)) return 0;
  return targets.gbuffer.h / (2 * tanHalf * Math.max(ahead, near));
}

/** Triangle soup builder: smooth normals are welded across patch borders, each patch faces outward. */
class Shape {
  pos = [];
  uv = [];
  index = [];

  /** Grid patch; `fn(s, t)` with s, t in [0,1] returns [x, y, z, u, v]. `upward`: it faces the sky, like the hollow of a bowl. */
  patch(nu, nv, fn, upward = false) {
    const base = this.pos.length / 3, first = this.index.length;
    for (let j = 0; j <= nv; j++)
      for (let i = 0; i <= nu; i++) {
        const [x, y, z, u = 0, v = 0] = fn(i / nu, j / nv);
        this.pos.push(x, y, z);
        this.uv.push(u, v);
      }
    for (let j = 0; j < nv; j++)
      for (let i = 0; i < nu; i++) {
        const a = base + j * (nu + 1) + i, b = a + 1, c = a + nu + 1, d = c + 1;
        this.index.push(a, b, c, b, d, c);
      }
    // Patches that close in a point or line leave empty triangles there.
    const full = [];
    for (let k = first; k < this.index.length; k += 3) if (Math.hypot(...this.faceNormal(k)) > 1e-9) full.push(this.index[k], this.index[k + 1], this.index[k + 2]);
    this.index.length = first;
    this.index.push(...full);
    this.faceOutward(base, first, upward);
    return this;
  }

  faceNormal(k) {
    const { pos, index } = this;
    const a = index[k] * 3, b = index[k + 1] * 3, c = index[k + 2] * 3;
    const ux = pos[b] - pos[a], uy = pos[b + 1] - pos[a + 1], uz = pos[b + 2] - pos[a + 2];
    const vx = pos[c] - pos[a], vy = pos[c + 1] - pos[a + 1], vz = pos[c + 2] - pos[a + 2];
    return [uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx];
  }

  faceOutward(base, first, upward) {
    const { pos, index } = this, n = pos.length / 3 - base, mid = [0, 0, 0];
    for (let i = base * 3; i < pos.length; i++) mid[i % 3] += pos[i] / n;
    let flux = 0;
    for (let k = first; k < index.length; k += 3) {
      const f = this.faceNormal(k), a = index[k] * 3;
      flux += upward ? f[1] : f[0] * (pos[a] - mid[0]) + f[1] * (pos[a + 1] - mid[1]) + f[2] * (pos[a + 2] - mid[2]);
    }
    if (flux < 0) for (let k = first; k < index.length; k += 3) [index[k], index[k + 1]] = [index[k + 1], index[k]];
  }

  normals() {
    const { pos, index } = this, sums = new Map(), out = new Float32Array(pos.length);
    const key = (i) => `${Math.round(pos[i] * 4096)},${Math.round(pos[i + 1] * 4096)},${Math.round(pos[i + 2] * 4096)}`;
    for (let k = 0; k < index.length; k += 3) {
      const f = this.faceNormal(k);
      for (let c = 0; c < 3; c++) {
        const id = key(index[k + c] * 3), s = sums.get(id) || [0, 0, 0];
        for (let a = 0; a < 3; a++) s[a] += f[a];
        sums.set(id, s);
      }
    }
    for (let i = 0; i < pos.length; i += 3) {
      const s = sums.get(key(i)) || [0, 1, 0], l = Math.hypot(...s) || 1;
      for (let a = 0; a < 3; a++) out[i + a] = s[a] / l;
    }
    return out;
  }

  /** Distance from the origin to the rim, seen from above, in `n` directions. */
  rim(n) {
    const { pos, index } = this;
    return Array.from({ length: n }, (_, i) => {
      const c = Math.cos((i / n) * TAU), s = Math.sin((i / n) * TAU);
      let r = 0;
      for (let k = 0; k < index.length; k++) {
        const a = index[k] * 3, b = index[k % 3 === 2 ? k - 2 : k + 1] * 3;
        const da = pos[a] * s - pos[a + 2] * c, db = pos[b] * s - pos[b + 2] * c;
        if (da * db > 0 || da === db) continue;
        const t = da / (da - db);
        r = Math.max(r, (pos[a] + (pos[b] - pos[a]) * t) * c + (pos[a + 2] + (pos[b + 2] - pos[a + 2]) * t) * s);
      }
      return r;
    });
  }

  /** Which way the contour leaves the shape at each vertex: square to the rim seen from above, or along the normals of tubes. */
  outward(normals) {
    if (this.limbs) return normals;
    const { pos } = this, n = 72, rim = this.rim(n), out = new Float32Array(pos.length);
    const at = (i) => {
      const a = (i / n) * TAU, r = rim[(i + n) % n];
      return [Math.cos(a) * r, Math.sin(a) * r];
    };
    for (let i = 0; i < pos.length; i += 3) {
      const k = Math.round((Math.atan2(pos[i + 2], pos[i]) / TAU) * n), a = at(k - 2), b = at(k + 2);
      const x = b[1] - a[1], z = a[0] - b[0], l = Math.hypot(x, z) || 1;
      out.set([x / l, 0.25, z / l], i);
    }
    return out;
  }

  mesh(gl) {
    const normals = this.normals();
    return new Mesh(gl, {
      attrs: [
        { loc: 0, size: 3, data: new Float32Array(this.pos) },
        { loc: 1, size: 3, data: normals },
        { loc: 2, size: 2, data: new Float32Array(this.uv) },
        { loc: 3, size: 3, data: this.outward(normals) },
      ],
      index: new Uint16Array(this.index),
    });
  }

  /** Flat fan with the outline seen from above, for cast shadows; the third component fades from 1 inside to 0 at the soft rim. */
  footprint(gl, n) {
    if (this.limbs) return this.ribbons(gl, n >> 1);
    const flat = [0, 0, 1], fan = [];
    this.rim(n).forEach((r, i) => {
      const c = Math.cos((i / n) * TAU), s = Math.sin((i / n) * TAU);
      flat.push(c * r * 0.94, s * r * 0.94, 1, c * (r * 1.04 + 0.05), s * (r * 1.04 + 0.05), 0);
      const a = 1 + i * 2, b = 1 + ((i + 1) % n) * 2;
      fan.push(0, a, b, a, a + 1, b, a + 1, b + 1, b);
    });
    return flatMesh(gl, flat, fan);
  }

  /** The same for branching shapes: one soft-edged ribbon per limb. Branches begin where they leave the shadow of the first limb. */
  ribbons(gl, n) {
    const flat = [], strips = [], [trunk] = this.limbs;
    const clear = ([x, , z]) => {
      let gap = 9;
      for (let i = 0; i <= 40; i++) {
        const [px, , pz] = trunk.at(i / 40);
        gap = Math.min(gap, Math.hypot(px - x, pz - z) - lerp(trunk.r0, trunk.r1, i / 40) * 0.8);
      }
      return Math.min(Math.max(gap / (trunk.r0 * 0.7), 0), 1);
    };
    for (const limb of this.limbs)
      for (let i = 0; i <= n; i++) {
        const { at, r0, r1 } = limb, t = i / n, c = at(t), b = at(Math.min(t + 0.02, 1)), a = at(Math.max(t - 0.02, 0)), base = flat.length / 3;
        const dx = b[0] - a[0], dz = b[2] - a[2], l = Math.hypot(dx, dz) || 1, r = r0 + (r1 - r0) * t, full = i % n ? (limb === trunk ? 1 : clear(c)) : 0;
        for (const [w, soft] of [[-r * 1.5, 0], [-r * 0.8, full], [r * 0.8, full], [r * 1.5, 0]]) flat.push(c[0] - (dz / l) * w, c[2] + (dx / l) * w, soft);
        if (i < n) for (let k = base; k < base + 3; k++) strips.push(k, k + 1, k + 4, k + 1, k + 5, k + 4);
      }
    return flatMesh(gl, flat, strips);
  }
}

const flatMesh = (gl, flat, index) => new Mesh(gl, { attrs: [{ loc: 0, size: 3, data: new Float32Array(flat) }], index: new Uint16Array(index) });

// Shapes are about one unit long, resting on y = 0; local +x is the growing direction (scallops open toward it).
// Each takes its number of segments, so small ones can be drawn with a simpler mesh.
const RIBS = 7;
/** Point of a scallop shell: u across the ribs (-1..1), r from the hinge to the rim. */
function fan(u, r) {
  const angle = u * 0.92, rib = Math.cos(u * RIBS * Math.PI);
  const l = r * (0.84 - 0.24 * Math.abs(u) ** 2.4) * (1 + 0.03 * rib * r ** 3);
  const dome = Math.max(Math.sin(Math.PI * r ** 0.62), 0) * (1 - Math.abs(u) ** 4) ** 0.6;
  return [Math.cos(angle) * l * 0.92 - 0.4, 0.02 + 0.23 * dome * (1 + 0.1 * rib * r), Math.sin(angle) * l * 0.92];
}
function scallop(nu, nv) {
  const s = new Shape().patch(nu, nv, (a, b) => {
    const u = a * 2 - 1, r = 0.04 + 0.96 * b;
    return [...fan(u, r), u, r];
  });
  // Hinge ears: a flat wing either side of the beak.
  for (const side of [-1, 1])
    s.patch(1, 1, (a, b) => [-0.41 + 0.2 * a, 0.06 - 0.04 * b, side * (0.02 + 0.16 * b * (1 - 0.1 * a)), side, 0.7]);
  return s;
}

const INSIDE = 2; // added to r on the pearly side of a shell
/** The other half of the shell, lying on its back. */
function valve(nu, nv) {
  const wall = (u, r, thick) => {
    const [x, y, z] = fan(u, r);
    return [x * (1 - thick), 0.275 - y + thick, z * (1 - thick)];
  };
  return new Shape()
    .patch(nu, nv, (a, b) => [...wall(a * 2 - 1, 0.04 + 0.96 * b, 0), a * 2 - 1, 0.04 + 0.96 * b])
    .patch(nu, nv, (a, b) => [...wall(a * 2 - 1, 0.04 + 0.96 * b, 0.018), a * 2 - 1, INSIDE + 0.04 + 0.96 * b], true)
    .patch(nu, 1, (a, b) => [...wall(a * 2 - 1, 1, 0.018 * b), a * 2 - 1, 1], true);
}

/** A broken piece from the rim of a scallop, about one unit long; `pearly` pieces show their inside. */
const shard = (u0, u1, r0, pearly) => (nu, nv) => {
  const mid = fan((u0 + u1) / 2, (1 + r0) / 2), grow = 0.9 / Math.max(fan(u1, 1)[2] - fan(u0, 1)[2], fan((u0 + u1) / 2, 1)[0] - fan((u0 + u1) / 2, r0)[0]);
  return new Shape().patch(nu, nv, (a, b) => {
    const u = lerp(u0 + 0.07 * Math.sin(b * 5), u1 + 0.08 * Math.sin(b * 7 + 1), a), r = lerp(r0 + 0.1 * Math.sin(a * 8 + u0 * 9), 1, b), [x, y, z] = fan(u, r);
    return [(x - mid[0]) * grow, pearly ? 0.3 - y : y, (z - mid[2]) * grow, u, r + (pearly ? INSIDE : 0)];
  }, true);
};

/** Surface of revolution around x with a hook to displace the radius; uv = (distance along the axis, turn). */
function turned(nu, nv, radius, { squash = 0.85, wobble = () => 1 } = {}) {
  const lift = squash * Math.max(...Array.from({ length: nu + 1 }, (_, i) => radius(i / nu))) * 0.86;
  return new Shape().patch(nu, nv, (t, a) => {
    const phi = a * TAU, r = radius(t) * wobble(t, a);
    return [0.5 - t, Math.max(lift + Math.sin(phi) * r * squash, 0), Math.cos(phi) * r, t, a];
  });
}

const whorl = (t, a, turns) => Math.abs((((t * turns + a) % 1) + 1) % 1 - 0.5) * 2;
const whelk = (nu, nv) =>
  turned(nu, nv, (t) => (t < 0.62 ? 0.31 * (t / 0.62) ** 0.85 : 0.31 * Math.max(1 - ((t - 0.62) / 0.38) ** 1.8, 0) ** 0.8 + 0.03 * (1 - t)), {
    wobble: (t, a) => 1 - (t < 0.62 ? 0.16 : 0.05) * whorl(t, a, 5.5) ** 2,
  });
const cone = (nu, nv) => turned(nu, nv, (t) => (t < 0.2 ? 0.256 * Math.sqrt(1 - (1 - t / 0.2) ** 2) : 0.244 * (1 - (t - 0.2) / 0.8) ** 0.85 + 0.012), { squash: 0.92 });

const pebble = (seed, height) => (nu, nv) => {
  const lump = (a) => 1 + 0.09 * Math.sin(a * 2 + seed) + 0.06 * Math.sin(a * 3 + seed * 2.3) + 0.035 * Math.sin(a * 5 + seed * 4.1);
  return new Shape().patch(nu, nv, (s, t) => {
    const a = s * TAU, up = (t * 1.25 - 0.25) * (Math.PI / 2), r = Math.cos(up) ** 0.8 * lump(a);
    return [Math.cos(a) * r * 0.5, Math.max((Math.sin(up) + 0.3) * height * 0.77, 0), Math.sin(a) * r * 0.36, s, t];
  });
};

function starfish(nu, nv) {
  return new Shape().patch(nu, nv, (s, t) => {
    const a = s * TAU, arm = 0.5 + 0.5 * Math.cos(a * 5), r = 1 - t;
    const l = 0.5 * (0.3 + 0.7 * arm ** 1.5), bend = 0.16 * Math.sin(a * 2 + 1) * r * r;
    return [Math.cos(a + bend) * l * r, 0.012 + 0.13 * (1 - r ** 1.6) * (0.35 + 0.65 * arm), Math.sin(a + bend) * l * r, arm, r];
  });
}

const coconut = (nu, nv) =>
  new Shape().patch(nu, nv, (s, t) => {
    const a = s * TAU, up = (t - 0.5) * Math.PI, r = Math.cos(up) * (0.4 + 0.035 * Math.cos(a * 3));
    const x = Math.sin(up);
    return [x * 0.5 - 0.05 * x * x, Math.max(0.36 + Math.sin(a) * r, 0), Math.cos(a) * r, t, s];
  });

const GRAIN = 0.157; // shape units per unit of wood texture; thick limbs repeat it around
/** Tubes along bent lines: `limbs` are { p: [[x, y, z], ...], r0, r1 }; uv = (turn, distance along) in units of GRAIN, v < 0 marks a snapped end. */
const driftwood = (limbs, seed) => (nu, nv) => {
  const s = new Shape();
  s.limbs = [];
  for (const { p, r0, r1 } of limbs) {
    const at = (t) => {
      const f = Math.min(t * (p.length - 1), p.length - 1.001), i = Math.floor(f), k = f - i, q = (j) => p[Math.min(Math.max(j, 0), p.length - 1)];
      return [0, 1, 2].map((c) => 0.5 * (2 * q(i)[c] + (q(i + 1)[c] - q(i - 1)[c]) * k + (2 * q(i - 1)[c] - 5 * q(i)[c] + 4 * q(i + 1)[c] - q(i + 2)[c]) * k * k + (3 * q(i)[c] - q(i - 1)[c] - 3 * q(i + 1)[c] + q(i + 2)[c]) * k ** 3));
    };
    const length = p.slice(1).reduce((sum, b, i) => sum + Math.hypot(...b.map((v, c) => v - p[i][c])), 0), around = Math.max(Math.round((r0 * TAU) / GRAIN), 1);
    const ring = (t, a, grow) => {
      const c = at(t), n = at(Math.min(t + 0.02, 1)), m = at(Math.max(t - 0.02, 0));
      const dx = n[0] - m[0], dz = n[2] - m[2], l = Math.hypot(dx, dz) || 1, phi = a * TAU;
      const knots = 1 + 0.12 * Math.sin(phi * 2 + t * 5 + seed) + 0.34 * noise2(t * 6 + seed, 0.5, seed) + 0.16 * noise2(t * 13, 3 * Math.cos(phi) + 9, seed);
      const r = (r0 + (r1 - r0) * t) * knots * grow, w = Math.cos(phi) * r;
      // Ends are snapped, not sawn: the last stretch runs out in splinters.
      const near = Math.max(Math.abs(t * 2 - 1) - 0.72, 0) / 0.28;
      const snap = (t < 0.5 ? -1 : 1) * near * r0 * (0.9 * Math.abs(Math.sin(phi * 1.5 + seed)) + 0.5 * Math.sin(phi * 4 + seed)) * grow;
      return [c[0] + (dx * snap - dz * w) / l, Math.max(c[1] + Math.sin(phi) * r, -0.01), c[2] + (dz * snap + dx * w) / l];
    };
    s.limbs.push({ at, r0, r1 });
    s.patch(nu, nv, (a, t) => [...ring(t, a, 1), a * around, (t * length) / GRAIN]);
    for (const end of [0, 1]) s.patch(nu, 1, (a, g) => [...ring(end, a, 1 - g * 0.999), g, -1]);
  }
  return s;
};

const KINDS = 'const int SCALLOP = 0, WHELK = 1, CONE = 2, STONE = 3, STAR = 4, WOOD = 5, COCONUT = 6, GLASS = 7, CORAL = 8;';
const FS = /* glsl */ `
#include <shadow>
#include <fractal>
#include <paint>
#include <gbuffer>
${KINDS}
uniform int uKind;
uniform bool uContour;
in vec3 vWorld;
in vec3 vNormal;
in vec3 vLocal;
in vec2 vUv;
in float vWorn;
flat in vec4 vLight;
flat in vec4 vShade;
flat in vec4 vFacet;
flat in vec3 vFacetNormal;
flat in float vScale;
// Soft step that never gets thinner than a pixel.
float edge(float at, float x, float soft) { float w = max(fwidth(x) * .6, soft); return smoothstep(at - w, at + w, x); }
float perPixel(float x) { return max(length(vec2(dFdx(x), dFdy(x))), 1e-6); }
// Strength of a mark that covers this many pixels: small ones wait until the eye is close enough.
float seen(float pixels) { return smoothstep(2.5, 7., pixels); }
// Pen line where d crosses zero, a pixel wide. px: how much d changes per pixel.
float hair(float d, float px) { return smoothstep(1.1, .3, abs(d) / px); }
// Uphill direction and steepness of a pattern coordinate over the surface (per metre).
vec3 across, down;
vec3 gradient(float f) { return across * dFdx(f) + down * dFdy(f); }
float sunOn(vec3 n, vec3 slope) { return dot(normalize(n - slope / max(1., length(slope) * 1.4)), uSun.xyz); }

// Ridges with period 1 in x. Each carries three finer ones, and those three more, as far as \`split\` lets them grow.
// x: height, y: its change per unit of x, z: pen lines in the finer furrows.
vec3 ridges(float x, float px, vec2 split) {
  vec3 r = seen(1. / px) * vec3(cos(TAU * x), -TAU * sin(TAU * x), 0.);
  split *= vec2(seen(.33 / px), seen(.11 / px));
  r.xy += split.x * vec2(cos(TAU * 3. * x) * .33, -TAU * sin(TAU * 3. * x)) * .8 + split.y * vec2(cos(TAU * 9. * x) * .11, -TAU * sin(TAU * 9. * x)) * .7;
  r.z = max(split.x * hair((fract(3. * x) - .5) / 3., px), split.y * .6 * hair((fract(9. * x) - .5) / 9., px));
  return r;
}
// Growth lines at uneven intervals of about 1, finer ones between them. x: the lines, y: tone of each band around 0.
vec2 bands(float x, float px, float seed) {
  vec2 r = vec2(0);
  float weight = 1.;
  for (int i = 0; i < 3; i++) {
    float at = x + .24 * sin(x * 2.3 + seed), k = floor(at), f = at - k, s = seen(1. / px) * weight;
    r.x = max(r.x, hair(min(f, 1. - f), px) * s);
    r.y += (hash12(vec2(k, floor(seed) + float(i) * 7.)) - .5) * s;
    x *= 3.7;
    px *= 3.7;
    seed += 3.1;
    weight *= .7;
  }
  return r;
}
// Round bumps, one to a cell of q, of uneven size. xy: slope in q, z: cover, w: size 0..1.
vec4 beads(vec2 q, float px, float least, float most, float seed) {
  vec2 cell = floor(q), f = q - cell - .5 - (hash22(cell + floor(seed)) - .5) * .24;
  float size = hash12(cell + floor(seed) * 1.7), r = mix(least, most, size), d = length(f), on = smoothstep(px, -px, d - r) * seen(1. / px);
  return vec4(-f / r * on, on, size);
}
// Fibres along y with period 1 in x, finer ones between them as the eye comes closer. \`grow\`: how far they stretch.
// x: height around 0, y: its change per unit of x, z: cracks, which fray into hairlines.
vec3 fibres(vec2 q, vec2 dx, vec2 dy, float grow, float seed) {
  vec3 r = vec3(0);
  vec2 k = vec2(1., grow);
  float weight = 1.;
  for (int i = 0; i < 3; i++) {
    vec4 t = textureGrad(uNoiseTex, q * k + seed, dx * k, dy * k), u = textureGrad(uNoiseTex, q * k + seed + vec2(.012, 0.), dx * k, dy * k);
    r.x += (t.r - .5) * weight;
    r.y += (u.r - t.r) / .012 * k.x * weight;
    // Cracks follow a contour of the noise: about as wide as a pen, closing here and there.
    float fine = length(vec2(dx.x, dy.x)) * k.x, wide = max(.016 * smoothstep(.45, .6, t.r), fine * .7);
    r.z = max(r.z, smoothstep(wide * 1.5, wide * .5, abs(t.g - .55) / max(abs(u.g - t.g) / .012, .6)) * min(1., .03 / fine) * smoothstep(.40, .47, t.r) * (1. - .22 * float(i)));
    k *= vec2(3., 2.6);
    seed += .37;
    weight *= .45;
  }
  return r;
}
// Mother of pearl: pink, mint and lavender in broad curved strokes.
vec3 pearl(float phase, vec3 tint) {
  vec3 c = mix(vec3(1., .89, .91), vec3(.86, .97, .93), smoothstep(-.25, .25, sin(phase * 5.)));
  c = mix(c, vec3(.86, .87, 1.), smoothstep(.25, .6, sin(phase * 8.3 + 2.)) * .8);
  return c * mix(vec3(1.), tint, .35);
}
// Two sizes of brush dabs in shape units. x, y: tones around 0, z: pigment rims.
vec4 strokes(vec2 p) { return (dabsAt(p, .9) - vec4(.5, .5, 0., .5)) + .8 * (dabsAt(TURN * p, .23) - vec4(.5, .5, 0., .5)); }

void main() {
  vec3 n = normalize(vNormal), dx = dFdx(vWorld), dy = dFdy(vWorld);
  float seed = vLight.w * 57.;
  if (uContour) {
    vec3 ink = mix(vShade.rgb * .8, mix(vec3(.50, .40, .42), vShade.rgb * .7, .4), vShade.w);
    writeSurface(sunTint(ink, 1.), n, 0., 0.);
    return;
  }
  across = cross(dy, n);
  down = cross(n, dx);
  float area = dot(dx, across);
  area = (area < 0. ? -1. : 1.) / max(abs(area), 1e-12);
  across *= area;
  down *= area;
  vec3 light = vLight.rgb, shade = vShade.rgb, white = mix(light, vec3(1., .985, .95), .7), toEye = normalize(uCamPos.xyz - vWorld);
  float nl = dot(n, uSun.xyz), brush = noiseAt(vLocal.xz + seed, .9).r - .5, fine = noiseAt(vLocal.xz * vec2(1., 3.) + seed, .35).g - .5;
  float px = max(sqrt(length(cross(dx, dy))), 1e-6) / vScale, near = seen(.07 / px); // px: shape units per pixel
  // Turned away from the sun, picked up as a lavender reflection.
  float away = 1. - edge(.30, nl + brush * .35, .09);
  vec3 cool = mix(shade, shade * vec3(.83, .82, 1.06), .7), c;
  if (uKind == SCALLOP) {
    bool inside = vUv.y > ${INSIDE - 0.4};
    float u = vUv.x, r = vUv.y - (inside ? ${INSIDE}. : 0.), phase = u * ${RIBS / 2}, comb = cos(TAU * phase), clear = 1. - smoothstep(.7, 1.5, fwidth(u) * ${RIBS}.);
    float own = hash12(vec2(floor(phase + .5), floor(seed))) - .5;
    // Every rib splits on its way to the rim, some sooner than others.
    vec3 rib = ridges(phase, perPixel(phase), smoothstep(vec2(.28, .58), vec2(.55, .85), vec2(r + own * .3)));
    vec2 age = bands(r * 5. + .30 * comb * r + brush * .9, perPixel(r) * 5., seed);
    vec4 dab = strokes(vLocal.xz + seed);
    float lit = sunOn(n, gradient(phase) * rib.y * .0075 * vScale * smoothstep(.05, .3, r));
    if (inside) {
      c = pearl(r * 1.2 + u * u * .5 + dab.x * .12 + nl * .5 + seed, light);
      c = mix(c, c * vec3(.80, .80, .95), (1. - edge(.40, nl + dab.x * .15, .04)) * .8);
      float scar = length(vec2(u - .24, (r - .5) * 1.5)) - .19 - fine * .1;
      c = mix(c, c * vec3(.93, .88, .92), smoothstep(perPixel(scar), 0., scar) * near);
      c = mix(c, shade, max(hair(scar, perPixel(scar)) * .4, rib.z * smoothstep(.6, .85, r) * .5) * near);
      c = mix(c, c * .93, age.x * smoothstep(.4, .8, r));
      c = mix(c, vec3(1.02, 1., .98), edge(.24, dab.y, .02) * near * .3);
    } else {
      float groove = edge(-.05 + brush * .7, -comb, .2) * smoothstep(.16, .42, r + fine * .3) * clear;
      c = mix(white, light, smoothstep(.2, .7, r + brush * .3));
      c = mix(c, shade, groove * .95);
      c = mix(c, white, edge(.55, comb, .2) * smoothstep(.3, .5, r) * (1. - smoothstep(.62, .85, r + fine * .4)) * .6 * clear);
      // The small ribs: lit on one flank, a thin wash on the other, a pen line between.
      float relief = lit - nl;
      c = mix(c, white * 1.03, smoothstep(.04, .12, relief) * near * .7);
      c = mix(c, mix(shade, light, .25), smoothstep(-.05, -.14, relief) * near * .6);
      c = mix(c, shade * .82, rib.z * .55);
      c *= 1. + .15 * age.y * smoothstep(.12, .3, r) + .10 * dab.x * near;
      c = mix(c, shade * vec3(.90, .84, .88), age.x * smoothstep(.12, .3, r) * .5);
      c = mix(c, c * vec3(1.03, .95, .90), smoothstep(.08, .16, dab.y) * near * .7);
      // Colour gathers toward the hinge.
      c = mix(c, c * mix(shade, vec3(.80, .66, .74), .5) * 1.12, smoothstep(.40, .10, r + fine * .3) * (.35 + .4 * near));
      c = mix(c, cool, away * .62);
      c = mix(c, cool, smoothstep(.84, .98, r + fine * .16) * .3);
      // Where the rim has chipped, the fresh break is pale.
      c = mix(c, mix(white, vec3(1.), .4), smoothstep(.01, .04, vWorn) * smoothstep(.93, .97, r + vWorn));
    }
  } else if (uKind == WHELK || uKind == CONE) {
    float t = vUv.x, turn = vUv.y, turns = uKind == WHELK ? 5.5 : 9., coil = t * turns + turn, w = abs(fract(coil) - .5) * 2.;
    // Cords wind along with the coil; two of them carry small nodes.
    float cords = uKind == WHELK ? 6. : 4., x = coil * cords, cordPx = perPixel(x), cord = mod(floor(x + .5), cords);
    vec3 ridge = ridges(x, cordPx, vec2(1., .8));
    vec4 node = beads(vec2(turn * 17. + cord * .37, x + .5), max(cordPx, perPixel(turn) * 17.), .28, .42, 3.) * (cord == 1. || cord == 3. ? 1. : 0.);
    vec4 dab = strokes(vec2(t, turn * .8) * vec2(1., 1.) + seed);
    float body = smoothstep(.03, .12, t) * (uKind == WHELK ? 1. - smoothstep(.62, .80, t) * .6 : 1.);
    float lit = sunOn(n, (gradient(x) * (ridge.y * .0016 * (.4 + .9 * hash11(cord + 3.)) + node.y * .035) + gradient(turn) * node.x * .6) * vScale * body), relief = (lit - nl) * near;
    c = mix(light, white, edge(.62, nl + brush * .3, .1) * .8);
    c = mix(c, cool, away * (uKind == WHELK ? .4 : .75));
    // Flames of colour cross the coils, broken by the cords.
    float flame = sin(TAU * turn * 5. + 2.4 * sin(coil * 1.7 + seed) + dab.x * 3.) + .5 * ridge.x;
    c = mix(c, mix(c, shade, .55) * vec3(1., .96, .96), smoothstep(.55, .75, flame) * near * body * .8);
    c *= 1. + .12 * dab.y * near;
    if (uKind == WHELK) {
      c = mix(c, shade * .9, edge(.86, w, .1) * step(t, .62) * .5);
      // The mouth: a leaning oval, darkest at its far side, pearly toward the lip.
      float lean = (turn - .07 - .15 * t) / .06, mouth = length(vec2((t - .69) / .19, lean)) - 1. - fine * .3;
      c = mix(c, mix(shade * .70, pearl(t * 3. + turn * 6., light) * .88, edge(.25, lean + brush, .1) * near * .8), (1. - edge(0., mouth, .12)) * .8);
      c = mix(c, mix(white, vec3(1.), .5), smoothstep(.0, .06, mouth) * smoothstep(.26, .2, mouth) * near * .7);
    } else {
      float band = edge(.1, noiseAt(vec2(t * 1.2, turn * .5) + seed, 1.).r - .5 + .12 * sin(t * 26.), .04);
      c = mix(c, shade * .85, band * .7 * smoothstep(.12, .24, t));
      c = mix(c, shade * .72, edge(.90, w, .06) * near * .5);
    }
    c = mix(c, white * 1.04, max(smoothstep(.04, .13, relief) * .6, node.z * step(0., relief) * .8));
    c = mix(c, mix(c, cool * .92, .6), smoothstep(-.03, -.13, relief));
    c = mix(c, shade * .7, ridge.z * body * .4);
    c = mix(c, white, (1. - smoothstep(0., .14, t)) * .8);
  } else if (uKind == STAR) {
    // Straightened arms: q.x runs along the nearest one, q.y across it.
    float turn = atan(vLocal.z, vLocal.x + 1e-5), arm = TAU / 5., r = length(vLocal.xz);
    turn -= .16 * sin(turn * 2. + 1.) * vUv.y * vUv.y;
    turn = mod(turn + arm * .5, arm) - arm * .5;
    vec2 q = r * vec2(cos(turn), sin(turn)) * vec2(21., 24.);
    float row = floor(q.y + .5), nodePx = 23. * px;
    q.x += .5 * mod(row, 2.);
    vec4 node = beads(q + vec2(0., .5), nodePx, row == 0. ? .34 : .16, row == 0. ? .44 : .36, seed), grain = fineCells(patchOf(vLocal.xz), .03, .6);
    vec4 dab = strokes(vLocal.xz + seed);
    float lit = sunOn(n, (gradient(r) * 21. * node.x + gradient(r * sin(turn)) * 24. * node.y) * .035 * vScale), relief = (lit - nl) * near;
    c = mix(light, white, edge(.70, vUv.x + brush * .3, .1) * (1. - smoothstep(.55, .95, vUv.y)) * .45);
    c = mix(c, c * vec3(1.02, .90, .84), smoothstep(.05, .14, dab.x) * near * .8);
    c *= 1. + (.14 * dab.y + .22 * grain.y) * near;
    c = mix(c, cool, away * .7);
    c = mix(c, shade * .85, grain.x * .35);
    float dots = noiseAt(vLocal.xz + seed, .5).b;
    c = mix(c, white, (1. - edge(.2, dots, .06)) * .5 * (1. - near));
    c = mix(c, mix(light, white, .75), node.z * .8);
    c = mix(c, shade * .9, node.z * smoothstep(-.02, -.12, relief) * .8);
    c = mix(c, vec3(1., .985, .94), node.z * smoothstep(.05, .13, relief) * .8);
  } else if (uKind == WOOD) {
    vec2 q = vUv, gx = dFdx(vUv), gy = dFdy(vUv);
    // One knot to a stretch of wood, here and there. The grain parts in front of it and closes behind.
    vec2 cell = vec2(floor(q.y / 1.5), floor(seed)), at = hash22(cell + 3.);
    float size = mix(.05, .10, hash12(cell)) * step(.3, hash12(cell + 9.));
    vec2 d = vec2(fract(q.x - at.x + .5) - .5, (fract(q.y / 1.5) - mix(.38, .62, at.y)) * .8);
    float far = max(length(d), 1e-3), knot = smoothstep(perPixel(far), -perPixel(far), far - size);
    q.x -= d.x * min(size * size / (far * far), 1.) * smoothstep(.5, .15, far);
    vec3 grain = fibres(q, gx, gy, .05, seed);
    vec4 dab = strokes(vUv * vec2(.5, .12) + seed);
    grain *= 1. - knot * .8;
    float lit = sunOn(n, gradient(vUv.x) * grain.y * .0035 * vScale);
    c = washes(cool, light, white, lit * .75 + .12 + grain.x * .5, brush);
    // Weather bleaches the ridges and leaves the hollows warm or grey.
    c = mix(c, c * mix(vec3(1.07, .97, .84), vec3(.90, .95, 1.06), smoothstep(-.05, .05, dab.x)), near * .6);
    c = mix(c, mix(white, vec3(.95, .93, .91), .5), smoothstep(.03, .12, grain.x) * edge(.40, lit, .06) * near * .65);
    c = mix(c, shade * .92, smoothstep(-.04, -.14, grain.x) * near * .45);
    c = mix(c, shade * .56, grain.z * .8);
    // Rings inside a knot, a dark heart, a swollen lip.
    vec2 ring = bands(far / max(size, 1e-3) * 3.2 + fine, perPixel(far) / max(size, 1e-3) * 3.2, seed + cell.x);
    c = mix(c, mix(shade, light, .45 + ring.y * .7) * vec3(1.04, .95, .86), knot * .85);
    c = mix(c, shade * .55, knot * max(ring.x * .6, smoothstep(.42, .30, far / max(size, 1e-3))));
    c = mix(c, white, smoothstep(.35, .0, abs(far / max(size, 1e-3) - 1.25)) * step(1e-3, size) * edge(.35, lit, .1) * near * .55);
    if (vUv.y < 0.) {
      vec2 rings = bands(vUv.x * 6. + brush * 2. + fine, perPixel(vUv.x) * 6., seed);
      c = mix(mix(white, shade, .35 + rings.y * .6), shade * .6, rings.x * .6);
      c = mix(c, cool * .8, away * .5);
    }
  } else if (uKind == COCONUT) {
    vec2 q = vec2(vUv.y * 2., vUv.x * 2.4 + .15 * sin(vUv.y * TAU * 2.));
    vec3 husk = fibres(q, dFdx(vUv.yx) * vec2(2., 2.4), dFdy(vUv.yx) * vec2(2., 2.4), .12, seed);
    vec4 dab = strokes(vec2(vUv.x, vUv.y * 2.) + seed);
    float lit = sunOn(n, gradient(vUv.y) * husk.y * .012 * vScale);
    c = mix(light, white, edge(.80, nl + brush * .4, .08) * .55 * (1. - .6 * near));
    c = mix(c, c * mix(vec3(1.10, .98, .82), vec3(.84, .84, .92), smoothstep(-.06, .06, dab.x)), near * .8);
    c = mix(c, cool, away * .85);
    c = mix(c, mix(light, vec3(.98, .86, .66), .6), smoothstep(.03, .11, husk.x) * edge(.15, lit, .08) * near * .75);
    c = mix(c, shade * .72, max(smoothstep(-.05, -.15, husk.x) * near * .7, husk.z * .75));
    // Three eyes at one end.
    float eye = length(vec2((fract(vUv.y * 3.) - .5) * .27, vUv.x - .93)) - .035;
    c = mix(c, shade * .42, smoothstep(perPixel(eye), 0., eye) * near);
  } else if (uKind == CORAL) {
    vec4 pit = fineCells(patchOn(vWorld, n), .1 * vScale, 1.);
    c = mix(light, white, edge(.55, nl + pit.y * .3, .08) * .8);
    c = mix(c, cool, away * .7);
    c = mix(c, shade * .85, max(pit.x * .5, smoothstep(.2, .3, pit.y) * .7));
  } else {
    // The dome of a pebble rolled out flat, so that marks keep their shape down its sides.
    vec2 p = (1. - vUv.y) * .62 * vec2(cos(TAU * vUv.x), sin(TAU * vUv.x)) + seed;
    vec4 dab = strokes(p);
    Patch skin = patchOf(p);
    if (uKind == GLASS) {
      // Frosted by the sand; the light that enters on one side glows on the other.
      vec4 frost = fineCells(skin, .07, .5);
      float glow = dot(n.xz, -uSun.xz), rim = 1. - max(dot(n, toEye), 0.);
      c = mix(light * .94, mix(light, vec3(1., 1., .96), .5), smoothstep(-.05, .35, glow + dab.x * .3));
      c = mix(c, shade, smoothstep(.15, .4, -glow + dab.y * .2) * .55);
      c = mix(c, vec3(1.), smoothstep(.55, .85, rim) * .3 + smoothstep(.2, .3, frost.y) * .25);
      c = mix(c, vec3(1.), smoothstep(.955, .975, dot(reflect(-uSun.xyz, n), toEye) + dab.x * .03) * .8);
    } else {
      float cut = dot(vLocal, vFacet.xyz) - vFacet.w, broken = smoothstep(0., perPixel(cut), cut);
      n = normalize(mix(n, vFacetNormal, broken));
      nl = dot(n, uSun.xyz);
      away = 1. - edge(.30, nl + brush * .35, .09);
      c = mix(light, white, edge(.80, nl + brush * .4, .08) * .55);
      c = mix(c, c * vec3(1.05, .96, .88), smoothstep(.06, .15, dab.y) * near);
      c = mix(c, c * vec3(.90, .94, 1.03), smoothstep(-.06, -.15, dab.y) * near);
      c *= 1. + (.16 * dab.x - .10 * dab.z) * near;
      float kind = fract(vLight.w * 13.7), warp = (noiseAt(p, 1.1).r - .5) * .5 + (noiseAt(p, .3).g - .5) * .07;
      vec3 axis = normalize(vec3(cos(seed * 3.), .5, sin(seed * 3.)));
      float s = dot(vLocal, axis) + warp, e = dot(vLocal, axis.zyx * vec3(-1., 1., 1.)) + warp * .8;
      bool pale = dot(light, vec3(.33)) > .80;
      if (kind < .36) {
        // A vein of quartz, its branch, and hairlines that run off both.
        float wide = .016 + .02 * sat(.5 + fine * 3.), main = abs(s - .06) - wide, branch = max(abs(e - .05) - wide * .5, .06 - s), hairs = min(abs(e + .11 - s * .4), abs(s + .13 + e * .3));
        float vein = max(smoothstep(px, -px, main), smoothstep(px, -px, branch) * .9);
        c = mix(c, pale ? mix(shade, vec3(.80, .62, .48), .5) : mix(white, vec3(1.), .5), vein * near * .75);
        c = mix(c, shade * .75, max(hair(main, px) * .45, hair(hairs, px) * .4 * smoothstep(-.1, .15, dab.x + .05)) * near);
      } else if (kind < .70) {
        // Speckles inside speckles.
        vec4 spot = fineCells(skin, .042, 0.);
        c = mix(c, shade * .72, smoothstep(.33, .38, spot.y) * .75);
        c = mix(c, white, smoothstep(-.35, -.40, spot.y) * .7);
      } else {
        vec2 layer = bands(s * 9., px * 9., seed);
        c *= 1. + .32 * layer.y * near;
        c = mix(c, c * vec3(1.05, .94, .84), smoothstep(.05, .15, layer.y) * near * .8);
        c = mix(c, shade * .8, layer.x * near * .45);
      }
      c = mix(c, cool * mix(vec3(1.), clamp(c / light, .55, 1.25), near * .75), away * .85);
      // A chipped corner shows paler stone; the break ran in arcs from where it was struck.
      vec2 ripple = bands(length(vLocal - vFacet.xyz * vFacet.w - vec3(.24, .1, .16)) * 13. + warp * 6., px * 13., seed);
      c = mix(c, mix(light, white, .4 + ripple.y * .4 + dab.x * .5) * mix(.78, 1.02, smoothstep(.1, .6, nl)), broken * .75);
      c = mix(c, shade * .8, broken * ripple.x * smoothstep(.0, .1, dab.y) * .3);
      c = mix(c, vec3(1., .985, .95), hair(cut, perPixel(cut)) * .55 * near);
      // Sea-polished: one crisp gleam, broken by the brush.
      c = mix(c, vec3(1., .99, .96), smoothstep(.945, .965, dot(reflect(-uSun.xyz, n), toEye) + dab.x * .05) * near * (1. - broken) * .65);
    }
  }
  // Rounded things darken where they settle into the sand.
  if (uKind == STONE || uKind == WOOD || uKind == COCONUT) c *= mix(vec3(.80, .76, .75), vec3(1.), max(smoothstep(-.01, .06, vLocal.y), 1. - near));
  float lit = sunShadow(vWorld, vec3(0., 1., 0.));
  writeSurface(sunTint(c, lit), n, vLight.w, 0.);
}`;

const PLACE = /* glsl */ `
layout(location = 8) in vec4 iPlace; // xyz, scale
layout(location = 9) in vec4 iPose;  // yaw, ground normal xz, shadow strength
uniform vec2 uSeen; // pixels long from which a thing begins to grow out of the sand, and has its full size
uniform float uHeight;
mat3 basis() {
  vec3 up = vec3(iPose.y, sqrt(max(1. - dot(iPose.yz, iPose.yz), 0.)), iPose.z), x = vec3(cos(iPose.x), 0., sin(iPose.x));
  x = normalize(x - up * dot(x, up));
  return mat3(x, up, cross(x, up));
}
// Things that would cover less than about a pixel are gone rather than left to sparkle.
float pixels() { return iPlace.w * uScreen.y * .5 / (uCamFwd.w * distance(iPlace.xyz, uCamPos.xyz)); }
float size() { return iPlace.w * smoothstep(uSeen.x, uSeen.y, pixels()); }
`;

const VS = /* glsl */ `
#include <frame>
#include <noise>
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUv;
layout(location = 3) in vec3 aOutward;
layout(location = 10) in vec4 iLight; // rgb, seed
layout(location = 11) in vec4 iShade; // rgb, contour strength
${PLACE}
${KINDS}
uniform int uKind;
uniform bool uContour;
out vec3 vWorld;
out vec3 vNormal;
out vec3 vLocal;
out vec2 vUv;
out float vWorn; // how much of the rim has chipped off here
flat out vec4 vLight;
flat out vec4 vShade;
flat out vec4 vFacet; // plane of a chipped corner: direction and distance in shape units
flat out vec3 vFacetNormal;
flat out float vScale;
void main() {
  mat3 m = basis();
  float s = size(), whole = pixels(), close = smoothstep(75., 150., whole), luck = hash11(iLight.w * 71.3 + .7);
  vec3 p = aPos;
  vLocal = aPos;
  vUv = aUv;
  vWorn = 0.;
  vLight = iLight;
  vShade = iShade;
  vNormal = m * aNormal;
  vScale = max(s, 1e-4);
  vFacet = vec4(0., 1., 0., 9.);
  if (uKind == STONE && luck > .55) {
    // Everything beyond a plane is planed off.
    vec3 dir = normalize(vec3(cos(luck * 40.) * .8, .6, sin(luck * 40.) * .7));
    vFacet = vec4(dir, uHeight * .22 * dir.y + length(dir * vec3(.5, uHeight * .85, .36)) * mix(1.4, .88, close));
    p -= dir * max(dot(p, dir) - vFacet.w, 0.);
  } else if (uKind == SCALLOP) {
    float at = aUv.x * 6.5 + iLight.w * 40., r = fract(aUv.y);
    r = r == 0. ? 1. : r;
    vWorn = max(1. - abs(fract(at) - .5) * 3., 0.) * step(.7, hash11(floor(at) + 5.)) * smoothstep(.70, 1., r) * .15 * close;
    p = mix(p, vec3(-.4, p.y, 0.), vWorn);
    vUv.y -= r * vWorn;
  }
  vFacetNormal = m * vFacet.xyz;
  vWorld = iPlace.xyz + m * p * s;
  gl_Position = uViewProj * vec4(vWorld, 1.);
  if (uContour) {
    // The contour is a slightly grown copy of the shape behind it: heavier away from the sun, lighter in places, never broken.
    vec3 grow = m * aOutward;
    vec4 d = uViewProj * vec4(grow, 0.);
    vec2 dir = (d.xy - gl_Position.xy / gl_Position.w * d.w) * vec2(uLens.z, 1.);
    float under = max(dot(normalize(grow.xz + 1e-4), -normalize(uSun.xz)), 0.);
    float press = mix(.6, 1., smoothstep(.2, .7, vnoise(aPos.xz * 3. + iLight.w * 91.))) * (.85 + .5 * under) * (.5 + .5 * iShade.w);
    float width = min(.022 * iPlace.w + .002, .0065) * uScreen.y * .5 / (uCamFwd.w * gl_Position.w);
    width = clamp(width * press, .4, 1.) * smoothstep(2.5, 7., whole) * uPaint.x;
    gl_Position.xy += dir / max(length(dir), 1e-5) * width * 2. * uScreen.zw * gl_Position.w;
  }
}`;

const CAST_VS = /* glsl */ `
#include <world>
layout(location = 0) in vec3 aPos; // local x, z and softness
${PLACE}
out float vEdge;
void main() {
  vec3 p = basis() * vec3(aPos.x, 0., aPos.y) * size() + iPlace.xyz;
  p.xz -= uSun.xz / max(uSun.y, .3) * uHeight * size();
  p.y = max(p.y, heightAt(p.xz)) + min(.012, .1 * iPlace.w);
  vEdge = aPos.z * iPose.w;
  gl_Position = uViewProj * vec4(p, 1.);
}`;

const CAST_FS = /* glsl */ `
#include <gbuffer>
in float vEdge;
void main() {
  oColor = vec4(mix(vec3(1.), vec3(.70, .62, .70), smoothstep(.1, .75, vEdge)), 1.);
  oInfo = vec4(1.);
}`;

const rgb = (hex) => [1, 3, 5].map((i) => parseInt(hex.slice(i, i + 2), 16) / 255);
// `ink`: strength of the contour, `cast`: of the shadow.
const look = (shape, light, shade, ink = 1, yaw = null, cast = Math.min(ink + 0.25, 1)) => ({ shape, light: rgb(light), shade: rgb(shade), ink, yaw, cast });
const loose = (shape, light, shade) => look(shape, light, shade, 0, null, 0.8);

// The finds of the reference painting, in the order of HERO.shells.
const HERO_LOOKS = [
  look('scallop', '#f4d3d6', '#cb97a8', 1, 1.1), look('scallop', '#dcebe3', '#8bb0ba', 1, 1.95), look('scallop', '#fff1da', '#d9b48a', 0.9, 2.45),
  look('scallop', '#d9cac0', '#aea4aa', 0, 2.2), look('whelk', '#fbdcb6', '#d49c74', 0.6, 0.1),
  look('pebble', '#f3dfb6', '#cdaa7e', 0.8, 0.1), look('pebble2', '#efe6cf', '#a39a80', 1, 0.1), look('pebble', '#dfc0aa', '#a78c90', 0.5, 1.2),
  look('flat', '#e0a37c', '#bb7f60', 0.3, 0.1), look('pebble2', '#a58a5c', '#7a6238', 0.2, 0.4), look('flat', '#dfb085', '#c08f64', 0.4, 0.2),
  look('flat', '#e8e4ec', '#b3a8b8', 1, 0.1), look('pebble', '#fdf3df', '#c99a80', 0.35, 0), look('flat', '#acb8dc', '#7a82ac', 0.8, 0.2),
  look('pebble2', '#aaa98e', '#77745c', 1, -0.2), look('pebble', '#fbf3ea', '#b38b78', 0.6, 0.3), look('flat', '#cdb588', '#b0976b', 0, -0.2),
  look('pebble2', '#ebe8f0', '#a0705c', 0.8, 0.2), look('pebble', '#fffdf6', '#97785f', 0.8, 0.1), look('pebble2', '#f5eadc', '#cba886', 0.4, -0.3),
  look('pebble', '#f7eee6', '#7c4f3d', 0.6, 0.2),
];
const SHELL_LOOKS = [
  ...HERO_LOOKS.slice(0, 3), look('whelk', '#f7d4ae', '#c48862', 0.8), look('scallop', '#f7d9b4', '#d09368'), look('cone', '#fbead0', '#b87c56', 0.9),
  look('valve', '#e6dde4', '#ab9cb2'), look('whelk', '#f3e6da', '#b08d84', 0.8), look('star', '#f0a673', '#c0644a', 0.8), look('cone', '#eadfe0', '#94798a', 0.9),
];
const PEBBLE_LOOKS = [...HERO_LOOKS.slice(5), look('pebble', '#d6ccba', '#9c9181', 0.8), look('flat', '#c6bfb1', '#8f8779', 0.8), look('pebble2', '#e9c7a6', '#b98f78', 0.6)];
const WOOD_LOOKS = [look('log', '#c4a68b', '#7a6358'), look('stick', '#c4a88c', '#7c6457'), look('fork', '#ba9c84', '#745d57')];
const NUT = look('coconut', '#a9835f', '#6b4c42');
const GRIT_LOOKS = [
  ['#c98f5c', '#93643f'], ['#b67b50', '#7f543a'], ['#93643f', '#64432f'], ['#e2a988', '#a8705a'], ['#f8ecd8', '#b59a86'], ['#fbf6ee', '#a99a9c'], ['#c3b6c6', '#857a90'], ['#d9b083', '#9c7350'],
].map((c) => loose('grit', ...c));
const CRUMB_LOOKS = [
  loose('chip', '#f6d2d2', '#c78c9c'), loose('chip', '#fbeedb', '#cfa47e'), loose('chip', '#f2c9a4', '#bd7c58'), loose('sliver', '#e9e2ea', '#a596b0'), loose('sliver', '#fdf6e8', '#c9a98a'),
  loose('nacre', '#f6ecf0', '#b49db4'), loose('nacre', '#e6f1ec', '#93aab0'), loose('spire', '#f7e2c4', '#ad7350'), loose('spire', '#e4d6da', '#84697c'), loose('curl', '#f3d3b0', '#b57a58'),
  loose('glass', '#b4dccb', '#74ac9c'), loose('glass', '#bad8e0', '#76a6bb'), loose('glass', '#e3c37e', '#b1843f'), loose('pod', '#a87b50', '#604232'), loose('pod', '#c79c68', '#7d5740'),
  loose('coral', '#fbeee6', '#c9a298'), loose('coral', '#f3b9a8', '#c0776c'),
];

const MAX_PEBBLE = 0.35; // larger ones belong to the rocks
const VISIBLE = [1.2, 2.4]; // pixels; see size() in PLACE
const CRUMB_VISIBLE = [2.7, 5.4]; // the same in a picture 882 pixels high, whatever the resolution
const INKED = 2.5; // pixels long from which it carries a contour

function buildShapes(gl) {
  // `segments`: of each mesh, finest first; `from`: pixels long from which each but the last is drawn. The coarsest loose finds cast no shadow.
  const make = (kind, height, build, segments, from = [75, 26]) => ({
    kind, height, from, items: [], crumb: false,
    levels: segments.map((n, k) => {
      const shape = build(...n);
      return { mesh: shape.mesh(gl), cast: shape.footprint(gl, [28, 28, 10][k + 3 - segments.length]), picked: [], first: 0, count: 0, inked: 0 };
    }),
  });
  const small = (kind, height, build, segments, from = [9]) => {
    const shape = make(kind, height, build, segments, from);
    shape.levels.at(-1).cast = null;
    return shape;
  };
  const crumb = (...args) => ({ ...small(...args), crumb: true });
  const stone = [[30, 14], [14, 6], [8, 3]], shell = [[RIBS * 12, 14], [RIBS * 8, 10], [RIBS * 4, 2]];
  const wood = (seed, limbs) => make(5, 0.09, driftwood(limbs, seed), [[20, 40], [9, 14], [5, 6]], [200, 70]);
  return {
    scallop: make(0, 0.26, scallop, shell),
    valve: make(0, 0.2, valve, shell),
    whelk: make(1, 0.4, whelk, [[48, 40], [20, 14], [9, 7]]),
    cone: make(2, 0.24, cone, [[30, 26], [14, 12], [6, 6]]),
    pebble: make(3, 0.42, pebble(1.3, 0.5), stone),
    pebble2: make(3, 0.38, pebble(4.6, 0.42), stone),
    flat: make(3, 0.2, pebble(2.4, 0.2), stone),
    star: make(4, 0.08, starfish, [[80, 14], [40, 6], [20, 3]]),
    coconut: make(6, 0.3, coconut, [[36, 24], [18, 10], [8, 5]]),
    log: wood(2, [
      { p: [[-0.5, 0.05, 0.06], [-0.2, 0.06, -0.01], [0.15, 0.07, 0.01], [0.5, 0.09, -0.05]], r0: 0.062, r1: 0.05 },
      { p: [[-0.12, 0.08, -0.01], [-0.22, 0.12, -0.1], [-0.34, 0.13, -0.15]], r0: 0.032, r1: 0.02 },
      { p: [[0.05, 0.08, 0.02], [0.09, 0.09, 0.1], [0.08, 0.08, 0.15]], r0: 0.024, r1: 0.016 },
    ]),
    stick: wood(5, [
      { p: [[-0.5, 0.02, 0.04], [-0.15, 0.04, -0.03], [0.2, 0.03, 0.03], [0.5, 0.03, -0.02]], r0: 0.026, r1: 0.013 },
      { p: [[0.05, 0.035, 0], [0.2, 0.06, -0.1], [0.36, 0.05, -0.15]], r0: 0.016, r1: 0.008 },
    ]),
    fork: wood(9, [
      { p: [[-0.5, 0.05, -0.05], [-0.2, 0.05, 0.02], [0.05, 0.06, 0], [0.42, 0.12, -0.13]], r0: 0.05, r1: 0.028 },
      { p: [[0, 0.06, 0], [0.2, 0.06, 0.09], [0.46, 0.05, 0.13]], r0: 0.036, r1: 0.018 },
      { p: [[-0.28, 0.07, 0], [-0.33, 0.12, 0.08], [-0.4, 0.12, 0.13]], r0: 0.018, r1: 0.012 },
    ]),
    grit: small(3, 0.4, pebble(3.1, 0.45), [[24, 10], [10, 4], [5, 2]], [36, 9]),
    chip: crumb(0, 0.12, shard(-0.35, 0.3, 0.52, false), [[9, 3], [5, 1]]),
    sliver: crumb(0, 0.12, shard(0.12, 0.48, 0.62, false), [[6, 4], [3, 2]]),
    nacre: crumb(0, 0.12, shard(-0.2, 0.42, 0.45, true), [[9, 3], [5, 1]]),
    spire: crumb(2, 0.24, cone, [[10, 7], [5, 5]]),
    curl: crumb(1, 0.4, whelk, [[12, 9], [6, 5]]),
    glass: crumb(7, 0.2, pebble(5.2, 0.28), [[12, 5], [6, 2]]),
    pod: crumb(6, 0.2, (nu, nv) => turned(nu, nv, (t) => 0.17 * Math.sin(Math.PI * t) ** 0.7), [[8, 8], [4, 5]]),
    coral: crumb(8, 0.2, driftwood([
      { p: [[-0.45, 0.06, 0], [-0.1, 0.08, 0.03], [0.4, 0.1, -0.12]], r0: 0.085, r1: 0.06 },
      { p: [[-0.1, 0.08, 0.02], [0.1, 0.1, 0.16], [0.28, 0.1, 0.28]], r0: 0.065, r1: 0.05 },
      { p: [[0.08, 0.1, -0.02], [0.08, 0.14, -0.14], [0.16, 0.14, -0.26]], r0: 0.055, r1: 0.045 },
    ], 4), [[6, 4], [4, 2]]),
  };
}

const CELL = 2; // metres; loose finds are strewn square by square
const FIELD = 100; // squares along each side of the island
const NEAR = 11; // metres from the eye beyond which no crumb is large enough to be seen

export default function create(ctx) {
  const { gl, terrain } = ctx;
  const shapes = buildShapes(gl), all = Object.values(shapes);
  const paint = ctx.program('beach', VS, FS), cast = ctx.program('beach-cast', CAST_VS, CAST_FS);
  const stream = new InstanceStream(gl, [8, 9, 10, 11]);
  const SOURCES = ['shell', 'pebble', 'driftwood', 'palm'];
  const add = (l, x, z, scale, yaw, s) => shapes[l.shape].items.push(seat({ ...l, x, z, scale, yaw: l.yaw ?? yaw, seed: s }));
  const heroIndex = (x, z) => (terrain.seed === 1 ? HERO.shells.findIndex((h) => Math.hypot(h[0] - x, h[1] - z) < 0.05) : -1);

  /** Sets a find on the ground. */
  function seat(i) {
    const [nx, , nz] = terrain.normalAt(i.x, i.z, Math.max(i.scale * 0.5, 0.25));
    i.y = terrain.heightAt(i.x, i.z);
    i.row = [i.x, i.y, i.z, i.scale, i.yaw, nx, nz, i.cast, ...i.light, i.seed, ...i.shade, i.ink];
    return i;
  }

  /**
   * Loose finds in the square (i, j). Every try takes its luck from the square alone and is judged on the ground as it is now,
   * so the same island always carries the same finds. `keeps(x, z, h, luck)` decides, `scale(luck)` sizes them.
   */
  function strew(i, j, salt, tries, looks, keeps, scale) {
    const rand = rng(hash2(i, j, terrain.seed * 131 + salt) * 2 ** 32), out = [];
    for (let k = 0; k < tries; k++) {
      const x = (i - FIELD / 2 + rand()) * CELL, z = (j - FIELD / 2 + rand()) * CELL, luck = rand(), size = rand(), yaw = rand() * TAU, s = rand();
      const h = terrain.heightAt(x, z);
      if (keeps(x, z, h, luck)) out.push(seat({ ...looks[Math.floor(s * looks.length)], x, z, scale: scale(size), yaw, seed: (s * 7919) % 1 }));
    }
    return out;
  }

  /** Shell grit gathered in drifts just above the last wave. */
  const isGrit = (x, z, h, luck) =>
    h > 0.24 && h < 0.46 && terrain.slopeAt(x, z) < 0.3 && noise2(x / 1.7, z / 1.7, 5) + noise2(x / 0.5, z / 0.5, 9) * 0.5 > 0.15 + Math.abs(h - 0.32) * 5 * luck;
  const strewGrit = (i, j) => strew(i, j, 7, 26, GRIT_LOOKS, isGrit, (r) => 0.02 + 0.045 * r ** 2.5);

  /** Crumbs lie along two tide lines, the last one and an older one higher up, in heaps and trails; a few are anywhere on the beach. */
  function isCrumb(x, z, h, luck) {
    if (h < 0.03 || h > 1.6) return false;
    if (luck > 0.03) {
      if (h < 0.22 || h > 0.95) return false;
      const last = (h - 0.35 - 0.05 * noise2(x / 4, z / 4, 21)) / 0.035, old = (h - 0.68 - 0.12 * noise2(x / 7, z / 7, 22)) / 0.045;
      const line = Math.max(Math.exp(-last * last), 0.7 * Math.exp(-old * old));
      if (luck > line || luck > line * Math.max(0.4 + 2.4 * noise2(x / 0.45, z / 0.45, 23), 0) * (0.85 + 0.7 * noise2(x / 2.2, z / 2.2, 24))) return false;
    }
    return terrain.slopeAt(x, z) < 0.4 && terrain.grassAt(x, z) < 0.3;
  }
  const strewCrumbs = (i, j) => strew(i, j, 17, 1000, CRUMB_LOOKS, isCrumb, (r) => 0.008 + 0.0115 * r);

  const grit = []; // finds of each square
  const crumbs = new Map(); // the same for squares near the eye, made when it arrives
  const square = (v) => Math.floor(v / CELL + FIELD / 2);
  /** Strews the squares again whose ground or slope has changed. */
  function restrew({ x0, z0, x1, z1, height }) {
    const inside = (v) => Math.min(Math.max(square(v), 0), FIELD - 1), i0 = inside(x0 - 1), i1 = inside(x1 + 1), j0 = inside(z0 - 1), j1 = inside(z1 + 1);
    for (let j = j0; j <= j1; j++)
      for (let i = i0; i <= i1; i++) {
        crumbs.delete(j * FIELD + i);
        if (height) grit[j * FIELD + i] = strewGrit(i, j);
      }
    if (height) shapes.grit.items = grit.flat();
  }

  /** Lays out the crumbs of the squares in view. */
  function kneel() {
    for (const shape of all) if (shape.crumb) shape.items.length = 0;
    const { eye } = ctx.camera, i0 = square(eye[0] - NEAR), i1 = square(eye[0] + NEAR), j0 = square(eye[2] - NEAR), j1 = square(eye[2] + NEAR);
    for (const key of crumbs.keys()) {
      const i = key % FIELD, j = Math.floor(key / FIELD);
      if (i < i0 || i > i1 || j < j0 || j > j1) crumbs.delete(key);
    }
    for (let j = Math.max(j0, 0); j <= Math.min(j1, FIELD - 1); j++)
      for (let i = Math.max(i0, 0); i <= Math.min(i1, FIELD - 1); i++) {
        const x = (i + 0.5 - FIELD / 2) * CELL, z = (j + 0.5 - FIELD / 2) * CELL, y = terrain.heightAt(x, z);
        if (Math.hypot(x - eye[0], y - eye[1], z - eye[2]) > NEAR + CELL || !pixelsPerMetre(ctx, x, y, z, CELL)) continue;
        const key = j * FIELD + i;
        if (!crumbs.has(key)) crumbs.set(key, strewCrumbs(i, j));
        for (const find of crumbs.get(key)) shapes[find.shape].items.push(find);
      }
  }

  /** Takes over what the island's scatter lists hold. */
  function gather() {
    for (const shape of all) if (!shape.crumb && shape !== shapes.grit) shape.items = [];
    const { items } = ctx.scatter;
    const pick = (list, i) => list[(Math.floor(i.seed * 997) + (i.variant || 0)) % list.length];
    const place = (type, i) => {
      if (i.hidden) return;
      const hero = type === 'shell' || type === 'pebble' ? heroIndex(i.x, i.z) : -1;
      if (hero >= 0) add(HERO_LOOKS[hero], i.x, i.z, HERO.shells[hero][2], 0, i.seed);
      else if (type === 'shell') add({ ...pick(SHELL_LOOKS, i), yaw: null }, i.x, i.z, i.scale, i.yaw, i.seed);
      else if (type === 'driftwood') add(pick(WOOD_LOOKS, i), i.x, i.z, i.scale, i.yaw, i.seed);
      else if (i.scale < MAX_PEBBLE) add({ ...pick(PEBBLE_LOOKS, i), yaw: null }, i.x, i.z, i.scale, i.yaw, i.seed);
    };
    for (const type of ['shell', 'pebble', 'driftwood']) items[type].forEach((i) => place(type, i));
    // Some palms have dropped a coconut or two on the sand.
    for (const p of items.palm)
      for (let k = 0; k < 2; k++) {
        const r = (p.seed * (37 + k * 54)) % 1, a = r * 97, x = p.x + Math.cos(a) * (0.7 + r), z = p.z + Math.sin(a) * (0.7 + r);
        if (!p.hidden && r < 0.3 && terrain.slopeAt(x, z) < 0.35) add(NUT, x, z, 0.24 + 0.2 * r, a * 3, r);
      }
  }

  /** Hands the finds in view to the mesh that suits their size on screen, those with a contour first. */
  function sort() {
    kneel();
    stream.clear();
    const fine = ctx.targets.gbuffer.h / 882;
    for (const shape of all) {
      const { items, levels, from } = shape;
      shape.seen = shape.crumb ? CRUMB_VISIBLE.map((v) => v * fine) : VISIBLE;
      for (const level of levels) level.picked.length = level.inked = 0;
      for (const i of items) i.px = i.scale * pixelsPerMetre(ctx, i.x, i.y, i.z, i.scale * 1.2);
      for (const inked of [true, false])
        for (const i of items) {
          if (i.px < shape.seen[0] || inked !== (i.ink > 0 && i.px > INKED)) continue;
          const k = from.findIndex((px) => i.px > px), level = levels[k < 0 ? from.length : k];
          level.picked.push(i.row);
          if (inked) level.inked++;
        }
      for (const level of levels) {
        level.count = level.picked.length;
        level.first = stream.reserve(level.count);
        level.picked.forEach((row, k) => stream.data.set(row, (level.first + k) * stream.stride));
      }
    }
    stream.upload();
  }

  let gathered = '', moved = false, rows = 0; // height of the picture when it was last sorted
  const view = new Float32Array(16);
  terrain.onChange((rect) => {
    restrew(rect);
    moved = true;
    if (rect.height) gathered = '';
  });

  return {
    name: 'beach',
    update() {
      const now = [terrain.seed, ...SOURCES.map((t) => ctx.scatter.version[t])].join();
      if (now !== gathered) {
        gathered = now;
        gather();
        moved = true;
      }
      const { viewProj } = ctx.camera, { h } = ctx.targets.gbuffer;
      if (moved || h !== rows || view.some((v, i) => v !== viewProj[i])) {
        view.set(viewProj);
        rows = h;
        sort();
      }
      moved = false;
    },
    drawOpaque() {
      setState(gl, { write: false, blend: 'mul', offset: [-2, -400] });
      cast.use();
      for (const { height, seen, levels } of all) {
        cast.set({ uHeight: height, uSeen: seen });
        for (const { cast, first, count } of levels) if (cast) stream.draw(cast, first, count);
      }
      paint.use();
      for (const uContour of [1, 0]) {
        // Everything lies on the sand, whose mesh is coarser than these shapes: pull them forward so flat ones are not swallowed.
        setState(gl, { write: !uContour, offset: [-2, -400] });
        for (const { kind, height, seen, levels } of all) {
          paint.set({ uContour, uKind: kind, uHeight: height, uSeen: seen });
          for (const { mesh, first, count, inked } of levels) stream.draw(mesh, first, uContour ? inked : count);
        }
      }
    },
  };
}
