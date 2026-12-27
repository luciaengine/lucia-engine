/*
 * Grid velocities before the pressure solve: momentum / mass, gravity, incoming waves and stirring. Runs after
 * p2g.wgsl.
 *
 * Staggered (MAC) grid: a cell stores the x velocity at the centre of its lower x face, the y velocity at its lower y
 * face and the z velocity at its lower z face. That is why the waves are sampled at three different points below.
 */

/// Sums from p2g.wgsl: per cell 3 masses, then 3 momenta, in fixed point. Both have the same scale, so it cancels.
@group(0) @binding(1) var<storage, read> gridSums: array<i32>;
/// Output. xyz: velocity on the cell's lower faces, m/s. w: validity bits, one set per axis a:
/// 1 << a if particles touched the face; 8 << a is added by project.wgsl once the value is divergence-free.
@group(0) @binding(2) var<storage, read_write> gridVelocity: array<vec4f>;
@group(0) @binding(3) var<storage, read> waterLevel: WaterLevel;

@compute @workgroup_size(4, 4, 8)
fn main(@builtin(workgroup_id) workgroup: vec3u, @builtin(local_invocation_id) local: vec3u) {
  let cell = tile_cell(workgroup, local);
  if (any(cell >= params.gridSize)) {
    return;
  }

  // Velocity = momentum / mass on each face. Faces with next to no mass are left out: dividing by it would only
  // amplify rounding errors. The limit is 8 / 65536 of a particle.
  let index = cell_index(cell);
  let mass = vec3f(vec3i(gridSums[index * 6u], gridSums[index * 6u + 1u], gridSums[index * 6u + 2u]));
  let momentum = vec3f(vec3i(gridSums[index * 6u + 3u], gridSums[index * 6u + 4u], gridSums[index * 6u + 5u]));
  let touched = mass > vec3f(8.0);
  var v = select(vec3f(0), momentum / max(mass, vec3f(1)), touched);

  // On a flat sea leftover motion would slosh around for a long time, so it is damped. No effect at normal waves.
  v *= 1.0 - 3.0 * params.calm * params.dt;

  // Gravity, 9.81 m/s^2. Faces without water get none; g2p.wgsl handles particles that fall through empty cells.
  if (touched.z) {
    v.z -= 9.81 * params.dt;
  }

  // Incoming sea. In the wave band the velocity is pulled towards the wave formula (waves.wgsl).
  let corner = vec3f(cell) * params.dx;
  let half = 0.5 * params.dx;
  let band = wave_band(corner.xy + half);
  if (band > 0.0 && (any(touched) || band > 0.9)) {
    let current = sea_current(waterLevel.lift);

    // Each component is evaluated at the centre of its own face.
    let wave =
      vec3f(
        wave_velocity(corner + vec3f(0, half, half)).x + WAVE_DIRECTION.x * current,
        wave_velocity(corner + vec3f(half, 0, half)).y + WAVE_DIRECTION.y * current,
        wave_velocity(corner + vec3f(half, half, 0)).z,
      );

    // Faces that hold no water take the formula only at the very edge, where new water is about to be seeded.
    v = select(select(v, wave, band > 0.9), mix(v, wave, wave_blend(band, params.dt)), touched);
  }

  // Stirring with the pointer: blend towards its velocity, with a Gaussian falloff around it.
  if (params.push.w > 0.0) {
    let offset = corner + half - params.pointer.xyz;
    let strength = params.push.w * exp(-dot(offset, offset) / (params.pointer.w * params.pointer.w));
    v = select(v, mix(v, params.push.xyz, min(strength, 1.0)), touched);
  }

  gridVelocity[index] = vec4f(v, f32(u32(touched.x) + 2u * u32(touched.y) + 4u * u32(touched.z)));
}
