/*
 * SPH, after the last substep: the velocities go back to `motions`, where the rest of the simulation looks for them.
 * Next, p2g.wgsl adds the particles to the grid.
 */

@group(0) @binding(1) var<storage, read> sphVelocities: array<vec4f>;
@group(0) @binding(2) var<storage, read_write> motions: array<Motion>;

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) id: vec3u) {
  let i = list_index(id);
  if (i < params.maxParticles) {
    motions[i] = Motion(sphVelocities[i].xyz, 0.0, vec2f(0), vec2f(0), 0.0, 0.0, vec2f(0));
  }
}
