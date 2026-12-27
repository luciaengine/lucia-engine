/*
 * Counts whitewater on two grids: foam per area and bubbles per volume.
 *
 * When:   every step, after emit.wgsl. The CPU clears both outputs first.
 * Input:  whitewater.
 * Output: whitewaterCounts. Foam per map cell feeds the foam map (raft.wgsl), which decides how foam spreads and
 *         holds together. Bubbles per volume cell become the milky colour of the water (volume.wgsl). bubbleSpots,
 *         with which visible bubbles keep each other at a distance (diffuse.wgsl).
 */

/// All whitewater particles.
@group(0) @binding(1) var<storage, read> whitewater: array<Whitewater>;
/// Counters: first all cells of the flat foam map, then all cells of the coarse volume grid.
@group(0) @binding(2) var<storage, read_write> whitewaterCounts: array<atomic<u32>>;
/// One visible bubble per foam map cell: position, and radius in w (0 = none).
@group(0) @binding(3) var<storage, read_write> bubbleSpots: array<vec4f>;

/// Add one particle to the grid of its kind. Spray is in the air and counts nowhere.
@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) invocation: vec3u) {
  let index = list_index(invocation);
  if (index >= params.maxWhitewater) {
    return;
  }

  let particle = whitewater[index];
  if (particle.life <= 0.0) {
    return;
  }

  let kind = particle.bits & 3u;

  if (kind == 1u) {
    let cell = vec2u(particle.position.xy / params.foamMapCell);
    atomicAdd(&whitewaterCounts[cell.y * params.foamMapSize.x + cell.x], 1u);

    // If several visible bubbles share a cell, the last one written stays. Neighbours do not need to know them all.
    let radius = dome_radius(particle.bits >> 2u, particle.life);
    if (radius > 0.0) {
      bubbleSpots[cell.y * params.foamMapSize.x + cell.x] = vec4f(particle.position, radius);
    }
  }

  if (kind == 2u) {
    // Cells of the volume grid are twice as wide as solver cells, hence the factor 0.5.
    let cell = vec3u(particle.position * params.invDx * 0.5);
    atomicAdd(
      &whitewaterCounts[params.foamMapSize.x * params.foamMapSize.y
        + (cell.y * params.volumeSize.x + cell.x) * params.volumeSize.z
        + cell.z],
      1u,
    );
  }
}
