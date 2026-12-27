/*
 * Draws the bare rock, without any water. First pass of a frame, once per pixel.
 *
 * Output: the look of the rock at each pixel, dry and wet kept apart, a few extra values, and the distance to it. The
 * later passes decide where water covers it and how wet it is, so this pass does not depend on the water's shape.
 *
 * Because rock does not move, its picture can be kept and improved:
 *   - While the camera rests, each frame shifts the rays by a fraction of a pixel, and the samples are averaged. That
 *     smooths edges and highlights smaller than a pixel.
 *   - While the camera moves, each point is looked up where it was in the previous picture. Without that, pixel-sized
 *     wet glints would flicker.
 * Shading is by far the dearest part. The picture is therefore split into tiles, and each frame shades one in eight.
 *
 * Words used below: "samples" (view.samples) is the number of samples the resting picture already has, 0 while the
 * camera moves. "History" (view.history) is how many samples the picture taken over from the moving phase counts for.
 *
 * Lengths are in metres. Numbers without an explanation were tuned by eye.
 */

/// Colour of dry rock in the previous picture.
@group(0) @binding(0) var previousDry: texture_2d<f32>;

/// Colour of wet rock in the previous picture; alpha is the local offset of the wetness (see `Out.wet`).
@group(0) @binding(1) var previousWet: texture_2d<f32>;

/// Clay shade, occlusion and rock mask of the previous picture (see `Out.misc`).
@group(0) @binding(2) var previousMisc: texture_2d<f32>;

/// Distance from the eye to the rock in the previous picture, in metres; 1e4 where there is none.
@group(0) @binding(3) var previousDepth: texture_2d<f32>;

/// Water normals of the previous frame. Only w matters here: 1 where water covers the rock.
@group(0) @binding(4) var previousNormals: texture_2d<f32>;

/// What this pass writes, one texture each.
struct Out {
  /// Colour of the rock when dry. Alpha is always 1.
  @location(0) dry: vec4f,
  /// Colour of the rock when wet. Alpha shifts the wetness at which it shows, so that wet patches get ragged edges.
  @location(1) wet: vec4f,
  /// x: grey shade for the Clay view. y: ambient occlusion. z: 1 where there is rock, 0 for the background.
  @location(2) misc: vec4f,
  /// x: distance from the eye along the ray, in metres; 1e4 where nothing was hit.
  @location(3) rayDistance: vec4f,
}

/// Corners of a tetrahedron around a point. Four samples there are enough to find the slope of a field.
const TETRAHEDRON = array(vec3f(1, -1, -1), vec3f(-1, -1, 1), vec3f(-1, 1, -1), vec3f(1, 1, 1));

/// Directions of x, y and z.
const AXES = array(vec3f(1, 0, 0), vec3f(0, 1, 0), vec3f(0, 0, 1));

/// Grain of about a millimetre: two octaves of noise.
fn rock_grain(p: vec3f) -> f32 {
  return 0.6 * noise(p * 700.0) + 0.55 * noise(p * 1500.0);
}

