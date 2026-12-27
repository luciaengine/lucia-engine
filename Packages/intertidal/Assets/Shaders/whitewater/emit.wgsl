/*
 * Birth of whitewater: decides which water particles trap air, and turns that into spray and foam.
 *
 * Whitewater is born where water traps air: near the surface, where streams run into each other or a crest tumbles,
 * the more so the faster it moves (after Ihmsen et al. 2012, "Unified Spray, Foam and Air Bubbles for Particle-Based
 * Fluids"). Water that only slides along a wall counts for little. The air is carried down as bubbles, and the harder
 * the crash, the longer its foam lasts. More foam drifts in from the open sea.
 *
 * When:   every step, after the grid has moved the liquid particles (g2p) and new ones were seeded.
 * Input:  particles, motions, fillLevels. Output: new entries in whitewater, a pool that is used in a circle.
 */

/// All liquid particles.
@group(0) @binding(1) var<storage, read> particles: array<Particle>;
/// Smoothed share of each cell that is filled with water. 0 is air, about 1 is full.
@group(0) @binding(2) var<storage, read> fillLevels: array<f32>;
/// The pool of whitewater particles.
@group(0) @binding(3) var<storage, read_write> whitewater: array<Whitewater>;
/// Number of slots handed out so far. Modulo the pool size it is the next slot to use.
@group(0) @binding(4) var<storage, read_write> whitewaterHead: atomic<u32>;
/// Velocities of the liquid particles and their gradients.
@group(0) @binding(6) var<storage, read> motions: array<Motion>;
/// The pool of fine droplets. It is separate, so that more spray never takes slots away from foam.
@group(0) @binding(7) var<storage, read_write> mist: array<Mist>;
/// Bookkeeping of that pool.
@group(0) @binding(8) var<storage, read_write> mistHead: MistHead;

/// Bookkeeping of the pool of fine droplets.
struct MistHead {
  next: atomic<u32>, // slots handed out so far
  live: u32, // droplets in the air (drift.wgsl)
}

/// Create one whitewater particle. `random` is any random number; part of it becomes the particle's id.
///
/// Slots are handed out in a circle, replacing the oldest. Above the default amount that would thin out foam that is
/// still visible, so then live slots are passed over for a few tries.
fn create_whitewater(position: vec3f, life: f32, velocity: vec3f, kind: u32, random: u32) {
  // Up to 6 tries at twice the default amount; the random part rounds up or down fairly.
  let tries = u32(6.0 * clamp(params.swell.w - 1.0, 0.0, 1.0) + hash1(random));
  var slot = atomicAdd(&whitewaterHead, 1u) % params.maxWhitewater;
  for (var attempt = 0u; attempt < tries && whitewater[slot].life > 0.0; attempt++) {
    slot = atomicAdd(&whitewaterHead, 1u) % params.maxWhitewater;
  }

  // Some patches of foam are coarse, with many visible bubbles (see dome_radius). Slowly changing noise decides
  // where.
  let coarse =
    noise(vec3f(position.xy * 11.0, params.time * 0.8)) + 0.5 * noise(
      vec3f(position.xy * 27.0, params.time * 1.5 + 9.0),
    ) > 0.20;

  // Pack the bits: kind, 29 random bits, and one bit for a coarse patch.
  whitewater[slot] =
    Whitewater(position, life, velocity, kind | (((random & 0x1fffffffu) | select(0u, 0x20000000u, coarse)) << 2u));
}

/// Lace-like foam on the open sea. True with a probability that follows a net of bright threads. `random` is evenly
/// spread from 0 to 1. The threads are where noise crosses zero, at two scales, bent by more noise. shade.wgsl paints
/// the same pattern outside the solver box, so foam continues across its edge.
fn lace(position: vec2f, random: f32) -> bool {
  let p = vec3f(position, params.time * 0.05) * 5.0;
  let bent = p + vec3f(noise(p * 1.3 + 5.0), noise(p * 1.3 + 9.0), 0.0) * 0.7;
  let wideThreads = 1.0 - abs(noise(bent * 1.7) * 2.2);
  let fineThreads = 1.0 - abs(noise(bent * 4.3 + 3.0) * 2.2);

  // The last factor leaves larger areas empty.
  return
    random < smooth_ramp(0.55, 1.0, wideThreads * 0.65 + fineThreads * 0.45) * smooth_ramp(
      -0.05,
      0.35,
      fbm(p * 0.6 + 20.0, 3),
    );
}

