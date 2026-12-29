import { createIsland } from '../src/island.js';
export { SCHEMA } from '../src/core/params.js';
export { TOOLS } from '../src/ui/editor.js';

// The renderer owns the context. Track only allocations made by the island.
function resources(context) {
  const handles = new Map(), functions = new Map();
  const gl = new Proxy(context, {
    get(target, key) {
      const value = target[key];
      if (typeof value !== 'function') return value;
      if (!functions.has(key)) functions.set(key, (...args) => {
        const result = value.apply(target, args);
        if (key.startsWith('create') && result) handles.set(result, 'delete' + key.slice(6));
        if (key.startsWith('delete')) handles.delete(args[0]);
        if (key === 'fenceSync') handles.set(result, 'deleteSync');
        return result;
      });
      return functions.get(key);
    },
  });
  return { gl, dispose() {
    for (const [handle, method] of handles) context[method](handle);
    handles.clear();
  } };
}

/** Draw before ordinary opaque objects, with autoClear disabled on the following scene pass. */
export function createShadeland(renderer, options = {}) {
  const { gl, dispose } = resources(renderer.getContext());
  const canvas = {};
  function resize(scale) {
    const { width, height, clientWidth, clientHeight } = renderer.domElement;
    Object.assign(canvas, { width: Math.round(width * scale), height: Math.round(height * scale),
      outputWidth: width, outputHeight: height, clientWidth: clientWidth || width, clientHeight: clientHeight || height });
  }
  function draw(fn) {
    const previous = renderer.getRenderTarget();
    renderer.resetState();
    gl.disable(gl.SCISSOR_TEST);
    gl.pixelStorei(gl.UNPACK_FLIP_Y_WEBGL, false);
    gl.pixelStorei(gl.UNPACK_PREMULTIPLY_ALPHA_WEBGL, false);
    try { return fn(); }
    finally {
      gl.bindVertexArray(null);
      gl.bindBufferBase(gl.UNIFORM_BUFFER, 0, null);
      gl.pixelStorei(gl.UNPACK_ALIGNMENT, 4);
      renderer.resetState();
      renderer.setRenderTarget(previous);
    }
  }
  resize(1);
  let island;
  try { island = draw(() => createIsland(gl, canvas, options)); }
  catch (error) { dispose(); throw error; }
  const { ctx } = island;
  return {
    set: island.set,
    world: Object.fromEntries(Object.entries(ctx.world).map(([key, method]) => [key, (...args) =>
      draw(() => { ctx.frame.upload(); return method.apply(ctx.world, args); })])),
    camera: ctx.camera,
    pointer(event) { return draw(() => { ctx.frame.upload(); return ctx.modules.editor.input(event); }); },
    render(dt, camera) {
      resize(ctx.params.resolution);
      let view;
      if (camera) {
        if (!camera.isPerspectiveCamera) throw new TypeError('Expected a perspective camera');
        camera.updateWorldMatrix(true, false);
        const m = camera.matrixWorld.elements;
        const eye = m.slice(12, 15), right = m.slice(0, 3), up = m.slice(4, 7), fwd = m.slice(8, 11).map(x => -x);
        view = { eye, right, up, fwd, aspect: camera.aspect, near: camera.near, far: camera.far,
          tanHalf: 1 / camera.projectionMatrix.elements[5] };
      }
      draw(() => island.render(dt, view));
    },
    dispose,
  };
}
