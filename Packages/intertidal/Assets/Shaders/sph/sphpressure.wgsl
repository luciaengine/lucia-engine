/*
 * SPH, end of a substep: pressure and viscosity between neighbours, and the move. Runs after sphdensity.wgsl.
 *
 * Water that is too dense has a pressure in proportion to the excess, and is pushed towards where it is lower. That
 * makes it slightly compressible, like a stiff spring. A stiffer one needs shorter substeps (see Sim.substeps).
 */

/// Where the particles are heading, sorted by bin.
@group(0) @binding(1) var<storage, read> sortedParticles: array<Particle>;
@group(0) @binding(2) var<storage, read> sphSortedVelocities: array<vec4f>;
@group(0) @binding(3) var<storage, read> sphDensities: array<vec4f>;
/// Where each bin ends.
@group(0) @binding(4) var<storage, read> sphBins: array<u32>;
@group(0) @binding(5) var<storage, read> solidDistance: array<f32>;
/// Output: the places after this substep.
@group(0) @binding(6) var<storage, read_write> particles: array<Particle>;
/// Output, in the same order.
@group(0) @binding(7) var<storage, read_write> sphVelocities: array<vec4f>;
/// Who is within reach (see the bottom of sphkernel.wgsl).
@group(0) @binding(8) var<storage, read> sphNeighbours: array<u32>;

/// Strength of the near pressure relative to that of the pressure.
const NEAR_STIFFNESS = 0.0075;

/// Water that is less dense than at rest would pull itself together. A little of that acts like surface tension; all
/// of it would tear a splash into clumps.
const PULL = 0.05;

/// The two pressures over water density, in m^2/s^2. `stiffness` is the speed of sound.
fn pressures(density: vec2f) -> vec2f {
  let excess = density.x - 1.0;
  return params.stiffness * params.stiffness * vec2f(max(excess, excess * PULL), density.y * NEAR_STIFFNESS);
}

@compute @workgroup_size(128)
fn main(@builtin(global_invocation_id) id: vec3u) {
  let i = list_index(id);
  if (i >= params.maxParticles) {
    return;
  }
  let particle = sortedParticles[i];
  if (particle.position.x <= 0.0) {
    particles[i].position = vec3f(-1);
    return;
  }

  let dt = params.substep;
  let ahead = particle.position;
  let velocity = sphSortedVelocities[i].xyz;
  let density = sphDensities[i].xyz;
  let pressure = pressures(density.xy);
  let invSupport = 1.0 / support();

  let inCells = ahead * params.invDx;
  let cell = bin_cell(ahead);
  let low = max(cell - 1, vec3i(0));
  let high = min(cell + 1, vec3i(params.gridSize) - 1);

  // ---- Neighbours ----

  var push = vec3f(0);
  var drag = vec3f(0);
  var neighbours = 0u;
  for (var y = low.y; y <= high.y; y++) {
    for (var x = low.x; x <= high.x; x++) {
      let bins = column_range(inCells, x, y);
      if (bins.x > bins.y) {
        continue;
      }
      var bits = sphNeighbours[neighbour_index(i, vec2i(x, y) - cell.xy)];
      if (bits == 0u) {
        continue;
      }
      let first = bin_index(vec3i(x, y, bins.x));
      var start = 0u;
      if (first > 0u) {
        start = sphBins[first - 1u];
      }

      // Where to go on searching after the particles that have a bit of their own.
      var next = start + 31u;
      var end = 0u;
      if (bits >= 0x80000000u) {
        end = min(sphBins[bin_index(vec3i(x, y, bins.y))], start + MAX_STRETCH);
        bits &= 0x7fffffffu;
      }

      while (bits != 0u || next < end) {
        var j = next;
        if (bits != 0u) {
          j = start + firstTrailingBit(bits);
          bits &= bits - 1u;
        } else {
          next++;
        }
        let offset = ahead - sortedParticles[j].position;
        let distanceSquared = dot(offset, offset) * invSupport * invSupport;
        if (distanceSquared >= 1.0 || j == i) {
          continue;
        }
        let q = sqrt(distanceSquared);
        let direction = offset * invSupport / max(q, 1e-4);

        // Both particles use the mean of their two pressures, so they push each other equally hard.
        let other = sphDensities[j].xy;
        let pairPressure = 0.5 * (pressure + pressures(other)) / max(other, vec2f(0.05));
        push += direction * dot(pairPressure, weight_slopes(q));

        drag += (sphSortedVelocities[j].xyz - velocity) * viscosity_weight(q);
        neighbours++;
      }
    }
  }

  // ---- Wall ----

  // Behind the wall there might as well be water of the same pressure. It only ever pushes.
  let wallQ = density.z * invSupport;
  var normal = vec3f(0);
  if (wallQ < 1.0) {
    normal = wall_normal(ahead);
    push += normal * dot(max(pressure, vec2f(0)) / max(density.xy, vec2f(0.05)), wall_slopes(max(wallQ, 0.0)));
  }

  // ---- New velocity and place ----

  // No push may change the speed by more than 1 m/s at once. Only particles that were added on top of each other get
  // near that.
  var kick = push * (invSupport / max(density.x, 0.05) * dt);
  kick *= min(1.0, 1.0 / max(length(kick), 1e-6));
  var newVelocity = velocity + kick + drag * min(params.viscosity * dt, 0.5);

  // Drops on their own feel the air a little.
  if (neighbours < 8u) {
    newVelocity *= 1.0 - 0.75 * dt;
  }

  // Speed limit of 6 m/s, as in g2p.wgsl.
  newVelocity *= min(1.0, 6.0 / max(length(newVelocity), 1e-6));
  var position = ahead - velocity * (LOOK_AHEAD * dt) + newVelocity * dt;

  // Keep a small distance to rock, and take away the part of the velocity that points into it. Over the short way of one
  // substep the wall is taken to be flat, which saves looking up the distance once more.
  if (wallQ < 1.0) {
    let distance = density.z + dot(normal, position - ahead) - 0.12 * params.dx;
    if (distance < 0.0) {
      position += normal * min(-distance, 0.5 * params.dx);
      newVelocity -= normal * min(dot(newVelocity, normal), 0.0);
    }
  }

  particles[i] = Particle(clamp(position, box_low(), box_high()), particle.id);
  sphVelocities[i] = vec4f(newVelocity, 0);
}
