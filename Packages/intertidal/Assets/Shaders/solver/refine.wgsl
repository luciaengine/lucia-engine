/*
 * Adds the correction found on the coarse grid to the pressure (see coarsen.wgsl). Adaptive solver only.
 */

@group(0) @binding(1) var<storage, read> coarsePressure: array<f32>;
/// 1 where pressure is solved for.
@group(0) @binding(2) var<storage, read> activeCells: array<u32>;
@group(0) @binding(3) var<storage, read_write> pressure: array<f32>;

/// A correction that is the same for a whole block changes in steps. Steps cost more energy than the smooth ramp they
/// stand for, so the coarse solve makes them too small, by about this factor.
const BOOST = 1.9;

@compute @workgroup_size(4, 4, 8)
fn main(@builtin(workgroup_id) workgroup: vec3u, @builtin(local_invocation_id) local: vec3u) {
  let cell = tile_cell(workgroup, local);
  if (any(cell >= params.gridSize)) {
    return;
  }
  let index = cell_index(cell);
  if (activeCells[index] != 0u) {
    let size = level_size();
    let block = cell / 2u;
    pressure[index] += BOOST * coarsePressure[(block.y * size.x + block.x) * size.z + block.z];
  }
}
