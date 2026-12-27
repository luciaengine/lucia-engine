/*
 * Highest and lowest density per block of 8³ voxels, so that rays can skip space where nothing happens.
 *
 * When:   once per drawn frame, after the density has been smoothed.
 * Input:  densityIn. Output: a small texture with one texel per block, read by water_march in water.wgsl.
 * A ray looking for water may jump over a block whose highest value is below the surface level, and one looking for
 * the way out over a block whose lowest value is above it.
 */

/// The finished surface density, one value per voxel, x fastest.
@group(0) @binding(1) var<storage, read> densityIn: array<f32>;
/// Not zero for blocks with water in them or next to them (blocks.wgsl).
@group(0) @binding(3) var<storage, read> blocksBefore: array<u32>;
/// Result: red = highest, green = lowest density of the block.
@group(0) @binding(2) var outputTexture: texture_storage_3d<rgba16float, write>;

/// Find both extremes of one block.
@compute @workgroup_size(4, 4, 4)
fn main(@builtin(global_invocation_id) block: vec3u) {
  if (any(block * 8u >= params.surfaceSize)) {
    return;
  }

  // Far from water everything is zero, and need not be read.
  let blockCount = (params.surfaceSize + 7u) / 8u;
  if (blocksBefore[(block.z * blockCount.y + block.y) * blockCount.x + block.x] == 0u) {
    textureStore(outputTexture, block, vec4f(0));
    return;
  }

  // The loops reach one voxel beyond the block on every side: a ray inside the block reads interpolated values, which
  // can depend on the voxels next door.
  var highest = 0.0;
  var lowest = 1.0;
  let gridSize = vec3i(params.surfaceSize);
  for (var z = -1; z < 9; z++) {
    for (var y = -1; y < 9; y++) {
      let voxel = clamp(vec3i(block * 8u) + vec3i(0, y, z), vec3i(0), gridSize - 1);
      let rowStart = (voxel.z * gridSize.y + voxel.y) * gridSize.x;
      for (var x = -1; x < 9; x++) {
        let density = densityIn[rowStart + clamp(i32(block.x * 8u) + x, 0, gridSize.x - 1)];
        highest = max(highest, density);
        lowest = min(lowest, density);
      }
    }
  }
  textureStore(outputTexture, block, vec4f(highest, lowest, 0, 0));
}
