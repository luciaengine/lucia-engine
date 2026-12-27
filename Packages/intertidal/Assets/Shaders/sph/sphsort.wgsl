/*
 * SPH, neighbour search: sorts the particles by grid cell, in every substep. Afterwards the particles of any cell sit
 * next to each other, and neighbours are found by reading 3 x 3 stretches of three cells.
 *
 * A counting sort, as in sort.wgsl, but with one bin per cell. That makes millions of bins, so the running total is
 * built in two levels: groups of 256 bins, and blocks of 256 groups.
 *   group_sums   add up the counts of each group
 *   block_sums   running total of the groups within each block
 *   scan         running total over the blocks
 *   spread       every bin learns where its particles start
 *   place        copy every particle to its place
 */

@group(0) @binding(1) var<storage, read> particles: array<Particle>;
@group(0) @binding(2) var<storage, read> sphVelocities: array<vec4f>;
/// Counts at first, then where each bin starts. After place(), where each bin ends.
@group(0) @binding(3) var<storage, read_write> sphBins: array<atomic<u32>>;
@group(0) @binding(4) var<storage, read_write> sphGroups: array<u32>;
@group(0) @binding(5) var<storage, read_write> sphBlocks: array<u32>;
/// Output. Holds the places the particles are heading for, not the ones they have.
@group(0) @binding(6) var<storage, read_write> sortedParticles: array<Particle>;
/// Output, in the same order.
@group(0) @binding(7) var<storage, read_write> sphSortedVelocities: array<vec4f>;
/// Stack of unused slots: the count first, then the slots.
@group(0) @binding(8) var<storage, read_write> freeSlots: array<u32>;

/// Sum over a workgroup.
var<workgroup> sum: atomic<u32>;

/// One invocation for each bin.
@compute @workgroup_size(256)
fn group_sums(@builtin(global_invocation_id) id: vec3u, @builtin(local_invocation_index) localIndex: u32) {
  let count = atomicLoad(&sphBins[id.x]);
  if (count > 0u) {
    atomicAdd(&sum, count);
  }
  workgroupBarrier();
  if (localIndex == 0u) {
    sphGroups[id.x / 256u] = atomicLoad(&sum);
  }
}

/// 256 numbers whose running total is wanted, and the sums of each 16 of them.
var<workgroup> counts: array<u32, 256>;
var<workgroup> rowSums: array<u32, 16>;

/// Total of all `counts` before a place. The whole workgroup calls this together, after filling in the counts. Each
/// invocation adds up what comes before it in its row of 16, and then the rows before that one.
fn total_before(place: u32) -> u32 {
  workgroupBarrier();
  let row = place / 16u;
  var total = 0u;
  for (var i = row * 16u; i < place; i++) {
    total += counts[i];
  }
  if (place % 16u == 15u) {
    rowSums[row] = total + counts[place];
  }
  workgroupBarrier();
  for (var i = 0u; i < row; i++) {
    total += rowSums[i];
  }
  return total;
}

/// One invocation for each group.
@compute @workgroup_size(256)
fn block_sums(@builtin(global_invocation_id) id: vec3u, @builtin(local_invocation_index) localIndex: u32) {
  let exists = id.x < arrayLength(&sphGroups);
  var count = 0u;
  if (exists) {
    count = sphGroups[id.x];
  }
  counts[localIndex] = count;
  let total = total_before(localIndex);
  if (exists) {
    sphGroups[id.x] = total;
  }
  if (localIndex == 255u) {
    sphBlocks[id.x / 256u] = total + count;
  }
}

@compute @workgroup_size(1)
fn scan() {
  var total = 0u;
  for (var i = 0u; i < arrayLength(&sphBlocks); i++) {
    let count = sphBlocks[i];
    sphBlocks[i] = total;
    total += count;
  }
}

/// One invocation for each bin.
@compute @workgroup_size(256)
fn spread(@builtin(global_invocation_id) id: vec3u, @builtin(local_invocation_index) localIndex: u32) {
  counts[localIndex] = atomicLoad(&sphBins[id.x]);
  let total = total_before(localIndex);
  let group = id.x / 256u;
  atomicStore(&sphBins[id.x], sphBlocks[group / 256u] + sphGroups[group] + total);
}

@compute @workgroup_size(256)
fn place(@builtin(global_invocation_id) id: vec3u) {
  let i = list_index(id);
  if (i >= params.maxParticles) {
    return;
  }

  let particle = particles[i];
  let velocity = sphVelocities[i];
  if (particle.position.x > 0.0) {
    let ahead = particle.position + velocity.xyz * (LOOK_AHEAD * params.substep);
    let destination = atomicAdd(&sphBins[bin_index(bin_cell(ahead))], 1u);
    sortedParticles[destination] = Particle(ahead, particle.id);
    sphSortedVelocities[destination] = velocity;
  } else {
    // Unused slots go to the end. The first one is also the number of particles.
    let destination = atomicAdd(&sphBins[params.gridSize.x * params.gridSize.y * params.gridSize.z], 1u);
    sortedParticles[destination] = Particle(vec3f(-1), 0u);
  }

  // Rebuild the stack of unused slots, which starts right after the particles.
  freeSlots[i + 1u] = params.maxParticles - 1u - i;
}
