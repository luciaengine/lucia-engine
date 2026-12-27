/*
 * How water looks in the Beauty view: what it reflects, what shows through it, and the light scattered inside it.
 *
 * The surface splits light in two. The Fresnel equations say how much is reflected; the rest is refracted into the
 * water. There it travels on until it meets rock or leaves through the back of a wave. On the way, the water absorbs
 * light, red most of all, and scatters some of it towards the eye. Bubbles scatter far more, which makes water look
 * milky.
 *
 * Absorption and scattering are per metre of water and come from settings.ts (view.absorb, view.scatter). Numbers
 * without an explanation were tuned by eye.
 */

/// How strongly bubbles scatter light at a point, per metre. It levels off, so that dense clouds do not turn into
/// solid white.
fn bubble_density(p: vec3f) -> f32 {
  let density = volume_at(p).r * 1.1 * view.bubbleBrightness;
  return density / (1.0 + 0.012 * density);
}

/// Normal of the water with ripples. They are finer than the simulation can resolve, so they only tilt the normal, and
/// they fade out on steep water.
fn rippled_normal(position: vec3f, normal: vec3f) -> vec3f {
  let slope = ripples(position.xy, view.time) * view.rippleStrength;
  return normalize(normal - vec3f(slope, 0) * max(normal.z, 0.0));
}

