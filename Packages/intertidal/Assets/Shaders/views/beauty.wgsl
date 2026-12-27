/*
 * Beauty view: the finished picture, with wet and dry rock, water, foam, bubbles and haze in the distance.
 *
 * Colours are linear light. The panel can change several of them: view.foamTint multiplies the colour of foam, and
 * view.paleTint is what a picked water colour adds to pale things (0 at the default). Numbers were tuned by eye.
 */

/// Colour of foam by thickness, from 0 to 1. A film takes on the colour of the water below. A pile scatters light so
/// many times that it turns white.
fn foam_tint(thickness: f32) -> vec3f {
  return
    view.foamTint * mix(
      mix(
        max(vec3f(0.13, 0.33, 0.37) + view.paleTint, vec3f(0.03)),
        vec3f(0.42, 0.57, 0.63) + view.paleTint * 0.4,
        smooth_ramp(0.0, 0.5, thickness),
      ),
      vec3f(0.68, 0.73, 0.77),
      smooth_ramp(0.4, 1.0, thickness),
    );
}

/// Light that falls on foam: from the sky, and from the sun unless it is in shadow (`sunVisibility` 0).
fn foam_light(normal: vec3f, sunVisibility: f32) -> vec3f {
  return
    ambient_light(normal) * 0.95 + view.sunColor * (max(dot(normal, view.sunDirection) * 1.0 + 0.02, 0.0)
      * 0.185
      * sunVisibility);
}

/// Colour of a pixel in the Beauty view, built up from back to front: water or rock, fine foam, bubbles, haze.
fn view_beauty(s: Surf) -> vec3f {
  var color = vec3f(0);

  // ---- How thick the foam is ----

  // Fine foam is itself made of tiny bubbles, with thin gaps between them. Inside a thick raft they matter less.
  let grain = mix(0.55 + 0.75 * s.cellHeight, 1.0, 0.5 * smooth_ramp(0.4, 1.4, s.foamWide));

  // Thickness from 0 to 1: what lies along the ray and around it. More foam adds less and less, as in Beer's law.
  let thickness =
    (1.0 - exp(-(0.65 * s.foamDensity + 0.7 * s.foamWide) * 0.26 * grain)) * (0.35 + 0.65 * (1.0 - exp(
      -s.foamWide * 0.9,
    )));

  // Thin foam is see-through. Its gaps stay clear, so that each speck has an edge.
  let foamAlpha =
    s.sheetOpacity
      * mix(0.22, 1.0, smooth_ramp(0.0, 0.62, thickness))
      * mix(0.25 + 0.75 * smooth_ramp(0.45, 1.3, s.foamWide), 1.0, smooth_ramp(0.0, 0.22, s.cellHeight));

  // ---- What lies below: water or rock ----

  if (s.isWater) {
    // Water is dear to shade, so leave it out below foam that hides it. The last argument is a pattern that differs
    // from pixel to pixel (interleaved gradient noise) and hides the few steps taken through the water.
    if (foamAlpha < 0.98) {
      color =
        shade_water(
          s.position,
          s.normal,
          s.rayDirection,
          s.distance,
          fract(52.98 * fract(dot(s.fragCoord, vec2f(0.0671, 0.00584)))),
        );
    }
  } else {
    // Blend dry and wet rock by the wetness just in front of it. The offset in alpha makes wet patches ragged.
    let dry = textureLoad(dryTexture, s.pixel, 0).rgb;
    let wet = textureLoad(wetTexture, s.pixel, 0);
    var wetness = 0.0;
    if (s.isNear) {
      wetness = smooth_ramp(0.12, 0.55, volume_at(s.position - s.rayDirection * 0.008).g + wet.a);
    }
    color = mix(dry, wet.rgb, wetness);
  }

  // ---- Foam ----

  if (s.foamOpacity > 0.0) {
    // Shadow of the rock, never quite black, because light also spreads inside foam. The start is 8 mm above the
    // surface.
    let sunVisibility =
      select(
        1.0,
        mix(0.18, 1.0, rock_shadow(s.position + select(vec3f(0, 0, 1), s.normal, s.isWater) * 0.008)),
        s.isNear,
      );

    // Low spots between higher foam get less light.
    let cavity = clamp(0.45 + 0.80 * (foam_height(s.pixel) - 0.0022) / 0.0060, 0.40, 1.0);

    // The fine foam: colour, light, cavities, and brighter tops of its tiny bubbles.
    color =
      mix(
        color,
        foam_tint(thickness)
          * foam_light(s.sheetNormal, sunVisibility)
          * cavity
          * mix(mix(0.62, 0.84, smooth_ramp(0.3, 1.5, s.foamWide)), 1.06, s.cellHeight),
        foamAlpha,
      );

    // ---- A visible bubble ----

    if (s.milk > 0.0) {
      // A bubble is a thin shell, clear in the middle and denser towards the rim. Alone it is nearly invisible. In a
      // crowd the many walls add up to white.
      let toEye = -s.rayDirection;
      let facing = max(dot(s.foamNormal, toEye), 0.0);
      let rim = 1.0 - facing;
      let crowd = smooth_ramp(0.05, 0.85, 1.0 - exp(-s.foamWide * 0.8));
      let filmOpacity =
        clamp(
          mix(
            0.03 + 0.10 * s.milk * s.milk + 0.30 * rim * rim * rim,
            0.10 + 0.40 * s.milk * s.milk + 0.55 * rim * rim * rim,
            crowd,
          ),
          0.0,
          0.92,
        );

      // The foot of a bubble is dark: little light reaches the crease between it and its neighbours.
      let upward = smooth_ramp(-0.35, 0.75, s.foamNormal.z);
      let whiteness = 0.22 + mix(0.15, 0.40, crowd) * s.milk + 0.38 * crowd;
      color =
        mix(
          color * mix(1.0, mix(mix(0.72, 0.40, crowd), 1.0, upward), s.dome),
          foam_tint(whiteness) * foam_light(s.foamNormal, sunVisibility) * mix(0.30, 1.0, upward),
          filmOpacity,
        );

      // Sunlight that enters the bubble gathers on the wall opposite the sun and makes a soft bright spot there.
      let innerGlow = pow(max(dot(normalize(s.foamNormal - 1.6 * toEye * facing), -view.sunDirection), 0.0), 6.0);

      // Add the reflection of the sky, the sharp highlight of the sun (capped), and that inner glow.
      color +=
        (sky_color(reflect(s.rayDirection, s.foamNormal)) * (1.3 * schlick(facing, 0.05))
          + min(view.sunColor * (sunVisibility * 0.05 * ggx(s.foamNormal, toEye, view.sunDirection, 0.09)), vec3f(4.0))
          + view.sunColor * view.foamTint * vec3f(0.55, 0.8, 0.85) * (0.03 * sunVisibility * innerGlow)) * s.dome;
    }
  }

  // ---- Haze ----

  // Beyond 3 m the open sea fades into the colour of the horizon.
  if (s.isWater && !inside_box(s.position.xy)) {
    color = mix(color, haze_color(s.rayDirection), 1.0 - exp(-max(s.distance - 3.0, 0.0) * 0.16));
  }
  return color;
}
