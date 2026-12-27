/*
 * SPH: velocity of the water on the grid, momentum / mass. Runs after p2g.wgsl.
 *
 * The SPH particles do not need a grid, but foam, bubbles and spray are carried along by this one. No pressure is
 * solved here; the particles have done that among themselves.
 */

/// Sums from p2g.wgsl: per cell 3 masses, then 3 momenta, in fixed point.
@group(0) @binding(1) var<storage, read> gridSums: array<i32>;
/// Output. xyz: velocity on the cell's lower faces, m/s. w: validity bits, 1 << axis if particles touched the face.
@group(0) @binding(2) var<storage, read_write> gridVelocity: array<vec4f>;

@compute @workgroup_size(4, 4, 8)
fn main(@builtin(workgroup_id) workgroup: vec3u, @builtin(local_invocation_id) local: vec3u) {
  let cell = tile_cell(workgroup, local);
  if (any(cell >= params.gridSize)) {
    return;
  }
  let index = cell_index(cell);
  let mass = vec3f(vec3i(gridSums[index * 6u], gridSums[index * 6u + 1u], gridSums[index * 6u + 2u]));
  let momentum = vec3f(vec3i(gridSums[index * 6u + 3u], gridSums[index * 6u + 4u], gridSums[index * 6u + 5u]));
  let touched = mass > vec3f(8.0);
  let velocity = select(vec3f(0), momentum / max(mass, vec3f(1)), touched);
  gridVelocity[index] = vec4f(velocity, f32(u32(touched.x) + 2u * u32(touched.y) + 4u * u32(touched.z)));
}
