/*
 * What all SPH kernels share: the smoothing functions and the bins of the neighbour search.
 *
 * SPH (smoothed particle hydrodynamics) has no pressure grid. Every quantity at a particle is a weighted mean over the
 * particles within SUPPORT cells, and pressure pushes those particles apart directly.
 *
 * All densities here are relative: 1 is water at rest. Needs common.wgsl.
 */

/// Reach of a particle in cells. Particles sit half a cell apart, so this is 1.715 times their spacing. It must not
/// exceed 1, or neighbours could lie outside the 3 x 3 x 3 bins that are searched.
const SUPPORT = 0.8575;

/// Most particles read from three stacked cells. About 24 are normal; the limit keeps a pile-up from stalling the card.
const MAX_STRETCH = 128u;

/// Pressure is worked out for where the particles will be after this many substeps, which damps vibration.
const LOOK_AHEAD = 1.5;

/// Reach of a particle in metres.
fn support() -> f32 {
  return SUPPORT * params.dx;
}

// ---- Smoothing functions -------------------------------------------------------------------------------------------
// Both are spikes that fall to zero at the edge of the reach. `q` is distance / reach, from 0 to 1. The volume of one
// particle at rest, (dx / 2)^3, is already multiplied in, so that a sum over the neighbours gives a relative density.

/// Volume of a particle at rest over the cube of the reach.
const VOLUME = 0.125 / (SUPPORT * SUPPORT * SUPPORT);

/// Sum of `density_weight` over particles at rest. A sum over a few points is not exactly the integral, which is 1.
const REST_SUM = 1.06;

/// Weight for the density: 15 / 2pi (1 - q)^2.
fn density_weight(q: f32) -> f32 {
  return 2.3873 * VOLUME / REST_SUM * (1.0 - q) * (1.0 - q);
}

/// Weight for the near density: 15 / pi (1 - q)^3. It is steeper, so it mostly counts particles that are very close.
fn near_weight(q: f32) -> f32 {
  return 4.7746 * VOLUME * (1.0 - q) * (1.0 - q) * (1.0 - q);
}

/// How fast the two weights fall with q.
fn weight_slopes(q: f32) -> vec2f {
  return VOLUME * vec2f(4.7746 / REST_SUM * (1.0 - q), 14.3239 * (1.0 - q) * (1.0 - q));
}

/// Weight for viscosity: 315 / 64pi (1 - q^2)^3.
fn viscosity_weight(q: f32) -> f32 {
  let falloff = 1.0 - q * q;
  return 1.5667 * VOLUME * falloff * falloff * falloff;
}

// ---- Bins of the neighbour search ----------------------------------------------------------------------------------

/// The solver cell of a position. Each cell is one bin.
fn bin_cell(position: vec3f) -> vec3i {
  return clamp(vec3i(floor(position * params.invDx)), vec3i(0), vec3i(params.gridSize) - 1);
}

/// Number of that bin. Bins of one column follow each other, so three stacked bins are one stretch of memory.
fn bin_index(cell: vec3i) -> u32 {
  return cell_index(vec3u(cell));
}

/// The bins of column (x, y) that a sphere of the size of the reach touches, as the lowest and highest z. The column is
/// out of reach if the first is larger. Only one in ten particles of the 27 bins around a point is within reach, so
/// leaving out bins early saves a lot. `position` is in cells.
fn column_range(position: vec3f, x: i32, y: i32) -> vec2i {
  let corner = vec2f(vec2i(x, y));
  let gap = position.xy - clamp(position.xy, corner, corner + 1.0);
  let left = SUPPORT * SUPPORT - dot(gap, gap);
  if (left <= 0.0) {
    return vec2i(1, 0);
  }
  let reach = sqrt(left);
  let highest = i32(params.gridSize.z) - 1;
  return vec2i(clamp(i32(floor(position.z - reach)), 0, highest), clamp(i32(floor(position.z + reach)), 0, highest));
}

// ---- Neighbours ----------------------------------------------------------------------------------------------------
// Only one in four particles that sphdensity.wgsl looks at is within reach. It notes which, so that sphpressure.wgsl need
// not look at the others again. There is one number for each of the nine columns around a particle. Its lowest bit
// stands for the first particle of the column, and so on. A set bit 31 says that there are more within reach from the
// 32nd on. That is rare, and those are searched again.

/// Place of the number for a column. `column` is counted from that of the particle, -1 to 1 along x and y.
fn neighbour_index(particle: u32, column: vec2i) -> u32 {
  return particle * 9u + u32((column.y + 1) * 3 + column.x + 1);
}
