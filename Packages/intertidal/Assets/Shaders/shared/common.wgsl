/*
 * Parameters, constants and noise shared by every simulation kernel (and by the views that need the water).
 *
 * Every shader is a list of files pasted together by gpu.ts, and this one usually comes first.
 *
 * Grid layout. The solver grid has gridSize cells of edge dx. A cell (i, j, k) lives at index
 *     (j * nx + i) * nz + k
 * so the cells of one vertical column sit next to each other in memory, as in the Rust solver. Hence the strides to
 * the next cell are nz along x, nx * nz along y and 1 along z.
 *
 * Units are metres, seconds and radians. z points up.
 */

/// Everything the kernels need to know about the current step. Filled by Sim.upload() in sim.ts, so the order and
/// the padding of the fields must stay in step with that file, with waves.ts and with motionBlock() in settings.ts.
struct Params {
  /// Solver grid: number of cells along x, y and z.
  gridSize: vec3u,
  /// Number of liquid particle slots. Not all of them are in use.
  maxParticles: u32,
  /// Grid the visible surface is built on, with voxels of dx / 2. x is padded because texture copies need aligned
  /// rows.
  surfaceSize: vec3u,
  /// Number of spray, foam and bubble slots.
  maxWhitewater: u32,
  /// Coarse grid for bubbles under water and for wet rock, with cells of 2 dx.
  volumeSize: vec3u,
  /// Steps since the last restart. Also used to seed random numbers.
  stepIndex: u32,
  /// Flat map of the foam seen from above: number of cells along x and y.
  foamMapSize: vec2u,
  /// Edge of one cell of that map in metres.
  foamMapCell: f32,
  /// Edge of a solver cell in metres.
  dx: f32,
  /// Length of a time step in seconds.
  dt: f32,
  /// 1 / dx, to turn metres into cells.
  invDx: f32,
  /// Edge of a voxel of the surface grid in metres, dx / 2.
  voxel: f32,
  /// Simulated time in seconds.
  time: f32,
  /// The two slow swells. x, y: their phases now; z: size of all waves; w: amount of whitewater set in the panel.
  swell: vec4f,
  /// Where the pointer stirs the water. xyz: position; w: radius of its reach.
  pointer: vec4f,
  /// How the pointer stirs. xyz: velocity it gives the water; w: strength, 0 when nobody is stirring.
  push: vec4f,
  /// Surges on their way. x: time since each arrived; y: height in metres, 0 for an unused entry; z: duration in
  /// seconds.
  surge: array<vec4f, 8>,
  /// Short waves, fixed part. xy: wave vector; z: its length k in rad/m; w: angular frequency in rad/s.
  chopWaves: array<vec4f, 12>,
  /// Short waves, changing part. x: amplitude in metres; y: phase now.
  chopState: array<vec4f, 12>,
  // Settings of the panel. They are plain multipliers, 1 by default, unless noted otherwise.

  /// Foam that drifts in from the open sea.
  seaFoam: f32,
  /// Amount of spray. Foam does not depend on it.
  sprayShare: f32,
  /// How hard water must be squeezed or sheared before it traps air.
  shearLimit: f32,
  /// How fast water must move before it traps air.
  speedLimit: f32,
  /// Lifetime of foam.
  foamLife: f32,
  /// How strongly small eddies spread foam out.
  foamSpread: f32,
  /// Lifetime of bubbles under water.
  bubbleLife: f32,
  /// Speed at which bubbles rise.
  bubbleRise: f32,
  /// Air drag on spray.
  sprayDrag: f32,
  /// Transfer scheme: 1 is APIC, 0 is PIC, values between blend the two.
  apic: f32,
  /// How strongly foam clings together.
  cohesion: f32,
  /// 0 at normal waves and above, 1 on a flat sea. Lets a few rules behave differently on calm water.
  calm: f32,
  /// Size of the single bubbles that are drawn as domes.
  bubbleSize: f32,
  // Only for the SPH solver.

  /// Speed of sound in the water, m/s. Real water has 1500; the lower, the easier it is squeezed.
  stiffness: f32,
  /// How quickly neighbours take on each other's velocity, 1/s.
  viscosity: f32,
  /// Length of a substep in seconds.
  substep: f32,
  // For every solver.

  /// Number of liquid particles this level of detail is meant for. The adaptive solver gets by with fewer slots, and what
  /// each particle near the surface contributes must not depend on that.
  usualParticles: f32,
}

/// Size of the simulated box in metres. Keep in step with DOMAIN in sim.ts.
const DOMAIN = vec3f(2.076, 1.74, 0.876);

/// Height of the sea at rest in metres above the bottom of the box.
const SEA_LEVEL = 0.34;

/// Particles in a full cell. New water is seeded at 2 x 2 x 2 per cell, and all fill levels are relative to this.
const PARTICLES_PER_CELL = 8.0;

// ---- Random numbers ------------------------------------------------------------------------------------------------

