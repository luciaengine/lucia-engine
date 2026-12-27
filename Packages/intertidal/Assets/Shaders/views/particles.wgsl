/*
 * Particles view: only a dark backdrop for the particles, which foam.wgsl and drops.wgsl draw on top.
 *
 * It shows where the simulation puts its spray, foam and bubbles, without any of the shading that turns them into
 * whitewater. Included by shade.wgsl, which calls it for every pixel on the right of the divider.
 */

/// Nearly black rock, dark blue water that is a little lighter where the surface faces up. Tuned by eye so that the
/// waves can just be made out and the particles stand out.
fn view_particles(s: Surf) -> vec3f {
  return
    select(
      vec3f(0.010) * s.occlusion * s.hasRock,
      vec3f(0.004, 0.018, 0.035) * (0.6 + 0.8 * max(s.normal.z, 0.0)),
      s.isWater,
    );
}
