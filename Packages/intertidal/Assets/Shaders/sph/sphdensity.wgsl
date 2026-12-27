/*
 * SPH: the density at every particle, from the particles around it. Runs after sphsort.wgsl.
 *
 * There are two densities (after Clavet et al. 2005, "Particle-based Viscoelastic Fluid Simulation"). The first says
 * how crowded the surroundings are. The near density mostly counts particles that almost touch; pushing against it
 * keeps particles from clustering in pairs.
 */

@group(0) @binding(1) var<storage, read> sortedParticles: array<Particle>;
/// Where each bin ends.
@group(0) @binding(2) var<storage, read> sphBins: array<u32>;
@group(0) @binding(3) var<storage, read> solidDistance: array<f32>;
/// Output. x: density, y: near density, z: distance to the nearest wall in metres.
@group(0) @binding(4) var<storage, read_write> sphDensities: array<vec4f>;
/// Output: who is within reach, for sphpressure.wgsl. See the bottom of sphkernel.wgsl.
@group(0) @binding(5) var<storage, read_write> sphNeighbours: array<u32>;

@compute @workgroup_size(128)
fn main(@builtin(global_invocation_id) id: vec3u) {
  let i = list_index(id);
  if (i >= params.maxParticles) {
    return;
  }
  let position = sortedParticles[i].position;
  if (position.x <= 0.0) {
    return;
  }

  let invSupport = 1.0 / support();
  let inCells = position * params.invDx;
  let cell = bin_cell(position);
  let low = max(cell - 1, vec3i(0));
  let high = min(cell + 1, vec3i(params.gridSize) - 1);

  var density = 0.0;
  var near = 0.0;
  for (var y = low.y; y <= high.y; y++) {
    for (var x = low.x; x <= high.x; x++) {
      let bins = column_range(inCells, x, y);
      if (bins.x > bins.y) {
        continue; // sphpressure.wgsl skips it in the same way
      }
      // Bins on top of each other are one stretch. The end of the bin before is where it starts.
      let first = bin_index(vec3i(x, y, bins.x));
      var j = 0u;
      if (first > 0u) {
        j = sphBins[first - 1u];
      }
      let end = min(sphBins[bin_index(vec3i(x, y, bins.y))], j + MAX_STRETCH);
      let start = j;
      var bits = 0u;
      for (; j < end; j++) {
        let offset = sortedParticles[j].position - position;
        let distanceSquared = dot(offset, offset) * invSupport * invSupport;
        if (distanceSquared < 1.0) {
          bits |= 1u << min(j - start, 31u);
          // The particle counts itself, too.
          let q = sqrt(distanceSquared);
          density += density_weight(q);
          near += near_weight(q);
        }
      }
      sphNeighbours[neighbour_index(i, vec2i(x, y) - cell.xy)] = bits;
    }
  }

  let distance = wall_distance(position);
  let q = distance * invSupport;
  if (q < 1.0) {
    let wall = wall_density(max(q, 0.0));
    density += wall.x;
    near += wall.y;
  }
  sphDensities[i] = vec4f(density, near, distance, 0);
}
