/*
 * SPH, end of a step: velocity gradients for the particles, and tidying up the edge of the sea.
 *
 * Whitewater is born where the velocity changes quickly from place to place. That gradient is read from the grid
 * instead of summed over neighbours. It then has the same smoothing as with the grid solver, so the limits in emit.wgsl
 * hold for both.
 */
@group(0) @binding(1) var<storage, read_write> particles: array<Particle>;
@group(0) @binding(2) var<storage, read> gridVelocity: array<vec4f>;
@group(0) @binding(3) var<storage, read> solidDistance: array<f32>;
/// Particles in each cell.
@group(0) @binding(4) var<storage, read> cellCounts: array<u32>;
/// Slots of removed particles go back here.
@group(0) @binding(5) var<storage, read_write> freeSlots: FreeSlots;
@group(0) @binding(6) var<storage, read_write> motions: array<Motion>;

/// Gradient of one velocity component, or zero where the grid holds none.
fn gradient_at(position: vec3f, axis: u32) -> vec3f {
  let sample = sample_face_velocity(position, axis);
  return select(vec3f(0), sample.xyz, sample.w < 1e8);
}

/// Velocity of particle `i` stays, its gradient is read from the grid.
fn read_gradient(i: u32, position: vec3f) {
  let x = gradient_at(position, 0u);
  let y = gradient_at(position, 1u);
  let z = gradient_at(position, 2u);
  motions[i] = Motion(motions[i].velocity, x.x, x.yz, y.xy, y.z, z.x, z.yz);
}

/// After the first transfer to the grid. That one blurs the flow, because particles arrive without a gradient. With the
/// gradient found here the transfer is repeated, and now keeps the steep changes at crests that whitewater needs.
@compute @workgroup_size(256)
fn sharpen(@builtin(global_invocation_id) id: vec3u) {
  let i = list_index(id);
  if (i < params.maxParticles && particles[i].position.x > 0.0) {
    read_gradient(i, particles[i].position);
  }
}

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) id: vec3u) {
  let i = list_index(id);
  if (i >= params.maxParticles) {
    return;
  }
  let particle = particles[i];
  let position = particle.position;
  if (position.x <= 0.0) {
    return;
  }

  // Same rules as in g2p.wgsl: gone if lost in rock, above the waves at the edge, or in a crowd there.
  var remove = sample_solid(position) < -1.5 * params.dx;
  let band = wave_band(position.xy);
  if (band > 0.55 && position.z > SEA_LEVEL - 0.2) {
    remove = remove || position.z > wave_height(position.xy) + 0.4 * params.dx;
  }
  let cell = vec3u(position * params.invDx);
  let crowd = f32(cellCounts[cell_index(cell)]);
  // Water at the bottom is a little compressed, so the limit is higher than there.
  let limit = 12.0 + 2.0 * params.calm;
  if (band > 0.3 && crowd > limit) {
    remove = remove || hash1(particle.id ^ (params.stepIndex * 7919u)) < 0.5 * (crowd - limit) / crowd;
  }
  if (remove) {
    particles[i].position = vec3f(-1);
    freeSlots.slots[atomicAdd(&freeSlots.count, 1)] = i;
    return;
  }

  read_gradient(i, position);
}
