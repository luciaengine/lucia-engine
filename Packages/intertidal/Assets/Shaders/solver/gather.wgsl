/*
 * Reading the water velocity from the grid at any point. Used by liquid and whitewater particles. Needs `params` and
 * `gridVelocity`. The distance to the rock is in solid.wgsl.
 *
 * Near the surface some faces around a point hold no trustworthy velocity. Those take the mean of the good ones. It
 * is a cheap stand-in for extrapolating the velocity into the air over several passes.
 */

/// One velocity component at a position. xyz: its gradient in 1/s; w: its value in m/s, or 1e9 when no face around
/// the point holds a valid one.
fn sample_face_velocity(position: vec3f, axis: u32) -> vec4f {
  // This component is stored on the lower faces along its own axis, and so in the middle of the other two.
  var shift = vec3f(0.5);
  shift[axis] = 0.0;
  let spot = grid_spot(position * params.invDx - shift);
  let index = spot.index;
  let fraction = spot.fraction;

  // The eight faces around the point. Four columns are listed here; +1 is the next face up in each.
  let strides = cell_strides();
  var columns = array(index, index + strides.x, index + strides.y, index + strides.y + strides.x);

  // Read them and rate each: 2 final after the pressure solve, 1 only touched by particles, 0 nothing there.
  var values: array<f32, 8>;
  var ratings: array<u32, 8>;
  var best = 0u;
  var allFinal = true;
  for (var i = 0u; i < 8u; i++) {
    let face = gridVelocity[columns[i & 3u] + (i >> 2u)];
    let bits = u32(face.w);
    let rating = select(select(0u, 1u, (bits & (1u << axis)) != 0u), 2u, (bits & (8u << axis)) != 0u);
    values[i] = face[axis];
    ratings[i] = rating;
    best = max(best, rating);
    allFinal = allFinal && rating == 2u;
  }

  if (best == 0u) {
    return vec4f(0, 0, 0, 1e9);
  }

  // Keep only the faces with the best rating and give the others their mean.
  if (!allFinal) {
    var mean = 0.0;
    var count = 0.0;
    for (var i = 0u; i < 8u; i++) {
      if (ratings[i] == best) {
        mean += values[i];
        count += 1.0;
      }
    }
    mean /= count;
    for (var i = 0u; i < 8u; i++) {
      if (ratings[i] != best) {
        values[i] = mean;
      }
    }
  }

  // Trilinear interpolation: first along z for the four columns, then x, then y. The differences along the way are
  // the derivatives of the interpolated value, so the gradient costs next to nothing.
  let bottom = vec4f(values[0], values[1], values[2], values[3]);
  let top = vec4f(values[4], values[5], values[6], values[7]);
  let alongZ = mix(bottom, top, fraction.z);
  let differenceZ = top - bottom;
  let alongX = mix(alongZ.xz, alongZ.yw, fraction.x);
  return
    vec4f(
      mix(alongZ.y - alongZ.x, alongZ.w - alongZ.z, fraction.y) * params.invDx,
      (alongX.y - alongX.x) * params.invDx,
      mix(
        mix(differenceZ.x, differenceZ.y, fraction.x),
        mix(differenceZ.z, differenceZ.w, fraction.x),
        fraction.y,
      ) * params.invDx,
      mix(alongX.x, alongX.y, fraction.y),
    );
}

/// Water velocity at a position in m/s, or `fallback` if any of its components is unknown there.
fn sample_velocity(position: vec3f, fallback: vec3f) -> vec3f {
  let vx = sample_face_velocity(position, 0u).w;
  let vy = sample_face_velocity(position, 1u).w;
  let vz = sample_face_velocity(position, 2u).w;
  return select(vec3f(vx, vy, vz), fallback, max(vx, max(vy, vz)) > 1e8);
}
