/*
 * Step 1 of 3 of preparing the rock for the solver. Runs once, when a simulation is created.
 *
 * The solver takes its rock from the same volume that is drawn (see rock/bake.wgsl), so water and picture always
 * agree. The result then goes twice through solidblur.wgsl and on to solidface.wgsl.
 */

/// Output: signed distance to the rock in metres at the lower corner of every cell, negative inside rock.
@group(0) @binding(1) var<storage, read_write> solidIn: array<f32>;
/// The baked signed distance volume.
@group(0) @binding(2) var rockTexture: texture_3d<f32>;
@group(0) @binding(3) var linearSampler: sampler;

/// Look the distance up at the corner (i, j, k) * dx of each cell. The rock is made 1 mm larger, a small margin that
/// keeps water from being simulated just behind the drawn surface.
@compute @workgroup_size(4, 4, 8)
fn sample_field(@builtin(global_invocation_id) cell: vec3u) {
  if (any(cell >= params.gridSize)) {
    return;
  }
  solidIn[cell_index(cell)] =
    textureSampleLevel(rockTexture, linearSampler, (vec3f(cell) * params.dx - ROCK_ORIGIN) / ROCK_SIZE, 0.0).r - 0.001;
}
