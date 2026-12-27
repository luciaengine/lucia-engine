/*
 * Turns the baked rock values into distances that are safe to step along.
 *
 * The problem: rays move through the rock volume by sphere tracing. At each point they read the distance to the
 * nearest rock and jump that far, which is safe only if the value is never larger than the real distance. The rock
 * formula is accurate only close to the surface. Beside a cliff it reports the drop to the sea bed instead of the
 * wall next to it, and rays would step straight through that wall.
 *
 * The cure: measure the real clearance on a grid of half the resolution, and cap the baked values with it.
 *   1. `seed`   reads how close each coarse cell comes to rock.
 *   2. `spread` passes distances on to neighbours, with strides of 16, 8, 4, 2, 1 and 1 cells (as in jump flooding).
 *   3. `limit`  takes the smaller of baked value and measured clearance.
 *
 * The three run twice when the rock is baked: once for the open side and once for the inside (see Task). `npm run
 * check` verifies that no value ends up more than 4 voxels too large.
 */

/// The baked volume so far: signed distance in metres, negative inside rock.
@group(0) @binding(1) var rockTexture: texture_3d<f32>;

/// Clearance of every coarse cell from the previous pass, in metres. The two buffers swap roles after each pass.
@group(0) @binding(2) var<storage, read_write> src: array<f32>;

/// Clearance of every coarse cell as written by this pass.
@group(0) @binding(3) var<storage, read_write> dst: array<f32>;

/// The capped slab as 16-bit floats, two voxels to a word, ready for the copy into the texture.
@group(0) @binding(4) var<storage, read_write> packed: array<u32>;

/// What the current run is to do. This is a buffer and not a pair of constants, because every set of constants would be
/// one more shader to compile, and the whole page waits for these.
struct Task {
  /// 1 measures the open side, -1 the inside of the rock. Both have to be right, because the solver averages distances
  /// across the surface when it works out how much of a cell is open.
  side: f32,
  /// How many cells away `spread` looks for its neighbours.
  stride: i32,
}

@group(0) @binding(5) var<uniform> task: Task;

/// Position of a coarse cell in the clearance buffers: x fastest, then y, then z.
fn cell_index(cell: vec3i, gridSize: vec3i) -> u32 {
  return u32((cell.z * gridSize.y + cell.y) * gridSize.x + cell.x);
}

/// Start value: how close the 2 x 2 x 2 voxels of a coarse cell come to the surface, seen from the chosen side.
@compute @workgroup_size(4, 4, 4)
fn seed(@builtin(global_invocation_id) id: vec3u) {
  let cell = vec3i(id);
  let gridSize = vec3i(slab.size / 2u);
  if (any(cell >= gridSize)) {
    return;
  }

  var closest = 1e3;
  for (var i = 0; i < 8; i++) {
    // The bits of i pick one of the eight voxels.
    closest = min(closest, task.side * textureLoad(rockTexture, cell * 2 + vec3i(i & 1, (i >> 1u) & 1, i >> 2u), 0).r);
  }

  // A cell that contains rock (or, on the inside, open space) has no clearance at all.
  dst[cell_index(cell, gridSize)] = max(closest, 0.0);
}

/// One round of passing distances on. If a neighbour is known to be d away from rock, this cell is at most d plus the
/// way to that neighbour away. Long strides first and short ones last carry this across the whole grid in a few
/// rounds.
@compute @workgroup_size(4, 4, 4)
fn spread(@builtin(global_invocation_id) id: vec3u) {
  let cell = vec3i(id);
  let gridSize = vec3i(slab.size / 2u);
  if (any(cell >= gridSize)) {
    return;
  }

  var closest = src[cell_index(cell, gridSize)];
  for (var i = 0; i < 27; i++) {
    // The 27 combinations of -1, 0 and 1 along the three axes, `stride` cells apart.
    let offset = (vec3i(i % 3, (i / 3) % 3, i / 9) - 1) * task.stride;
    let neighbour = cell + offset;
    if (any(neighbour < vec3i(0)) || any(neighbour >= gridSize)) {
      continue;
    }

    // A coarse cell is two voxels wide, hence the factor 2.
    closest = min(closest, src[cell_index(neighbour, gridSize)] + length(vec3f(offset)) * 2.0 * slab.voxel);
  }
  dst[cell_index(cell, gridSize)] = closest;
}

/// The baked value of a voxel, but no larger than the measured clearance. The sign of the chosen side is kept.
///
/// The allowance of 3.5 voxels is there because clearance is only known per coarse cell, and a cell counts from its
/// nearest corner. Without it, correct values would be cut as well.
fn capped(voxelIndex: vec3i, gridSize: vec3i) -> f32 {
  let baked = task.side * textureLoad(rockTexture, voxelIndex, 0).r;
  return task.side * min(baked, src[cell_index(voxelIndex / 2, gridSize)] + 3.5 * slab.voxel);
}

/// Last pass: write the capped values of one slab. Each invocation handles two voxels, which share a word.
@compute @workgroup_size(8, 8, 1)
fn limit(@builtin(global_invocation_id) id: vec3u) {
  let voxelIndex = vec3i(i32(id.x) * 2, i32(id.y), i32(id.z + slab.firstSlice));
  let gridSize = vec3i(slab.size / 2u);
  packed[(id.z * slab.size.y + id.y) * (slab.size.x / 2u) + id.x] =
    pack2x16float(vec2f(capped(voxelIndex, gridSize), capped(voxelIndex + vec3i(1, 0, 0), gridSize)));
}
