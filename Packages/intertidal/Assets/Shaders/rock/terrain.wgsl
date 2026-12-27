/*
 * The shape of the basalt inlet, as a formula. Ported from rust/src/terrain.rs, without its loose flake and with
 * broader ledges.
 *
 * It works in two levels:
 *   - `rock_field` is the large shape with its lumps and ledges. bake.wgsl evaluates it once per voxel and stores it.
 *   - `rock_detail` is relief finer than a voxel. rock.wgsl adds it live, where a ray is about to land.
 *
 * The sign convention is that of a signed distance: negative inside rock, positive outside, in metres. Heights are
 * measured from the bottom of the water box, and the calm sea lies at 0.34 m (SEA_LEVEL).
 *
 * This file has no entry point and needs the noise functions of common.wgsl. Offsets such as + 40.0 inside noise
 * calls only make sure that two noises are unrelated. The other numbers were tuned by eye to resemble a photographed
 * coast.
 */

/// Outlines of the three rocks, seen from above: corners in metres, x to the right and y away from the viewer. Some run
/// far outside the picture, so that their outer edges never show.
var<private> OUTLINES: array<vec2f, 31> =
  array(
    // The large rock on the left
    vec2f(-1.5, -1.5),
    vec2f(0.56, -1.5),
    vec2f(0.62, 0.15),
    vec2f(0.70, 0.40),
    vec2f(0.84, 0.50),
    vec2f(0.905, 0.69),
    vec2f(0.87, 0.88),
    vec2f(0.77, 1.04),
    vec2f(0.63, 1.24),
    vec2f(0.46, 1.5),
    vec2f(0.3, 2.0),
    vec2f(0.2, 3.6),
    vec2f(-1.5, 3.6),
    // The buttress in the middle, which narrows to a point towards the sea
    vec2f(1.05, 0.81),
    vec2f(1.16, 0.92),
    vec2f(1.215, 1.15),
    vec2f(1.28, 1.5),
    vec2f(1.4, 3.6),
    vec2f(0.4, 3.6),
    vec2f(0.48, 1.85),
    vec2f(0.70, 1.42),
    vec2f(0.86, 1.13),
    vec2f(0.95, 0.95),
    // The wall at the back right
    vec2f(1.1, 1.22),
    vec2f(1.3, 1.13),
    vec2f(1.45, 1.17),
    vec2f(1.62, 1.11),
    vec2f(1.85, 1.18),
    vec2f(3.5, 1.10),
    vec2f(3.5, 3.6),
    vec2f(1.1, 3.6),
  );

/// Where each outline starts in the list, and how many corners it has.
const LEFT_ROCK = vec2i(0, 13);
const MIDDLE_ROCK = vec2i(13, 10);
const BACK_ROCK = vec2i(23, 8);

/// Distance from p to an outline: positive inside, negative outside.
fn outline_distance(p: vec2f, outline: vec2i) -> f32 {
  var nearestSquared = 1e9;
  // Flips each time a horizontal line from p crosses an edge. An odd number of crossings means that p lies inside.
  var side = -1.0;
  for (var i = 0; i < outline.y; i++) {
    let start = OUTLINES[outline.x + i];
    let end = OUTLINES[outline.x + (i + outline.y - 1) % outline.y];

    // Vector from the nearest point on the edge to p. The clamp keeps that point between the two ends.
    let along = end - start;
    let toPoint = p - start;
    let nearest = toPoint - along * clamp(dot(toPoint, along) / dot(along, along), 0.0, 1.0);
    nearestSquared = min(nearestSquared, dot(nearest, nearest));

    // Does the edge span the height of p, and does it cross to the right of p?
    if ((start.y > p.y) != (end.y > p.y) && p.x < along.x * toPoint.y / along.y + start.x) {
      side = -side;
    }
  }
  return side * sqrt(nearestSquared);
}

/// The larger of two values, with the crease between them rounded off where they are within `radius` of each other.
fn smooth_max(a: f32, b: f32, radius: f32) -> f32 {
  let blend = max(radius - abs(a - b), 0.0) / radius;
  return max(a, b) + blend * blend * radius * 0.25;
}

