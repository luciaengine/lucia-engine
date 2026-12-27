/*
 * Turns raw foam counts into a smooth map of foam thickness, seen from above.
 *
 * When:   every step, after scatter.wgsl has counted and before cohere.wgsl.
 * Input:  whitewaterCounts. Output: foamLayers, where 1 means one closed layer of bubbles.
 * A raw count per 6 mm cell is noisy, and its slope would shake the foam, so it is blurred a little first.
 */

/// Foam particles per map cell. Bubble counts of the volume grid follow behind them and are not used here.
@group(0) @binding(1) var<storage, read> whitewaterCounts: array<u32>;
/// Foam per area, 1 = one closed layer.
@group(0) @binding(2) var<storage, read_write> foamLayers: array<f32>;

/// Blur the counts over 5 x 5 cells and express them in layers.
@compute @workgroup_size(8, 8)
fn main(@builtin(global_invocation_id) invocation: vec3u) {
  if (any(invocation.xy >= params.foamMapSize)) {
    return;
  }

  // Binomial weights, close to a Gaussian. They add up to 16 per axis, so 256 for the square.
  var sum = 0.0;
  let weights = array(1.0, 4.0, 6.0, 4.0, 1.0);
  for (var i = 0; i < 25; i++) {
    let offset = vec2i(i % 5, i / 5);
    let cell = vec2u(clamp(vec2i(invocation.xy) + offset - 2, vec2i(0), vec2i(params.foamMapSize) - 1));
    sum += f32(whitewaterCounts[cell.y * params.foamMapSize.x + cell.x]) * weights[offset.x] * weights[offset.y];
  }

  // Particles in one closed layer: 26 in a cell of 6 mm when the pool holds 2.5 million. It grows with the area of
  // the cell, and with the size of the pool, because each particle then stands for less foam.
  let closedLayer =
    26.0 * (params.foamMapCell / 0.006) * (params.foamMapCell / 0.006) * f32(params.maxWhitewater) / 2.5e6;
  foamLayers[invocation.y * params.foamMapSize.x + invocation.x] = sum / 256.0 / closedLayer;
}
