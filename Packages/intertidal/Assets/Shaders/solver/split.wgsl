/*
 * Splits heavy particles that have come close to air or rock. Adaptive solver only, in every step after g2p.wgsl.
 *
 * It runs so often because a breaking wave can turn deep water into surface within a few steps. If no slots are left,
 * the particle stays heavy and tries again in the next step.
 */

@group(0) @binding(1) var<storage, read_write> particles: array<Particle>;
@group(0) @binding(2) var<storage, read_write> motions: array<Motion>;
@group(0) @binding(3) var<storage, read_write> freeSlots: FreeSlots;

/// Split at fewer than this many cells from air.
const REACH = 3;

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) id: vec3u) {
  let i = list_index(id);
  if (i >= params.maxParticles) {
    return;
  }
  let heavy = particles[i];
  if (heavy.position.x <= 0.0 || (heavy.id & HEAVY) == 0u || is_deep(heavy.position, REACH)) {
    return;
  }

  let count = i32(HEAVY_WEIGHT) - 1;
  let top = atomicSub(&freeSlots.count, count) - 1;
  if (top < count - 1) {
    atomicAdd(&freeSlots.count, count);
    return;
  }

  // The four go to the corners of a tetrahedron, half a cell apart along each axis, which is how far apart particles are
  // in calm water. It is mirrored at random, so that no pattern shows.
  let motion = motions[i];
  let hash = hash3(i32(i), i32(params.stepIndex), 41);
  let mirror = vec3f(vec3u(hash & 1u, (hash >> 1u) & 1u, (hash >> 2u) & 1u)) * 2.0 - 1.0;
  for (var n = 0; n <= count; n++) {
    let x = f32(n & 1) * 2.0 - 1.0;
    let y = f32(n >> 1) * 2.0 - 1.0;
    let offset = vec3f(x, y, x * y) * mirror * 0.25 * params.dx;

    // Each moves as the water does at its new place. The offsets add up to zero, so the momentum stays the same.
    let velocityChange =
      vec3f(
        dot(vec3f(motion.vxDx, motion.vxDyz), offset),
        dot(vec3f(motion.vyDxy, motion.vyDz), offset),
        dot(vec3f(motion.vzDx, motion.vzDyz), offset),
      );
    var slot = i;
    if (n > 0) {
      slot = freeSlots.slots[top - n + 1];
    }
    var part = motion;
    part.velocity += velocityChange;
    motions[slot] = part;
    particles[slot] = Particle(heavy.position + offset, hash3(i32(hash), n, 43) & ~HEAVY);
  }
}
