/*
 * Step 2 of 3 of preparing the rock for the solver. Runs twice, when a simulation is created.
 *
 * The drawn rock has bumps and cracks smaller than a cell. The solver cannot resolve those; they would only trap
 * particles and give jagged faces. Two passes of a small blur remove them.
 */

/// Signed distance to the rock, metres.
@group(0) @binding(1) var<storage, read> solidIn: array<f32>;
/// The same, smoothed.
@group(0) @binding(2) var<storage, read_write> solidOut: array<f32>;

/// Distance at a grid point. Points outside the grid take the value at its edge.
fn distance_at(point: vec3i) -> f32 {
  let inside = vec3u(clamp(point, vec3i(0), vec3i(params.gridSize) - 1));
  return solidIn[cell_index(inside)];
}

/// Average over the 3 x 3 x 3 neighbours with weights 1-2-1 along each axis. They add up to 4^3 = 64.
@compute @workgroup_size(4, 4, 8)
fn blur(@builtin(global_invocation_id) cell: vec3u) {
  if (any(cell >= params.gridSize)) {
    return;
  }

  var sum = 0.0;
  for (var i = 0; i < 27; i++) {
    // Count through the offsets -1..1 on all three axes.
    let offset = vec3i(i % 3, i / 3 % 3, i / 9) - 1;
    let weight = 2 - abs(offset);
    sum += distance_at(vec3i(cell) + offset) * f32(weight.x * weight.y * weight.z);
  }
  solidOut[cell_index(cell)] = sum / 64.0;
}
