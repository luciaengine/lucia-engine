/*
 * Moves whitewater and lets it age. This is where spray, foam and bubbles behave differently, and turn into each
 * other.
 *
 * When:   every step, after the foam map and its potential are ready (scatter, raft, cohere).
 * Input:  the grid's velocity and fill, the rock, the foam map, the visible bubbles and the density of bubbles.
 * Output: whitewater, updated in place.
 *
 * The kind is decided anew each time from how much water is around the particle:
 *   air (0, spray):       falls under gravity and is slowed by the air
 *   surface (1, foam):    drifts with the water, stays on the surface, spreads, holds together and slowly dies
 *   under water (2, bubble): is carried along and rises
 * Helpers from gather.wgsl: sample_velocity, sample_solid, solid_normal.
 */

/// All whitewater particles.
@group(0) @binding(1) var<storage, read_write> whitewater: array<Whitewater>;
/// Velocity on the faces of the grid cells, m/s; w holds validity bits (see gather.wgsl).
@group(0) @binding(2) var<storage, read> gridVelocity: array<vec4f>;
/// Distance to the rock at the grid nodes, metres; negative inside it.
@group(0) @binding(3) var<storage, read> solidDistance: array<f32>;
/// Smoothed share of each cell that is filled with water. 0 is air, about 1 is full.
@group(0) @binding(4) var<storage, read> fillLevels: array<f32>;
/// Foam per area on the flat map, 1 = one closed layer (raft.wgsl).
@group(0) @binding(5) var<storage, read> foamLayers: array<f32>;
/// Potential that foam slides down (cohere.wgsl), m²/s.
@group(0) @binding(6) var<storage, read> foamPotential: array<f32>;
/// One visible bubble per map cell: position, and radius in w (scatter.wgsl).
@group(0) @binding(7) var<storage, read> bubbleSpots: array<vec4f>;
/// Foam per map cell, then bubbles per volume cell (scatter.wgsl).
@group(0) @binding(8) var<storage, read> whitewaterCounts: array<u32>;

/// How fast thick foam ages compared to normal ageing.
override RAFT_AGEING: f32 = 0.65;

/// The same for visible bubbles: on their own, and inside thick foam.
override LONE_BUBBLE_AGEING: f32 = 9.0;
override RAFT_BUBBLE_AGEING: f32 = 0.65;

/// Foam keeps up to this many cells away from steep rock, each speck its own distance. With 0 all specks that drift into
/// a wall end up exactly on it, at the same height, and draw a thin white line along the water's edge. That only shows
/// where the water is calm, as with SPH; with the grid solver eddies wash it away.
override WALL_ROOM: f32 = 0.0;

/// Bubbles per cubic centimetre around a point, on the scale of volume.wgsl: the same at every quality level.
fn bubble_crowd(position: vec3f) -> f32 {
  let cell = min(vec3u(max(position, vec3f(0)) * params.invDx * 0.5), params.volumeSize - 1u);
  let foamCells = params.foamMapSize.x * params.foamMapSize.y;
  let count = whitewaterCounts[foamCells + (cell.y * params.volumeSize.x + cell.x) * params.volumeSize.z + cell.z];

  // Edge of a volume cell in centimetres: 2 dx.
  let edge = params.dx * 200.0;
  return f32(count) / (edge * edge * edge) * 1.6e6 / f32(params.maxWhitewater);
}

/// Fill level at any point, interpolated between the eight nearest cell centres.
fn sample_fill(position: vec3f) -> f32 {
  // Minus one half, because values belong to cell centres.
  let spot = grid_spot(position * params.invDx - 0.5);
  let strides = cell_strides();
  let columns = spot.index + vec4u(0u, strides.x, strides.y, strides.y + strides.x);
  return
    trilinear(
      vec4f(fillLevels[columns.x], fillLevels[columns.y], fillLevels[columns.z], fillLevels[columns.w]),
      vec4f(
        fillLevels[columns.x + 1u],
        fillLevels[columns.y + 1u],
        fillLevels[columns.z + 1u],
        fillLevels[columns.w + 1u],
      ),
      spot.fraction,
    );
}

