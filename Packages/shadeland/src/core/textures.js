// Adapted from github.com/xikhar/shadeland (MIT, Copyright 2026 Shikhar). See ../../Licenses/LICENSE.txt.
import { createTexture, drawFullscreen, FULLSCREEN_VS, generateMips, Mesh, setState } from './gl.js';
import { rng } from './math.js';

const NOISE_FS = /* glsl */ `
in vec2 vUv;
out vec4 o;
uvec3 pcg(uvec3 v) { v = v * 1664525u + 1013904223u; v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y; v ^= v >> 16u; v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y; return v; }
// A remainder is only defined for positive numbers, hence the added periods.
vec3 h3(ivec2 p, int per, int s) { p = (p + per * 4) % per; return vec3(pcg(uvec3(p, s))) / 4294967295.; }
float grad(ivec2 i, vec2 f, int per, int s) { float a = h3(i, per, s).x * 6.2831853; return dot(vec2(cos(a), sin(a)), f); }
float perlin(vec2 p, int per, int s) {
  ivec2 i = ivec2(floor(p)); vec2 f = fract(p), u = f * f * f * (f * (f * 6. - 15.) + 10.);
  return mix(mix(grad(i, f, per, s), grad(i + ivec2(1, 0), f - vec2(1, 0), per, s), u.x),
             mix(grad(i + ivec2(0, 1), f - vec2(0, 1), per, s), grad(i + ivec2(1, 1), f - vec2(1, 1), per, s), u.x), u.y);
}
float fbm(vec2 uv, int per, int oct, int s) {
  float v = 0., a = .62;
  for (int k = 0; k < oct; k++) { v += a * perlin(uv * float(per), per, s + k); per *= 2; a *= .5; }
  return v + .5;
}
void main() {
  vec2 q = vUv * 16.; ivec2 c = ivec2(floor(q)); float d = 9.;
  for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) { ivec2 n = c + ivec2(x, y); vec2 r = vec2(n) + h3(n, 16, 71).xy - q; d = min(d, dot(r, r)); }
  o = vec4(fbm(vUv, 8, 4, 3), fbm(vUv, 4, 4, 40), sqrt(d), h3(ivec2(gl_FragCoord.xy), 65536, 9).x);
}`;

// Irregular cells: distance to the border, a random value per cell, and where in the cell a point lies.
const CELLS = 24; // per tile
const CELL_FS = /* glsl */ `
uniform sampler2D uNoise;
in vec2 vUv;
out vec4 o;
uvec3 pcg(uvec3 v) { v = v * 1664525u + 1013904223u; v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y; v ^= v >> 16u; v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y; return v; }
vec3 h3(ivec2 p) { p = (p + ${CELLS * 4}) % ${CELLS}; return vec3(pcg(uvec3(p, 17))) / 4294967295.; }
vec2 seat(ivec2 c) { return vec2(c) + .06 + .88 * h3(c).xy; }
void main() {
  vec2 q = vUv * ${CELLS}. + (textureLod(uNoise, vUv * 2., 0.).rg - .5) * 1.1 + (textureLod(uNoise, vUv * 5. + .3, 0.).rg - .5) * .5;
  ivec2 c = ivec2(floor(q)), own = c;
  float near = 9.;
  for (int y = -2; y <= 2; y++) for (int x = -2; x <= 2; x++) {
    ivec2 n = c + ivec2(x, y);
    float d = distance(seat(n), q);
    if (d < near) { near = d; own = n; }
  }
  vec2 mid = seat(own);
  float border = 9.;
  for (int y = -2; y <= 2; y++) for (int x = -2; x <= 2; x++) {
    ivec2 n = own + ivec2(x, y);
    vec2 across = seat(n) - mid;
    if (n != own) border = min(border, dot((mid + seat(n)) * .5 - q, normalize(across)));
  }
  o = vec4(clamp(border * 1.8, 0., 1.), h3(own).z, clamp((q - mid) * .6 + .5, 0., 1.));
}`;

// Each instance is one brush dab: a soft-cornered stroke with a dry, streaky tail and a darker pigment rim.
const DAB_VS = /* glsl */ `
layout(location = 0) in vec2 aPos;
layout(location = 8) in vec4 iRect;  // centre, half size
layout(location = 9) in vec4 iStyle; // angle, value, opacity, seed
out vec2 vP; flat out vec4 vStyle; flat out vec2 vHalf;
void main() {
  vP = aPos * 2.6 - 1.3; vStyle = iStyle; vHalf = iRect.zw;
  float c = cos(iStyle.x), s = sin(iStyle.x);
  vec2 q = vP * iRect.zw;
  vec2 p = iRect.xy + mat2(c, s, -s, c) * q;
  gl_Position = vec4(p * 2. - 1., 0., 1.);
}`;
const DAB_FS = /* glsl */ `
uniform sampler2D uNoise;
in vec2 vP; flat in vec4 vStyle; flat in vec2 vHalf;
out vec4 o;
void main() {
  vec2 q = vP * vHalf;
  vec2 n = texture(uNoise, q * 3.1 + vStyle.w).rg - .5;
  vec2 p = vP + n * vec2(.5, .75);
  float body = 1. - length(max(abs(p) - vec2(.62, .45), 0.)) / .5;
  float streak = texture(uNoise, vec2(q.x * .55, q.y * 9.) + vStyle.w * 1.7).r;
  float dry = smoothstep(.15, 1., p.x) * smoothstep(.38, .62, streak);
  float a = smoothstep(.02, .13, body - dry * .9);
  float rim = smoothstep(.02, .10, body) * (1. - smoothstep(.10, .34, body));
  o = vec4(clamp(vStyle.y + (streak - .5) * .16 + n.x * .10, 0., 1.), 0., 0., 0.);
  o.b = rim * .9; o.g = o.r; o.a = a * vStyle.z;
}`;

