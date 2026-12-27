/*
 * Applies the pressure: subtracts its differences from the velocities, which makes the flow divergence-free. Runs
 * after the sweeps in sor.wgsl, before g2p.wgsl.
 *
 * It also marks which face velocities can be trusted, because particles near the surface reach faces that hold no
 * water.
 */

/// Input and output. xyz: velocity on the lower faces, m/s. w: validity bits: 1 << axis if particles touched the
/// face, 8 << axis if its velocity is final.
@group(0) @binding(1) var<storage, read_write> gridVelocity: array<vec4f>;
/// xyz: open fraction of the lower faces.
@group(0) @binding(2) var<storage, read> openFractions: array<vec4f>;
/// Smoothed fill level, 0 air to 1 full.
@group(0) @binding(3) var<storage, read> fillLevels: array<f32>;
/// 1 where pressure was solved for.
@group(0) @binding(4) var<storage, read> activeCells: array<u32>;
/// Pressure, scaled to m/s.
@group(0) @binding(5) var<storage, read> pressure: array<f32>;

/// Correct the three lower faces of one cell. Each face lies between this cell and the one below it along the axis.
@compute @workgroup_size(4, 4, 8)
fn main(@builtin(workgroup_id) workgroup: vec3u, @builtin(local_invocation_id) local: vec3u) {
  let cell = tile_cell(workgroup, local);
  if (any(cell >= params.gridSize)) {
    return;
  }

  let strides = cell_strides();
  let index = cell_index(cell);
  var v = gridVelocity[index];
  var bits = u32(v.w);

  if (all(cell >= vec3u(1))) {
    let upperIsWater = activeCells[index] != 0u;

    for (var axis = 0u; axis < 3u; axis++) {
      let below = index - strides[axis];
      let lowerIsWater = activeCells[below] != 0u;
      let open = openFractions[index][axis];

      // Closed by rock: nothing flows through. That is a reliable value if there is water next to it.
      if (open == 0.0) {
        v[axis] = 0.0;
        bits &= ~(1u << axis);
        if (upperIsWater || lowerIsWater) {
          bits |= 8u << axis;
        }
        continue;
      }

      // Air on both sides: no pressure acts here.
      if (!upperIsWater && !lowerIsWater) {
        continue;
      }

      // Faces on the edge of the box, with air on one side, keep the velocity they have.
      var difference = 0.0;
      let atWall = cell[axis] == 1u || cell[axis] == params.gridSize[axis] - 1u;
      if (upperIsWater && lowerIsWater) {
        difference = pressure[index] - pressure[below];
      } else if (!atWall) {
        // Water on one side, air on the other. Pressure is zero at the water surface.
        if (upperIsWater) {
          difference = pressure[index] / surface_distance(fillLevels[index], fillLevels[below]);
        } else {
          difference = -pressure[below] / surface_distance(fillLevels[below], fillLevels[index]);
        }
      }

      v[axis] -= difference;
      bits |= 8u << axis;
    }
  }

  gridVelocity[index] = vec4f(v.xyz, f32(bits));
}