/// Colour of the water surface at a point.
///
/// `surfacePoint` is the visible point, `surfaceNormal` its normal without ripples, `rayDirection` the direction from
/// the eye, `surfaceDistance` the distance from the eye in metres, and `seed` a number from 0 to 1 that differs
/// between pixels.
fn shade_water(
  surfacePoint: vec3f,
  surfaceNormal: vec3f,
  rayDirection: vec3f,
  surfaceDistance: f32,
  seed: f32,
) -> vec3f {
  // ---- Normal with ripples ----

  var normal = rippled_normal(surfacePoint, surfaceNormal);

  // The tilt must not turn a visible surface away from the eye.
  let facing = dot(normal, rayDirection);
  if (facing > -0.03) {
    normal = normalize(normal - rayDirection * (facing + 0.03));
  }
  let toEye = -rayDirection;
  let cosView = dot(normal, toEye);

  // ---- Reflection ----

  // Water reflects 2 % of the light seen straight on, and nearly all of it at a flat angle.
  let fresnel = min(schlick(cosView, 0.02) * view.reflectivity, 1.0);

  // Two things can be seen on water: a reflection (0), and what lies behind it (1). Each is rock at a point or sky in a
  // direction. Their colours are looked up together further below, because the compiler copies those long functions to
  // every place that calls them. Six copies made this shader take twice as long to compile.
  var isRock = array(false, false);
  var isSky = array(false, false);
  // A point on rock, or a direction towards the sky.
  var seen = array(vec3f(0), vec3f(0));
  // What the colour behind is multiplied with, and what is added to it.
  var behindFactor = vec3f(1);
  var behindExtra = vec3f(0);

  // Follow the reflected ray, from 6 mm above the surface, for up to 1.2 m. It meets either rock or the sky.
  let reflectedRay = reflect(rayDirection, normal);
  let reflectionStart = surfacePoint + normal * 0.006;
  let reflectionHit = rock_hit_coarse(reflectionStart, reflectedRay, 0.004, 1.2);
  isRock[0] = reflectionHit < 1.2;
  isSky[0] = !isRock[0];
  seen[0] = select(reflectedRay, reflectionStart + reflectedRay * reflectionHit, isRock[0]);

  // ---- The way through the water ----

  // Refraction with the ratio of refractive indices, air to water: 1 / 1.33, about 0.75.
  let refractedRay = refract(rayDirection, normal, 0.75);
  let refractionStart = surfacePoint - normal * 0.004;

  // Where the ray meets rock, up to 1.5 m away. If it meets none, it ends at the latest on the floor at z = 0.
  var rockHit = rock_hit_coarse(refractionStart, refractedRay, 0.0, 1.5);
  if (rockHit >= 1.5 && refractedRay.z < 0.0) {
    rockHit = min(refractionStart.z / -refractedRay.z, 1.5);
  }

  // Where it leaves the water again, through the back of a crest or a sheet.
  var exitDistance = 1e3;
  if (inside_box(surfacePoint.xy)) {
    exitDistance = water_march(refractionStart, refractedRay, 0.010, rockHit, -1.0);

    // If water begins again within 35 mm, this was only a small gap, not the back of a wave. Ignore the exit.
    if
      (exitDistance < rockHit && water_march(
        refractionStart,
        refractedRay,
        exitDistance + 0.004,
        min(exitDistance + 0.035, rockHit),
        1.0,
      ) < min(exitDistance + 0.035, rockHit))
    {
      exitDistance = rockHit;
    }
  }
  let isThin = exitDistance < rockHit;
  let pathLength = min(exitDistance, rockHit);
  let pathEnd = refractionStart + refractedRay * pathLength;

  // ---- What lies behind the water ----

  if (isThin) {
    // Look out through the back of a crest or sheet. For simplicity the ray goes on in its original direction, as if
    // it were bent back on leaving. It can meet more water, rock or the sky.
    let backPoint = refractionStart + refractedRay * (exitDistance + 0.005);
    let farRock = rock_hit_coarse(backPoint, rayDirection, 0.0, 1.5);
    let farWater = water_march(backPoint, rayDirection, 0.005, farRock, 1.0);
    if (farWater < farRock) {
      // More water: a cheaper version of this whole function, with sky reflection, a colour by depth, and bubbles.
      let farPoint = backPoint + rayDirection * farWater;
      let farNormal = rippled_normal(farPoint, water_normal(farPoint));
      let farDepth = rock_hit_coarse(farPoint, normalize(rayDirection * 0.75 - farNormal * 0.35), 0.004, 0.5);
      let farBubbles = bubble_density(farPoint - farNormal * 0.01);
      isSky[1] = true;
      seen[1] = reflect(rayDirection, farNormal);
      behindFactor = vec3f(schlick(-dot(farNormal, rayDirection), 0.02));
      behindExtra =
        max(
          mix(
            vec3f(0.030, 0.050, 0.045) + view.paleTint * 0.12,
            vec3f(0.008, 0.045, 0.058) + view.paleTint * 0.2,
            smooth_ramp(0.0, 0.25, farDepth),
          ),
          vec3f(0.002),
        ) * (0.3 * view.skyLight + 0.7 * view.sunInWater) + (vec3f(0.16, 0.26, 0.28) + view.paleTint * 0.3)
          * (farBubbles / (farBubbles + 40.0))
          * (0.25 * view.skyLight + 0.9 * max(dot(farNormal, view.sunDirection), 0.0) * view.sunInWater);
    } else if (farRock < 1.5) {
      isRock[1] = true;
      seen[1] = backPoint + rayDirection * farRock;
    } else {
      isSky[1] = true;
      seen[1] = rayDirection;
      behindFactor = vec3f(0.4);
    }
  } else if (rockHit < 1.49) {
    // Rock under water. The light had to come down through the water first, which takes out red. A second set of
    // ripples stands in for caustics, the bright lines that waves focus onto the bottom.
    let causticRipples = ripples(pathEnd.xy * 0.8 + vec2f(3, 1), view.time);
    isRock[1] = true;
    seen[1] = pathEnd;
    behindFactor =
      0.85
        * exp(-view.absorb * max(surfacePoint.z - pathEnd.z, 0.0) * 0.8)
        * (1.0 + 3.5 * max(0.10 - abs(causticRipples.x + causticRipples.y), -0.1));
  }

  var colors = array(vec3f(0), vec3f(0));
  for (var i = 0; i < 2; i++) {
    if (isRock[i]) {
      colors[i] = rock_color_coarse(seen[i]);
    } else if (isSky[i]) {
      colors[i] = sky_color(seen[i]);
    }
  }
  let reflection = colors[0];
  let behind = colors[1] * behindFactor + behindExtra;

  // ---- Light scattered inside the water ----

  // Shadow of the rock on the surface. Water in shadow still gets 30 %, because light spreads sideways inside it.
  let sunlit = mix(0.30, 1.0, rock_shadow(surfacePoint + surfaceNormal * 0.006));

  // Six steps along the refracted ray, over 45 cm at most. They are close together near the surface, where most of
  // the light comes from. `transmittance` is the share of light that still gets through from there to the surface.
  var scattered = vec3f(0);
  var transmittance = vec3f(1);
  let marchLength = min(pathLength, 0.45);
  for (var i = 0; i < 6; i++) {
    // Squaring the fraction bunches the steps up at the start. `seed` shifts them, which turns bands into fine noise.
    let fraction = (f32(i) + seed) / 6.0;
    let p = refractionStart + refractedRay * (marchLength * fraction * fraction);
    let stepLength = marchLength * (2.0 * fraction + 0.05) / 6.0;
    let bubbles = bubble_density(p);

    // Light that arrives here from above, dimmed by the water over this point (Beer-Lambert law).
    let arriving =
      exp(-view.absorb * max(surfacePoint.z - p.z, 0.0) * 0.9) * (0.42 * view.skyLight + 0.95
        * sunlit
        * view.sunInWater);

    // Extinction is all that weakens light along the ray: absorption, and scattering by bubbles. Dividing by it and
    // multiplying by (1 - stepTransmittance) adds up the scattered light over the whole step exactly.
    let extinction = view.absorb + bubbles;
    let stepTransmittance = exp(-extinction * stepLength);
    scattered +=
      transmittance
        * (view.scatter * 0.55 + (vec3f(0.62, 0.90, 0.95) + view.paleTint) * (bubbles * 0.24))
        * arriving
        / extinction
        * (1.0 - stepTransmittance);
    transmittance *= stepTransmittance;
  }

  // Absorption over the rest of the way, beyond the part that was marched.
  transmittance *= exp(-view.absorb * max(pathLength - marchLength, 0.0));

  // ---- Put it together ----

  // Reflection, then everything from inside and behind the water, then the glitter of the sun. The highlight gets
  // broader with distance, when ripples become smaller than a pixel, and is capped so that single pixels do not
  // flash.
  return
    reflection * fresnel
      + (scattered + behind * transmittance) * (1.0 - fresnel)
      + min(
        view.sunColor * (sunlit
          * 0.62
          * ggx(normal, toEye, view.sunDirection, 0.020 + 9.0 * view.pixelSize * surfaceDistance)
          * schlick(dot(normalize(toEye + view.sunDirection), toEye), 0.02)
          * 0.23),
        vec3f(8),
      );
}
