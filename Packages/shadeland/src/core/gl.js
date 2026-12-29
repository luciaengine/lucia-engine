// Adapted from github.com/xikhar/shadeland (MIT, Copyright 2026 Shikhar). See ../../Licenses/LICENSE.txt.
// Thin WebGL2 layer: shader chunks, programs, textures, render targets and meshes.
const chunks = new Map();

/** Registers GLSL source usable from any shader as `#include <name>`. */
export function chunk(name, src) {
  chunks.set(name, src);
}

function expand(src, seen) {
  return src.replace(/^[ \t]*#include <([\w-]+)>[ \t]*$/gm, (_, name) => {
    if (seen.has(name)) return '';
    seen.add(name);
    const body = chunks.get(name);
    if (body === undefined) throw new Error(`unknown shader chunk <${name}>`);
    return expand(body, seen);
  });
}

const HEAD = `#version 300 es
precision highp float;
precision highp int;
precision highp sampler2D;
precision highp sampler2DShadow;
precision highp sampler3D;
// GLSL leaves smoothstep undefined when its edges descend. Falling ramps are used everywhere here, so it is defined for both.
float fallstep(float a, float b, float x) { x = clamp((x - a) / (b - a), 0., 1.); return x * x * (3. - 2. * x); }
vec2 fallstep(float a, float b, vec2 x) { x = clamp((x - a) / (b - a), 0., 1.); return x * x * (3. - 2. * x); }
vec3 fallstep(float a, float b, vec3 x) { x = clamp((x - a) / (b - a), 0., 1.); return x * x * (3. - 2. * x); }
vec4 fallstep(float a, float b, vec4 x) { x = clamp((x - a) / (b - a), 0., 1.); return x * x * (3. - 2. * x); }
vec2 fallstep(vec2 a, vec2 b, vec2 x) { x = clamp((x - a) / (b - a), 0., 1.); return x * x * (3. - 2. * x); }
vec3 fallstep(vec3 a, vec3 b, vec3 x) { x = clamp((x - a) / (b - a), 0., 1.); return x * x * (3. - 2. * x); }
vec4 fallstep(vec4 a, vec4 b, vec4 x) { x = clamp((x - a) / (b - a), 0., 1.); return x * x * (3. - 2. * x); }
#define smoothstep fallstep
`;

/** Vertex shader for a screen-covering triangle; provides `vUv`. Draw with `drawFullscreen`. */
export const FULLSCREEN_VS = /* glsl */ `
out vec2 vUv;
void main() {
  vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
  vUv = p;
  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}`;

function compile(gl, type, src) {
  const sh = gl.createShader(type);
  gl.shaderSource(sh, src);
  gl.compileShader(sh);
  return sh;
}

function explain(gl, sh, src, name) {
  if (gl.getShaderParameter(sh, gl.COMPILE_STATUS)) return '';
  const log = gl.getShaderInfoLog(sh) || 'unknown compile error';
  const lines = src.split('\n');
  const near = [...log.matchAll(/ERROR: \d+:(\d+)/g)].slice(0, 4).map((m) => {
    const n = +m[1];
    return lines.slice(Math.max(0, n - 3), n + 2).map((l, i) => `${Math.max(1, n - 2) + i}: ${l}`).join('\n');
  });
  return `[${name}] ${log}\n${near.join('\n--\n')}`;
}

const SAMPLERS = { 0x8b5e: '2D', 0x8b62: '2DShadow', 0x8b5f: '3D' };

/**
 * Linked program. Samplers named in `shared` bind automatically on `use()`;
 * the `Frame` uniform block is bound to slot 0. `set()` infers types from the shader.
 * The constructor only hands the sources to the driver, so many programs compile side by side;
 * `finish()`, at the latest on first use, waits for the result.
 */
export class Program {
  constructor(gl, name, vs, fs, shared, defines = {}) {
    this.gl = gl;
    this.name = name;
    this.shared = shared;
    const defs = Object.entries(defines).map(([k, v]) => `#define ${k} ${v}\n`).join('');
    const vsrc = HEAD + defs + expand(vs, new Set());
    const fsrc = HEAD + defs + expand(fs, new Set());
    const v = compile(gl, gl.VERTEX_SHADER, vsrc);
    const f = compile(gl, gl.FRAGMENT_SHADER, fsrc);
    const p = (this.handle = gl.createProgram());
    gl.attachShader(p, v);
    gl.attachShader(p, f);
    gl.linkProgram(p);
    this.uniforms = new Map();
    this.samplers = [];
    this.building = { v, f, vsrc, fsrc };
  }

