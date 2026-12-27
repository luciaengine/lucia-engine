/*
 * First step from particles to a visible surface: every particle adds a soft blob to a fine density grid.
 *
 * When:   once per drawn frame, first of the surface passes. The CPU clears densitySums before.
 * Input:  particles, fillLevels. Output: densitySums, with x fastest so that it can be copied into a texture later.
 *
 * Particles are sorted by place (sort.wgsl), so the 256 of one workgroup lie close together. As in p2g.wgsl, each
 * workgroup first adds up its own window of the grid in fast local memory, and then writes that once. That saves most
 * of the slow atomic additions to the shared buffer. Sums are integers, so the result does not depend on the order.
 */

/// All liquid particles.
@group(0) @binding(1) var<storage, read> particles: array<Particle>;
/// Smoothed share of each solver cell that is filled with water.
@group(0) @binding(2) var<storage, read> fillLevels: array<f32>;
/// The result: one integer per voxel, 4096 = the peak of one blob.
@group(0) @binding(3) var<storage, read_write> densitySums: array<atomic<u32>>;

/// Output: 1 for each block of 4³ solver cells, or 8³ voxels, that holds particles (blocks.wgsl). Zeroed before.
@group(0) @binding(4) var<storage, read_write> blocksNow: array<atomic<u32>>;

/// Particles are sorted by column of cells (sphsort.wgsl) instead of by block.
override COLUMNS: bool = false;

/// Edge of the window in voxels. One sorting block is 8 voxels wide; the blob and some drift reach 4 further on each
/// side.
const SIZE = 16;

/// The window. 16 x 16 x 15 leaves room for the other shared variables within the 16 KiB that WebGPU guarantees.
var<workgroup> windowSums: array<atomic<u32>, 3840>;
/// Voxel at the window's lowest corner.
var<workgroup> windowStart: vec3i;
/// Which blocks hold particles of this workgroup, one bit for each (block_bit).
var<workgroup> blockBits: atomic<u32>;
/// 1 as soon as any particle has written to the window.
var<workgroup> windowUsed: atomic<u32>;

/// The bit that stands for a block, or 32 or more if it has none. `offset` is counted from the middle block. Particles
/// sorted by column share a stack of blocks, all others a cube of 3 x 3 x 3.
fn block_bit(offset: vec3i, height: u32) -> u32 {
  if (COLUMNS) {
    return select(32u, height, all(offset.xy == vec2i(0)));
  }
  let place = offset + 1;
  return select(32u, u32(place.x + place.y * 3 + place.z * 9), all(place >= vec3i(0)) && all(place < vec3i(3)));
}

fn mark_block(block: vec3u) {
  let blockCount = (params.surfaceSize + 7u) / 8u;
  atomicStore(&blocksNow[(block.z * blockCount.y + block.y) * blockCount.x + block.x], 1u);
}

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) invocation: vec3u, @builtin(local_invocation_index) localIndex: u32) {
  // --- Load ---

  let index = list_index(invocation);
  var position = vec3f(-1);
  if (index < params.maxParticles) {
    position = particles[index].position;
  }

  // The particle in the middle of the workgroup decides where the window lies: around its sorting block of 4³ cells.
  if (localIndex == 128u) {
    windowStart = vec3i(vec3u(max(position, vec3f(0)) * params.invDx * 0.25) * 8u) - 4;
  }
  let windowOrigin = workgroupUniformLoad(&windowStart);
  let middleBlock = (windowOrigin + 4) / 8;

  // Skip free slots, and particles deep in the water: resolve.wgsl fills those places in from the fill level.
  var needed = position.x > 0.0;
  if (needed) {
    let cell = vec3u(position * params.invDx);

    // Mark the block, by its place around the middle one if it is that close.
    let block = cell / 4u;
    let bit = block_bit(vec3i(block) - middleBlock, block.z);
    if (bit < 32u) {
      atomicOr(&blockBits, 1u << bit);
    } else {
      mark_block(block);
    }
    needed = fillLevels[cell_index(cell)] <= 0.985;
  }

  // --- Add the blob ---

  if (needed) {
    // Position in voxels, relative to voxel centres. The blob has a radius of 2.5 voxels and so touches 5 along each
    // axis.
    let voxelPosition = position / params.voxel - 0.5;
    let firstVoxel = vec3i(ceil(voxelPosition - 2.5));
    let invRadiusSquared = 1.0 / 6.25;

    // Particles drift between two sorts. One whose blob does not fit into the window writes to the grid directly.
    let inWindow = firstVoxel - windowOrigin;
    let fits = all(inWindow >= vec3i(0)) && all(inWindow < vec3i(SIZE - 4, SIZE - 4, SIZE - 5));
    if (fits) {
      atomicStore(&windowUsed, 1u);
    }

    for (var z = 0; z < 5; z++) {
      let dz = f32(firstVoxel.z + z) - voxelPosition.z;
      for (var y = 0; y < 5; y++) {
        let dy = f32(firstVoxel.y + y) - voxelPosition.y;

        // The whole row along x is out of reach.
        if (1.0 - (dy * dy + dz * dz) * invRadiusSquared <= 0.0) {
          continue;
        }
        let rowYZ = firstVoxel.yz + vec2i(y, z);
        if (any(rowYZ < vec2i(0)) || any(rowYZ >= vec2i(params.surfaceSize.yz))) {
          continue;
        }

        // Start of this row in the grid and in the window.
        let gridRow = (u32(rowYZ.y) * params.surfaceSize.y + u32(rowYZ.x)) * params.surfaceSize.x;
        let windowRow = ((inWindow.z + z) * SIZE + inWindow.y + y) * SIZE + inWindow.x;

        for (var x = 0; x < 5; x++) {
          let voxelX = firstVoxel.x + x;
          let offset = vec3f(f32(voxelX) - voxelPosition.x, dy, dz);
          let falloff = 1.0 - dot(offset, offset) * invRadiusSquared;
          if (falloff <= 0.0 || voxelX < 0 || voxelX >= i32(params.surfaceSize.x)) {
            continue;
          }

          // Blob shape (1 - r²/R²)³, as a fixed-point number: smooth in the middle and at the rim, and needs no root.
          let amount = u32(falloff * falloff * falloff * 4096.0);
          if (fits) {
            atomicAdd(&windowSums[windowRow + x], amount);
          } else {
            atomicAdd(&densitySums[gridRow + u32(voxelX)], amount);
          }
        }
      }
    }
  }

  // --- Write the window to the grid ---

  // Wait until everyone in the workgroup has added its part.
  workgroupBarrier();
  if (localIndex < 32u && (atomicLoad(&blockBits) & (1u << localIndex)) != 0u) {
    let place = vec3i(vec3u(localIndex % 3u, localIndex / 3u % 3u, localIndex / 9u)) - 1;
    mark_block(vec3u(select(middleBlock + place, vec3i(middleBlock.xy, i32(localIndex)), COLUMNS)));
  }
  if (atomicLoad(&windowUsed) == 0u) {
    return;
  }

  // The 256 invocations share the window among them, each taking every 256th entry.
  for (var entry = i32(localIndex); entry < SIZE * SIZE * (SIZE - 1); entry += 256) {
    let amount = atomicLoad(&windowSums[entry]);
    if (amount == 0u) {
      continue;
    }
    let voxel = vec3u(vec3i(entry % SIZE, (entry / SIZE) % SIZE, entry / (SIZE * SIZE)) + windowOrigin);
    atomicAdd(&densitySums[(voxel.z * params.surfaceSize.y + voxel.y) * params.surfaceSize.x + voxel.x], amount);
  }
}
