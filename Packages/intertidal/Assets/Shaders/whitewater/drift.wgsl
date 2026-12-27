/*
 * Moves the fine spray: droplets that are thrown up, slowed by the air, and rain back down.
 *
 * When:   every step, after emit.wgsl has added new droplets.
 * Input:  fill levels and rock. Output: mist, updated in place; mistHead.live, the number of droplets in the air.
 *
 * One law covers all sizes. A droplet approaches the speed of the air around it, plus its own falling speed. How fast
 * it falls and how quickly it adapts both follow from its diameter: a droplet of 0.5 mm falls at 2 m/s and flies in an
 * arc, one of 0.3 mm is slowed soon and comes down at 1 m/s. Both start out in free fall.
 */

/// Bookkeeping of the pool.
struct MistHead {
  next: u32, // slots handed out so far (emit.wgsl)
  live: atomic<u32>, // droplets in the air, set to zero before every step
}

/// The pool of fine droplets.
@group(0) @binding(1) var<storage, read_write> mist: array<Mist>;
/// Velocity on the faces of the grid cells. Only gather.wgsl needs it.
@group(0) @binding(2) var<storage, read> gridVelocity: array<vec4f>;
/// Distance to the rock at the grid nodes, metres; negative inside it.
@group(0) @binding(3) var<storage, read> solidDistance: array<f32>;
/// Smoothed share of each cell that is filled with water. 0 is air, about 1 is full.
@group(0) @binding(4) var<storage, read> fillLevels: array<f32>;
/// Bookkeeping of the pool.
@group(0) @binding(5) var<storage, read_write> mistHead: MistHead;

/// Mean wind, blowing towards the shore, m/s.
const WIND = 0.12;

/// Velocity of the air: wind that comes in gusts, with eddies about 25 and 8 cm in size.
fn air_velocity(position: vec3f) -> vec3f {
  let p = position * 4.0 - vec3f(WAVE_DIRECTION * params.time * 0.9, 0.0);
  let time = vec3f(0.0, 0.0, params.time * 0.7);
  let large = vec3f(noise(p + time), noise(p + time + 31.0), noise(p + time + 67.0));
  let small = vec3f(noise(p * 3.1 + 11.0 + time), noise(p * 3.1 + 43.0 + time), noise(p * 3.1 + 83.0 + time));
  return vec3f(WAVE_DIRECTION * WIND, 0.0) + large * 0.16 + small * 0.10;
}

/// Advance one droplet by one step.
@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) invocation: vec3u) {
  let index = list_index(invocation);
  if (index >= arrayLength(&mist)) {
    return;
  }
  var drop = mist[index];
  if (drop.life <= 0.0) {
    return;
  }

  // Falling speed, and the time in which a droplet adapts to the air: speed / g. That makes
  // the start of every fall a free one.
  let fall = falling_speed(droplet_diameter(drop.id)) / max(params.sprayDrag, 0.05);
  let adaptTime = fall / 9.81;

  // Exact solution of the linear drag law for one step, which is stable for any droplet and step size.
  let settled = air_velocity(drop.position) - vec3f(0, 0, fall);
  drop.velocity = settled + (drop.velocity - settled) * exp(-params.dt / adaptTime);

  drop.position += drop.velocity * params.dt;
  drop.life -= params.dt;

  // Gone when it leaves the box, touches rock, or falls into the water.
  if (any(drop.position < vec3f(1.5 * params.dx)) || any(drop.position > DOMAIN - 1.6 * params.dx)) {
    drop.life = -1.0;
  } else {
    let cell = vec3u(drop.position * params.invDx);
    let fill = fillLevels[cell_index(cell)];
    if (fill > 0.5 || sample_solid(drop.position) < 0.0) {
      drop.life = -1.0;
    }
  }

  if (drop.life > 0.0) {
    atomicAdd(&mistHead.live, 1u);
  }
  mist[index] = drop;
}