/// Foam potential at any point of the map, interpolated between the four nearest cells.
fn pull_at(position: vec2f) -> f32 {
  let mapPosition = clamp(position / params.foamMapCell - 0.5, vec2f(0), vec2f(params.foamMapSize) - 1.01);
  let corner = vec2u(mapPosition);
  let fraction = mapPosition - vec2f(corner);
  let base = corner.y * params.foamMapSize.x + corner.x;
  return
    mix(
      mix(foamPotential[base], foamPotential[base + 1u], fraction.x),
      mix(foamPotential[base + params.foamMapSize.x], foamPotential[base + params.foamMapSize.x + 1u], fraction.x),
      fraction.y,
    );
}

/// Visible bubbles cannot overlap: returns the direction and distance (metres) to move away from those that do.
fn elbow(position: vec3f, radius: f32) -> vec2f {
  var shift = vec2f(0);
  let centre = vec2i(position.xy / params.foamMapCell);
  let mapSize = vec2i(params.foamMapSize);

  // Look at the 5 x 5 map cells around, each of which remembers one visible bubble.
  for (var i = 0; i < 25; i++) {
    let cell = centre + vec2i(i % 5, i / 5) - 2;
    if (any(cell < vec2i(0)) || any(cell >= mapSize)) {
      continue;
    }
    let other = bubbleSpots[cell.y * mapSize.x + cell.x];
    if (other.w == 0.0) {
      continue;
    }

    // How deep the two spheres overlap. The factor 0.92 lets them touch closely, as bubbles in foam do.
    let offset = position - other.xyz;
    let separation = length(offset);
    let overlap = (radius + other.w) * 0.92 - separation;

    // The second condition skips the bubble itself, which is in the map too. The smaller bubble gives way more.
    if (overlap > 0.0 && separation > 1e-5) {
      shift += offset.xy / separation * overlap * (other.w / (radius + other.w));
    }
  }
  return shift;
}

/// Small eddies the grid cannot resolve: a flow made from noise that only turns and never gathers or thins out foam.
/// It is the curl of a noise field, (dn/dy, -dn/dx), which has no divergence by construction (Bridson et al. 2007).
/// `frequency` is in 1/m, `phase` moves through the noise and makes the eddies change with time.
fn swirl(position: vec3f, frequency: f32, phase: f32) -> vec2f {
  let p = vec3f(position.xy * frequency, phase);
  let n = noise(p);
  return vec2f(noise(p + vec3f(0, 0.08, 0)) - n, n - noise(p + vec3f(0.08, 0, 0))) / 0.08;
}