  /** False while the driver is still at work, where it can tell. */
  get done() {
    const { gl } = this, parallel = gl.getExtension('KHR_parallel_shader_compile');
    return !this.building || !parallel || gl.getProgramParameter(this.handle, parallel.COMPLETION_STATUS_KHR);
  }

  finish() {
    if (!this.building) return;
    const { gl, name, handle: p } = this, { v, f, vsrc, fsrc } = this.building;
    this.building = null;
    if (!gl.getProgramParameter(p, gl.LINK_STATUS)) {
      throw new Error(explain(gl, v, vsrc, `${name}.vert`) || explain(gl, f, fsrc, `${name}.frag`) || `[${name}] ${gl.getProgramInfoLog(p)}`);
    }
    gl.deleteShader(v);
    gl.deleteShader(f);
    const n = gl.getProgramParameter(p, gl.ACTIVE_UNIFORMS);
    gl.useProgram(p);
    for (let i = 0; i < n; i++) {
      const info = gl.getActiveUniform(p, i);
      const key = info.name.replace(/\[0\]$/, '');
      const loc = gl.getUniformLocation(p, info.name);
      if (!loc) continue;
      const u = { loc, type: info.type, size: info.size, unit: -1 };
      if (SAMPLERS[info.type]) {
        u.unit = this.samplers.length;
        u.kind = SAMPLERS[info.type];
        gl.uniform1i(loc, u.unit);
        this.samplers.push([key, u]);
      }
      this.uniforms.set(key, u);
    }
    const block = gl.getUniformBlockIndex(p, 'Frame');
    if (block !== gl.INVALID_INDEX) gl.uniformBlockBinding(p, block, 0);
  }

  use() {
    this.finish();
    this.gl.useProgram(this.handle);
    for (const [key, u] of this.samplers) this.bindTexture(u, this.shared[key]);
    return this;
  }

  bindTexture(u, tex) {
    const gl = this.gl;
    const t = tex || this.shared[u.kind === '2DShadow' ? '_shadowFallback' : '_fallback'];
    gl.activeTexture(gl.TEXTURE0 + u.unit);
    gl.bindTexture(t.target || gl.TEXTURE_2D, t);
  }

  /** `set({ uFloat: 1, uVec: [x, y], uTex: texture })`; unknown names are ignored. Call after `use()`. */
  set(values) {
    const gl = this.gl;
    for (const key in values) {
      const u = this.uniforms.get(key);
      if (!u) continue;
      const v = values[key];
      if (u.unit >= 0) {
        this.bindTexture(u, v);
        continue;
      }
      switch (u.type) {
        case gl.FLOAT: typeof v === 'number' ? gl.uniform1f(u.loc, v) : gl.uniform1fv(u.loc, v); break;
        case gl.FLOAT_VEC2: gl.uniform2fv(u.loc, v); break;
        case gl.FLOAT_VEC3: gl.uniform3fv(u.loc, v); break;
        case gl.FLOAT_VEC4: gl.uniform4fv(u.loc, v); break;
        case gl.FLOAT_MAT3: gl.uniformMatrix3fv(u.loc, false, v); break;
        case gl.FLOAT_MAT4: gl.uniformMatrix4fv(u.loc, false, v); break;
        case gl.INT_VEC2: gl.uniform2iv(u.loc, v); break;
        case gl.UNSIGNED_INT: gl.uniform1ui(u.loc, v); break;
        default: gl.uniform1i(u.loc, v);
      }
    }
    return this;
  }
}

function formats(gl) {
  return {
    r8: [gl.R8, gl.RED, gl.UNSIGNED_BYTE],
    rg8: [gl.RG8, gl.RG, gl.UNSIGNED_BYTE],
    rgba8: [gl.RGBA8, gl.RGBA, gl.UNSIGNED_BYTE],
    r16f: [gl.R16F, gl.RED, gl.HALF_FLOAT],
    rg16f: [gl.RG16F, gl.RG, gl.HALF_FLOAT],
    rgba16f: [gl.RGBA16F, gl.RGBA, gl.HALF_FLOAT],
    r32f: [gl.R32F, gl.RED, gl.FLOAT],
    rg32f: [gl.RG32F, gl.RG, gl.FLOAT],
    rgba32f: [gl.RGBA32F, gl.RGBA, gl.FLOAT],
    depth24: [gl.DEPTH_COMPONENT24, gl.DEPTH_COMPONENT, gl.UNSIGNED_INT],
    depth32f: [gl.DEPTH_COMPONENT32F, gl.DEPTH_COMPONENT, gl.FLOAT],
  };
}

