/*
 * Builds the pressure equations. Runs after gridupdate.wgsl, before the sweeps in sor.wgsl.
 *
 * Water does not compress, so as much must flow out of a cell as flows in. The velocities from gridupdate.wgsl do not
 * respect that yet. We look for a pressure in every water cell whose differences push the flow into balance:
 *
 *     sum over the 6 faces of  open * (p - p_neighbour)  =  -divergence
 *
 * `open` is the open fraction of the face, so rock blocks both flow and pressure. The pressure is scaled by
 * dt / (density * dx), which leaves it in m/s: project.wgsl can subtract differences from velocities directly.
 *
 * Neighbours come in three kinds. Water adds its own pressure as an unknown. Rock adds nothing: no flow crosses it.
 * Air has pressure zero, but not at the centre of the neighbour: at the water surface, which lies somewhere in
 * between. This is the ghost fluid method (Enright et al. 2003, Gibou et al. 2002), and it keeps the surface from
 * showing cell steps.
 *
 * Cells are coloured like a chessboard. A cell only depends on neighbours of the other colour, so sor.wgsl can update
 * all cells of a colour at the same time. Each active cell becomes one row in the red or the black list that holds
 * everything the solver needs, so solving reads memory in order.
 */

/// Velocity on the lower faces of each cell, m/s.
@group(0) @binding(1) var<storage, read> gridVelocity: array<vec4f>;
/// xyz: open fraction of the lower faces; w: open volume.
@group(0) @binding(2) var<storage, read> openFractions: array<vec4f>;
/// Smoothed fill level, 0 air to 1 full.
@group(0) @binding(3) var<storage, read> fillLevels: array<f32>;
/// Particles in each cell.
@group(0) @binding(4) var<storage, read> cellCounts: array<u32>;
/// Output: 1 where pressure is solved for, 0 elsewhere.
@group(0) @binding(5) var<storage, read_write> activeCells: array<u32>;
/// Pressure. Values of the last step stay as the first guess, others are set to zero.
@group(0) @binding(6) var<storage, read_write> pressure: array<f32>;
/// Output: the equations.
@group(0) @binding(7) var<storage, read_write> matrix: Matrix;

struct Matrix {
  /// Length of each list. Zeroed before.
  counts: array<atomic<u32>, 4>,
  /// The lists, see matrixlists.wgsl.
  words: array<u32>,
}

/// Sum of the open fractions of all six faces. The upper faces are the lower faces of the next cells. 0 means that
/// the cell is closed off by rock.
fn open_face_sum(index: u32, strides: vec3u) -> f32 {
  return
    dot(openFractions[index].xyz, vec3f(1))
      + openFractions[index + strides.x].x
      + openFractions[index + strides.y].y
      + openFractions[index + strides.z].z;
}

/// False for the outermost layer of cells, which acts as a wall.
fn is_inner_cell(cell: vec3u) -> bool {
  return all(cell >= vec3u(1)) && all(cell < params.gridSize - 1u);
}

/// What a cell is made of: 0 air, 1 water, 2 rock or wall.
/// A cell without particles still counts as water when its surroundings are nearly full. Such a gap is chance, and
/// calling it air would let the water collapse into it.
fn cell_kind(cell: vec3u, index: u32, strides: vec3u) -> u32 {
  if (!is_inner_cell(cell)) {
    return 2u;
  }
  if (open_face_sum(index, strides) == 0.0) {
    return 2u;
  }
  return select(0u, 1u, cellCounts[index] > 0u || fillLevels[index] > 0.85);
}

/// The row built by this invocation.
var<private> row: Row;