/// Reads a texture between pixels with a Catmull-Rom filter, which keeps it sharp.
///
/// While the camera moves, the picture is resampled every frame. Plain bilinear lookups would blur it a little more
/// each time. The filter covers 4 x 4 pixels. The two middle ones along each axis are read with one bilinear lookup,
/// and the four corners are left out because their weights are tiny, so 5 lookups do the work of 16. The division at
/// the end makes up for the missing corners.
fn sample_sharp(source: texture_2d<f32>, pixelPosition: vec2f) -> vec4f {
  // Centre of the pixel up and to the left, and the fraction of the way to the next one.
  let center = floor(pixelPosition - 0.5) + 0.5;
  let f = pixelPosition - center;

  // Catmull-Rom weights of the four pixels along each axis.
  let w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
  let w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
  let w2 = f * (0.5 + f * (2.0 - 1.5 * f));
  let w3 = f * f * (-0.5 + 0.5 * f);
  let middleWeight = w1 + w2;

  // Texture coordinates of the first pixel, of the point between the two middle ones, and of the last pixel.
  let first = (center - 1.0) / view.resolution;
  let middle = (center + w2 / middleWeight) / view.resolution;
  let last = (center + 2.0) / view.resolution;

  let sum =
    textureSampleLevel(source, linearSampler, middle, 0.0) * middleWeight.x * middleWeight.y
      + textureSampleLevel(source, linearSampler, vec2f(first.x, middle.y), 0.0) * w0.x * middleWeight.y
      + textureSampleLevel(source, linearSampler, vec2f(last.x, middle.y), 0.0) * w3.x * middleWeight.y
      + textureSampleLevel(source, linearSampler, vec2f(middle.x, first.y), 0.0) * middleWeight.x * w0.y
      + textureSampleLevel(source, linearSampler, vec2f(middle.x, last.y), 0.0) * middleWeight.x * w3.y;
  return sum / (middleWeight.x * middleWeight.y + (w0.x + w3.x) * middleWeight.y + middleWeight.x * (w0.y + w3.y));
}

/// Whether this pixel's tile is shaded in this frame. Tiles are 16 x 16 pixels and take turns in a pattern of eight,
/// in which neighbours never share a turn, so that no part of the picture falls visibly behind. On slow graphics chips
/// the pattern grows to 16 or 32 tiles, so that each frame has less to do.
fn my_turn(pixel: vec2i) -> bool {
  let tile = vec2u(pixel) / 16u;
  let turn = (tile.x & 1u) + 2u * ((tile.x + tile.y) & 1u) + 4u * (((tile.x >> 1u) + (tile.y >> 1u)) & 1u);
  let farTurn = 8u * (((tile.x >> 2u) & 1u) + 2u * ((tile.y >> 2u) & 1u));
  return (turn + farTurn) % u32(view.tileTurns) == u32(view.tilePhase);
}

/// Where a point was in the last picture, in pixels. The point is given relative to the last eye, with its depth.
fn previous_pixel(fromPreviousEye: vec3f, depth: f32) -> vec2f {
  return
    vec2f(
      dot(fromPreviousEye, view.prevRight),
      -dot(fromPreviousEye, view.prevUp),
    ) / (depth * view.pixelSize) + view.resolution * 0.5;
}

/// Finds the rock along a ray from the previous picture instead of tracing it, which is much cheaper.
///
/// `direction` is the ray of this pixel from the current eye. Returns the distance to the surface that the previous
/// picture shows along it, or 0 if that picture does not show it.
///
/// It is a search: guess a distance, see where that point was in the previous picture, read the distance stored
/// there, turn it back into a point in space, and use that point for a better guess.
fn carried_t(pixel: vec2i, direction: vec3f) -> f32 {
  // First guess: the previous distance at the same pixel. The camera moves little from one frame to the next.
  var guess = textureLoad(previousDepth, pixel, 0).r;
  if (guess > 1e3) {
    return 0.0;
  }

  for (var i = 0; i < 6; i++) {
    // Project the guessed point into the previous camera. Give up behind the camera or outside the picture.
    let fromPreviousEye = view.eye + direction * guess - view.prevEye;
    let depth = dot(fromPreviousEye, view.prevForward);
    if (depth < 0.05) {
      return 0.0;
    }
    let previousPixel = previous_pixel(fromPreviousEye, depth) - 0.5;
    if (any(previousPixel < vec2f(1)) || any(previousPixel > view.resolution - 3.0)) {
      return 0.0;
    }

    // Read the four distances around it.
    let corner = vec2i(previousPixel);
    let f = fract(previousPixel);
    let around =
      vec4f(
        textureLoad(previousDepth, corner, 0).r,
        textureLoad(previousDepth, corner + vec2i(1, 0), 0).r,
        textureLoad(previousDepth, corner + vec2i(0, 1), 0).r,
        textureLoad(previousDepth, corner + 1, 0).r,
      );
    let nearest = min(min(around.x, around.y), min(around.z, around.w));
    let farthest = max(max(around.x, around.y), max(around.z, around.w));

    // On a continuous surface, blend the four.
    var stored = mix(mix(around.x, around.y, f.x), mix(around.z, around.w, f.x), f.y);
    var samplePixel = previousPixel;
    if (farthest - nearest > 0.015 * nearest) {
      // They differ by more than 1.5 %, so there is an edge. Mixing its two sides would give a point in mid-air. Take
      // the closest pixel as it is.
      let offset = select(vec2i(0), vec2i(1), f > vec2f(0.5));
      stored = around[offset.x + 2 * offset.y];
      if (stored > 1e3) {
        return 0.0;
      }
      samplePixel = vec2f(corner + offset);
    }

    // The point in space that the previous picture shows there.
    let screenPosition = (samplePixel + 0.5 - view.resolution * 0.5) * view.pixelSize;
    let surfacePoint =
      view.prevEye + normalize(
        view.prevForward + view.prevRight * screenPosition.x - view.prevUp * screenPosition.y,
      ) * stored;

    // Its distance along the current ray is the next guess. Done once it lies within 0.75 pixels of that ray.
    let along = dot(surfacePoint - view.eye, direction);
    let miss = length(surfacePoint - view.eye - direction * along);
    guess = along;
    if (miss < 0.75 * view.pixelSize * along) {
      return guess;
    }
  }
  return 0.0;
}

