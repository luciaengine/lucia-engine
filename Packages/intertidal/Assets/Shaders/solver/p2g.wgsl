/*
 * Particles to grid: every particle hands its mass and momentum to the faces around it. First kernel of a step.
 *
 * Adding to the grid from thousands of threads needs atomic operations, which are slow on storage buffers. But the
 * particles are sorted (sort.wgsl), so the 256 particles of a workgroup sit close together. Each workgroup therefore
 * adds up its own small window of the grid in fast workgroup memory and writes that once at the end.
 *
 * Sums are integers in fixed point. WebGPU has no atomic floats, and integer sums do not depend on the order in which
 * threads add, so the same run always gives the same water.
 */

@group(0) @binding(1) var<storage, read> particles: array<Particle>;
/// Output: per cell the masses on its lower x, y and z face, then the momenta, all times FIXED_POINT. Zeroed before.
@group(0) @binding(2) var<storage, read_write> gridSums: array<atomic<i32>>;
/// Output: number of particles in each cell, with the bit HEAVY if one of them is. A heavy one counts as several. Zeroed
/// before.
@group(0) @binding(3) var<storage, read_write> cellCounts: array<atomic<u32>>;
@group(0) @binding(4) var<storage, read> motions: array<Motion>;

/// Output: 1 for each tile of the grid that holds particles (tiles.wgsl). Zeroed before.
@group(0) @binding(5) var<storage, read_write> tilesNow: array<atomic<u32>>;

/// Fixed-point scale: 1.0 is stored as 65536.
const FIXED_POINT = 65536.0;

/// Edges of the window in cells: one sorting block of 4 cells, and 2 cells on either side for particles that have
/// moved since the last sort and for the faces around them.
override SIZE_X: u32 = 8;
override SIZE_Y: u32 = 8;
override SIZE_Z: u32 = 8;

/// SPH sorts by column of cells instead (sphsort.wgsl). There a workgroup holds the water of one or two columns side by
/// side, and the window is a thin upright slice that starts at its lowest particle.
override COLUMNS: bool = false;

/// Some particles are heavy (deep.wgsl).
override ADAPTIVE: bool = false;

/// The window, with 6 sums per cell. WebGPU sets workgroup memory to zero.
var<workgroup> window: array<atomic<i32>, SIZE_X * SIZE_Y * SIZE_Z * 6>;

/// Only for columns: how many cells the lowest particle is below the top of the grid.
var<workgroup> depth: atomic<u32>;

/// Grid cell of the window's lower corner, and the tile of the particle in the middle of the workgroup.
struct Middle {
  windowStart: vec3i,
  tile: vec3i,
}

var<workgroup> middle: Middle;