// Half-float storage also takes plain floats, so callers can always pass a Float32Array.
const uploadType = (gl, type, data) => (type === gl.HALF_FLOAT && data instanceof Float32Array ? gl.FLOAT : type);

/** `format` is a key of `formats()`: 'rgba8', 'rgba16f', 'r32f', 'depth32f', … */
export function createTexture(gl, { w, h, format = 'rgba8', data = null, filter = 'linear', wrap = 'clamp', mips = false, aniso = 1, compare = false }) {
  const [internal, fmt, type] = formats(gl)[format];
  const tex = gl.createTexture();
  Object.assign(tex, { target: gl.TEXTURE_2D, w, h, format, mips });
  gl.bindTexture(gl.TEXTURE_2D, tex);
  gl.pixelStorei(gl.UNPACK_ALIGNMENT, 1);
  gl.texStorage2D(gl.TEXTURE_2D, mips ? Math.floor(Math.log2(Math.max(w, h))) + 1 : 1, internal, w, h);
  if (data) gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, w, h, fmt, uploadType(gl, type, data), data);
  const lin = filter === 'linear';
  const W = wrap === 'repeat' ? gl.REPEAT : gl.CLAMP_TO_EDGE;
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, W);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, W);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, lin ? gl.LINEAR : gl.NEAREST);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, mips ? (lin ? gl.LINEAR_MIPMAP_LINEAR : gl.NEAREST_MIPMAP_NEAREST) : lin ? gl.LINEAR : gl.NEAREST);
  if (compare) {
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_COMPARE_MODE, gl.COMPARE_REF_TO_TEXTURE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_COMPARE_FUNC, gl.LEQUAL);
  }
  if (aniso > 1) {
    const ext = gl.getExtension('EXT_texture_filter_anisotropic');
    if (ext) gl.texParameterf(gl.TEXTURE_2D, ext.TEXTURE_MAX_ANISOTROPY_EXT, Math.min(aniso, gl.getParameter(ext.MAX_TEXTURE_MAX_ANISOTROPY_EXT)));
  }
  if (mips && data) gl.generateMipmap(gl.TEXTURE_2D);
  return tex;
}

/** Uploads a sub-rectangle of a tightly packed full-size array. */
export function updateTexture(gl, tex, data, x, y, w, h) {
  const [, fmt, type] = formats(gl)[tex.format];
  gl.bindTexture(gl.TEXTURE_2D, tex);
  gl.pixelStorei(gl.UNPACK_ALIGNMENT, 1);
  gl.pixelStorei(gl.UNPACK_ROW_LENGTH, tex.w);
  gl.pixelStorei(gl.UNPACK_SKIP_PIXELS, x);
  gl.pixelStorei(gl.UNPACK_SKIP_ROWS, y);
  gl.texSubImage2D(gl.TEXTURE_2D, 0, x, y, w, h, fmt, uploadType(gl, type, data), data);
  gl.pixelStorei(gl.UNPACK_ROW_LENGTH, 0);
  gl.pixelStorei(gl.UNPACK_SKIP_PIXELS, 0);
  gl.pixelStorei(gl.UNPACK_SKIP_ROWS, 0);
}

// Highest sample count up to `want` that all the formats share; 0 means no multisampling.
function commonSamples(gl, internals, want) {
  const lists = internals.map((f) => [...gl.getInternalformatParameter(gl.RENDERBUFFER, f, gl.SAMPLES)]);
  return Math.max(0, ...lists[0].filter((n) => n > 1 && n <= want && lists.every((l) => l.includes(n))));
}

export function generateMips(gl, tex) {
  gl.bindTexture(gl.TEXTURE_2D, tex);
  gl.generateMipmap(gl.TEXTURE_2D);
}

/**
 * Render target. `color` lists formats (one texture each); `depth` is 'texture', 'buffer' or null.
 * With `samples` > 0, draw into it with `bind()` then call `resolve()` before sampling.
 */