/// Height of the ground at a point seen from above, in metres: sea bed, cliffs and the tops of the three rocks.
fn terrain_height(p0: vec2f) -> f32 {
  // Shift the point by up to a few centimetres, so that the straight polygon edges turn into irregular ones.
  let noisePosition = vec3f(p0 * 4.5, 3.7);
  let p = p0 + 0.035 * vec2f(noise(noisePosition), noise(noisePosition + vec3f(31, 7, 0)));

  // How far inside (positive) or outside (negative) of each rock the point lies.
  let leftInside = outline_distance(p, LEFT_ROCK);
  let middleInside = outline_distance(p, MIDDLE_ROCK);
  let backInside = outline_distance(p, BACK_ROCK);

  // The sea bed rises towards the rocks, and more steeply at the far end of the channel between left and middle rock.
  var bed = 0.06 + 0.13 * smooth_ramp(-0.7, 0.0, max(max(leftInside, middleInside), backInside));
  bed +=
    0.34 * smooth_ramp(1.0, 1.75, p.y + (0.9 - p.x) * 0.35) * smooth_ramp(1.3, 1.0, p.x) + 0.03 * noise(
      vec3f(p * 6.0, 1.0),
    );

  // Height of the top of each rock. All three rise away from the water, and noise keeps them from being flat.
  let leftTop =
    0.525
      + 0.03 * smooth_ramp(0.75, 0.35, p.y)
      + 0.22 * smooth_ramp(0.0, 0.75, leftInside)
      + 0.05 * noise(vec3f(p.x * 3.0, p.y * 5.0, 9.0));
  let middleTop = 0.50 + 0.20 * smooth_ramp(0.0, 0.55, middleInside) + 0.05 * smooth_ramp(1.0, 2.2, p.y);
  let backTop =
    0.450
      + 0.05 * smooth_ramp(0.05, 0.12, backInside)
      + 0.12 * smooth_ramp(0.2, 0.75, backInside)
      + 0.03 * noise(vec3f(p * 5.0, 4.0));

  // The cliffs: from sea bed to top within a few centimetres on either side of the outline.
  let leftHeight = mix(bed, leftTop, smooth_ramp(-0.085, 0.085 * 0.55, leftInside));
  let middleHeight = mix(bed, middleTop, smooth_ramp(-0.060, 0.033, middleInside));
  let backHeight = mix(bed, backTop, smooth_ramp(-0.055, 0.03, backInside));

  // Join the three, with a slightly rounded crease where they meet.
  return smooth_max(smooth_max(leftHeight, middleHeight, 0.03), backHeight, 0.03);
}

/// Which of two kinds of surface a point has: 0 for smooth slabs, 1 for rough crust, with soft transitions.
/// The noise is stretched differently along each axis, which makes the patches flatter than they are wide.
fn rough_mask(p: vec3f) -> f32 {
  return smooth_ramp(-0.12, 0.16, fbm(p * vec3f(3.2, 4.6, 6.0) + vec3f(7, 1, 3), 4));
}

/// Random height of a rock layer, between -0.5 and 0.5.
fn layer_offset(layer: i32, seed: i32) -> f32 {
  return f32(hash3(layer, seed, 5) >> 8u) / 16777216.0 - 0.5;
}

/// Thin rock layers: how far each one sticks out or lies back, in metres. `amplitude` is the full range.
///
/// `thickness` is the height of a layer in metres. `seed` gives each use its own set of random layers.
fn strata(q: vec3f, thickness: f32, amplitude: f32, seed: i32) -> f32 {
  // Height above the slightly tilted bedding plane, counted in layers, with noise that makes the layers wavy.
  let layerPosition = dot(q, vec3f(0.27, -0.33, 0.905)) / thickness + 0.9 * noise(q * 3.5 + f32(seed));
  let layer = floor(layerPosition);
  let fraction = layerPosition - layer;

  // A random value between -0.5 and 0.5 for this layer and for the one above.
  let thisLayer = layer_offset(i32(layer), seed);
  let nextLayer = layer_offset(i32(layer) + 1, seed);

  // A layer is even over 80 % of its height, then steps to the next one. A groove marks the border between them.
  return
    amplitude * mix(thisLayer, nextLayer, smooth_ramp(0.80, 1.0, fraction)) - amplitude
      * 0.35
      * smooth_ramp(0.12, 0.0, min(fraction, 1.0 - fraction));
}

