/*
 * Solves the pressure equations from matrix.wgsl: one half sweep of red-black successive over-relaxation (SOR).
 *
 * sim.ts runs this many times per step, for red and black cells in turn. Each pass sets the pressure of every cell of
 * one colour to what its equation asks for, given the present pressure of its neighbours, and then overshoots a
 * little. Neighbours always have the other colour, so all cells of a pass can be updated at once and in place.
 *
 * The number of sweeps is fixed. A small error remains; the drift correction in matrix.wgsl keeps it from adding up.
 */

/// What this pass does.
struct Sweep {
  /// Over-relaxation factor: 1 is plain Gauss-Seidel, values towards 2 carry corrections across the grid faster.
  omega: f32,
  /// 0 updates the red cells, 1 the black ones.
  color: u32,
}

/// The equations.
@group(0) @binding(1) var<storage, read> matrix: Matrix;
/// Pressure of every cell, scaled to m/s. Improved in place.
@group(0) @binding(2) var<storage, read_write> pressure: array<f32>;
@group(0) @binding(3) var<uniform> sweep: Sweep;
/// Output of `residual`: per cell what its equation is off by, and its diagonal.
@group(0) @binding(4) var<storage, read_write> cellErrors: array<vec2f>;

struct Matrix {
  /// Length of each list.
  counts: array<u32, 4>,
  /// The lists, see matrixlists.wgsl.
  words: array<u32>,
}

/// One of the couplings of a full row.
fn weight(row: u32, n: u32) -> f32 {
  return bitcast<f32>(matrix.words[row + 3u + n]);
}

/// One equation, evaluated for the present pressure.
struct Equation {
  /// Index of the cell.
  cell: u32,
  /// Right-hand side plus what the neighbours contribute.
  sum: f32,
  inverseDiagonal: f32,
}

/// Evaluate the equation that belongs to an invocation. First come enough workgroups for the plain rows, then those for
/// the full ones (args.wgsl), so all invocations of a workgroup have the same kind. Without a row, `inverseDiagonal` is
/// 0.
fn evaluate(invocation: u32) -> Equation {
  let plainCount = matrix.counts[list_of(sweep.color, false)];
  let plainEnd = (plainCount + 63u) / 64u * 64u;
  let isFull = invocation >= plainEnd;
  let i = select(invocation, invocation - plainEnd, isFull);
  if (i >= select(plainCount, matrix.counts[list_of(sweep.color, true)], isFull)) {
    return Equation(0u, 0.0, 0.0);
  }

  let row = select(plain_row(sweep.color, i), full_row(sweep.color, i), isFull);
  let index = matrix.words[row];
  let rhs = bitcast<f32>(matrix.words[row + 1u]);

  // The pressure at -x, -y, -z, +x, +y, +z.
  let size = level_size();
  let strides = vec2u(size.z, size.x * size.z);
  let p0 = pressure[index - strides.x];
  let p1 = pressure[index - strides.y];
  let p2 = pressure[index - 1u];
  let p3 = pressure[index + strides.x];
  let p4 = pressure[index + strides.y];
  let p5 = pressure[index + 1u];

  var neighbours = 0.0;
  var inverseDiagonal = 1.0 / 6.0;
  if (isFull) {
    // Air and rock have weight 0, so it does not matter what is stored there.
    neighbours =
      weight(row, 0u) * p0
        + weight(row, 1u) * p1
        + weight(row, 2u) * p2
        + weight(row, 3u) * p3
        + weight(row, 4u) * p4
        + weight(row, 5u) * p5;
    inverseDiagonal = bitcast<f32>(matrix.words[row + 2u]);
  } else {
    neighbours = p0 + p1 + p2 + p3 + p4 + p5;
  }

  return Equation(index, rhs + neighbours, inverseDiagonal);
}

/// Update one cell. Dispatched indirectly.
@compute @workgroup_size(64)
fn main(@builtin(global_invocation_id) id: vec3u) {
  let equation = evaluate(id.x);
  if (equation.inverseDiagonal > 0.0) {
    // The sum divided by the diagonal solves this one equation. Go omega times as far from the old value.
    let old = pressure[equation.cell];
    pressure[equation.cell] = old + sweep.omega * (equation.sum * equation.inverseDiagonal - old);
  }
}

/// Note how far off each equation still is, for the coarse grid of the adaptive solver (coarsen.wgsl).
@compute @workgroup_size(64)
fn residual(@builtin(global_invocation_id) id: vec3u) {
  let equation = evaluate(id.x);
  if (equation.inverseDiagonal > 0.0) {
    let diagonal = 1.0 / equation.inverseDiagonal;
    cellErrors[equation.cell] = vec2f(equation.sum - pressure[equation.cell] * diagonal, diagonal);
  }
}