export class Target {
  constructor(gl, { w, h, color = ['rgba8'], depth = null, samples = 0, filter = 'linear', wrap = 'clamp', mips = false }) {
    this.gl = gl;
    const internals = [...color.map((f) => formats(gl)[f][0]), ...(depth ? [gl.DEPTH_COMPONENT32F] : [])];
    this.opts = { color, depth, samples: samples && commonSamples(gl, internals, samples), filter, wrap, mips };
    this.resize(w, h);
  }

  resize(w, h) {
    if (this.w === w && this.h === h) return false;
    this.dispose();
    const gl = this.gl;
    const { color, depth, samples, filter, wrap, mips } = this.opts;
    this.w = w;
    this.h = h;
    this.fbo = gl.createFramebuffer();
    gl.bindFramebuffer(gl.FRAMEBUFFER, this.fbo);
    this.color = color.map((format, i) => {
      const t = createTexture(gl, { w, h, format, filter, wrap, mips });
      gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0 + i, gl.TEXTURE_2D, t, 0);
      return t;
    });
    this.buffers = [];
    const renderbuffer = (format, attachment) => {
      const rb = gl.createRenderbuffer();
      gl.bindRenderbuffer(gl.RENDERBUFFER, rb);
      if (samples) gl.renderbufferStorageMultisample(gl.RENDERBUFFER, samples, format, w, h);
      else gl.renderbufferStorage(gl.RENDERBUFFER, format, w, h);
      gl.framebufferRenderbuffer(gl.FRAMEBUFFER, attachment, gl.RENDERBUFFER, rb);
      this.buffers.push(rb);
    };
    this.depth = null;
    if (depth === 'texture') {
      this.depth = createTexture(gl, { w, h, format: 'depth32f', filter: 'nearest' });
      gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.DEPTH_ATTACHMENT, gl.TEXTURE_2D, this.depth, 0);
    } else if (depth === 'buffer' && !samples) {
      renderbuffer(gl.DEPTH_COMPONENT32F, gl.DEPTH_ATTACHMENT);
    }
    this.drawBuffers = color.length ? color.map((_, i) => gl.COLOR_ATTACHMENT0 + i) : [gl.NONE];
    gl.drawBuffers(this.drawBuffers);
    let status = gl.checkFramebufferStatus(gl.FRAMEBUFFER);
    this.msFbo = null;
    if (samples) {
      this.msFbo = gl.createFramebuffer();
      gl.bindFramebuffer(gl.FRAMEBUFFER, this.msFbo);
      color.forEach((format, i) => renderbuffer(formats(gl)[format][0], gl.COLOR_ATTACHMENT0 + i));
      if (depth) renderbuffer(gl.DEPTH_COMPONENT32F, gl.DEPTH_ATTACHMENT);
      gl.drawBuffers(this.drawBuffers);
      if (status === gl.FRAMEBUFFER_COMPLETE) status = gl.checkFramebufferStatus(gl.FRAMEBUFFER);
    }
    if (status !== gl.FRAMEBUFFER_COMPLETE) {
      this.dispose();
      throw new Error(`framebuffer incomplete: 0x${status.toString(16)}`);
    }
    return true;
  }

  bind() {
    const gl = this.gl;
    gl.bindFramebuffer(gl.FRAMEBUFFER, this.msFbo || this.fbo);
    gl.viewport(0, 0, this.w, this.h);
  }

  resolve() {
    if (!this.msFbo) return;
    const gl = this.gl;
    const { w, h } = this;
    gl.bindFramebuffer(gl.READ_FRAMEBUFFER, this.msFbo);
    gl.bindFramebuffer(gl.DRAW_FRAMEBUFFER, this.fbo);
    this.drawBuffers.forEach((att, i) => {
      gl.readBuffer(att);
      gl.drawBuffers(this.drawBuffers.map((a, j) => (j === i ? a : gl.NONE)));
      gl.blitFramebuffer(0, 0, w, h, 0, 0, w, h, gl.COLOR_BUFFER_BIT, gl.NEAREST);
    });
    if (this.depth) gl.blitFramebuffer(0, 0, w, h, 0, 0, w, h, gl.DEPTH_BUFFER_BIT, gl.NEAREST);
    gl.drawBuffers(this.drawBuffers);
    gl.readBuffer(gl.COLOR_ATTACHMENT0);
    gl.bindFramebuffer(gl.FRAMEBUFFER, this.fbo);
  }

  dispose() {
    const gl = this.gl;
    if (!this.fbo) return;
    gl.deleteFramebuffer(this.fbo);
    if (this.msFbo) gl.deleteFramebuffer(this.msFbo);
    this.color.forEach((t) => gl.deleteTexture(t));
    if (this.depth) gl.deleteTexture(this.depth);
    this.buffers.forEach((b) => gl.deleteRenderbuffer(b));
    this.fbo = null;
    this.w = this.h = 0;
  }
}

