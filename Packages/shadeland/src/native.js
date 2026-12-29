import { createIsland } from './island.js';

globalThis.performance ??= { now: () => Date.now() };
const canvas = { width: 640, height: 360, clientWidth: 640, clientHeight: 360 };
const gl = globalThis.__luciaCreateWebGL2Context(canvas);
if (!gl) throw new Error('Unable to create the island graphics context');
gl.MAX_RENDERBUFFER_SIZE ??= 0x84e8;
const island = createIsland(gl, canvas);
const { ctx } = island;

// Keep a matched color/depth pair in each slot. A stationary animated view can overlap
// this frame's draw with the previous transfer. Navigation and edits always read the new pair.
const slots = [gl.createBuffer(), gl.createBuffer()];
let current = 0, previous = '', painting = false;
function transfer(width, height, key, immediate) {
  const size = width * height * 8;
  if (width !== globalThis.frameWidth || height !== globalThis.frameHeight) {
    globalThis.frameWidth = width;
    globalThis.frameHeight = height;
    globalThis.frameBytes = new Uint8Array(size);
    for (const slot of slots) {
      gl.bindBuffer(gl.PIXEL_PACK_BUFFER, slot);
      gl.bufferData(gl.PIXEL_PACK_BUFFER, size, gl.STREAM_READ);
    }
    previous = '';
  }
  gl.bindBuffer(gl.PIXEL_PACK_BUFFER, slots[current]);
  gl.readPixels(0, 0, width, height, gl.RGBA, gl.UNSIGNED_BYTE, 0);
  gl.bindFramebuffer(gl.READ_FRAMEBUFFER, ctx.targets.comp.fbo);
  gl.readPixels(0, 0, width, height, gl.DEPTH_COMPONENT, gl.FLOAT, size / 2);
  gl.bindFramebuffer(gl.READ_FRAMEBUFFER, null);
  gl.flush();
  if (!immediate && key === previous) gl.bindBuffer(gl.PIXEL_PACK_BUFFER, slots[1 - current]);
  gl.getBufferSubData(gl.PIXEL_PACK_BUFFER, 0, globalThis.frameBytes);
  gl.bindBuffer(gl.PIXEL_PACK_BUFFER, null);
  previous = immediate ? '' : key;
  current = 1 - current;
}

globalThis.drawIsland = (width, height, dt, params, camera, editor) => {
  island.set(params);
  Object.assign(canvas, { width, height, clientWidth: width, clientHeight: height });
  canvas.detailHeight = Math.round(height / ctx.params.resolution);
  ctx.editing = editor;
  island.render(dt, camera);
  // Gusts change every animation frame, even when the camera is stationary.
  const key = camera && { ...camera, wind: undefined };
  transfer(width, height, JSON.stringify([key, params, editor]), !dt || painting);
  const error = gl.getError();
  if (error) throw new Error('Island graphics error 0x' + error.toString(16));
};
globalThis.restoreIsland = (seed, strokes) => {
  previous = '';
  ctx.world.regenerate(seed);
  for (const edit of strokes) ctx.modules.editor.replay(edit);
};
globalThis.paintIsland = event => {
  previous = '';
  if (event.phase !== 'move') painting = event.phase === 'down';
  globalThis.edit = JSON.stringify(ctx.modules.editor.input(event));
};
