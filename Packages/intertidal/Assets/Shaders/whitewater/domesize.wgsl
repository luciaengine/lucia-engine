/*
 * Decides which foam particles are bubbles large enough to see, and how large. Shared by the simulation (scatter,
 * diffuse) and the renderer (compact, domes), so all of them agree about every single bubble. Needs `params`.
 */

/// Radius in metres of a foam particle that is a visible bubble; 0 for the fine foam that most particles are.
///
/// `id` is the particle's random number (`bits >> 2`). Bit 29 of it is set for foam born in a coarse patch (see `put`
/// in emit.wgsl). There, many particles are bubbles, mostly tiny and a few big. Elsewhere bubbles are rare and small.
/// `life` is the remaining life: a bubble shrinks as it runs out, instead of popping from full size.
fn dome_radius(id: u32, life: f32) -> f32 {
  let coarse = (id >> 29u) == 1u;

  // Share of particles that are bubbles: 3 % or 30 % at 2 million particles. With fewer particles the share is
  // higher, so every quality level shows about the same number of bubbles.
  let share = select(0.03, 0.30, coarse) * 2.0e6 / f32(params.maxWhitewater);

  // The constant only makes this random number independent of others drawn from the same id.
  let pick = hash1(id ^ 0x5bd1u);
  if (pick >= share) {
    return 0.0;
  }

  // Below the limit the same number is evenly spread from 0 to 1 once more, and chooses the size.
  let u = pick / share;
  let u2 = u * u;

  // 0.5 to 1.7 mm in fine foam, 0.6 to 3.7 mm in coarse foam. The eighth power keeps the largest ones rare.
  return
    params.bubbleSize
      * select(0.5e-3 + 1.2e-3 * u2, 0.6e-3 + 1.3e-3 * u2 + 1.8e-3 * u2 * u2 * u2 * u2, coarse)
      * clamp(0.15 + 0.7 * life, 0.0, 1.0);
}
