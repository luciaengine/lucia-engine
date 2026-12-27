/*
 * Creates liquid particles. Runs in three ways:
 *   reset          marks all slots as unused (on every restart)
 *   main, INIT on  fills the inlet with calm water (on every restart, after reset)
 *   main           tops up the wave band in every step, after g2p.wgsl
 */

/// New particles are written here.
@group(0) @binding(1) var<storage, read_write> particles: array<Particle>;
/// Signed distance to the rock, metres.
@group(0) @binding(2) var<storage, read> solidDistance: array<f32>;
/// w: open fraction of a cell's volume.
@group(0) @binding(3) var<storage, read> openFractions: array<vec4f>;
/// Particles in each cell, as counted at the start of the step.
@group(0) @binding(4) var<storage, read> cellCounts: array<u32>;
/// Slots for new particles are taken from here.
@group(0) @binding(5) var<storage, read_write> freeSlots: FreeSlots;
@group(0) @binding(6) var<storage, read_write> motions: array<Motion>;
/// Smoothed fill level of each cell. Only the adaptive solver needs it.
@group(0) @binding(7) var<storage, read> fillLevels: array<f32>;

/// True for the pipeline that fills the inlet at the start.
override INIT: bool = false;

/// How irregularly new particles are placed, 0 to 1. SPH pushes apart particles that are too close, so it starts from a
/// more even spread.
override JITTER: f32 = 1.0;

/// Deep cells get heavy particles from the start (deep.wgsl), and no light one may carry their mark.
override ADAPTIVE: bool = false;

/// Put `count` particles into a cell, moving with `waveShare` times the velocity of the incoming waves. Heavy ones
/// replace several each, spread over opposite corners of the cell.
fn spawn(cell: vec3u, cellIndex: u32, count: u32, waveShare: f32, heavy: bool) {
  for (var i = 0u; i < count; i++) {
    if (heavy && i % HEAVY_WEIGHT != 0u) {
      continue;
    }
    let n = select(i, i / HEAVY_WEIGHT * 7u, heavy);
    // Three random numbers from one hash, 10 bits each.
    let hash = hash3(i32(cellIndex), i32(n), i32(params.stepIndex));
    let random = mix(vec3f(0.5), vec3f(vec3u(hash & 1023u, (hash >> 10u) & 1023u, hash >> 22u)) / 1024.0, JITTER);

    // Jittered sampling: one particle at a random place in each eighth of the cell. That spreads them far more evenly
    // than eight random points would, yet leaves no pattern.
    let position = (vec3f(cell) + (vec3f(vec3u(n & 1u, (n >> 1u) & 1u, n >> 2u)) + random) * 0.5) * params.dx;

    // Not in rock. The nearest grid point is accurate enough for this.
    let corner = vec3u(position * params.invDx + 0.5);
    if (solidDistance[cell_index(corner)] < 0.1 * params.dx) {
      continue;
    }

    // Take a slot from the stack. If it is empty, undo that and stop.
    let top = atomicSub(&freeSlots.count, 1) - 1;
    if (top < 0) {
      atomicAdd(&freeSlots.count, 1);
      return;
    }

    let slot = freeSlots.slots[top];
    particles[slot] = Particle(position, select(hash, (hash & ~HEAVY) | select(0u, HEAVY, heavy), ADAPTIVE));
    motions[slot] = Motion(wave_velocity(position) * waveShare, 0.0, vec2f(0), vec2f(0), 0.0, 0.0, vec2f(0));
  }
}

/// Decide for one cell whether it needs water.
@compute @workgroup_size(4, 4, 8)
fn main(@builtin(global_invocation_id) cell: vec3u) {
  // Leave out the outermost layer, which acts as a wall.
  if (any(cell >= params.gridSize - 1u) || any(cell < vec3u(1))) {
    return;
  }

  let index = cell_index(cell);
  let center = (vec2f(cell.xy) + 0.5) * params.dx;
  let band = wave_band(center);
  let top = f32(cell.z + 1u) * params.dx;

  // Start: flat water at sea level in the inlet, changing over to the shape of the waves in the band.
  if (INIT) {
    if (openFractions[index].w > 0.0 && top < mix(SEA_LEVEL, wave_height(center), band)) {
      let isDeep = top < SEA_LEVEL - 4.0 * params.dx && solidDistance[index] > 2.0 * params.dx;
      spawn(cell, index, 8u, band, ADAPTIVE && isDeep);
    }
    return;
  }

  // Later: only the outer part of the band, near or below the surface, and not in rock.
  if (band < 0.55 || top > SEA_LEVEL + 0.25 || openFractions[index].w < 0.5) {
    return;
  }

  // Top up cells below the wave surface that have become sparse. Waiting until several are missing avoids adding one
  // particle here and there all the time. On a calm sea it reacts sooner.
  // In the deep, where particles are heavy, a cell that has run empty gets a single one.
  if (ADAPTIVE && fillLevels[index] >= 0.985 && top < wave_height(center) - 4.0 * params.dx) {
    if (cellCounts[index] == 0u) {
      spawn(cell, index, HEAVY_WEIGHT, 1.0, true);
    }
    return;
  }
  let count = particle_count(cellCounts[index]);
  if (f32(count) >= 5.0 + params.calm || top > wave_height(center)) {
    return;
  }
  spawn(cell, index, 8u - count, 1.0, false);
}

/// Mark every slot as unused and put all of them on the stack.
@compute @workgroup_size(256)
fn reset(@builtin(global_invocation_id) id: vec3u) {
  let i = list_index(id);
  if (i >= params.maxParticles) {
    return;
  }
  particles[i].position = vec3f(-1);
  freeSlots.slots[i] = i;
  if (i == 0u) {
    atomicStore(&freeSlots.count, i32(params.maxParticles));
  }
}