/** Copies colour and/or depth between same-sized single-sample targets. */
export function blit(gl, src, dst, { color = true, depth = false } = {}) {
  gl.bindFramebuffer(gl.READ_FRAMEBUFFER, src.fbo);
  gl.bindFramebuffer(gl.DRAW_FRAMEBUFFER, dst.fbo);
  const bits = (color ? gl.COLOR_BUFFER_BIT : 0) | (depth ? gl.DEPTH_BUFFER_BIT : 0);
  gl.blitFramebuffer(0, 0, src.w, src.h, 0, 0, dst.w, dst.h, bits, gl.NEAREST);
}

/**
 * Vertex array. `attrs`: [{ loc, size, data, type = FLOAT, normalized, divisor = 0, dynamic }].
 * `draw(n)` draws `n` instances when any attribute has a divisor, otherwise once.
 */
export class Mesh {
  constructor(gl, { attrs, index = null, count = 0, mode = gl.TRIANGLES }) {
    this.gl = gl;
    this.mode = mode;
    this.vao = gl.createVertexArray();
    this.buffers = new Map();
    gl.bindVertexArray(this.vao);
    this.instanced = false;
    for (const a of attrs) {
      const { loc, size, data, type = gl.FLOAT, normalized = false, divisor = 0, dynamic = false } = a;
      const buf = gl.createBuffer();
      gl.bindBuffer(gl.ARRAY_BUFFER, buf);
      gl.bufferData(gl.ARRAY_BUFFER, data, dynamic ? gl.DYNAMIC_DRAW : gl.STATIC_DRAW);
      gl.enableVertexAttribArray(loc);
      gl.vertexAttribPointer(loc, size, type, normalized, 0, 0);
      if (divisor) {
        gl.vertexAttribDivisor(loc, divisor);
        this.instanced = true;
      }
      this.buffers.set(loc, buf);
      if (!count && !divisor && typeof data !== 'number') count = data.length / size;
    }
    this.count = count;
    this.indexType = 0;
    if (index) {
      const ib = gl.createBuffer();
      gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, ib);
      gl.bufferData(gl.ELEMENT_ARRAY_BUFFER, index, gl.STATIC_DRAW);
      this.count = index.length;
      this.indexType = index.BYTES_PER_ELEMENT === 4 ? gl.UNSIGNED_INT : gl.UNSIGNED_SHORT;
    }
    gl.bindVertexArray(null);
  }

  /** Replaces the whole content of one attribute buffer (it may grow or shrink). */
  update(loc, data) {
    const gl = this.gl;
    gl.bindBuffer(gl.ARRAY_BUFFER, this.buffers.get(loc));
    gl.bufferData(gl.ARRAY_BUFFER, data, gl.DYNAMIC_DRAW);
  }

  draw(instances = 1) {
    if (instances < 1) return;
    const gl = this.gl;
    gl.bindVertexArray(this.vao);
    if (this.indexType) {
      if (this.instanced || instances > 1) gl.drawElementsInstanced(this.mode, this.count, this.indexType, 0, instances);
      else gl.drawElements(this.mode, this.count, this.indexType, 0);
    } else if (this.instanced || instances > 1) gl.drawArraysInstanced(this.mode, 0, this.count, instances);
    else gl.drawArrays(this.mode, 0, this.count);
    gl.bindVertexArray(null);
  }
}

/**
 * Per-instance vec4 attributes of many meshes, packed into one buffer that is uploaded once per change. Direct3D pays for
 * every buffer that is rewritten, so meshes whose copies follow the camera must not keep instance buffers of their own.
 */
export class InstanceStream {
  /** `locs`: attribute locations, one vec4 each. */
  constructor(gl, locs) {
    this.gl = gl;
    this.locs = locs;
    this.stride = locs.length * 4; // floats per instance
    this.data = new Float32Array(this.stride * 64);
    this.count = 0;
    this.buffer = gl.createBuffer();
    this.capacity = 0;
  }

