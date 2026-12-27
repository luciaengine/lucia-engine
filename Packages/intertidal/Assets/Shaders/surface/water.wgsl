/*
 * Questions a ray can ask about the water: where does it hit, and which way does the surface face there?
 *
 * Inside the solver box the answers come from the density texture made by the surface passes. Beyond it the open sea
 * is drawn from the same wave formulas that drive the simulation (waves.wgsl), so there is no visible seam. Used by
 * waterg.wgsl for the first hit, and while shading for refracted and reflected rays. Needs `params`, `view` with its
 * helpers, and the rock's box.
 */

/// Smoothed water density, 0 air to 1 water, one texel per voxel.
@group(1) @binding(3) var surfaceTexture: texture_3d<f32>;
/// Highest (red) and lowest (green) density per block of 8³ voxels (occupancy.wgsl).
@group(1) @binding(4) var occupancyTexture: texture_3d<f32>;

/// The density at which the surface is drawn.
const WATER_LEVEL_SET = 0.36;

/// Signed field of the water: negative inside it, zero at the surface, positive in the air. Not a distance.
fn water_field(position: vec3f) -> f32 {
  return
    WATER_LEVEL_SET - textureSampleLevel(
      surfaceTexture,
      linearSampler,
      position / (vec3f(params.surfaceSize) * params.voxel),
      0.0,
    ).r;
}

/// Whether a point, seen from above, belongs to the solver box or the land around it.
/// The open sea is drawn everywhere else, also behind the rocks.
fn inside_box(position: vec2f) -> bool {
  let farCorner = ROCK_ORIGIN.xy + ROCK_SIZE.xy;
  return
    position.y > 3.0 * params.dx
      && position.x < DOMAIN.x - 3.0 * params.dx
      && position.x > ROCK_ORIGIN.x
      && position.y < farCorner.y;
}

/// Follow a ray through the solver box until it crosses the surface, and return the distance of the crossing.
///
/// `side` = 1 starts in the air and looks for water, -1 starts in water and looks for the way out: it stops where
/// side * field changes to <= 0. Returns `maxDistance` when that does not happen.
fn water_march(origin: vec3f, direction: vec3f, minDistance: f32, maxDistance: f32, side: f32) -> f32 {
  // The part of the ray inside the box, a few cells in from the edges.
  let inverse = safe_inverse(direction);
  let range =
    ray_box(origin, inverse, vec3f(params.dx, 3.0 * params.dx, params.dx), DOMAIN - vec3f(3.0, 1.0, 1.0) * params.dx);
  var t = max(minDistance, range.x + 1e-4);
  let end = min(maxDistance, range.y - 1e-4);
  let blockSize = 8.0 * params.voxel;

  // The last sample before the surface: its distance (-1 = none yet) and its value.
  var previousT = -1.0;
  var previousValue = 0.0;

  for (var i = 0; i < 260 && t < end; i++) {
    let position = origin + direction * t;

    // Skip a whole block if the surface cannot be in it: jump to where the ray leaves it.
    let block = floor(position / blockSize);
    let extremes = textureLoad(occupancyTexture, vec3i(block), 0).rg;
    if ((side > 0.0 && extremes.r < WATER_LEVEL_SET) || (side < 0.0 && extremes.g > WATER_LEVEL_SET)) {
      let exits = max((block * blockSize - origin) * inverse, ((block + 1.0) * blockSize - origin) * inverse);
      t = max(min(exits.x, min(exits.y, exits.z)), t) + 1e-4;
      previousT = -1.0;
      continue;
    }

    let value = water_field(position) * side;
    if (value <= 0.0) {
      // Already across at the first sample: there is nothing to refine.
      if (previousT < 0.0) {
        return t;
      }

      // The crossing lies between the last two samples. Narrow it down four times: guess it on a straight line
      // between the two values, but stay a tenth away from both ends, or one end might never move.
      var nearT = previousT;
      var nearValue = previousValue;
      var farT = t;
      var farValue = value;
      for (var k = 0; k < 4; k++) {
        let middleT = mix(nearT, farT, clamp(nearValue / (nearValue - farValue), 0.1, 0.9));
        let middleValue = water_field(origin + direction * middleT) * side;
        if (middleValue > 0.0) {
          nearT = middleT;
          nearValue = middleValue;
        } else {
          farT = middleT;
          farValue = middleValue;
        }
      }
      return mix(nearT, farT, nearValue / (nearValue - farValue));
    }

    // Step on, by about half a voxel close to the surface and a full one further away.
    previousT = t;
    previousValue = value;
    t += params.voxel * clamp(value * 3.0, 0.45, 1.0);
  }
  return maxDistance;
}

/// Normal of the water surface at a point on it, pointing into the air.
fn water_normal(position: vec3f) -> vec3f {
  // Open sea: slope of the wave formula over 4 mm.
  if (!inside_box(position.xy)) {
    let h = 0.004;
    let height = wave_height(position.xy);
    return
      normalize(
        vec3f(height - wave_height(position.xy + vec2f(h, 0)), height - wave_height(position.xy + vec2f(0, h)), h),
      );
  }

  // Solver box: gradient of the field from the four corners of a tetrahedron, which takes four samples instead of
  // six. Two sizes are added: the narrow one keeps detail, the wide one smooths out the voxel grid.
  let corner = vec2f(1, -1);
  var gradient = vec3f(0);
  for (var i = 0; i < 2; i++) {
    let h = params.voxel * select(2.6, 1.3, i == 0);
    gradient +=
      corner.xyy * water_field(position + corner.xyy * h)
        + corner.yyx * water_field(position + corner.yyx * h)
        + corner.yxy * water_field(position + corner.yxy * h)
        + corner.xxx * water_field(position + corner.xxx * h);
  }

  // The tiny upward part avoids dividing by zero where the field is flat.
  return normalize(gradient + vec3f(0, 0, 1e-6));
}

/// Distance at which a ray hits the open sea outside the solver box, or `maxDistance` if it does not.
fn open_sea_hit(origin: vec3f, direction: vec3f, maxDistance: f32) -> f32 {
  // Looking up or along the horizon. The horizon itself is hidden by haze.
  if (direction.z > -0.01) {
    return maxDistance;
  }

  // Only the slice from 16 cm above to 12 cm below the mean level is searched. Waves are taken to stay within it.
  var t = max((SEA_LEVEL + 0.16 - origin.z) / direction.z, 0.0);
  let end = min((SEA_LEVEL - 0.12 - origin.z) / direction.z, maxDistance);
  let stepLength = (end - t) / 14.0;
  if (stepLength <= 0.0) {
    return maxDistance;
  }

  for (var i = 0; i < 15; i++) {
    let position = origin + direction * t;
    if (position.z < wave_height(position.xy)) {
      // Below the surface for the first time: halve the last step five times to find the crossing.
      var low = t - stepLength;
      var high = t;
      for (var k = 0; k < 5; k++) {
        let middle = 0.5 * (low + high);
        let sample = origin + direction * middle;
        if (sample.z < wave_height(sample.xy)) {
          high = middle;
        } else {
          low = middle;
        }
      }

      // Where the solver has real water the formula does not count.
      return select(high, maxDistance, inside_box((origin + direction * high).xy));
    }
    t += stepLength;
  }
  return maxDistance;
}
