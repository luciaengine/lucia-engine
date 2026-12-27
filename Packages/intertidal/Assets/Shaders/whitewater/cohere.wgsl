/*
 * Foam cohesion: turns the map of foam thickness into a potential that foam slides down.
 *
 * Real foam holds together. Its bubbles push each other apart where they are crowded, and surface tension draws them
 * towards foam a little further away, so foam that has thinned out gathers again. Comparing every pair of particles
 * would be far too slow, so both effects are computed on a flat map seen from above and handed back as one number per
 * map cell. diffuse.wgsl then moves foam against the slope of that number. Too much attraction pulls a sheet apart
 * into ropes.
 *
 * When:   every step, after raft.wgsl and before diffuse.wgsl. Two passes: `across`, then `main`.
 * Input:  foamLayers. Output: foamPotential, in m²/s, so that its slope is directly a velocity in m/s.
 */

/// Foam per area, one value per map cell. 1 = one closed layer of bubbles.
@group(0) @binding(1) var<storage, read> foamLayers: array<f32>;
/// The same map blurred along x only: the result of the first pass and the input of the second.
@group(0) @binding(2) var<storage, read_write> foamLayersBlurred: array<f32>;
/// The result: low values attract foam, high values repel it.
@group(0) @binding(3) var<storage, read_write> foamPotential: array<f32>;

/// How far the attraction looks, in map cells to each side (cells are 6 mm wide, so 48 mm).
const REACH = 8;

/// Gaussian weight for a cell `i` cells away, with a standard deviation of 3 cells (2 * 3² = 18).
/// 7.47 is about the sum over all cells within reach, so the weights add up to one.
fn weight(i: i32) -> f32 {
  return exp(-f32(i * i) / 18.0) / 7.47;
}

/// First pass: blur along x. A Gaussian blur in 2D equals one along x followed by one along y, which needs
/// 17 + 17 samples per cell instead of 17 * 17.
@compute @workgroup_size(8, 8)
fn across(@builtin(global_invocation_id) invocation: vec3u) {
  // Workgroups cover whole 8 x 8 tiles, so some invocations fall outside the map.
  if (any(invocation.xy >= params.foamMapSize)) {
    return;
  }

  let mapSize = vec2i(params.foamMapSize);
  let cell = vec2i(invocation.xy);

  var sum = 0.0;
  for (var i = -REACH; i <= REACH; i++) {
    // Thickness counts up to 1.6 layers only, or a single thick pile would attract everything around it.
    // Beyond the edge the last cell is repeated.
    sum += min(foamLayers[cell.y * mapSize.x + clamp(cell.x + i, 0, mapSize.x - 1)], 1.6) * weight(i);
  }
  foamLayersBlurred[cell.y * mapSize.x + cell.x] = sum;
}

/// Second pass: blur along y, then combine repulsion and attraction into the potential.
@compute @workgroup_size(8, 8)
fn main(@builtin(global_invocation_id) invocation: vec3u) {
  if (any(invocation.xy >= params.foamMapSize)) {
    return;
  }

  let mapSize = vec2i(params.foamMapSize);
  let cell = vec2i(invocation.xy);

  // Finished blur: the average amount of foam in the neighbourhood.
  var blurred = 0.0;
  for (var i = -REACH; i <= REACH; i++) {
    blurred += foamLayersBlurred[clamp(cell.y + i, 0, mapSize.y - 1) * mapSize.x + cell.x] * weight(i);
  }

  let layers = foamLayers[cell.y * mapSize.x + cell.x];

  // Repulsion without cohesion: only crowding matters, and it starts at about a third of a layer.
  let crowding = clamp(layers - 0.35, 0.0, 8.0);

  // Repulsion raises the potential. It blends from the linear law above to a quadratic one, which leaves thin foam
  // alone and pushes hard in piles; at the default cohesion of 1 the quadratic law has a share of 12 %. Attraction
  // lowers the potential wherever there is much foam nearby. The strengths were tuned by eye.
  foamPotential[cell.y * mapSize.x + cell.x] =
    mix(7.5e-4 * crowding, 1.3e-3 * min(layers * layers, 9.0), min(0.12 * params.cohesion, 1.0)) - 4.0e-4
      * params.cohesion
      * blurred;
}
