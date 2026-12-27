/*
 * Distance to the rock at any point, and the direction away from it. Used by liquid and whitewater particles. Needs
 * `params` and `solidDistance`.
 */

/// Signed distance to the rock in metres, negative inside. Stored at cell corners, so there is no half-cell shift.
fn sample_solid(position: vec3f) -> f32 {
  let spot = grid_spot(position * params.invDx);
  let strides = cell_strides();
  let columns = spot.index + vec4u(0u, strides.x, strides.y, strides.y + strides.x);
  return
    trilinear(
      vec4f(solidDistance[columns.x], solidDistance[columns.y], solidDistance[columns.z], solidDistance[columns.w]),
      vec4f(
        solidDistance[columns.x + 1u],
        solidDistance[columns.y + 1u],
        solidDistance[columns.z + 1u],
        solidDistance[columns.w + 1u],
      ),
      spot.fraction,
    );
}

/// Unit vector away from the rock: the direction in which the distance grows fastest, from central differences over
/// 0.7 cells to either side. The tiny upward part keeps it defined where the distance is flat.
fn solid_normal(position: vec3f) -> vec3f {
  let reach = params.dx * 0.7;
  let e = vec2f(reach, 0);
  return
    normalize(
      vec3f(
        sample_solid(position + e.xyy) - sample_solid(position - e.xyy),
        sample_solid(position + e.yxy) - sample_solid(position - e.yxy),
        sample_solid(position + e.yyx) - sample_solid(position - e.yyx),
      ) + vec3f(0, 0, 1e-6),
    );
}
