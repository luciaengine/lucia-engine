/*
 * Where the water surface lies between a water cell and an air cell (the ghost fluid method). matrix.wgsl and
 * project.wgsl must agree on it, so both use this function.
 */

/// Distance from the centre of a water cell to the surface, in cells. The surface is where the fill level, taken to
/// change linearly between the two centres, crosses 0.5. A water cell at the surface may be less than half full; then
/// it counts as just above it. The lower limit of 0.15 cells keeps the system solvable.
fn surface_distance(waterFill: f32, airFill: f32) -> f32 {
  let fill = max(waterFill, 0.52);
  return clamp((fill - 0.5) / (fill - min(airFill, 0.48)), 0.15, 1.0);
}