/// Whether the way to a carried distance is free. After a turn, nearer rock may have moved in front of the point that
/// the previous picture shows. Without this test, water would show through that rock, and stay there.
///
/// Returns false as well if the march does not get there within its steps. The ray is then traced properly.
fn in_sight(direction: vec3f, startDistance: f32, targetDistance: f32) -> bool {
  var travelled = startDistance;

  // Stop 2 cm short, or the surface itself would count as an obstacle.
  let end = targetDistance - 0.02;
  for (var i = 0; i < 48; i++) {
    if (travelled >= end) {
      return true;
    }
    let gap = rock_distance(view.eye + direction * travelled);
    if (gap < -0.002) {
      return false;
    }
    travelled += max(gap, 0.004);
  }
  return false;
}

/// One pixel of rock: find it, then either keep its previous look or shade it afresh, then average.
@fragment
fn main(@builtin(position) fragCoord: vec4f) -> Out {
  let pixel = vec2i(fragCoord.xy);
  let rayDirection = pixel_ray(fragCoord.xy + view.jitter);
  var out: Out;
  let samples = view.samples;

  // Shade this pixel now? While moving, pixels that water covered in the last frame are skipped: the kept picture
  // will do.
  let isMyTurn = my_turn(pixel) && (samples > 0.0 || textureLoad(previousNormals, pixel, 0).w < 0.5);

  // At rest and not this tile's turn: pass the previous result on unchanged.
  if (samples > 0.0 && !isMyTurn) {
    return
      Out(
        textureLoad(previousDry, pixel, 0),
        textureLoad(previousWet, pixel, 0),
        textureLoad(previousMisc, pixel, 0),
        textureLoad(previousDepth, pixel, 0),
      );
  }

  // ---- Step 1: find the rock along the ray ----

  // 1e4 stands for "nothing hit".
  var rayDistance = 1e4;
  var roughness = 0.0;
  let boxRange = ray_box(view.eye, safe_inverse(rayDirection), ROCK_ORIGIN + 0.004, ROCK_ORIGIN + ROCK_SIZE - 0.004);

  // Moving, and this pixel will not be shaded: a distance carried over from the previous picture is good enough.
  if (samples == 0.0 && !isMyTurn && view.history > 0.0) {
    let carried = carried_t(pixel, rayDirection);
    if (carried > 0.0 && in_sight(rayDirection, max(boxRange.x, 0.05), carried)) {
      rayDistance = carried;
    }
  }

  // Otherwise trace the ray through the rock volume, if it passes through it at all.
  if (rayDistance > 1e3 && boxRange.y > max(boxRange.x, 0.0)) {
    var travelled = max(boxRange.x, 0.05);
    var hasRoughness = false;
    var i = 0;
    for (; i < 190 && travelled < boxRange.y; i++) {
      let p = view.eye + rayDirection * travelled;
      let coarseDistance = rock_distance(p);

      // More than 15 mm away, the fine relief cannot be in the way, so only the cheap distance is needed.
      if (coarseDistance > 0.015) {
        travelled += (coarseDistance - 0.012) * 0.75;
        continue;
      }

      // The kind of surface changes slowly. Working it out once per ray is enough.
      if (!hasRoughness) {
        roughness = rough_mask(p);
        hasRoughness = true;
      }

      // Close by, include the relief. Within about a third of a pixel counts as a hit. Half steps, because relief
      // makes the distance less reliable.
      let fineDistance = coarseDistance - rock_detail(p, roughness);
      if (fineDistance < 0.35 * view.pixelSize * travelled) {
        rayDistance = travelled;
        break;
      }
      travelled += max(fineDistance * 0.5, 0.0004);
    }

    // Out of steps: the ray is grazing a ledge and is close enough to call it a hit.
    if (i == 190) {
      rayDistance = travelled;
    }
  }

  // ---- Step 2: while the camera moves, look the point up in the previous picture ----

  var hasPrevious = false;
  var previous: Out;
  if (samples == 0.0 && view.history > 0.0 && rayDistance < 1e3) {
    let fromPreviousEye = view.eye + rayDirection * rayDistance - view.prevEye;
    let depth = dot(fromPreviousEye, view.prevForward);
    let previousPixel = previous_pixel(fromPreviousEye, depth);
    if (depth > 0.05 && all(previousPixel > vec2f(1)) && all(previousPixel < view.resolution - 1.0)) {
      let previousDistance = length(fromPreviousEye);

      // Compare distances (within 2.5 %): it has to be the same surface, not something this point was hidden behind.
      if (abs(textureLoad(previousDepth, vec2i(previousPixel), 0).r - previousDistance) < 0.025 * previousDistance) {
        // The sharp filter can overshoot below zero at bright edges, and colours must not be negative. The alpha of
        // `wet` is an offset and may be.
        hasPrevious = true;
        previous =
          Out(
            max(sample_sharp(previousDry, previousPixel), vec4f(0)),
            sample_sharp(previousWet, previousPixel),
            textureSampleLevel(previousMisc, linearSampler, previousPixel / view.resolution, 0.0),
            vec4f(rayDistance, 0, 0, 1),
          );
        previous.wet = vec4f(max(previous.wet.rgb, vec3f(0)), previous.wet.a);
        if (!isMyTurn) {
          return previous;
        }
      }
    }
  }

  // ---- Step 3: shade the point ----

  var dry = vec3f(0);
  var wet = vec3f(0);
  var wetnessOffset = 0.0;
  var clayShade = 0.13;
  var occlusion = 1.0;
  if (rayDistance < 1e3) {
    let p = view.eye + rayDirection * rayDistance;

    // Everything that depends on the fine relief, from 19 samples of it in a single loop:
    //    0 to 3    slope, which gives the normal: four samples in a tetrahedron, as in `rock_normal`
    //    4         height at the point itself: hollows are darker than peaks
    //    5 to 14   ten samples towards the sun, up to 3 cm away, in which the relief shadows itself
    //   15 to 18   four samples along the normal, up to 3 cm away, for occlusion
    //
    // Separate loops would be easier to read. But the compiler copies a function to every place that calls it, and the
    // relief is so large that each copy made the first visit to the page more than half a second longer.
    let spacing = max(0.0006, view.pixelSize * rayDistance * 0.8); // about a pixel; finer relief would only flicker
    roughness = rough_mask(p);
    var gradient = vec3f(0);
    var normal = vec3f(0);
    var cavity = 1.0;
    var reliefShadow = 1.0;
    var reliefOcclusion = 0.0;
    for (var i = 0; i < 19; i++) {
      // Where to sample.
      var samplePoint = p;
      var reach = 0.0;
      if (i < 4) {
        samplePoint = p + TETRAHEDRON[i] * spacing;
      } else if (i == 4) {
        normal = normalize(gradient);
      } else if (i < 15) {
        let nth = i - 4;
        reach = 0.0003 * f32(nth * nth) + 0.0012;
        samplePoint = p + normal * 0.0012 + view.sunDirection * reach;
      } else {
        let nth = i - 14;
        reach = 0.0035 * f32(nth * nth) * 0.5 + 0.001;
        samplePoint = p + normal * reach;
      }

      // What the sample is for.
      let relief = rock_detail(samplePoint, roughness);
      if (i < 4) {
        gradient += TETRAHEDRON[i] * (rock_distance_smooth(samplePoint) - relief);
      } else if (i == 4) {
        cavity = clamp(0.80 + 55.0 * relief, 0.25, 1.0);
      } else if (i < 15) {
        reliefShadow = min(reliefShadow, 0.55 + 9.0 * (rock_distance(samplePoint) - relief) / reach);
      } else {
        reliefOcclusion += max(reach - (rock_distance(samplePoint) - relief), 0.0) / reach;
      }
    }

    // Normal of the large shape alone, for pushing shadow and occlusion rays off the surface.
    let coarseNormal = rock_normal(p, 0.007);

    // Grain of about a millimetre, too small for real relief: tilt the normal by the slope of a noise instead (bump
    // mapping). The slope is a difference over one pixel. Its part along the normal is removed, since only sideways
    // tilt counts.
    let grainSpacing = max(view.pixelSize * rayDistance, 0.0003);
    let grainHere = rock_grain(p);
    var grainSlope = vec3f(0);
    for (var i = 0; i < 3; i++) {
      grainSlope += AXES[i] * (rock_grain(p + AXES[i] * grainSpacing) - grainHere);
    }
    let grainNormal =
      normalize(
        normal - (grainSlope - normal * dot(grainSlope, normal)) * (0.0009 / grainSpacing) * mix(0.6, 0.85, roughness),
      );
    let toEye = -rayDirection;

    // Occlusion: the large shape, times what the relief adds.
    occlusion =
      rock_ao(p + coarseNormal * 0.004, coarseNormal) * cavity * clamp(1.12 - 0.36 * reliefOcclusion, 0.12, 1.0);

    // Sun: the shadow of the large shape, times that of the relief.
    let sunVisibility = rock_shadow(p + coarseNormal * 0.010) * clamp(reliefShadow, 0.0, 1.0);

    // Dry rock: diffuse light of sky and sun, plus a faint, broad highlight.
    let albedo = rock_albedo(p, roughness) * (1.0 + 0.3 * noise(p * 800.0));
    let diffuseLight =
      ambient_light(grainNormal) * occlusion + view.sunColor * (max(
        dot(grainNormal, view.sunDirection),
        0.0,
      ) * sunVisibility);
    dry =
      albedo * 0.52 * diffuseLight + view.sunColor * (sunVisibility
        * ggx(grainNormal, toEye, view.sunDirection, 0.55)
        * 0.035);

    // Wet rock is darker, because light trapped in the water film meets the rock more than once. The film itself
    // reflects the sky. Schlick's formula gives how much; 0.022 is close to the reflectance of water seen straight
    // on.
    let filmNormal = normalize(normal * 0.2 + grainNormal * 0.8);
    let reflected = reflect(rayDirection, filmNormal);
    wet =
      albedo * 0.22 * diffuseLight + sky_color(reflected) * (schlick(dot(filmNormal, toEye), 0.022)
        * occlusion
        * smooth_ramp(-0.25, 0.35, dot(reflected, normal))
        * 0.6);

    // Glints: divide space into cells of about 2 mm with warped borders, and give each one a facet with a random
    // tilt. Those that happen to mirror the sun into the eye light up.
    let facetPosition = p * 430.0 + vec3f(noise(p * 300.0), noise(p * 300.0 + 9.0), noise(p * 300.0 + 19.0)) * 0.9;
    let facetCell = vec3i(floor(facetPosition));
    let facetHash = hash3(facetCell.x, facetCell.y, facetCell.z);

    // Three groups of 10 bits of the hash, each turned into a number from -1 to 1.
    let facetTilt =
      vec3f(vec3u(facetHash & 1023u, (facetHash >> 10u) & 1023u, (facetHash >> 20u) & 1023u)) / 511.5 - 1.0;
    let facetNormal = normalize(normal * 0.8 + grainNormal * 0.2 + facetTilt * 0.45);
    let fresnel = schlick(dot(normalize(toEye + view.sunDirection), toEye), 0.025);

    // Sharp highlights on the facets and a softer one on the film, only in patches. The cap keeps single pixels from
    // outshining everything when the picture is averaged.
    wet +=
      min(
        view.sunColor * (max(sunVisibility, 0.55)
          * smooth_ramp(-0.25, 0.35, noise(p * 21.0))
          * (ggx(facetNormal, toEye, view.sunDirection, 0.05) * 0.9 + ggx(
            filmNormal,
            toEye,
            view.sunDirection,
            0.25,
          ) * 0.14)
          * fresnel),
        vec3f(9),
      );
    wetnessOffset = 0.22 * noise(p * 38.0) + 0.10 * noise(p * 120.0);

    // Clay view: a plain grey material, lit softly from above and from a lamp at the upper left.
    let clayNormal = normalize(normal * 0.7 + grainNormal * 0.3);
    clayShade = mix(0.165, 0.085, roughness) * occlusion * clay_light(clayNormal);
  } else {
    // No rock here: the sky and the haze at the horizon.
    dry = backdrop(rayDirection);
    wet = dry;
  }

  out.dry = vec4f(dry, 1);
  out.wet = vec4f(wet, wetnessOffset);
  out.misc = vec4f(clayShade, occlusion, select(0.0, 1.0, rayDistance < 1e3), 1);
  out.rayDistance = vec4f(rayDistance, 0, 0, 1);

  // ---- Step 4: average with what is already there ----

  // Moving: half the new shading, half the previous picture. Bright glints are capped, or they would leave trails.
  if (hasPrevious) {
    let newWeight = 0.5;
    out.dry = mix(previous.dry, out.dry, newWeight);
    out.wet = mix(previous.wet, vec4f(min(out.wet.rgb, vec3f(3)), out.wet.a), newWeight);
    out.misc = mix(previous.misc, out.misc, newWeight);
  }

  // The view has just come to rest: where the carried distance was wrong by over 2 %, start afresh with the new
  // result.
  let oldDistance = textureLoad(previousDepth, pixel, 0).r;
  if (samples == 1.0 && abs(oldDistance - rayDistance) > 0.02 * min(oldDistance, rayDistance)) {
    return out;
  }

  // At rest: a running average, in which each new sample gets its fair share. The distance is kept from the first
  // sample, since averaged distances would blur the outlines of the rock.
  if (samples > 0.0) {
    let newWeight = 1.0 / (samples + 1.0 + view.history);
    out.dry = mix(textureLoad(previousDry, pixel, 0), out.dry, newWeight);
    out.wet = mix(textureLoad(previousWet, pixel, 0), out.wet, newWeight);
    out.misc = mix(textureLoad(previousMisc, pixel, 0), out.misc, newWeight);
    out.rayDistance = textureLoad(previousDepth, pixel, 0);
  }
  return out;
}