  clear() {
    this.count = 0;
  }

  /** Makes room for `n` more instances and returns the index of the first. */
  reserve(n) {
    const first = this.count, need = (first + n) * this.stride;
    if (need > this.data.length) {
      const old = this.data;
      this.data = new Float32Array(Math.max(need, old.length * 2));
      this.data.set(old);
    }
    this.count += n;
    return first;
  }

  upload() {
    const { gl, data } = this;
    if (!this.count) return;
    gl.bindBuffer(gl.ARRAY_BUFFER, this.buffer);
    if (data.byteLength > this.capacity) gl.bufferData(gl.ARRAY_BUFFER, (this.capacity = data.byteLength), gl.DYNAMIC_DRAW);
    gl.bufferSubData(gl.ARRAY_BUFFER, 0, data, 0, this.count * this.stride);
  }

  /** Draws `count` copies of `mesh`, starting with instance `first`. */
  draw(mesh, first, count) {
    if (count < 1) return;
    const { gl, locs, stride } = this;
    gl.bindVertexArray(mesh.vao);
    gl.bindBuffer(gl.ARRAY_BUFFER, this.buffer);
    locs.forEach((loc, k) => {
      gl.enableVertexAttribArray(loc);
      gl.vertexAttribDivisor(loc, 1);
      gl.vertexAttribPointer(loc, 4, gl.FLOAT, false, stride * 4, (first * stride + k * 4) * 4);
    });
    mesh.instanced = true;
    mesh.draw(count);
  }
}

const emptyVaos = new WeakMap();
export function drawFullscreen(gl) {
  if (!emptyVaos.has(gl)) emptyVaos.set(gl, gl.createVertexArray());
  gl.bindVertexArray(emptyVaos.get(gl));
  gl.drawArrays(gl.TRIANGLES, 0, 3);
  gl.bindVertexArray(null);
}

/**
 * Sets the whole raster state so passes never inherit it.
 * blend: null | 'alpha' | 'premul' | 'add' | 'mul' | 'max'; cull: null | 'back' | 'front'.
 */
export function setState(gl, { depth = true, write = true, func = 'lequal', cull = null, blend = null, a2c = false, offset = null } = {}) {
  const on = (cap, v) => (v ? gl.enable(cap) : gl.disable(cap));
  on(gl.DEPTH_TEST, depth || write);
  gl.depthFunc(!depth ? gl.ALWAYS : func === 'less' ? gl.LESS : func === 'equal' ? gl.EQUAL : gl.LEQUAL);
  gl.depthMask(write);
  on(gl.CULL_FACE, cull);
  if (cull) gl.cullFace(cull === 'front' ? gl.FRONT : gl.BACK);
  on(gl.SAMPLE_ALPHA_TO_COVERAGE, a2c);
  on(gl.POLYGON_OFFSET_FILL, offset);
  if (offset) gl.polygonOffset(offset[0], offset[1]);
  on(gl.BLEND, blend);
  if (blend) {
    gl.blendEquation(blend === 'max' ? gl.MAX : gl.FUNC_ADD);
    if (blend === 'alpha') gl.blendFuncSeparate(gl.SRC_ALPHA, gl.ONE_MINUS_SRC_ALPHA, gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
    else if (blend === 'premul') gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
    else if (blend === 'mul') gl.blendFunc(gl.DST_COLOR, gl.ZERO);
    else gl.blendFunc(gl.ONE, gl.ONE);
  }
}

/** Grid of (nx+1)*(nz+1) vertices in the unit square, as vec2 positions plus a triangle index. */
export function gridMesh(nx, nz) {
  const pos = new Float32Array((nx + 1) * (nz + 1) * 2);
  let o = 0;
  for (let j = 0; j <= nz; j++) for (let i = 0; i <= nx; i++) (pos[o++] = i / nx), (pos[o++] = j / nz);
  const index = new Uint32Array(nx * nz * 6);
  o = 0;
  for (let j = 0; j < nz; j++)
    for (let i = 0; i < nx; i++) {
      const a = j * (nx + 1) + i, b = a + 1, c = a + nx + 1, d = c + 1;
      index[o++] = a; index[o++] = c; index[o++] = b;
      index[o++] = b; index[o++] = c; index[o++] = d;
    }
  return { pos, index };
}
