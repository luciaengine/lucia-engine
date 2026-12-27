/*
 * Keeps the sea level in the inlet steady. Runs once per step, after fill.wgsl.
 *
 * Water enters and leaves through the wave band, and the two never balance exactly. This kernel measures the mean
 * level in the inlet and derives a small current from it, which gridupdate.wgsl adds to the incoming waves.
 */

/// Fill level of each cell, 0 air to 1 full.
@group(0) @binding(1) var<storage, read> fillLevels: array<f32>;
/// Signed distance to the rock, metres.
@group(0) @binding(2) var<storage, read> solidDistance: array<f32>;
/// Input and output.
@group(0) @binding(3) var<storage, read_write> waterLevel: WaterLevel;

/// Height of the water in each of the 60 probed columns, metres. 0 where the column is not open water.
var<workgroup> tops: array<f32, 60>;

/// Measure one column. The probes form a grid of 10 x 6 points, 8 by 9 cm apart, over the open part of the inlet.
fn column(probe: u32) {
  let p = vec2f(1.0 + f32(probe % 10u) * 0.08, 0.32 + f32(probe / 10u) * 0.09);
  let cell = vec2u(p * params.invDx);
  let bottom = cell_index(vec3u(cell, 0u));

  // Skip points in the wave band, where the level is prescribed, and points above rock (tested 27 cm up).
  if (wave_band(p) > 0.0 || solidDistance[bottom + u32(0.27 * params.invDx)] < 0.0) {
    return;
  }

  // Walk down from 70 cm until the first cell that is at least half full.
  var k = u32(0.70 * params.invDx);
  while (k > 2u && fillLevels[bottom + k] < 0.5) {
    k--;
  }
  tops[probe] = (f32(k) + 1.0) * params.dx;
}

/// All 60 columns are measured by one workgroup, then its first invocation combines them.
@compute @workgroup_size(60)
fn main(@builtin(local_invocation_index) probe: u32) {
  tops[probe] = 0.0;
  column(probe);
  workgroupBarrier();
  if (probe != 0u) {
    return;
  }

  // Mean over the columns that were open.
  var sum = 0.0;
  var open = 0.0;
  for (var j = 0u; j < 60u; j++) {
    if (tops[j] > 0.0) {
      sum += tops[j];
      open += 1.0;
    }
  }
  let level = sum / max(open, 1.0);
  waterLevel.level = level;

  // Follow the shortfall with a time constant of 0.45 s, so single waves do not jerk the current about.
  waterLevel.lift =
    clamp(waterLevel.lift + (SEA_LEVEL - level - waterLevel.lift) * min(params.dt / 0.45, 1.0), -0.2, 0.2);
}