/// Hash of three integers to 32 random-looking bits. The same input always gives the same output, which makes the
/// noise below repeatable and lets every particle draw its own random numbers without storing any state.
fn hash3(x: i32, y: i32, z: i32) -> u32 {
  var h = (bitcast<u32>(x) * 0x8da6b343u) ^ (bitcast<u32>(y) * 0xd8163841u) ^ (bitcast<u32>(z) * 0xcb1ab31fu);

  // Mix high bits into low ones and back, so that neighbouring inputs give unrelated results.
  h ^= h >> 15u;
  h *= 0x2c1b3c6du;
  h ^= h >> 12u;
  h *= 0x297a2d39u;
  return h ^ (h >> 15u);
}

/// Random number from 0 up to but not including 1 for one integer. The upper 24 bits are used, which is as many as
/// fit into the mantissa of an f32.
fn hash1(x: u32) -> f32 {
  return f32(hash3(bitcast<i32>(x), 71, 13) >> 8u) / 16777216.0;
}

// ---- Noise ---------------------------------------------------------------------------------------------------------

/// Contribution of one lattice point to gradient noise: a random vector, dotted with the offset from that point.
/// The vector takes its x, y and z from 10 bits of the hash each, mapped to -1..1.
fn lattice_gradient(hash: u32, offset: vec3f) -> f32 {
  return dot(vec3f(vec3u(hash & 1023u, (hash >> 10u) & 1023u, (hash >> 20u) & 1023u)) * (2.0 / 1023.0) - 1.0, offset);
}

/// Gradient (Perlin) noise: smooth, zero on average, with features about one unit in size.
/// Evaluates the eight corners of the lattice cell around p and blends them.
fn noise(p: vec3f) -> f32 {
  let base = floor(p);
  let corner = vec3i(base);
  let f = p - base;

  // Fade curve 6t^5 - 15t^4 + 10t^3. Its first and second derivatives vanish at 0 and 1, so no lattice lines show.
  let fade = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);

  // Blend along x on the four edges of the cell, named by their y and z.
  let y0z0 =
    mix(
      lattice_gradient(hash3(corner.x, corner.y, corner.z), f),
      lattice_gradient(hash3(corner.x + 1, corner.y, corner.z), f - vec3f(1, 0, 0)),
      fade.x,
    );
  let y1z0 =
    mix(
      lattice_gradient(hash3(corner.x, corner.y + 1, corner.z), f - vec3f(0, 1, 0)),
      lattice_gradient(hash3(corner.x + 1, corner.y + 1, corner.z), f - vec3f(1, 1, 0)),
      fade.x,
    );
  let y0z1 =
    mix(
      lattice_gradient(hash3(corner.x, corner.y, corner.z + 1), f - vec3f(0, 0, 1)),
      lattice_gradient(hash3(corner.x + 1, corner.y, corner.z + 1), f - vec3f(1, 0, 1)),
      fade.x,
    );
  let y1z1 =
    mix(
      lattice_gradient(hash3(corner.x, corner.y + 1, corner.z + 1), f - vec3f(0, 1, 1)),
      lattice_gradient(hash3(corner.x + 1, corner.y + 1, corner.z + 1), f - vec3f(1, 1, 1)),
      fade.x,
    );

  // Then along y and z. The factor widens the range, which would otherwise rarely come near -1 or 1.
  return 1.5 * mix(mix(y0z0, y1z0, fade.y), mix(y0z1, y1z1, fade.y), fade.z);
}

/// Fractal noise: several octaves of noise added up, each about twice as fine and half as strong as the one before.
/// The offset between octaves keeps their lattices from lining up.
fn fbm(p0: vec3f, octaves: i32) -> f32 {
  var p = p0;
  var amplitude = 0.5;
  var sum = 0.0;

  for (var i = 0; i < octaves; i++) {
    sum += amplitude * noise(p);
    p = p * 2.03 + vec3f(17.3, 5.1, 9.7);
    amplitude *= 0.5;
  }
  return sum;
}

/// Ridged noise: sharp crests where plain noise crosses zero. Used for cracks and edges in rock. The result is not
/// negative.
fn ridged(p0: vec3f, octaves: i32) -> f32 {
  var p = p0;
  var amplitude = 0.5;
  var sum = 0.0;
  var previous = 1.0;

  for (var i = 0; i < octaves; i++) {
    // Fold the noise at zero and turn it over, so its zero crossings become the crests. Squaring makes them sharper.
    var ridge = 1.0 - min(abs(noise(p) * 1.4), 1.0);
    ridge *= ridge;

    // Each octave counts only where the coarser one has a ridge too: detail sits on the crests, valleys stay smooth.
    sum += amplitude * ridge * previous;
    previous = ridge;

    p = p * 2.11 + vec3f(3.3, 15.1, 7.7);
    amplitude *= 0.55;
  }
  return sum;
}

/// Smooth ramp from 0 at a to 1 at b. Same curve as the built-in smoothstep, but this one is also valid for a > b,
/// where it falls from 1 to 0 as x grows.
fn smooth_ramp(a: f32, b: f32, x: f32) -> f32 {
  let t = clamp((x - a) / (b - a), 0.0, 1.0);
  return t * t * (3.0 - 2.0 * t);
}
