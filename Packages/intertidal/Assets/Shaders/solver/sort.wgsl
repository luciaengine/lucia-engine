/*
 * Sorts the liquid particles by position. Runs every few steps, before p2g.wgsl (SORT_EVERY in sim.ts).
 *
 * Particles that are close in space should be close in memory: the transfers between particles and grid then touch
 * the same cells again and again, which the caches of the GPU reward. It also moves unused slots to the end.
 *
 * This is a counting sort with one bin per block of 4 x 4 x 4 cells:
 *   tally      count the particles of each bin
 *   block_sum  add up the counts in groups of 256 bins
 *   scan       running total over the groups
 *   spread     running total within each group; every bin now knows where its particles start
 *   free_count note how many slots are unused
 *   place      copy every particle to its place
 * Order within a bin does not matter and may differ from run to run.
 */

@group(0) @binding(1) var<storage, read> particles: array<Particle>;
/// Output. sim.ts swaps it with `particles` afterwards.
@group(0) @binding(2) var<storage, read_write> sortedParticles: array<Particle>;
/// One entry per bin: first the number of particles, then the slot the next one goes to.
@group(0) @binding(3) var<storage, read_write> binCounts: array<atomic<u32>>;
/// One entry per 256 bins: their sum, then the running total before them.
@group(0) @binding(4) var<storage, read_write> binSums: array<u32>;
/// Stack of unused slots: the count first, then the slots. Other kernels see the same buffer as a FreeSlots struct.
@group(0) @binding(5) var<storage, read_write> freeSlots: array<u32>;
@group(0) @binding(6) var<storage, read> motions: array<Motion>;
/// Output, in the same order as sortedParticles.
@group(0) @binding(7) var<storage, read_write> sortedMotions: array<Motion>;

/// Number of blocks along each axis, rounded up.
fn blocks() -> vec3u {
  return (params.gridSize + 3u) / 4u;
}

/// The extra bin after all blocks, which collects the unused slots.
fn dead_bin() -> u32 {
  let size = blocks();
  return size.x * size.y * size.z;
}

/// Bin of a particle.
fn bin_of(position: vec3f) -> u32 {
  if (position.x <= 0.0) {
    return dead_bin();
  }
  let size = blocks();
  let block = vec3u(position * params.invDx * 0.25);
  return (block.y * size.x + block.x) * size.z + block.z;
}

/// Count the particles of each bin. One invocation per slot; ids beyond 65536 continue in y, because WebGPU limits
/// how many workgroups fit along one axis.
@compute @workgroup_size(256)
fn tally(@builtin(global_invocation_id) id: vec3u) {
  let i = list_index(id);
  if (i < params.maxParticles) {
    atomicAdd(&binCounts[bin_of(particles[i].position)], 1u);
  }
}

/// Add up 256 bins.
@compute @workgroup_size(64)
fn block_sum(@builtin(global_invocation_id) id: vec3u) {
  if (id.x >= arrayLength(&binSums)) {
    return;
  }
  var sum = 0u;
  for (var i = 0u; i < 256u; i++) {
    sum += atomicLoad(&binCounts[id.x * 256u + i]);
  }
  binSums[id.x] = sum;
}

/// Turn the sums into running totals. There are few enough of them for a single invocation.
@compute @workgroup_size(1)
fn scan() {
  var total = 0u;
  for (var i = 0u; i < arrayLength(&binSums); i++) {
    let count = binSums[i];
    binSums[i] = total;
    total += count;
  }
}

/// Finish the running totals inside each group. Every bin then holds the slot where its first particle goes.
@compute @workgroup_size(64)
fn spread(@builtin(global_invocation_id) id: vec3u) {
  if (id.x >= arrayLength(&binSums)) {
    return;
  }
  var total = binSums[id.x];
  for (var i = 0u; i < 256u; i++) {
    let count = atomicLoad(&binCounts[id.x * 256u + i]);
    atomicStore(&binCounts[id.x * 256u + i], total);
    total += count;
  }
}

/// The bin of unused slots starts right after the last live particle, so its start is the number of live particles.
/// Must run before place(), which moves that start.
@compute @workgroup_size(1)
fn free_count() {
  freeSlots[0] = params.maxParticles - atomicLoad(&binCounts[dead_bin()]);
}

/// Copy each particle to the next free slot of its bin.
@compute @workgroup_size(256)
fn place(@builtin(global_invocation_id) id: vec3u) {
  let i = list_index(id);
  if (i >= params.maxParticles) {
    return;
  }

  let particle = particles[i];
  let destination = atomicAdd(&binCounts[bin_of(particle.position)], 1u);
  sortedParticles[destination] = particle;
  if (particle.position.x > 0.0) {
    sortedMotions[destination] = motions[i];
  }

  // Rebuild the stack of unused slots. The highest slot is at the bottom, so the ones right after the live particles
  // are used first.
  freeSlots[i + 1u] = params.maxParticles - 1u - i;
}