/// Broad, uneven ledges, about 5.5 cm high. Their steps span several voxels of the baked volume on purpose: sharper
/// ones cannot be stored in it and turn into regular stripes.
fn ledges(q: vec3f) -> f32 {
  // As in `strata`, but with much stronger noise, so that no ledge runs straight for long.
  let layerPosition =
    dot(q, vec3f(0.27, -0.33, 0.905)) / 0.055 + 1.6 * noise(q * 4.0 + 3.0) + 0.5 * noise(q * 11.0 + 8.0);
  let layer = floor(layerPosition);
  let thisLayer = layer_offset(i32(layer), 3);
  let nextLayer = layer_offset(i32(layer) + 1, 3);

  // A gentle step over most of the height, and no ledges at all in some places.
  return
    0.024
      * mix(thisLayer, nextLayer, smooth_ramp(0.35, 1.0, layerPosition - layer))
      * smooth_ramp(-0.35, 0.25, noise(q * 6.0 + 21.0));
}

/// Moves a point by up to about 2 cm. Patterns evaluated at the moved point lose their straight lines.
fn warp(p: vec3f) -> vec3f {
  return p + vec3f(noise(p * 9.0), noise(p * 9.0 + 40.0), noise(p * 9.0 + 80.0)) * 0.018;
}

/// The large shape of the rock plus all relief that the baked volume can hold. This is what bake.wgsl stores.
fn rock_field(p: vec3f) -> f32 {
  // Height above ground is not yet a distance: beside a steep slope the ground is much closer sideways. Dividing by
  // sqrt(1 + slope^2) corrects for that, exactly on a plane and approximately elsewhere. The slope is a difference
  // over 4 mm.
  let spacing = 0.004;
  let height = terrain_height(p.xy);
  let slope =
    vec2f(
      terrain_height(p.xy + vec2f(spacing, 0)) - height,
      terrain_height(p.xy + vec2f(0, spacing)) - height,
    ) / spacing;
  let groundDistance = (p.z - height) / sqrt(1.0 + dot(slope, slope));

  // Far from the surface the relief cannot matter. Skip it, but move the value towards zero to allow for relief.
  if (abs(groundDistance) > 0.09) {
    return groundDistance - 0.045 * sign(groundDistance);
  }

  // Close to it, push the surface outwards by lumps, ledges and sharp ridges. The 0.35 centres the ridges around
  // zero.
  let q = warp(p);
  return groundDistance - 0.050 * fbm(p * 5.0, 3) - ledges(q) - 0.014 * (ridged(q * vec3f(14, 17, 26), 3) - 0.35);
}

/// Relief below the voxel size of the volume, in metres outwards. `roughness` comes from `rough_mask`.
fn rock_detail(p: vec3f, roughness: f32) -> f32 {
  let q = warp(p);

  // Thin layers show in some places only. Everywhere, they would draw contour lines over the rock.
  let layerMask = smooth_ramp(0.0, 0.45, noise(p * 8.0 + 60.0));
  var relief = strata(q + 0.006 * noise(p * 45.0), 0.0105, 0.0060, 11) * 0.5 * layerMask + 0.0040 * fbm(p * 42.0, 3);

  // Sharp ridges at two sizes, much stronger on crust than on slabs, and an even fine grain.
  relief += mix(0.0034, 0.0110, roughness) * (ridged(q * vec3f(58, 66, 90), 3) - 0.32);
  relief += mix(0.0022, 0.0042, roughness) * (ridged(p * vec3f(170, 190, 240), 2) - 0.3) + 0.0018 * fbm(p * 110.0, 3);

  // Cracks run where this noise passes through zero. A second noise limits them to parts of the rock.
  let crack = abs(noise(q * vec3f(3.5, 6.0, 21.0) + 11.0));
  let crackMask = smooth_ramp(-0.05, 0.25, noise(p * 13.0 + 4.0));
  return relief - 0.0025 * crackMask * smooth_ramp(0.030, 0.0, crack);
}