/** Builds the tileable textures every material samples: smooth noise, irregular cells and layered brush dabs. */
export function buildTextures(ctx) {
  const { gl } = ctx;
  const fbo = gl.createFramebuffer();
  const into = (tex) => {
    gl.bindFramebuffer(gl.FRAMEBUFFER, fbo);
    gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, tex, 0);
    gl.viewport(0, 0, tex.w, tex.h);
  };

  const noise = createTexture(gl, { w: 512, h: 512, format: 'rgba8', wrap: 'repeat', mips: true, aniso: 8 });
  into(noise);
  setState(gl, { depth: false, write: false });
  ctx.program('bake-noise', FULLSCREEN_VS, NOISE_FS).use();
  drawFullscreen(gl);
  generateMips(gl, noise);

  const cells = createTexture(gl, { w: 1024, h: 1024, format: 'rgba8', wrap: 'repeat', mips: true, aniso: 8 });
  into(cells);
  ctx.program('bake-cells', FULLSCREEN_VS, CELL_FS).use().set({ uNoise: noise });
  drawFullscreen(gl);
  generateMips(gl, cells);

  const dabs = createTexture(gl, { w: 1024, h: 1024, format: 'rgba8', wrap: 'repeat', mips: true, aniso: 8 });
  into(dabs);
  gl.clearColor(0.5, 0.5, 0, 0.5);
  gl.clear(gl.COLOR_BUFFER_BIT);
  const prog = ctx.program('bake-dabs', DAB_VS, DAB_FS);
  const layer = (seed, mask) => {
    const rand = rng(seed);
    const rect = [], style = [];
    // Broad washes first, then progressively smaller strokes on top.
    for (const [count, size, alpha] of [[70, 0.17, 0.75], [170, 0.085, 0.8], [420, 0.042, 0.85], [700, 0.02, 0.8]]) {
      for (let i = 0; i < count; i++) {
        const x = rand(), y = rand(), w = size * (0.6 + rand() * 0.9), h = w * (0.24 + rand() * 0.3);
        const st = [(rand() - 0.5) * 0.9 + (rand() < 0.5 ? Math.PI : 0), rand(), alpha * (0.55 + 0.45 * rand()), rand()];
        for (let k = 0; k < 9; k++) {
          rect.push(x + (k % 3) - 1, y + ((k / 3) | 0) - 1, w, h);
          style.push(...st);
        }
      }
    }
    const mesh = new Mesh(gl, {
      attrs: [
        { loc: 0, size: 2, data: new Float32Array([0, 0, 1, 0, 0, 1, 1, 0, 1, 1, 0, 1]) },
        { loc: 8, size: 4, data: new Float32Array(rect), divisor: 1 },
        { loc: 9, size: 4, data: new Float32Array(style), divisor: 1 },
      ],
    });
    setState(gl, { depth: false, write: false, blend: 'alpha' });
    gl.colorMask(...mask);
    prog.use().set({ uNoise: noise });
    mesh.draw(rect.length / 4);
    gl.colorMask(true, true, true, true);
  };
  layer(11, [true, false, true, false]);
  layer(29, [false, true, false, false]);

  // Bristle streaks fill the alpha channel.
  setState(gl, { depth: false, write: false });
  gl.colorMask(false, false, false, true);
  ctx.program('bake-bristle', FULLSCREEN_VS, /* glsl */ `
    uniform sampler2D uNoise; in vec2 vUv; out vec4 o;
    void main() { float a = texture(uNoise, vUv * vec2(1., 14.)).r, b = texture(uNoise, vUv * vec2(3., 31.) + .37).g; o = vec4(clamp((a * .6 + b * .4 - .5) * 2.2 + .5, 0., 1.)); }`)
    .use().set({ uNoise: noise });
  drawFullscreen(gl);
  gl.colorMask(true, true, true, true);
  generateMips(gl, dabs);
  gl.deleteFramebuffer(fbo);

  ctx.shared.uNoiseTex = noise;
  ctx.shared.uCellTex = cells;
  ctx.shared.uDabTex = dabs;
}