/// Leftover foam on calm water: round patches of several sizes with a few threads between them.
/// True with a probability that follows this pattern; `random` is evenly spread from 0 to 1.
fn patches(position: vec2f, random: f32) -> bool {
  let p = vec3f(position, params.time * 0.03);
  let bent = p + vec3f(noise(p * 9.0 + 5.0), noise(p * 9.0 + 9.0), 0.0) * 0.035;

  // Very broad noise: where foam is common at all.
  let region = noise(p * 2.2 + 31.0);

  // Noise above a limit gives round spots, large ones and small ones.
  let blobs =
    max(
      smooth_ramp(0.30, 0.40, noise(bent * 9.0) + 0.35 * region),
      smooth_ramp(0.38, 0.48, noise(bent * 21.0 + 7.0) + 0.3 * region),
    );

  // Noise close to zero gives thin lines.
  let threads = smooth_ramp(0.93, 0.98, 1.0 - abs(noise(bent * 7.0 + 17.0))) * smooth_ramp(-0.05, 0.15, region);
  return random < max(blobs, threads * 0.6);
}

/// Let one liquid particle give birth to whitewater, if it traps air.
@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) invocation: vec3u) {
  let index = list_index(invocation);
  if (index >= params.maxParticles) {
    return;
  }

  let particle = particles[index];
  if (particle.position.x <= 0.0) {
    return;
  }

  // Water jammed against a wall shears hard, but its foam would leave the domain at once and only use up slots.
  if (any(particle.position < vec3f(4.0 * params.dx)) || any(particle.position > DOMAIN - 4.0 * params.dx)) {
    return;
  }

  // --- Only near the surface ---

  // Deep inside there is no air to trap. In a nearly empty cell there is no water to trap it.
  let cell = vec3u(particle.position * params.invDx);
  let cellIndex = cell_index(cell);
  let fill = fillLevels[cellIndex];
  if (fill < 0.06 || fill > 0.93) {
    return;
  }

  // There must be open air two cells above or to one of the four sides.
  let strides = cell_strides();
  if
    (min(
      fillLevels[cellIndex + 2u],
      min(
        min(fillLevels[cellIndex + 2u * strides.x], fillLevels[cellIndex - 2u * strides.x]),
        min(fillLevels[cellIndex + 2u * strides.y], fillLevels[cellIndex - 2u * strides.y]),
      ),
    ) > 0.40)
  {
    return;
  }

  // --- Chance ---

  // Random numbers for this particle and step: r.x for chance, r.y for patterns, r.z for life.
  let motion = motions[index];
  let random = hash3(i32(index), i32(params.stepIndex), 17);
  let r = vec4f(hash1(random), hash1(random + 1u), hash1(random + 2u), hash1(random + 3u));
  let edge = wave_band(particle.position.xy);

  // Rates below are per water particle. This factor keeps the amount of foam per area the same at every quality
  // level: more slots mean more whitewater in total, more water particles mean less from each.
  let perParticle = f32(params.maxWhitewater) / 1.0e6 * 1.3e6 / params.usualParticles;

  // --- Foam from the open sea ---

  // In the band where waves are fed in, foam arrives in a lace pattern that drifts with the waves at 0.45 m/s.
  // Nothing else is born here, because the water is forced and its motion says nothing about trapped air.
  if (edge > 0.05) {
    if
      (edge < 0.7
        && r.x < 14.0 * params.dt * perParticle * params.swell.w * params.seaFoam
        && lace(particle.position.xy - WAVE_DIRECTION * 0.45 * params.time, r.y))
    {
      create_whitewater(particle.position, 0.4 + 2.6 * r.z, motion.velocity, 1u, random);
    }
    return;
  }

  // Calm water keeps slowly drifting patches of old foam, long-lived and independent of how the water moves.
  if
    (params.calm > 0.0
      && fill < 0.6
      && r.x < 9.0 * params.calm * params.dt * perParticle * params.swell.w * params.seaFoam
      && patches(particle.position.xy - WAVE_DIRECTION * 0.04 * params.time, r.y))
  {
    create_whitewater(particle.position, 3.0 + 6.0 * r.z, motion.velocity, 1u, random);
  }

  // --- Trapped air ---

  // Split the velocity gradient (1/s) into parts. Squeezing means that water runs into water, along one axis at a
  // time. Shear is the symmetric rest, spin the antisymmetric part. Squeezing counts in full, shear and spin for
  // less.
  let squeeze = min(vec3f(motion.vxDx, motion.vyDxy.y, motion.vzDyz.y), vec3f(0));
  let shear = vec3f(motion.vxDyz.x + motion.vyDxy.x, motion.vxDyz.y + motion.vzDx, motion.vyDz + motion.vzDyz.x) * 0.5;
  let spin = vec3f(motion.vxDyz.x - motion.vyDxy.x, motion.vxDyz.y - motion.vzDx, motion.vyDz - motion.vzDyz.x) * 0.5;

  // Velocity difference across 0.42 of a cell, m/s. A finer grid sees steeper gradients over shorter distances; the
  // last factor evens that out, relative to the 12 mm cells of the Medium level. Weights were tuned by eye.
  let trapping =
    0.42
      * params.dx
      * sqrt(2.6 * dot(squeeze, squeeze) + 0.8 * dot(shear, shear) + 0.5 * dot(spin, spin))
      * sqrt(0.012 / params.dx);
  let speed = length(motion.velocity);

  // Births per second: it takes both, a clash and speed.
  let rate =
    115.0
      * perParticle
      * params.swell.w
      * smooth_ramp(0.06 * params.shearLimit, 0.40 * params.shearLimit, trapping)
      * smooth_ramp(0.15 * params.speedLimit, 1.2 * params.speedLimit, speed);

  // How hard the crash is, 0 to 1. It decides how deep air is carried and how long its foam lasts.
  let force = smooth_ramp(0.10 * params.shearLimit, 0.60 * params.shearLimit, trapping) * smooth_ramp(0.3, 2.0, speed);

  // --- Fine spray ---

  // Thin, fast water that is torn apart also turns to drizzle and mist. This comes on top of everything below: the
  // panel's amount of spray changes how much of it there is, and never how much foam.
  if (fill < 0.36 && speed > 0.8) {
    let mistRate =
      900.0
        * 1.3e6
        / params.usualParticles
        * params.sprayShare
        * smooth_ramp(0.10 * params.shearLimit, 0.50 * params.shearLimit, trapping)
        * smooth_ramp(0.8, 2.4, speed);
    var droplets = i32(mistRate * params.dt + r.w);
    while (droplets > 0) {
      let id = hash3(i32(random), droplets, 29);
      let scatter = vec3f(hash1(id), hash1(id + 1u), hash1(id + 2u)) * 2.0 - 1.0;

      // Take the next free slot, so that mist already in the air does not vanish. After a few tries give up.
      var slot = atomicAdd(&mistHead.next, 1u) % arrayLength(&mist);
      for (var attempt = 0; attempt < 6 && mist[slot].life > 0.0; attempt++) {
        slot = atomicAdd(&mistHead.next, 1u) % arrayLength(&mist);
      }
      if (mist[slot].life > 0.0) {
        break;
      }

      // It leaves with the speed of the water, scattered to all sides.
      mist[slot] =
        Mist(
          particle.position + scatter.zxy * 0.6 * params.dx,
          droplet_lifetime(id),
          motion.velocity * (0.8 + 0.5 * hash1(id + 3u)) + scatter * 0.28 * speed,
          id,
        );
      droplets--;
    }
  }

  // Whole number of births in this step. Adding a random fraction before rounding down keeps the average exact.
  var remaining = i32(rate * params.dt + r.x);
  while (remaining > 0) {
    let birthRandom = hash3(i32(random), remaining, 3);
    let e = vec3f(hash1(birthRandom), hash1(birthRandom + 1u), hash1(birthRandom + 2u));
    let jitter = e * 2.0 - 1.0;
    let choice = hash1(birthRandom + 3u);

    if (fill < 0.36 && speed > 0.9 && choice < 0.46) {
      // Thin, fast water throws large drops: up to a quarter faster than the water, with some scatter to all sides.
      // With little or no spray set in the panel some are left out, but they do not become foam instead.
      if (choice < 0.46 * params.sprayShare) {
        create_whitewater(
          particle.position + jitter * 0.35 * params.dx,
          3.0,
          motion.velocity * (1.0 + 0.25 * e.x) + jitter.yzx * 0.22 * speed,
          0u,
          birthRandom,
        );
      }
    } else {
      // Everything else starts as foam. A hard crash places it up to 9 cm deep, where diffuse.wgsl turns it into
      // bubbles. Life follows an exponential law: most specks die early, a few last long.
      create_whitewater(
        particle.position + jitter * 0.35 * params.dx - vec3f(0, 0, 0.09 * force * e.z * e.z),
        (1.4 + 5.0 * force) * -log(max(1.0 - 0.95 * e.y, 1e-3)) + 0.25,
        motion.velocity,
        1u,
        birthRandom,
      );
    }
    remaining--;
  }
}
