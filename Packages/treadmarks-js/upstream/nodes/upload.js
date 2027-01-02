// Three r185-r188 uploads a whole DataTexture on needsUpdate. Keep storage,
// lifetime and binding ownership with Three. Only the subimage call needs a
// native handle. All descriptors are reused and all offsets are in bytes.
export function regionWriter(renderer, texture) {
  const backend = renderer?.backend
  if (!backend?.isWebGPUBackend && !backend?.isWebGLBackend)
    throw TypeError('Expected an initialized WebGPURenderer')
  const { data, width } = texture.image
  renderer.initTexture(texture)
  const resident = backend.get(texture)
  if (backend.isWebGPUBackend) {
    if (!resident.texture || !backend.device?.queue) throw Error('Missing WebGPU texture storage')
    const destination = { texture: resident.texture, origin: { x: 0, y: 0 } }
    const layout = { offset: 0, bytesPerRow: width * 4 }
    const extent = { width: 0, height: 0 }
    return {
      begin() {},
      write(x, y, w, h) {
        destination.origin.x = x
        destination.origin.y = y
        layout.offset = (y * width + x) * 4
        extent.width = w
        extent.height = h
        backend.device.queue.writeTexture(destination, data, layout, extent)
      },
      end() {},
    }
  }

  const { gl, state } = backend
  if (!resident.textureGPU || !state?.parameters || !gl) throw Error('Missing WebGL2 texture storage')
  // Use Three's cache, including the active unit. Direct gl.bindTexture can
  // otherwise leave later materials drawing from a different sampler.
  const keys = [gl.UNPACK_ROW_LENGTH, gl.UNPACK_ALIGNMENT, gl.UNPACK_FLIP_Y_WEBGL,
    gl.UNPACK_PREMULTIPLY_ALPHA_WEBGL, gl.UNPACK_SKIP_PIXELS, gl.UNPACK_SKIP_ROWS]
  const defaults = [0, 4, false, false, 0, 0]
  const desired = [width, 1, false, false, 0, 0]
  const saved = defaults.slice()
  let previous, type
  return {
    begin() {
      const bound = state.currentBoundTextures[state.currentTextureSlot]
      previous = bound?.texture
      type = bound?.type
      state.bindTexture(gl.TEXTURE_2D, resident.textureGPU)
      for (let i = 0; i < keys.length; ++i) {
        saved[i] = state.parameters[keys[i]] ?? defaults[i]
        state.pixelStorei(keys[i], desired[i])
      }
    },
    write(x, y, w, h) {
      gl.texSubImage2D(gl.TEXTURE_2D, 0, x, y, w, h, gl.RGBA, gl.UNSIGNED_BYTE, data, (y * width + x) * 4)
    },
    end() {
      for (let i = 0; i < keys.length; ++i) state.pixelStorei(keys[i], saved[i])
      if (type !== gl.TEXTURE_2D) state.unbindTexture()
      if (type !== undefined) state.bindTexture(type, previous)
      previous = undefined
    },
  }
}
