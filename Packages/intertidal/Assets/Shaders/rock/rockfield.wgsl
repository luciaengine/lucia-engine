/*
 * Questions about the baked rock: how far away it is, which way it faces, whether it blocks the sun, and what it
 * looks like in a reflection.
 *
 * This file has no entry point. The rock pass, the water pass and the final shading include it. It needs
 * rockbox.wgsl, view.wgsl (camera, light and sampler) and the noise functions of common.wgsl.
 *
 * All lengths are in metres. Numbers without an explanation were tuned by eye.
 */

/// The baked rock volume (see bake.wgsl): signed distance to the surface in metres, negative inside rock.
@group(1) @binding(2) var rockTexture: texture_3d<f32>;

/// Signed distance from a point to the rock, blended linearly between the eight nearest voxels.
fn rock_distance(p: vec3f) -> f32 {
  return textureSampleLevel(rockTexture, linearSampler, (p - ROCK_ORIGIN) / ROCK_SIZE, 0.0).r;
}

/// The same distance with cubic B-spline blending instead of linear.
///
/// Linear blending is continuous, but its slope jumps at voxel borders. Shading depends on that slope, so the jumps
/// would show as fine lines on the rock. A cubic B-spline has a continuous slope. It costs more, so it is used for
/// shading only.
///
/// A direct version would read 4 x 4 x 4 voxels. This one uses the known trick of letting the texture unit help: one
/// linear lookup between two voxels gives their weighted sum, so 8 lookups replace 64.
fn rock_distance_smooth(p: vec3f) -> f32 {
  // Position in voxels, measured from voxel centres, split into the voxel and the fraction within it.
  let textureSize = vec3f(textureDimensions(rockTexture));
  let voxelPosition = (p - ROCK_ORIGIN) / ROCK_SIZE * textureSize - 0.5;
  let voxelIndex = floor(voxelPosition);
  let f = voxelPosition - voxelIndex;

  // B-spline weights of the four voxels along each axis. The third, w2, is never needed by itself: all four add up to
  // 1.
  let f2 = f * f;
  let f3 = f2 * f;
  let u = 1.0 - f;
  let w0 = u * u * u / 6.0;
  let w1 = (4.0 - 6.0 * f2 + 3.0 * f3) / 6.0;
  let w3 = f3 / 6.0;

  // Weight of the lower and of the upper pair of voxels.
  let lowerWeight = w0 + w1;
  let upperWeight = 1.0 - lowerWeight;

  // Texture coordinates between the two voxels of each pair, placed so that linear blending gives the right
  // proportions.
  let lowerCoord = (voxelIndex - 0.5 + w1 / lowerWeight) / textureSize;
  let upperCoord = (voxelIndex + 1.5 + w3 / upperWeight) / textureSize;

  // Add up the eight combinations of lower and upper pairs along x, y and z.
  var sum = 0.0;
  for (var corner = 0u; corner < 8u; corner++) {
    let isUpper = vec3<bool>((corner & 1u) != 0u, (corner & 2u) != 0u, (corner & 4u) != 0u);
    let weight = select(lowerWeight, upperWeight, isUpper);
    sum +=
      weight.x
        * weight.y
        * weight.z
        * textureSampleLevel(rockTexture, linearSampler, select(lowerCoord, upperCoord, isUpper), 0.0).r;
  }
  return sum;
}

/// Direction the rock faces at a point: the normalised gradient of the distance.
///
/// Four samples at the corners of a tetrahedron are enough for a gradient, where central differences need six.
/// `spacing` sets the size of the tetrahedron, and with it how much fine relief is smoothed away.
fn rock_normal(p: vec3f, spacing: f32) -> vec3f {
  // Swizzles of (1, -1) give the four corners: (1,-1,-1), (-1,-1,1), (-1,1,-1) and (1,1,1).
  let e = vec2f(1, -1);
  return
    normalize(
      e.xyy * rock_distance(p + e.xyy * spacing)
        + e.yyx * rock_distance(p + e.yyx * spacing)
        + e.yxy * rock_distance(p + e.yxy * spacing)
        + e.xxx * rock_distance(p + e.xxx * spacing),
    );
}

