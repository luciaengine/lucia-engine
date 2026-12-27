/*
 * Coarse volume texture for the renderer: bubbles under water and wet rock. Last kernel of a step.
 *
 * Bubbles below the surface are too many and too small to draw one by one. As a density in a volume they make the
 * water milky. The same cells remember where water has been, so that rock stays dark and shiny for a while after a
 * wave.
 */

/// Counts from scatter.wgsl: first the cells of the flat foam map, then bubbles per cell of this volume.
@group(0) @binding(1) var<storage, read> whitewaterCounts: array<u32>;
/// Liquid particles in each solver cell.
@group(0) @binding(2) var<storage, read> cellCounts: array<u32>;
/// Wetness of each volume cell, 0 dry to 1 wet. Kept from step to step.
@group(0) @binding(3) var<storage, read_write> wetness: array<f32>;
/// Output. r: bubbles per cubic centimetre; g: wetness.
@group(0) @binding(4) var outputTexture: texture_storage_3d<rgba16float, write>;

@compute @workgroup_size(4, 4, 4)
fn main(@builtin(global_invocation_id) cell: vec3u) {
  if (any(cell >= params.volumeSize)) {
    return;
  }
  let index = (cell.y * params.volumeSize.x + cell.x) * params.volumeSize.z + cell.z;
  // The counts of this volume come after those of the foam map.
  let foamCells = params.foamMapSize.x * params.foamMapSize.y;

  // Rock dries with a time constant of 9 s.
  var wet = wetness[index] * exp(-params.dt / 9.0);

  // Right after a restart nothing has been wet yet. Pretend that earlier waves reached a little above sea level, with
  // an uneven edge.
  if (params.stepIndex == 0u) {
    let position = vec3f(cell) * 2.0 * params.dx;
    wet = 0.95 * smooth_ramp(0.27, 0.10, position.z - SEA_LEVEL + 0.12 * fbm(position * 5.0, 3));
  }

  // One volume cell covers 2 x 2 x 2 solver cells. With at least two particles in them it is wet; a single stray drop
  // is not enough.
  var liquid = 0u;
  for (var i = 0u; i < 8u; i++) {
    let solverCell = cell * 2u + vec3u(i & 1u, (i >> 1u) & 1u, i >> 2u);
    if (all(solverCell < params.gridSize)) {
      liquid += particle_count(cellCounts[cell_index(solverCell)]);
    }
  }
  if (liquid > 1u) {
    wet = 1.0;
  }
  wetness[index] = wet;

  // Edge of a volume cell in centimetres: 2 dx.
  let edge = params.dx * 200.0;
  // Quality levels have different numbers of whitewater particles, and each stands for more or fewer real bubbles.
  // Scaling to 1.6 million slots makes the water look equally milky on all of them.
  textureStore(
    outputTexture,
    cell,
    vec4f(
      f32(whitewaterCounts[foamCells + index]) / (edge * edge * edge) * 1.6e6 / f32(params.maxWhitewater),
      wet,
      0.0,
      0.0,
    ),
  );
}