/// Advance one whitewater particle by one step.
@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) invocation: vec3u) {
  let index = list_index(invocation);
  if (index >= params.maxWhitewater) {
    return;
  }

  var particle = whitewater[index];
  if (particle.life <= 0.0) {
    return;
  }

  // Foam and bubbles feel the slow forces every other step, one half of them at a time; in between they drift with
  // the water. Blocks of 256 take turns, so a whole workgroup is either cheap or not.
  if ((particle.bits & 3u) != 0u && (((index >> 8u) ^ params.stepIndex) & 1u) == 1u) {
    whitewater[index].position = particle.position + particle.velocity * params.dt;
    return;
  }

  // Ageing and slow forces therefore cover two steps at once.
  let longDt = 2.0 * params.dt;
  let previousKind = particle.bits & 3u;
  let id = particle.bits >> 2u;
  let fill = sample_fill(particle.position);
  let dt = params.dt;

  // --- Which kind is it now? ---

  // Under water: a full cell, or a fairly full one with water two cells above as well.
  let buried = fill >= 0.80 || (fill > 0.55 && sample_fill(particle.position + vec3f(0, 0, 2.0 * params.dx)) > 0.6);

  // In the air: almost no water around. Foam riding just above the surface is still foam, so what was not spray
  // before must also have nothing below it.
  let airborne =
    fill < 0.10 && (previousKind == 0u || (fill < 0.05 && sample_fill(
      particle.position - vec3f(0, 0, 1.4 * params.dx),
    ) < 0.05));

  let kind = select(select(1u, 2u, buried), 0u, airborne);

  if (kind == 0u) {
    // --- Spray: a free flight ---

    // Air drag, linear in the speed. The random factor stands for drop size: fine drops are slowed more than large
    // ones.
    particle.velocity *= 1.0 - (0.9 / (0.35 + hash1(id))) * dt * 0.6 * params.sprayDrag;
    particle.velocity.z -= 9.81 * dt;
    particle.position += particle.velocity * dt;

    // Spray ages slowly, since it usually lands long before. Foam that was torn off lives for a short while only.
    particle.life -= dt * 0.3;
    if (previousKind != 0u) {
      particle.life = min(particle.life, 1.0);
    }
  } else if (kind == 1u) {
    // --- Foam: drifts on the surface ---

    let flow = sample_velocity(particle.position, particle.velocity);

    // Spray that has just landed leaves only a brief speck of foam.
    if (previousKind == 0u) {
      particle.life = min(particle.life, 0.35);
    }

    // Slope of the fill level by central differences. It points into the water.
    let probe = vec2f(0.7 * params.dx, 0);
    let fillGradient =
      vec3f(
        sample_fill(particle.position + probe.xyy) - sample_fill(particle.position - probe.xyy),
        sample_fill(particle.position + probe.yxy) - sample_fill(particle.position - probe.yxy),
        sample_fill(particle.position + probe.yyx) - sample_fill(particle.position - probe.yyx),
      ) / (1.4 * params.dx);
    let gradientLength = length(fillGradient);

    // `drift` collects the water's velocity and all slow forces, as a velocity.
    var drift = flow;

    // Keep it on the surface, where the fill level is 0.45. (0.45 - fill) / slope is the distance to go. Where the
    // slope is small there is no clear surface to hold on to.
    if (gradientLength > 6.0) {
      drift +=
        fillGradient
          / gradientLength
          * clamp((0.45 - fill) / gradientLength, -0.6 * params.dx, 0.6 * params.dx)
          * min(12.0, 1.0 / longDt);
    }

    // Strength of the unresolved eddies, m/s: some always, more in fast water.
    let eddySpeed = 0.040 + 0.065 * min(length(flow), 2.0);

    // Slide down the slope of the foam potential: away from crowds, towards foam nearby.
    let probeStep = 0.005;
    let jitter = vec2f(hash1(id ^ (params.stepIndex * 31u)), hash1(id ^ (params.stepIndex * 57u))) * 2.0 - 1.0;
    var push =
      vec2f(
        pull_at(particle.position.xy + vec2f(probeStep, 0)) - pull_at(particle.position.xy - vec2f(probeStep, 0)),
        pull_at(particle.position.xy + vec2f(0, probeStep)) - pull_at(particle.position.xy - vec2f(0, probeStep)),
      ) / (-2.0 * probeStep);

    // 0 for a lonely speck, 1 inside a raft of foam, which moves as a whole and shields its bubbles.
    let mapCell = min(vec2u(max(particle.position.xy, vec2f(0)) / params.foamMapCell), params.foamMapSize - 1u);
    let held = smooth_ramp(0.10, 0.9, foamLayers[mapCell.y * params.foamMapSize.x + mapCell.x]);

    // At most 0.32 m/s.
    push *= 0.32 / max(length(push), 0.32);

    // Eddies of two sizes, about 4 cm and 1.6 cm. To save time each particle feels only one of them at a time, taking
    // turns, and that one is made stronger to make up for it.
    var curl = vec2f(0);
    if ((((params.stepIndex >> 1u) ^ id) & 1u) == 0u) {
      curl = swirl(particle.position, 24.0, params.time * 1.6) * 2.0;
    } else {
      curl = swirl(particle.position + 3.0, 62.0, params.time * 3.0) * 1.5;
    }

    // Eddies, potential and a random walk. The square root makes the walk independent of the time step: its variance
    // grows by about 1.2e-4 m² per second and axis. Inside a raft eddies and walk are weaker.
    drift +=
      vec3f(
        curl * (eddySpeed * params.foamSpread * (1.0 - 0.6 * held))
          + push
          + jitter * 1.7 * sqrt(1.2e-4 / longDt) * (1.0 - 0.75 * held),
        0.0,
      );

    // Visible bubbles make room for each other, at no more than 0.15 m/s ...
    let bubbleRadius = dome_radius(id, particle.life);
    if (bubbleRadius > 0.0) {
      let away = elbow(particle.position, bubbleRadius) * 10.0;
      drift += vec3f(away * min(1.0, 0.15 / max(length(away), 1e-6)), 0.0);
    }

    // ... and follow the potential more strongly than fine foam does, so they gather in clusters.
    if (bubbleRadius > 0.0) {
      drift += vec3f(push * 0.8 * params.cohesion, 0.0);
    }

    // Move with the water for this step, and by the slow forces for two. Only the water's velocity is kept, because
    // the plain steps in between must not repeat the slow forces.
    particle.velocity = flow;
    particle.position += flow * dt + (drift - flow) * longDt;

    // Foam only dies at the surface: thick foam drains slowly, a thin film tears, loose visible bubbles pop first.
    // The numbers are how much life is used up per second.
    let visible = dome_radius(id, 1.0) > 0.0;
    let ageing = mix(select(1.5, LONE_BUBBLE_AGEING, visible), select(RAFT_AGEING, RAFT_BUBBLE_AGEING, visible), held);
    particle.life -= longDt / params.foamLife * ageing;
  } else {
    // --- Bubble: carried along and rising ---

    // Big bubbles rise fast, fine ones linger as a milky cloud: 0.06 to 0.38 m/s. Few die before they surface.
    particle.velocity =
      sample_velocity(particle.position, particle.velocity) + vec3f(
        0,
        0,
        (0.06 + 0.32 * pow(hash1(id), 2.0)) * params.bubbleRise,
      );

    // Next to rock, slide along it. The grid's velocity can point into the wall there, and the push out of the rock
    // below would then hold bubbles in place: thousands of them used to pile up in single points, which showed as
    // glowing squares in the water.
    if (sample_solid(particle.position) < params.dx) {
      let away = solid_normal(particle.position);
      particle.velocity -= away * min(dot(particle.velocity, away), 0.0);
    }
    particle.position += particle.velocity * dt;

    // Bubbles need room. In a dense cloud they knock each other about, which spreads the cloud: a random walk that
    // gets stronger with the crowd, up to a diffusion of 20 cm² per second.
    let crowd = bubble_crowd(particle.position);
    let random = hash3(i32(id), i32(params.stepIndex), 5);
    let jitter = vec3f(hash1(random), hash1(random + 1u), hash1(random + 2u)) * 2.0 - 1.0;
    particle.position += jitter * 1.7 * sqrt(2.0 * 0.002 * smooth_ramp(3.0, 40.0, crowd) * longDt);

    particle.life -= longDt * 0.12 / params.bubbleLife;
  }

  // --- Rock and walls ---

  // Spray that hits rock is gone. Foam and bubbles are pushed back out, by at most one cell.
  let rockDistance = sample_solid(particle.position);
  if (rockDistance < 0.0) {
    if (kind == 0u) {
      particle.life = -1.0;
    } else {
      particle.position += solid_normal(particle.position) * min(-rockDistance, params.dx);
    }
  }

  // Spread foam out next to steep rock. Flat rock is left out, or foam on a thin sheet of water would be lifted off it.
  if (kind == 1u && WALL_ROOM > 0.0 && rockDistance < WALL_ROOM * params.dx) {
    let away = solid_normal(particle.position);
    let room = WALL_ROOM * params.dx * hash1(id ^ 0x93a7u) * (1.0 - smooth_ramp(0.4, 0.8, away.z));
    particle.position += vec3f(away.xy, 0.0) * clamp(room - max(rockDistance, 0.0), 0.0, 0.25 * params.dx);
  }

  // Whatever leaves the solver box dies.
  if (any(particle.position < vec3f(1.5 * params.dx)) || any(particle.position > DOMAIN - 1.6 * params.dx)) {
    particle.life = -1.0;
  }

  // Store the new kind next to the unchanged id.
  particle.bits = kind | (id << 2u);
  whitewater[index] = particle;
}
