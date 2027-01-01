// Adapted from github.com/xikhar/shadeland (MIT, Copyright 2026 Shikhar). See ../../Licenses/LICENSE.txt.
import { chunk } from './gl.js';

// Per-frame uniform block shared by every program (std140, only mat4 and vec4 members).
const FIELDS = [
  ['uView', 16],
  ['uProj', 16],
  ['uViewProj', 16],
  ['uInvViewProj', 16],
  ['uShadowMat', 16], // world -> shadow map uv and depth, already in [0,1]
  ['uCamPos', 4], // xyz eye, w time in seconds
  ['uCamFwd', 4], // xyz forward, w tan(fovy/2)
  ['uFocus', 4], // xyz orbit target, w eye-to-target distance
  ['uScreen', 4], // render size in px, then 1/size
  ['uLens', 4], // near, far, aspect, metres per pixel at the orbit target
  ['uSun', 4], // xyz direction TO the sun, w shadow map texel size in metres
  ['uSunCol', 4], // rgb light tint in display space, w intensity
  ['uShadeCol', 4], // rgb tint multiplied into shadowed paint, w shadow strength
  ['uWind', 4], // xy direction in xz, z strength, w gust phase
  ['uWave', 4], // sea level (m), period (s), run-up height (m), breaker height (m)
  ['uBeat', 4], // x wave periods elapsed, yz integrated wind displacement for clouds and shadows, w ocean enabled
  ['uSea', 4], // foam amount, caustic strength, clarity, cloud amount
  ['uPaint', 4], // ink, wash, grain, zoom: 0 at beach distance .. 1 at whole-island distance
  ['uBrush', 4], // xz, radius (0 = hidden), strength
  ['uWorld', 4], // world size (m), 1/size, height texture resolution, seabed level outside the map
  ['uSunTint', 4], // rgb what the hour lays over sunlit paint, w 1 when hour or weather differ from a clear noon
  ['uShadeTint', 4], // the same for paint in the shade
  ['uSeaTint', 4], // the same for water, w stars 0..1
  ['uFoamTint', 4], // the same for foam, w lightning 0..1
  ['uCloudTint', 4], // the same for clouds, w rain 0..1
  ['uSkyRim', 4], // sky at the horizon, w share of the sky that has the colours of the hour
  ['uSkyLow', 4], // sky above it, w moon 0..1
  ['uSkyHigh', 4], // sky overhead
  ['uAir', 4], // rgb mist and distance, w mist 0..1
  ['uGlow', 4], // rgb light around the sun or moon and on the water below it
  ['uClimate', 4], // snow line, highlands, lake fill, wind-shaped sand
];

chunk(
  'frame',
  `layout(std140) uniform Frame {\n${FIELDS.map(([n, s]) => `  ${s === 16 ? 'mat4' : 'vec4'} ${n};`).join('\n')}\n};\n#define uTime uCamPos.w\n#define PI 3.14159265359\n#define TAU 6.28318530718\n`,
);

export class FrameBlock {
  constructor(gl) {
    this.gl = gl;
    this.offsets = {};
    let n = 0;
    for (const [name, size] of FIELDS) {
      this.offsets[name] = n;
      n += size;
    }
    this.data = new Float32Array(n);
    this.buffer = gl.createBuffer();
    gl.bindBuffer(gl.UNIFORM_BUFFER, this.buffer);
    gl.bufferData(gl.UNIFORM_BUFFER, this.data.byteLength, gl.DYNAMIC_DRAW);
    gl.bindBufferBase(gl.UNIFORM_BUFFER, 0, this.buffer);
  }

  /** `set('uWave', [..])`; missing trailing components keep their value. */
  set(name, values) {
    this.data.set(values, this.offsets[name]);
  }

  get(name) {
    const o = this.offsets[name];
    return this.data.subarray(o, o + 4);
  }

  upload() {
    const gl = this.gl;
    gl.bindBuffer(gl.UNIFORM_BUFFER, this.buffer);
    gl.bufferSubData(gl.UNIFORM_BUFFER, 0, this.data);
    gl.bindBufferBase(gl.UNIFORM_BUFFER, 0, this.buffer);
  }
}
