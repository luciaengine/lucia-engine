/*
 * Final shading of a frame, once per pixel: collects what is known about the visible surface and hands it to a view.
 *
 * Every view lives in its own file and only sees a `Surf`, so changing one view cannot break another. With the
 * comparison split, pixels left of the line show Beauty and pixels right of it the chosen view.
 *
 * Input: the textures of the earlier passes (see surf.wgsl). Output: linear colour for post.wgsl, with the amount of
 * foam in alpha. Single droplets are drawn on top afterwards. Numbers without an explanation were tuned by eye.
 */

/// Builds the `Surf` for one pixel and lets the view in charge turn it into a colour.
@fragment
fn main(@builtin(position) fragCoord: vec4f) -> @location(0) vec4f {
  // ---- The visible surface: water if there is any, else rock or background ----

  let pixel = vec2i(fragCoord.xy);
  let rayDirection = pixel_ray(fragCoord.xy);
  let waterNormal = textureLoad(normalTexture, pixel, 0);
  let isWater = waterNormal.w > 0.5;
  let rockDistance = textureLoad(rockDepthTexture, pixel, 0).r;
  let misc = textureLoad(miscTexture, pixel, 0);
  var surfaceDistance = rockDistance;
  if (isWater) {
    surfaceDistance = textureLoad(depthTexture, pixel, 0).r;
  }
  let position = view.eye + rayDirection * surfaceDistance;
  let normal = waterNormal.xyz;
  let isNear = surfaceDistance < 30.0;

  // ---- Fine foam ----

  let foam = textureLoad(foamTexture, pixel, 0);
  let foamDensity = foam.r;
  let foamWide = textureSampleLevel(foamWideTexture, linearSampler, fragCoord.xy / view.resolution, 0.0).r;
  var opacity = 0.0;
  var foamNormal = normal;
  if (isNear && foamDensity > 0.02) {
    // One sheet where foam is dense. As it thins, holes open where the specks have drifted apart, and the last of it
    // is a faint film. The noise makes the edges of the holes irregular.
    let edgeNoise = 1.0 + 0.22 * noise(position * 210.0) + 0.12 * noise(position * 520.0);
    let sheet = smooth_ramp(0.45, 1.30, foamWide);
    let specks = smooth_ramp(0.28, 0.72, foamDensity * edgeNoise);

    // Foam left behind on rock is thinner than foam on water.
    opacity = mix(specks, 1.0, sheet) * select(0.6, 1.0, isWater);
  }

  // Outside the simulated box there are no foam particles. Paint a drifting net of foam streaks instead. It matches
  // the foam that the simulation lets in from the open sea (`lace` in emit.wgsl), so the border does not show.
  if (isWater && !inside_box(position.xy)) {
    // Drifts with the waves at 0.45 m/s and changes slowly over time.
    let p = vec3f(position.xy - WAVE_DIRECTION * 0.45 * view.time, view.time * 0.05) * 5.0;
    let warped = p + noise(p * 1.3) * 0.7;

    // 1 - |noise| peaks where the noise passes through zero, which draws thin lines. Two sizes of them make the net.
    // The next noise limits it to patches, and the last one breaks it up into specks.
    opacity =
      max(
        opacity,
        smooth_ramp(
          0.55,
          1.0,
          (1.0 - abs(noise(warped * 1.7) * 2.2)) * 0.65 + (1.0 - abs(noise(warped * 4.3 + 3.0) * 2.2)) * 0.45,
        )
          * smooth_ramp(-0.05, 0.35, fbm(p * 0.6 + 20.0, 3))
          * smooth_ramp(-0.3, 0.3, noise(position * 180.0))
          * 0.9,
      );
  }

  // Normal of the foam: the slope of its height across the picture, plus a fine bumpiness.
  if (opacity > 0.0) {
    // Distance in space between the pixels to the left and right, in metres. Height difference over it is the slope.
    let spacing = view.pixelSize * surfaceDistance * 2.0;
    let heightSlope =
      vec2f(
        foam_height(pixel + vec2i(1, 0)) - foam_height(pixel - vec2i(1, 0)),
        foam_height(pixel - vec2i(0, 1)) - foam_height(pixel + vec2i(0, 1)),
      ) / spacing;

    // The bumps come from noise fixed in space, compared half a millimetre to the right and up. In a loop, because the
    // compiler copies `noise` to every place that calls it, which takes time when the page loads.
    let bumpOffsets = array(vec3f(0), view.right * 5e-4, view.up * 5e-4);
    var bumps: array<f32, 3>;
    for (var i = 0; i < 3; i++) {
      let p = position + bumpOffsets[i];
      bumps[i] = noise(p * 330.0) + 0.6 * noise(p * 800.0);
    }
    let bumpSlope = (vec2f(bumps[1], bumps[2]) - bumps[0]) * 0.6;

    // Tilt the normal of the water, or straight up for foam on rock. The limit avoids normals that lie flat.
    let tilt = clamp(heightSlope + bumpSlope, vec2f(-1.6), vec2f(1.6));
    foamNormal = normalize(select(vec3f(0, 0, 1), normal, isWater) - view.right * tilt.x - view.up * tilt.y);
  }

  // Remember the fine foam by itself before visible bubbles are added.
  let sheetOpacity = opacity;
  let sheetNormal = foamNormal;

  // ---- Visible bubbles ----

  // domes.wgsl packs w as 1 + twice the radius in whole pixels, plus 0.9 times the milkiness as the fraction. Bubbles
  // fade in between a radius of 0.6 and 4 pixels.
  let bubble = textureLoad(domeTexture, pixel, 0);
  let dome = smooth_ramp(0.6, 4.0, (floor(bubble.w) - 1.0) * 0.5);
  if (bubble.w > 0.0) {
    // A bubble is a thin shell. Towards its rim the ray passes through more of it, so it looks denser there.
    let rim = 1.0 - max(dot(bubble.xyz, -rayDirection), 0.0);
    opacity = max(opacity * 0.92, 0.10 + 0.75 * rim * rim + 0.35 * smooth_ramp(0.05, 0.5, foamWide));
    opacity = min(opacity, 1.0);
    foamNormal = normalize(mix(foamNormal, bubble.xyz, 0.35 + 0.65 * dome));
  }

  // ---- Hand over to the view ----

  let surf =
    Surf(
      position,
      surfaceDistance,
      rayDirection,
      opacity,
      normal,
      foamWide,
      foamNormal,
      misc.g,
      pixel,
      isWater,
      isNear,
      misc.r,
      misc.b,
      fragCoord.xy,
      dome,
      sheetOpacity,
      sheetNormal,
      foamDensity,
      fract(bubble.w) / 0.9,
      foam.a,
    );
  var color: vec3f;
  switch (i32(view_mode_at(fragCoord.xy))) {
    case 1: {
      color = view_clay(surf);
    }
    case 2: {
      color = view_particles(surf);
    }
    case 3: {
      color = view_wetness(surf);
    }
    case 4: {
      color = view_mesh(surf);
    }
    default: {
      color = view_beauty(surf);
    }
  }

  // The cap keeps extreme highlights from flooding the bloom. Alpha tells post.wgsl how much foam there is to
  // sharpen.
  return vec4f(min(color, vec3f(14)), min(surf.foamOpacity, 1.0));
}
