/*
 * Collects what has to be drawn into compact lists, and counts it for the indirect draw calls.
 *
 * Particle buffers are mostly full of things that need no sprite: buried water, free slots, dead foam. The vertex
 * shaders should not have to visit those. So these two kernels go over all particles once and append the interesting
 * ones to lists:
 *   liquid: water particles that have come clear of the surface, drawn as droplets
 *   white:  spray (as droplets), foam and bubbles (as specks), and bubbles large enough to see (as domes)
 *
 * When:   once per drawn frame, at the end of Sim.surface(), after the surface density has been built.
 * Input:  particles, motions, whitewater, surfaceDensity. Output: dropList, foamList, domeList and drawArgs.
 * Before this runs, the CPU sets every instance count in drawArgs to zero.
 */

/// Arguments of one indirect draw call, in the layout WebGPU prescribes.
struct Draw {
  vertexCount: u32, // 4 corners of a square, as a triangle strip; 0 for the plain count
  instanceCount: atomic<u32>, // counted here
  firstVertex: u32,
  firstInstance: u32,
}

/// All liquid particles.
@group(0) @binding(1) var<storage, read> particles: array<Particle>;
/// All whitewater particles.
@group(0) @binding(2) var<storage, read> whitewater: array<Whitewater>;
/// Smoothed density of the drawn surface, one value per voxel. 0 is air, 1 is inside water.
@group(0) @binding(3) var<storage, read> surfaceDensity: array<f32>;
/// Droplets to draw.
@group(0) @binding(4) var<storage, read_write> dropList: array<Drop>;
/// Indices into `whitewater` of all foam and bubbles.
@group(0) @binding(5) var<storage, read_write> foamList: array<u32>;
/// Four entries: droplets, foam, a plain count of spray (shown in the panel, never drawn), visible bubbles.
@group(0) @binding(6) var<storage, read_write> drawArgs: array<Draw, 4>;
/// Velocities of the liquid particles.
@group(0) @binding(7) var<storage, read> motions: array<Motion>;
/// Indices into `whitewater` of bubbles large enough to be drawn as spheres.
@group(0) @binding(8) var<storage, read_write> domeList: array<u32>;

/// Surface density of the voxel that contains `position`, without interpolation.
fn density_at(position: vec3f) -> f32 {
  let voxel = min(vec3u(position / params.voxel), params.surfaceSize - 1u);
  return surfaceDensity[(voxel.z * params.surfaceSize.y + voxel.y) * params.surfaceSize.x + voxel.x];
}

/// Append a droplet to the list. When the list is full, the count is taken back, so the draw call never reads past
/// the end.
fn add_drop(drop: Drop) {
  let slot = atomicAdd(&drawArgs[0].instanceCount, 1u);
  if (slot < arrayLength(&dropList)) {
    dropList[slot] = drop;
  } else {
    atomicSub(&drawArgs[0].instanceCount, 1u);
  }
}

/// Liquid particles that fly free of the surface. The surface density is too coarse to show single drops, so without
/// this a splash would vanish as soon as it broke up.
@compute @workgroup_size(256)
fn liquid(@builtin(global_invocation_id) invocation: vec3u) {
  let index = list_index(invocation);
  if (index >= params.maxParticles) {
    return;
  }

  // Skip free slots, and the band at the edge where waves are fed in: particles come and go there.
  let particle = particles[index];
  if (particle.position.x <= 0.0 || wave_band(particle.position.xy) > 0.5) {
    return;
  }

  // Only what is clear of the water counts, and it fades in: particles in the surface hover around any single limit
  // and would blink. Look at the particle's own voxel and below it first, which rejects nearly everything.
  let offset = 2.5 * params.voxel;
  var nearby = max(density_at(particle.position), density_at(particle.position - vec3f(0, 0, offset)));
  if (nearby > 0.2) {
    return;
  }

  // Then to the four sides.
  nearby =
    max(
      nearby,
      max(
        max(density_at(particle.position + vec3f(offset, 0, 0)), density_at(particle.position - vec3f(offset, 0, 0))),
        max(density_at(particle.position + vec3f(0, offset, 0)), density_at(particle.position - vec3f(0, offset, 0))),
      ),
    );

  // 1 when nothing is around, falling to 0 at a density of 0.2.
  let clearance = 1.0 - smooth_ramp(0.05, 0.20, nearby);
  if (clearance <= 0.02) {
    return;
  }

  // Radius from 0.5 to 2.7 mm. The cube of a random number makes small drops common and large ones rare.
  let random = hash1(particle.id);
  add_drop(
    Drop(
      particle.position,
      (0.5 + 2.2 * random * random * random) * 1e-3 * clearance,
      motions[index].velocity,
      particle.id,
    ),
  );
}

/// Sort living whitewater into the lists by kind.
@compute @workgroup_size(256)
fn white(@builtin(global_invocation_id) invocation: vec3u) {
  let index = list_index(invocation);
  if (index >= params.maxWhitewater) {
    return;
  }

  let particle = whitewater[index];
  if (particle.life <= 0.0) {
    return;
  }

  if ((particle.bits & 3u) == 0u) {
    // Spray: a droplet of 0.4 to 1.6 mm radius, again mostly small.
    atomicAdd(&drawArgs[2].instanceCount, 1u);
    let random = hash1(particle.bits >> 2u);
    add_drop(
      Drop(particle.position, (0.4 + 1.2 * random * random * random) * 1e-3, particle.velocity, particle.bits >> 2u),
    );
  } else {
    // Foam and bubbles. This list has room for every whitewater particle, so it needs no check.
    foamList[atomicAdd(&drawArgs[1].instanceCount, 1u)] = index;

    // A few of them are bubbles large enough to see, and are drawn as spheres as well (domes.wgsl).
    if (dome_radius(particle.bits >> 2u, particle.life) > 0.0) {
      let slot = atomicAdd(&drawArgs[3].instanceCount, 1u);
      if (slot < arrayLength(&domeList)) {
        domeList[slot] = index;
      } else {
        atomicSub(&drawArgs[3].instanceCount, 1u);
      }
    }
  }
}
