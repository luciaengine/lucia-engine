// Three maps a changed vertex range to one queue.writeBuffer. With hundreds
// of scattered contacts, pack those ranges once and let a workgroup per run
// copy the words into Three's resident buffer. No colour conversion, atomics,
// readback or changes to the vertex layout are involved.
const regionPass = { label: 'terrain scatter' }
const maxChunk = 1024
const batchThreshold = 48
const capacity = 2 * 1024 * 1024
const shader = `
@group(0) @binding(0) var<storage, read> edits: array<u32>;
@group(0) @binding(1) var<storage, read_write> vertices: array<u32>;

@compute @workgroup_size(128)
fn applyRanges(@builtin(workgroup_id) groupId: vec3<u32>,
               @builtin(local_invocation_index) lane: u32) {
  let h = groupId.x * 3u;
  let dest = edits[h];
  let src = edits[h + 1u];
  let length = edits[h + 2u];
  for (var i = lane; i < length; i += 128u) {
    vertices[dest + i] = edits[src + i];
  }
}
`

// Offsets are 32-bit words. Chunks are disjoint because mesh ranges are
// sorted and non-overlapping. Return zero before writing on overflow.
export function packRegions(src, ranges, packed) {
  let groups = 0, words = 0, end = 0
  for (let i = 0; i < ranges.length; i++) {
    const { start, count } = ranges[i]
    if (start < end || count <= 0 || start + count > src.length) return 0
    end = start + count
    groups += Math.ceil(count / maxChunk)
    words += count
  }
  if (groups > 65535 || groups * 3 + words > packed.length) return 0
  let header = 0, cursor = groups * 3
  for (let i = 0; i < ranges.length; i++) {
    const { start, count } = ranges[i]
    for (let j = 0; j < count; j += maxChunk) {
      packed[header++] = start + j
      packed[header++] = cursor + j
      packed[header++] = Math.min(maxChunk, count - j)
    }
    // Copy word pairs without allocating a typed array view per run.
    // Preserve the bit pattern of both words.
    const last = start + count - 1
    let j = start
    for (; j < last; j += 2) {
      packed[cursor] = src[j]
      packed[cursor + 1] = src[j + 1]
      cursor += 2
    }
    if (j === last) packed[cursor++] = src[j]
  }
  return cursor
}

export function regionBatch(device, target, array, flags) {
  const packed = new Uint32Array(Math.min(capacity, array.byteLength) / 4)
  const src = new Uint32Array(array.buffer, array.byteOffset, array.length)
  const staging = device.createBuffer({ label: 'Treadmarks changes', size: packed.byteLength,
    usage: flags.STORAGE | flags.COPY_DST })
  const pipeline = device.createComputePipeline({
    label: 'Treadmarks changed vertices', layout: 'auto',
    compute: { module: device.createShaderModule({ code: shader }), entryPoint: 'applyRanges' },
  })
  const group = device.createBindGroup({
    layout: pipeline.getBindGroupLayout(0),
    entries: [
      { binding: 0, resource: { buffer: staging } },
      { binding: 1, resource: { buffer: target } },
    ],
  })
  const commands = [null]
  return {
    bytes: packed.byteLength,
    write(ranges) {
      if (ranges.length < batchThreshold) return false
      const words = packRegions(src, ranges, packed)
      if (!words || packed[1] / 3 > device.limits.maxComputeWorkgroupsPerDimension) return false
      device.queue.writeBuffer(staging, 0, packed, 0, words)
      const encoder = device.createCommandEncoder()
      const pass = encoder.beginComputePass(regionPass)
      pass.setPipeline(pipeline)
      pass.setBindGroup(0, group)
      // The first payload offset is three words per run.
      pass.dispatchWorkgroups(packed[1] / 3)
      pass.end()
      commands[0] = encoder.finish()
      device.queue.submit(commands)
      commands[0] = null
      return true
    },
    dispose() { staging.destroy() },
  }
}

// Request combined vertex/storage usage before the first draw. Three still
// owns the target and releases it with the geometry. A renderer which already
// allocated a vertex-only buffer keeps the normal partial update path.
export function bindRegions(mesh, buffer, bed, bytes) {
  let batch, backend, device, resident, version = -1
  const after = mesh.onAfterRender
  function prepare(renderer) {
    const next = renderer?.backend
    const current = next?.isWebGPUBackend ? next.get?.(buffer)?.buffer : undefined
    if (next === backend && next?.device === device && current === resident) return
    // Recovery can replace the device before Three retires its old
    // attributes. A buffer belonging to the old device is never bindable.
    const orphan = next === backend && current && current === resident && device !== next.device
    if (backend) {
      batch?.dispose()
      batch = resident = null
      bytes.staging = 0
      version = -1
      // The other renderer may have missed edits consumed by this one.
      buffer.clearUpdateRanges()
      buffer.needsUpdate = true
    }
    backend = next
    device = next?.device
    resident = current
    if (orphan) return
    const flags = globalThis.GPUBufferUsage
    if (!next?.isWebGPUBackend || !device || !flags || !next.createStorageAttribute || !next.get ||
      device.limits.maxComputeInvocationsPerWorkgroup < 128 || device.limits.maxComputeWorkgroupSizeX < 128 ||
      device.limits.maxStorageBuffersPerShaderStage < 2 ||
      buffer.array.byteLength > device.limits.maxStorageBufferBindingSize) return
    if (!resident) {
      next.createStorageAttribute(buffer)
      resident = next.get(buffer)?.buffer
    }
    if (!(resident?.usage & flags.STORAGE)) return
    batch = regionBatch(device, resident, buffer.array, flags)
    bytes.staging = batch.bytes
  }
  mesh.onBeforeRender = prepare
  mesh.onAfterRender = renderer => {
    after()
    if (batch && renderer?.backend === backend) version = buffer.version
  }
  bed.batch = {
    write(ranges) {
      return batch && buffer.version === version && backend.device === device &&
        backend.get(buffer)?.buffer === resident && batch.write(ranges)
    },
    dispose() {
      batch?.dispose()
      backend = device = batch = resident = null
      bytes.staging = 0
    },
  }
}
