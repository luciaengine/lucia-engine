/*
 * SPH: what rock and the sides of the box do to the water next to them. Needs gather.wgsl for the distance to the rock.
 *
 * Rock holds no particles. Without them the density next to it would come out too low, and water would be squeezed
 * against it. So the missing part is added: the integral of each weight over everything behind a flat wall.
 */

/// Density that a wall at distance q (relative to the reach, 0 to 1) adds. x: density, y: near density. Both are 0.5
/// right at the wall, because half of the surroundings then lie behind it.
fn wall_density(q: f32) -> vec2f {
  let q3 = q * q * q;
  return
    vec2f(
      15.0 * (1.0 / 30.0 - q / 12.0 + q3 * (1.0 / 6.0 - q / 6.0 + q * q / 20.0)),
      30.0 * (1.0 / 60.0 - q / 20.0 + q3 * (1.0 / 6.0 - q / 4.0 + q * q * (0.15 - q / 30.0))),
    );
}

/// How fast these fall with q.
fn wall_slopes(q: f32) -> vec2f {
  let q2 = q * q;
  return
    vec2f(
      15.0 * (1.0 / 12.0 - q2 * (0.5 - q * 2.0 / 3.0 + q2 / 4.0)),
      30.0 * (0.05 - q2 * (0.5 - q + q2 * 0.75 - q2 * q * 0.2)),
    );
}

/// Lowest and highest place a particle can have.
fn box_low() -> vec3f {
  return vec3f(1.05 * params.dx);
}

fn box_high() -> vec3f {
  return DOMAIN - 1.6 * params.dx;
}

/// Distance to the nearest wall in metres: rock, or a side of the box. The box is open at the top.
fn wall_distance(position: vec3f) -> f32 {
  let low = position - box_low();
  let high = box_high() - position;
  return min(sample_solid(position), min(min(low.x, min(low.y, low.z)), min(high.x, high.y)));
}

/// Unit vector away from that wall.
fn wall_normal(position: vec3f) -> vec3f {
  let low = position - box_low();
  let high = box_high() - position;
  let nearest = min(min(low.x, min(low.y, low.z)), min(high.x, high.y));
  if (sample_solid(position) <= nearest) {
    return solid_normal(position);
  }
  if (nearest == low.z) {
    return vec3f(0, 0, 1);
  }
  if (nearest == low.x) {
    return vec3f(1, 0, 0);
  }
  if (nearest == low.y) {
    return vec3f(0, 1, 0);
  }
  return select(vec3f(0, -1, 0), vec3f(-1, 0, 0), nearest == high.x);
}