/// Where a ray first meets the rock, for reflected and refracted rays. They need speed more than precision, so the
/// fine detail is left out. Returns `maxDistance` when nothing is hit.
fn rock_hit_coarse(origin: vec3f, direction: vec3f, minDistance: f32, maxDistance: f32) -> f32 {
  // Only the part of the ray inside the volume matters. The box is 4 mm smaller, to keep samples away from its
  // border.
  let boxRange = ray_box(origin, safe_inverse(direction), ROCK_ORIGIN + 0.004, ROCK_ORIGIN + ROCK_SIZE - 0.004);
  var t = max(minDistance, boxRange.x);
  let end = min(maxDistance, boxRange.y);

  // Sphere tracing: the distance to the nearest rock is a safe step length. 80 % of it leaves a margin, and a minimum
  // of 2.5 mm keeps rays that graze the surface moving.
  for (var i = 0; i < 56 && t < end; i++) {
    let gap = rock_distance(origin + direction * t);
    if (gap < 0.0004) {
      return t;
    }
    t += max(gap * 0.8, 0.0025);
  }
  return maxDistance;
}

/// How much of the sun reaches a point: 0 in full shadow of the rock, 1 in full light.
///
/// This marches towards the sun and remembers the narrowest gap it passes, relative to the distance travelled. That
/// ratio is roughly the angle by which the ray misses the rock, and turning it into brightness gives soft shadow
/// edges.
fn rock_shadow(p: vec3f) -> f32 {
  var t = 0.008;
  var light = 1.0;
  for (var i = 0; i < 40 && t < 1.0; i++) {
    let position = p + view.sunDirection * t;

    // Above the top of the volume (0.96 m) there is nothing left that could block the light.
    if (position.z > 0.95) {
      break;
    }

    // A larger factor than 26 would give harder shadow edges.
    let gap = rock_distance(position);
    light = min(light, gap * 26.0 / t);
    if (light < 0.01) {
      return 0.0;
    }
    t += clamp(gap * 0.8, 0.004, 0.06);
  }
  return clamp(light, 0.0, 1.0);
}

/// Ambient occlusion: how much of the sky a point sees, from 0 (deep in a crevice) to 1 (open).
///
/// Walk out along the normal. On a flat surface the distance to the rock grows as fast as the distance walked. Where
/// it lags behind, other rock is close by and hides part of the sky.
fn rock_ao(p: vec3f, normal: vec3f) -> f32 {
  var occlusion = 0.0;
  var weight = 1.0;
  for (var i = 1; i < 6; i++) {
    // Sample points 5 mm to 135 mm away, further apart the further out they are. Nearby rock counts for more.
    let height = 0.012 * f32(i * i) * 0.45;
    occlusion += weight * max(height - rock_distance(p + normal * height), 0.0) / height;
    weight *= 0.75;
  }
  return clamp(1.0 - 0.33 * occlusion, 0.0, 1.0);
}

/// Base colour (albedo) of dry rock. `roughness` is 0 on smooth slabs and 1 on rough crust (see `rough_mask`).
fn rock_albedo(p: vec3f, roughness: f32) -> vec3f {
  // Large patches, and fine grain on top of them.
  let patches = fbm(p * 11.0 + 2.0, 3);
  let grain = fbm(p * 60.0, 2);

  // Smooth slabs are blue-grey, crust is nearly black with a hint of brown. Both vary between a dark and a light
  // tone.
  let slabColor =
    mix(vec3f(0.050, 0.056, 0.072), vec3f(0.096, 0.103, 0.122), smooth_ramp(-0.3, 0.4, patches + 0.5 * grain));
  let crustColor =
    mix(vec3f(0.020, 0.021, 0.023), vec3f(0.052, 0.050, 0.043), smooth_ramp(-0.1, 0.5, grain + 0.4 * patches));

  // Here and there a warm brown stain, at most 35 % strong.
  return
    mix(
      mix(slabColor, crustColor, roughness),
      vec3f(0.095, 0.068, 0.045),
      0.35 * smooth_ramp(0.25, 0.5, fbm(p * 7.0 + 30.0, 2)),
    );
}

/// A cheap estimate of the light coming from a point on the rock, for rock seen in or through water.
///
/// It leaves out shadows, occlusion, fine relief and highlights, which are hard to make out there anyway.
fn rock_color_coarse(p: vec3f) -> vec3f {
  let normal = rock_normal(p, 0.006);

  // The same mask as `rough_mask` in terrain.wgsl, with one octave less.
  let roughness = smooth_ramp(-0.12, 0.16, fbm(p * vec3f(3.2, 4.6, 6.0) + vec3f(7, 1, 3), 3));
  let albedo = rock_albedo(p, roughness) * (0.75 + 0.35 * noise(p * 95.0));

  // Light from the sky plus diffuse sunlight.
  return
    albedo * 0.75 * (ambient_light(normal) * 0.55 + view.sunColor * (max(dot(normal, view.sunDirection), 0.0) * 0.25));
}
