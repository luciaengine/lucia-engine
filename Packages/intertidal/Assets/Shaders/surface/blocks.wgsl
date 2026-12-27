/*
 * Finds the parts of the render grid that need work.
 *
 * Most of the render grid is air or rock. This kernel lists the blocks of 8³ voxels (4³ solver cells) near water,
 * and the surface passes then visit only those. A block that has just run dry is listed once more, which
 * resets it to zero.
 *
 * When:   once per drawn frame, after splat.wgsl and before the other surface passes.
 * Input:  blocksNow. Output: blockList and blockArgs; blocksBefore also tells occupancy.wgsl which blocks have water.
 * The CPU resets blockArgs to (0, 2, 1) before each frame.
 */

/// 1 for each block that holds water now, set by splat.wgsl.
@group(0) @binding(2) var<storage, read> blocksNow: array<u32>;
/// Not zero for blocks that had water in or next to them; afterwards this describes the current frame.
@group(0) @binding(3) var<storage, read_write> blocksBefore: array<u32>;
/// The blocks to work on, packed as x, y, z with 10 bits each.
@group(0) @binding(4) var<storage, read_write> blockList: array<u32>;
/// Size of the indirect dispatches. The first number counts listed blocks.
@group(0) @binding(5) var<storage, read_write> blockArgs: array<atomic<u32>, 4>;

/// Number of blocks along each axis, rounded up.
fn block_grid_size() -> vec3u {
  return (params.surfaceSize + 7u) / 8u;
}

/// Index of a block. x runs fastest, as in the render grid.
fn block_index(block: vec3u) -> u32 {
  return (block.z * block_grid_size().y + block.y) * block_grid_size().x + block.x;
}

/// List blocks with water in them or in a neighbour. Neighbours count because a particle's splat reaches beyond its
/// block.
@compute @workgroup_size(4, 4, 4)
fn main(@builtin(global_invocation_id) block: vec3u) {
  let blockCount = block_grid_size();
  if (any(block >= blockCount)) {
    return;
  }

  // Check the 3 x 3 x 3 blocks around, cut off at the edge of the grid.
  let low = max(block, vec3u(1)) - 1u;
  let high = min(block + 2u, blockCount);
  var found = 0u;
  for (var z = low.z; z < high.z; z++) {
    for (var y = low.y; y < high.y; y++) {
      for (var x = low.x; x < high.x; x++) {
        found |= blocksNow[block_index(vec3u(x, y, z))];
      }
    }
  }

  // Blocks that had water last time are visited once more even if they are dry now. Otherwise old water would stay
  // behind.
  let index = block_index(block);
  if ((found | blocksBefore[index]) != 0u) {
    blockList[atomicAdd(&blockArgs[0], 1u)] = block.x | (block.y << 10u) | (block.z << 20u);
  }
  blocksBefore[index] = found;
}
