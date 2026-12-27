/*
 * Merges light particles in deep water into heavy ones. Adaptive solver only, right before sort.wgsl.
 *
 *   tally   count the light particles of each deep cell
 *   merge   number them; every group of HEAVY_WEIGHT keeps one, which takes over the mass of the others
 *
 * Particles that do not fill a group stay as they are, so no mass is lost. The survivor keeps its own place and
 * velocity instead of the average. In the deep, water in the same cell moves almost as one, and the pressure solve evens
 * out the rest.
 */

@group(0) @binding(1) var<storage, read_write> particles: array<Particle>;
/// Per cell: light particles in the lower 16 bits, how many of them have been numbered in the upper 16. This borrows a
/// buffer that matrix.wgsl fills anew in every step. Zeroed before.
@group(0) @binding(2) var<storage, read_write> activeCells: array<atomic<u32>>;

/// Merge only this many cells away from air. One more than in split.wgsl, or particles would go back and forth.
const REACH = 4;

/// Whether a particle can be merged.
fn is_candidate(i: u32) -> bool {
  if (i >= params.maxParticles) {
    return false;
  }
  let particle = particles[i];
  return particle.position.x > 0.0 && (particle.id & HEAVY) == 0u && is_deep(particle.position, REACH);
}

@compute @workgroup_size(256)
fn tally(@builtin(global_invocation_id) id: vec3u) {
  let i = list_index(id);
  if (is_candidate(i)) {
    atomicAdd(&activeCells[cell_index(vec3u(particles[i].position * params.invDx))], 1u);
  }
}

@compute @workgroup_size(256)
fn merge(@builtin(global_invocation_id) id: vec3u) {
  let i = list_index(id);
  if (!is_candidate(i)) {
    return;
  }
  let entry = atomicAdd(&activeCells[cell_index(vec3u(particles[i].position * params.invDx))], 65536u);
  let count = entry & 0xffffu;
  let number = entry >> 16u;
  if (number >= count - count % HEAVY_WEIGHT) {
    return;
  }
  if (number % HEAVY_WEIGHT == 0u) {
    particles[i].id |= HEAVY;
  } else {
    // The sort that follows collects the unused slots.
    particles[i].position = vec3f(-1);
  }
}
