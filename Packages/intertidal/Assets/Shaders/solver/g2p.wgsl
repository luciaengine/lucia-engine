/*
 * Grid to particles: every liquid particle picks up its new velocity from the grid and moves. Runs after
 * project.wgsl.
 *
 * It also keeps particles out of the rock, thins out crowded cells along it, and removes particles that have left the
 * water in the wave band.
 */

/// Input and output.
@group(0) @binding(1) var<storage, read_write> particles: array<Particle>;
/// Final velocities on the cell faces, m/s, with validity bits in w. Read through gather.wgsl.
@group(0) @binding(2) var<storage, read> gridVelocity: array<vec4f>;
/// Signed distance to the rock, metres.
@group(0) @binding(3) var<storage, read> solidDistance: array<f32>;
/// w: open fraction of a cell's volume.
@group(0) @binding(4) var<storage, read> openFractions: array<vec4f>;
/// Particles in each cell, as counted at the start of the step.
@group(0) @binding(5) var<storage, read> cellCounts: array<u32>;
/// Slots of removed particles go back here.
@group(0) @binding(6) var<storage, read_write> freeSlots: FreeSlots;
/// Input and output.
@group(0) @binding(7) var<storage, read_write> motions: array<Motion>;

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) id: vec3u) {
  let i = list_index(id);
  if (i >= params.maxParticles) {
    return;
  }
  var particle = particles[i];
  if (particle.position.x <= 0.0) {
    return;
  }

  // ---- New velocity ----

  // Take the velocity from the grid, not the change in velocity: this is PIC/APIC, not FLIP. The gradient is what
  // lets APIC keep rotation that a single velocity per particle would lose.
  var newVelocity = motions[i].velocity;
  var gradientX = vec3f(0);
  var gradientY = vec3f(0);
  var gradientZ = vec3f(0);
  let position = particle.position;
  let sampleX = sample_face_velocity(position, 0u);
  let sampleY = sample_face_velocity(position, 1u);
  let sampleZ = sample_face_velocity(position, 2u);

  // Where the grid knows nothing the particle keeps its own velocity: it is a drop in free flight.
  if (sampleX.w < 1e8) {
    newVelocity.x = sampleX.w;
    gradientX = sampleX.xyz;
  }
  if (sampleY.w < 1e8) {
    newVelocity.y = sampleY.w;
    gradientY = sampleY.xyz;
  }
  if (sampleZ.w < 1e8) {
    newVelocity.z = sampleZ.w;
    gradientZ = sampleZ.xyz;
  } else {
    // Gravity is normally applied on the grid, so a free drop needs it here.
    newVelocity.z -= 9.81 * params.dt;
  }

  // Speed limit of 6 m/s. Nothing in this scene gets there by itself; it stops a stray value from doing damage.
  let speed = length(newVelocity);
  if (speed > 6.0) {
    newVelocity *= 6.0 / speed;
  }

  // ---- Move ----

  // Midpoint rule: go half a step ahead, look up the velocity there, and use it for the whole step. Unlike a plain
  // Euler step this follows curved paths, so eddies do not spiral outwards.
  var stepVelocity = sample_velocity(position + newVelocity * (0.5 * params.dt), newVelocity);
  // Over a sharp edge the two can differ wildly. Then the simple step is the safer one.
  if (length(stepVelocity - newVelocity) > 1.0 + 0.5 * speed) {
    stepVelocity = newVelocity;
  }
  var newPosition = position + stepVelocity * params.dt;

  // ---- Rock ----

  // Distance to the rock with a margin of 0.12 cells.
  let distance = sample_solid(newPosition) - 0.12 * params.dx;
  let cell = vec3u(position * params.invDx);
  let cellIndex = cell_index(cell);
  let crowd = f32(particle_count(cellCounts[cellIndex]));
  // A new random number for this particle in every step.
  let random = hash1(particle.id ^ (params.stepIndex * 7919u));

  if (distance < 0.0) {
    // Inside: push it out along the normal and take away the part of the velocity that points into the rock. The part
    // along the rock stays, so water slides freely.
    let normal = solid_normal(newPosition);
    newPosition += normal * min(-distance, 1.5 * params.dx);
    let normalSpeed = dot(newVelocity, normal);
    if (normalSpeed < 0.0) {
      newVelocity -= normal * normalSpeed;
    }
  } else if (distance < 2.0 * params.dx) {
    // Close to rock, particles pile up in cells that are partly closed. If this one holds more than its open volume
    // should, some of them, chosen at random, are moved a little away from the rock.
    let capacity = PARTICLES_PER_CELL * (0.15 + openFractions[cellIndex].w);
    if (crowd > capacity * 1.15 && random < 0.8 * (crowd - capacity) / crowd) {
      newPosition += solid_normal(newPosition) * params.dx * (0.4 + 0.6 * hash1(particle.id));
    }
  }
  newPosition = clamp(newPosition, vec3f(1.05 * params.dx), DOMAIN - 1.6 * params.dx);

  // ---- Remove ----

  let band = wave_band(newPosition.xy);
  // Deep inside rock despite everything: lost.
  var remove = distance < -1.6 * params.dx;

  // In the wave band the sea is given by a formula. Whatever sticks out above it goes; seed.wgsl fills up what is
  // missing.
  if (band > 0.55 && newPosition.z > SEA_LEVEL - 0.2) {
    remove = remove || newPosition.z > wave_height(newPosition.xy) + 0.4 * params.dx;
  }

  // Thin out crowded cells in the band. Culling early loses some water; a big sea hides that, a calm one shows it, so
  // the limit is higher when it is calm.
  // Where particles are heavy, the count jumps in larger steps.
  let limit = select(10.0 + 3.0 * params.calm, 16.0, cellCounts[cellIndex] >= HEAVY);
  if (band > 0.3 && crowd > limit) {
    remove = remove || random < 0.5 * (crowd - limit) / crowd;
  }

  if (remove) {
    newPosition = vec3f(-1);
    let top = atomicAdd(&freeSlots.count, 1);
    freeSlots.slots[top] = i;
  }

  // ---- Store ----

  particle.position = newPosition;
  particles[i] = particle;
  motions[i] = Motion(newVelocity, gradientX.x, gradientX.yz, gradientY.xy, gradientY.z, gradientZ.x, gradientZ.yz);
}
