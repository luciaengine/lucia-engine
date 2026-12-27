/*
 * Builds the pressure equations of a grid with cells twice as wide. Adaptive solver only.
 *
 * Sweeps (sor.wgsl) are quick to remove errors between neighbours and slow to remove those that span the inlet, because
 * each sweep passes a correction on by one cell only. On a coarser grid, the wide errors are only half as many cells
 * wide, and there is an eighth of the work. So after two sweeps, what is still wrong is handed to a coarse grid, solved
 * there, and the answer is added back (refine.wgsl). With this correction, six sweeps do for this solver's equations what
 * took 28 without. What is left is an error in speed of about 3 mm/s at Medium. The method is known as two-grid or
 * multigrid; blocks of cells that share one correction are called aggregates.
 *
 * All cells of a block get the same correction, so the equation of a block is the sum of those of its cells. Couplings
 * inside the block cancel out, and those to other blocks add up.
 *
 * One workgroup handles the 2 x 2 x 4 blocks of one tile.
 */

/// xyz: open fractions of the lower faces, which are the couplings between water cells.
@group(0) @binding(1) var<storage, read> openFractions: array<vec4f>;
/// 1 where pressure is solved for.
@group(0) @binding(2) var<storage, read> activeCells: array<u32>;
/// Per cell: what its equation is still off by, and its diagonal (residual() in sor.wgsl).
@group(0) @binding(3) var<storage, read> cellErrors: array<vec2f>;
/// Output: the equations of the blocks, in the format of matrixlists.wgsl. The lists of plain rows stay empty.
@group(0) @binding(4) var<storage, read_write> coarseMatrix: Matrix;
/// Output: zero, as the first guess of the correction.
@group(0) @binding(5) var<storage, read_write> coarsePressure: array<f32>;

struct Matrix {
  counts: array<atomic<u32>, 4>,
  words: array<u32>,
}

@compute @workgroup_size(2, 2, 4)
fn main(@builtin(workgroup_id) workgroup: vec3u, @builtin(local_invocation_id) local: vec3u) {
  let corner = tile_cell(workgroup, local * 2u);
  if (any(corner >= params.gridSize)) {
    return;
  }
  let block = corner / 2u;
  let size = level_size();
  let blockIndex = (block.y * size.x + block.x) * size.z + block.z;
  coarsePressure[blockIndex] = 0.0;

  let strides = cell_strides();
  var error = 0.0;
  var diagonal = 0.0;
  var weights = array<f32, 6>();
  for (var i = 0u; i < 8u; i++) {
    let side = vec3u(i & 1u, (i >> 1u) & 1u, i >> 2u);
    let cell = corner + side;
    if (any(cell >= params.gridSize)) {
      continue;
    }
    let index = cell_index(cell);
    // Active cells never lie at the edge of the grid, so their neighbours exist.
    if (activeCells[index] == 0u) {
      continue;
    }
    error += cellErrors[index].x;
    diagonal += cellErrors[index].y;

    for (var axis = 0u; axis < 3u; axis++) {
      let lower = openFractions[index][axis] * f32(activeCells[index - strides[axis]]);
      let upper = openFractions[index + strides[axis]][axis] * f32(activeCells[index + strides[axis]]);
      if (side[axis] == 0u) {
        weights[axis] += lower;
        diagonal -= upper;
      } else {
        diagonal -= lower;
        weights[axis + 3u] += upper;
      }
    }
  }

  // No water, or water without any link to air or other blocks, whose pressure is arbitrary.
  if (diagonal < 1e-3) {
    return;
  }
  let color = (block.x + block.y + block.z) & 1u;
  let word = full_row(color, atomicAdd(&coarseMatrix.counts[list_of(color, true)], 1u));
  coarseMatrix.words[word] = blockIndex;
  coarseMatrix.words[word + 1u] = bitcast<u32>(error);
  coarseMatrix.words[word + 2u] = bitcast<u32>(1.0 / diagonal);
  for (var n = 0u; n < 6u; n++) {
    coarseMatrix.words[word + 3u + n] = bitcast<u32>(weights[n]);
  }
}