/// Which of the 27 tiles around that one hold particles of this workgroup, one bit for each. Like the window, it saves
/// writing the same thing to shared memory many times.
var<workgroup> tileBits: atomic<u32>;

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) id: vec3u, @builtin(local_invocation_index) localIndex: u32) {
  let i = list_index(id);
  var particle = Particle(vec3f(-1), 0u);
  if (i < params.maxParticles) {
    particle = particles[i];
  }

  if (COLUMNS) {
    if (particle.position.x > 0.0) {
      atomicMax(&depth, params.gridSize.z - u32(particle.position.z * params.invDx));
    }
    workgroupBarrier();
  }

  // Place the window around the block of the particle in the middle of the workgroup.
  if (localIndex == 128u) {
    let cell = vec3i(max(particle.position, vec3f(0)) * params.invDx);
    let block = Middle((cell / 4) * 4 - 2, cell / vec3i(4, 4, 8));
    if (COLUMNS) {
      let lowest = i32(params.gridSize.z - atomicLoad(&depth));
      middle = Middle(vec3i(cell.xy - vec2i(2, 1), lowest - 1), vec3i(cell.xy / 4, lowest / 8 + 1));
    } else {
      middle = block;
    }
  }
  let group = workgroupUniformLoad(&middle);
  let origin = group.windowStart;

  if (particle.position.x > 0.0) {
    let motion = motions[i];
    let cell = vec3u(particle.position * params.invDx);
    var particleMass = 1u;
    if (ADAPTIVE && (particle.id & HEAVY) != 0u) {
      particleMass = HEAVY_WEIGHT;
      atomicOr(&cellCounts[cell_index(cell)], HEAVY);
    }
    atomicAdd(&cellCounts[cell_index(cell)], particleMass);

    // Mark the tile, by its place around the middle one if it is that close.
    let tile = cell / vec3u(4u, 4u, 8u);
    let place = vec3i(tile) - group.tile + 1;
    if (all(place >= vec3i(0)) && all(place < vec3i(3))) {
      atomicOr(&tileBits, 1u << u32(place.x + place.y * 3 + place.z * 9));
    } else {
      atomicStore(&tilesNow[tile_index(tile)], 1u);
    }

    // Rows of the velocity gradient, one per velocity component.
    let gradient =
      array(vec3f(motion.vxDx, motion.vxDyz), vec3f(motion.vyDxy, motion.vyDz), vec3f(motion.vzDx, motion.vzDyz));

    // The three velocity components live on different faces, so each has its own grid, shifted by half a cell.
    for (var axis = 0u; axis < 3u; axis++) {
      var shift = vec3f(0.5);
      shift[axis] = 0.0;
      let gridPosition = particle.position * params.invDx - shift;
      let base = vec3u(gridPosition);
      let fraction = gridPosition - vec3f(base);

      // Does the whole 2 x 2 x 2 stencil lie inside the window?
      let inWindow = vec3i(base) - origin;
      let fits = all(inWindow >= vec3i(0)) && all(inWindow < vec3i(vec3u(SIZE_X, SIZE_Y, SIZE_Z)) - 1);

      for (var n = 0u; n < 8u; n++) {
        // Trilinear weight of this face.
        let offset = vec3u(n & 1u, (n >> 1u) & 1u, n >> 2u);
        let weights = mix(1.0 - fraction, fraction, vec3f(offset));
        let weight = weights.x * weights.y * weights.z;

        // APIC: the velocity this particle suggests at the face is its own plus gradient times distance. Without the
        // second term (apic = 0) it is PIC, which averages all rotation away and makes water look thick.
        let faceVelocity =
          motion.velocity[axis] + dot(gradient[axis], (vec3f(offset) - fraction) * params.dx) * params.apic;

        // Every light particle has mass 1; only ratios matter.
        let mass = i32(weight * FIXED_POINT) * i32(particleMass);
        let momentum = i32(weight * faceVelocity * FIXED_POINT) * i32(particleMass);

        if (fits) {
          let node = vec3u(inWindow) + offset;
          let slot = ((node.y * SIZE_X + node.x) * SIZE_Z + node.z) * 6u + axis;
          atomicAdd(&window[slot], mass);
          atomicAdd(&window[slot + 3u], momentum);
        } else {
          // Stragglers write straight to the grid.
          let slot = cell_index(base + offset) * 6u + axis;
          atomicAdd(&gridSums[slot], mass);
          atomicAdd(&gridSums[slot + 3u], momentum);
        }
      }
    }
  }

  // All particles are done: the 256 invocations share the cells of the window and add them to the grid.
  workgroupBarrier();
  if (localIndex < 27u && (atomicLoad(&tileBits) & (1u << localIndex)) != 0u) {
    let place = vec3i(vec3u(localIndex % 3u, localIndex / 3u % 3u, localIndex / 9u));
    atomicStore(&tilesNow[tile_index(vec3u(group.tile + place - 1))], 1u);
  }
  for (var k = localIndex; k < SIZE_X * SIZE_Y * SIZE_Z; k += 256u) {
    let node = vec3i(vec3u((k / SIZE_Z) % SIZE_X, k / (SIZE_Z * SIZE_X), k % SIZE_Z)) + origin;
    if (any(node < vec3i(0)) || any(node >= vec3i(params.gridSize))) {
      continue;
    }

    let slot = cell_index(vec3u(node)) * 6u;
    for (var n = 0u; n < 6u; n++) {
      let value = atomicLoad(&window[k * 6u + n]);
      if (value != 0) {
        atomicAdd(&gridSums[slot + n], value);
      }
    }
  }
}
