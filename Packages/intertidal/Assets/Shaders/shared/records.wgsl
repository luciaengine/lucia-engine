/*
 * How particles and other records are laid out in GPU buffers. Every shader that touches one of these buffers uses the
 * definition here. The sizes in sim.ts must match.
 */

/// Adaptive solver: this bit of a particle's id marks a heavy one, which stands for several (see deep.wgsl).
const HEAVY = 0x80000000u;
/// How many light particles a heavy one stands for.
const HEAVY_WEIGHT = 4u;

/// Particle count of a cell without the mark that p2g.wgsl leaves for heavy ones.
fn particle_count(entry: u32) -> u32 {
  return entry & ~HEAVY;
}

/// Where a liquid particle is. Kept apart from Motion because most kernels need only one of the two.
struct Particle {
  /// Metres. x <= 0 marks an unused slot.
  position: vec3f,
  /// Random number that stays with the particle for life.
  id: u32,
}

/// Velocity of a liquid particle and its gradient, row by row. The odd grouping avoids padding: 48 bytes in total.
struct Motion {
  velocity: vec3f, // m/s
  vxDx: f32, // change of x velocity along x, 1/s
  vxDyz: vec2f, // change of x velocity along y and z
  vyDxy: vec2f, // change of y velocity along x and y
  vyDz: f32, // change of y velocity along z
  vzDx: f32, // change of z velocity along x
  vzDyz: vec2f, // change of z velocity along y and z
}

/// A particle of whitewater: spray, foam or a bubble.
struct Whitewater {
  position: vec3f, // metres
  life: f32, // what is left of its life; 0 or less marks a free slot
  velocity: vec3f, // m/s
  bits: u32, // lowest two bits: kind (0 spray, 1 foam, 2 bubble); above them a random id
}

/// A droplet of fine spray.
struct Mist {
  position: vec3f, // metres
  life: f32, // seconds left; 0 or less marks a free slot
  velocity: vec3f, // m/s
  id: u32, // random number; diameter and lifetime follow from it (droplet.wgsl)
}

/// One droplet to draw (see drops.wgsl).
struct Drop {
  position: vec3f, // metres
  radius: f32, // metres
  velocity: vec3f, // m/s, for motion blur
  id: u32, // random number for variation in size and brightness
}

/// State of the level control, kept from step to step.
struct WaterLevel {
  /// Smoothed shortfall in metres: positive when the inlet is too low.
  lift: f32,
  /// Mean level measured in this step, metres. Only read by the tests.
  level: f32,
}

/// Stack of unused particle slots.
struct FreeSlots {
  /// How many there are.
  count: atomic<i32>,
  /// Their indices. The next one to use is slots[count - 1].
  slots: array<u32>,
}

/// Equation of one cell. How rows are stored is explained in matrixlists.wgsl.
struct Row {
  /// Index of the cell.
  cell: u32,
  /// Right-hand side: how much the pressure has to correct, m/s.
  rhs: f32,
  /// 1 / diagonal.
  inverseDiagonal: f32,
  /// Couplings to the neighbours at -x, -y, -z, +x, +y, +z. 0 for air and rock.
  weights: array<f32, 6>,
}