/// Fills `row` and returns true for a cell that takes part in the solve.
fn build_row(cell: vec3u) -> bool {
  if (any(cell >= params.gridSize)) {
    return false;
  }

  let strides = cell_strides();
  let index = cell_index(cell);

  // Assume the cell is inactive, but remember its last pressure.
  activeCells[index] = 0u;
  let lastPressure = pressure[index];
  pressure[index] = 0.0;

  // Most cells are plain air. The first test repeats part of cell_kind(), to be done with them quickly.
  if ((cellCounts[index] == 0u && fillLevels[index] <= 0.85) || cell_kind(cell, index, strides) != 1u) {
    return false;
  }

  var lowerWeights = vec3f(0);
  var upperWeights = vec3f(0);
  var diagonal = 0.0;
  var divergence = 0.0;
  // Stays true if no neighbour is air.
  var inside = true;

  let fill = fillLevels[index];

  for (var axis = 0u; axis < 3u; axis++) {
    var unit = vec3u(0);
    unit[axis] = 1u;
    let stride = strides[axis];

    // Flow out through the upper face minus flow in through the lower one, each limited to the open part of its face.
    let lowerOpen = openFractions[index][axis];
    let upperOpen = openFractions[index + stride][axis];
    divergence += upperOpen * gridVelocity[index + stride][axis] - lowerOpen * gridVelocity[index][axis];

    let lowerKind = cell_kind(cell - unit, index - stride, strides);
    let upperKind = cell_kind(cell + unit, index + stride, strides);

    // Next to air, pressure drops to zero at the surface, which is closer than the next centre. So the face counts for
    // more: open / distance.
    if (lowerKind == 1u) {
      diagonal += lowerOpen;
      lowerWeights[axis] = lowerOpen;
    } else if (lowerKind == 0u) {
      inside = false;
      diagonal += lowerOpen / surface_distance(fill, fillLevels[index - stride]);
    }

    if (upperKind == 1u) {
      diagonal += upperOpen;
      upperWeights[axis] = upperOpen;
    } else if (upperKind == 0u) {
      inside = false;
      diagonal += upperOpen / surface_distance(fill, fillLevels[index + stride]);
    }
  }

  // Practically no open face: nothing to solve.
  if (diagonal < 1e-4) {
    return false;
  }

  var rhs = -divergence;

  // Drift correction. Particles do not follow the flow exactly, so over time some cells get crowded and others empty.
  // A crowded cell asks for a little outflow and an empty one for inflow, which holds the volume. Done only away from
  // the surface, where a cell that is not full is perfectly normal.
  if (inside) {
    let open = openFractions[index].w;

    // Next to rock the smoothed level is not reliable, so there only clear crowding counts: more than 1.35 times the
    // particles that the open part of the cell should hold.
    let excess =
      select(
        max(f32(particle_count(cellCounts[index])) / (PARTICLES_PER_CELL * max(open, 0.3)) - 1.35, 0.0),
        fillLevels[index] - 1.0,
        open > 0.99,
      );
    // Correct 35 % per step, within limits. dx / dt turns the share of a cell into a velocity.
    rhs += clamp(0.35 * excess, -0.03, 0.20) * params.dx / params.dt;
  }

  activeCells[index] = 1u;
  // The flow changes little from step to step, so the last pressure is a good start and saves many sweeps.
  pressure[index] = lastPressure;
  row =
    Row(
      index,
      rhs,
      1.0 / diagonal,
      array(lowerWeights.x, lowerWeights.y, lowerWeights.z, upperWeights.x, upperWeights.y, upperWeights.z),
    );
  return true;
}

/// Store `row` at a place in its list.
fn store_row(color: u32, isFull: bool, i: u32) {
  if (isFull) {
    let word = full_row(color, i);
    matrix.words[word] = row.cell;
    matrix.words[word + 1u] = bitcast<u32>(row.rhs);
    matrix.words[word + 2u] = bitcast<u32>(row.inverseDiagonal);
    for (var n = 0u; n < 6u; n++) {
      matrix.words[word + 3u + n] = bitcast<u32>(row.weights[n]);
    }
  } else {
    let word = plain_row(color, i);
    matrix.words[word] = row.cell;
    matrix.words[word + 1u] = bitcast<u32>(row.rhs);
  }
}

/// Number of rows this workgroup has built for each list.
var<workgroup> found: array<atomic<u32>, 4>;
/// Where they start in the lists.
var<workgroup> first: vec4u;

/// Rows of one workgroup go into the lists together: cells that are close in space stay close in memory.
@compute @workgroup_size(4, 4, 8)
fn main(
  @builtin(workgroup_id) workgroup: vec3u,
  @builtin(local_invocation_id) local: vec3u,
  @builtin(local_invocation_index) localIndex: u32,
) {
  let cell = tile_cell(workgroup, local);
  let isActive = build_row(cell);
  let color = (cell.x + cell.y + cell.z) & 1u;
  var isFull = false;
  for (var n = 0u; n < 6u; n++) {
    isFull = isFull || row.weights[n] != 1.0;
  }
  let list = list_of(color, isFull);

  // Number the rows within the workgroup.
  var slot = 0u;
  if (isActive) {
    slot = atomicAdd(&found[list], 1u);
  }
  workgroupBarrier();

  // One invocation reserves space in the lists for all of them.
  if (localIndex == 0u) {
    for (var n = 0u; n < 4u; n++) {
      first[n] = atomicAdd(&matrix.counts[n], atomicLoad(&found[n]));
    }
  }

  let start = workgroupUniformLoad(&first);
  let i = start[list] + slot;
  if (isActive && i < list_capacity()) {
    store_row(color, isFull, i);
  }
}
