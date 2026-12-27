/*
 * Sets the sums of p2g.wgsl back to zero before particles are added again. Only on listed tiles, which are all that can
 * hold anything: clearing the whole buffers would move up to 100 MB per step, too much for a phone or a laptop.
 */

/// Masses and momenta of each cell, see p2g.wgsl.
@group(0) @binding(1) var<storage, read_write> gridSums: array<i32>;
/// Particles in each cell.
@group(0) @binding(2) var<storage, read_write> cellCounts: array<u32>;

@compute @workgroup_size(4, 4, 8)
fn main(@builtin(workgroup_id) workgroup: vec3u, @builtin(local_invocation_id) local: vec3u) {
  let cell = tile_cell(workgroup, local);
  if (any(cell >= params.gridSize)) {
    return;
  }
  let index = cell_index(cell);
  cellCounts[index] = 0u;
  for (var n = 0u; n < 6u; n++) {
    gridSums[index * 6u + n] = 0;
  }
}
