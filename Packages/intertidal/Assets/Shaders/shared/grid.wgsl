/*
 * The parameters of the simulation, and how cells and particles are numbered in their buffers. Needs common.wgsl.
 */

@group(0) @binding(0) var<uniform> params: Params;

/// Place of a cell in every buffer of the solver grid. Cells on top of each other are neighbours in memory.
fn cell_index(cell: vec3u) -> u32 {
  return (cell.y * params.gridSize.x + cell.x) * params.gridSize.z + cell.z;
}

/// Distance in memory from a cell to the next one along x, y and z.
fn cell_strides() -> vec3u {
  return vec3u(params.gridSize.z, params.gridSize.x * params.gridSize.z, 1u);
}

/// Number of tiles of 4 x 4 x 8 cells along each axis, rounded up (see tile.wgsl).
fn tile_grid_size() -> vec3u {
  return (params.gridSize + vec3u(3u, 3u, 7u)) / vec3u(4u, 4u, 8u);
}

/// Place of a tile in the buffers that hold one value per tile.
fn tile_index(tile: vec3u) -> u32 {
  let size = tile_grid_size();
  return (tile.y * size.x + tile.x) * size.z + tile.z;
}

/// Place in a long list. WebGPU limits how many workgroups fit along one axis, so lists are dispatched in rows of 65536
/// (see `linear` in gpu.ts).
fn list_index(invocation: vec3u) -> u32 {
  return invocation.x + invocation.y * 65536u;
}

/// A point between the values of a grid: index of the lowest of the eight around it, and how far it is towards the next.
struct GridSpot {
  index: u32,
  fraction: vec3f,
}

/// Find the values around a position that is given in cells. Outside the grid the nearest place inside counts.
fn grid_spot(position: vec3f) -> GridSpot {
  let inside = clamp(position, vec3f(0), vec3f(params.gridSize) - 1.01);
  let base = vec3u(inside);
  return GridSpot(cell_index(base), inside - vec3f(base));
}

/// Interpolate between eight values, along z, x and y in turn. Each vector holds the columns (0, 0), (1, 0), (0, 1) and
/// (1, 1) along x and y.
fn trilinear(bottom: vec4f, top: vec4f, fraction: vec3f) -> f32 {
  let alongZ = mix(bottom, top, fraction.z);
  let alongX = mix(alongZ.xz, alongZ.yw, fraction.x);
  return mix(alongX.x, alongX.y, fraction.y);
}
