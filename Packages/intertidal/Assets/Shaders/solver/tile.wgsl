/*
 * Shared by the grid kernels that only visit places near water; tiles.wgsl makes the list.
 *
 * A tile is a block of 4 x 4 x 8 cells, the size of one workgroup. Most of the inlet is air or rock, so visiting only
 * tiles near water leaves out about three quarters of the grid. Those kernels are dispatched indirectly, one workgroup
 * for each listed tile.
 */

/// Tiles near water. Each entry packs the tile's x, y and z into 10 bits each.
@group(0) @binding(9) var<storage, read> tileList: array<u32>;

/// The cell an invocation is responsible for. It can lie outside the grid, whose size need not be a multiple of a tile.
fn tile_cell(workgroup: vec3u, local: vec3u) -> vec3u {
  let packed = tileList[workgroup.x];
  return vec3u(packed & 1023u, (packed >> 10u) & 1023u, packed >> 20u) * vec3u(4u, 4u, 8u) + local;
}
