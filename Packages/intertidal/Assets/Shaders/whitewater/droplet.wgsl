/*
 * What follows from the random number of a droplet of fine spray: its size, how fast it falls, how long it is seen.
 * Shared by emit.wgsl, drift.wgsl and mist.wgsl, so that none of it has to be stored.
 */

/// Diameter in millimetres, from 0.28 to 1.1. Fine droplets are the most common. Real spray also holds much finer
/// mist, but that hangs in the air and looks like smoke at this scale.
fn droplet_diameter(id: u32) -> f32 {
  let random = hash1(id ^ 0x51u);
  return 0.28 * exp(1.35 * random * random);
}

/// Falling speed in still air, m/s, for a diameter in millimetres. A fit to the known curve for water: it grows with
/// the square of the diameter for mist (Stokes drag), and about linearly for drizzle. 0.3 mm gives 1.1 m/s, 1 mm 4 m/s.
fn falling_speed(diameter: f32) -> f32 {
  return 4.2 * diameter * diameter / (diameter + 0.06);
}

/// Longest time in the air, in seconds. Most droplets land sooner.
fn droplet_lifetime(id: u32) -> f32 {
  return 0.4 + 1.5 * hash1(id ^ 0x2fu);
}
