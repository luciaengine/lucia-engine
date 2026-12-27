/*
 * Finds the tiles of the solver grid that are near water (see tile.wgsl), so that the grid kernels can skip the rest.
 *
 * When:   every step, right after p2g.wgsl has marked the tiles that hold particles.
 * Input:  tilesNow. Output: tileList and tileArgs.
 *
 * Tiles around a marked one are listed as well, because the grid is read and written up to two cells away from a
 * particle. A tile that has just run dry is listed once more, which resets its cells. So cells that are not listed
 * always hold what an empty cell should.
 */

/// 1 for each tile that holds liquid particles.
@group(0) @binding(1) var<storage, read> tilesNow: array<u32>;
/// Not zero for tiles that had water in or next to them in the last step.
@group(0) @binding(2) var<storage, read_write> tilesBefore: array<u32>;
/// Output: the tiles to visit, packed as x, y, z with 10 bits each.
@group(0) @binding(3) var<storage, read_write> tileList: array<u32>;
/// Output: size of the indirect dispatches. The first number counts listed tiles and is zeroed before.
@group(0) @binding(4) var<storage, read_write> tileArgs: array<atomic<u32>, 4>;

@compute @workgroup_size(4, 4, 4)
fn main(@builtin(global_invocation_id) tile: vec3u) {
  let tileCount = tile_grid_size();
  if (any(tile >= tileCount)) {
    return;
  }

  // Check the 3 x 3 x 3 tiles around, cut off at the edge of the grid.
  let low = max(tile, vec3u(1)) - 1u;
  let high = min(tile + 2u, tileCount);
  var found = 0u;
  for (var y = low.y; y < high.y; y++) {
    for (var x = low.x; x < high.x; x++) {
      for (var z = low.z; z < high.z; z++) {
        found |= tilesNow[tile_index(vec3u(x, y, z))];
      }
    }
  }

  let index = tile_index(tile);
  if ((found | tilesBefore[index]) != 0u) {
    tileList[atomicAdd(&tileArgs[0], 1u)] = tile.x | (tile.y << 10u) | (tile.z << 20u);
  }
  tilesBefore[index] = found;
}
