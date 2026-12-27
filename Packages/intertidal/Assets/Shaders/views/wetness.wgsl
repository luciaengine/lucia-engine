/*
 * Wetness view: water coloured by its depth, rock by how recently water touched it.
 *
 * Rock goes from nearly black (dry) to orange (wet). Water goes from pale green (a thin sheet) over teal to dark blue
 * (30 cm or deeper). The colours were picked by eye.
 */

/// Colour of a pixel in the Wetness view.
fn view_wetness(s: Surf) -> vec3f {
  if (!s.isWater) {
    // Read the wetness 8 mm in front of the rock, where the cells of the coarse grid are open rather than buried.
    return
      mix(
        vec3f(0.10, 0.085, 0.075),
        vec3f(0.95, 0.36, 0.05),
        smooth_ramp(0.05, 0.95, volume_at(s.position - s.rayDirection * 0.008).g),
      )
        * (0.35 + 0.65 * s.occlusion)
        * s.hasRock;
  }

  // Send a ray down through the water, bent roughly as refraction would bend it, to the rock below. The vertical part
  // of its length is the depth of the water; 1 stands for 30 cm.
  let downDirection = normalize(s.rayDirection * 0.75 - s.normal * 0.35);
  let depth = clamp(rock_hit_coarse(s.position, downDirection, 0.004, 0.8) * -downDirection.z / 0.30, 0.0, 1.0);

  // A little sunlight on top keeps the waves visible.
  return
    mix(
      mix(vec3f(0.75, 0.95, 0.75), vec3f(0.02, 0.42, 0.50), smooth_ramp(0.0, 0.45, depth)),
      vec3f(0.015, 0.04, 0.16),
      smooth_ramp(0.35, 1.0, depth),
    ) * (0.6 + 0.4 * max(dot(s.normal, view.sunDirection), 0.0));
}
