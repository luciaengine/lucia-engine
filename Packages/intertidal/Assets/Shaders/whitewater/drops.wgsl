/*
 * Draws droplets in the air: spray, and water particles that have come clear of the surface.
 *
 * Drops are stretched along their motion, as in a photo with a short exposure. The shape is a capsule: a line with
 * round ends. A drop thinner than a pixel is drawn one pixel wide and fainter, or it would flicker.
 *
 * When:   while rendering, on top of the shaded picture and before bloom and tone mapping. Blended by alpha.
 * Input:  dropList (compact.wgsl), depthTexture. `view` and its helpers come from view.wgsl.
 */

/// Droplets, one per instance.
@group(0) @binding(0) var<storage, read> dropList: array<Drop>;
/// Distance along each pixel's ray to the first visible surface, metres.
@group(0) @binding(1) var depthTexture: texture_2d<f32>;

/// What the vertex shader hands to the fragment shader.
struct VertexOut {
  @builtin(position) position: vec4f, // clip space; in the fragment shader the pixel position
  @location(0) offset: vec2f, // pixels from the centre: x along the motion, y across it
  @location(1) @interpolate(flat) axis: vec2f, // direction of motion on the screen
  @location(2) @interpolate(flat) shape: vec4f, // radius and half the streak in pixels, view depth in m, speed in m/s
  @location(3) @interpolate(flat) id: u32, // random number
  @location(4) @interpolate(flat) dim: f32, // below 1 for drops thinner than a pixel, which are fainter instead
}

/// One corner of the rectangle around a streak.
@vertex
fn vs(@builtin(vertex_index) vertex: u32, @builtin(instance_index) instance: u32) -> VertexOut {
  let drop = dropList[instance];
  let projected = project_point(drop.position); // pixel position, view depth
  let pixelsPerMetre = 1.0 / (projected.z * view.pixelSize);

  // True radius in pixels, varied once more by the drop's random number; what is drawn is at least half a pixel.
  let random = hash1(drop.id ^ 77u);
  let trueRadius = drop.radius * view.dropScale * pixelsPerMetre * (0.45 + 0.75 * random * random);
  let radius = max(trueRadius, 0.5);

  // Way on the screen during an exposure of 1.4 ms (simulated time). A resting drop needs some direction too.
  let motion = vec2f(dot(drop.velocity, view.right), -dot(drop.velocity, view.up)) * 0.0014 * pixelsPerMetre;
  let streak = length(motion);
  let axis = select(vec2f(1, 0), motion / streak, streak > 1e-3);
  let halfStreak = streak * 0.5;

  // Corner of the rectangle, with a margin of one pixel for the soft edge.
  let uv = vec2f(f32(vertex & 1u), f32(vertex >> 1u)) * 2.0 - 1.0;
  let offset = uv * vec2f(radius + halfStreak + 1.0, radius + 1.0);

  var out: VertexOut;
  out.offset = offset;
  out.axis = axis;
  out.shape = vec4f(radius, halfStreak, projected.z, length(drop.velocity));
  out.dim = min(trueRadius * 2.0, 1.0);
  out.id = drop.id;

  // Turn the corner into the direction of motion, and convert pixels to clip space.
  out.position =
    vec4f(
      (projected.xy + axis * offset.x + vec2f(-axis.y, axis.x) * offset.y) / view.resolution * vec2f(2, -2) + vec2f(
        -1,
        1,
      ),
      0.5,
      1,
    );

  // Behind or too close to the camera: move it out of the picture.
  if (projected.z < 0.1) {
    out.position = vec4f(2, 2, 2, 1);
  }
  return out;
}

/// Shade one pixel of a droplet.
@fragment
fn fs(in: VertexOut) -> @location(0) vec4f {
  let radius = in.shape.x;
  let halfStreak = in.shape.y;

  // Motion blur: the share of the exposure for which the moving drop covers this pixel. `halfWidth` is half the
  // length of the drop's circle at this pixel's height, `halfExposure` half the way the centre travels.
  let halfWidth = sqrt(max((radius + 0.4) * (radius + 0.4) - in.offset.y * in.offset.y, 0.0));
  let halfExposure = max(halfStreak, 0.5);
  let blur =
    clamp(
      (min(in.offset.x + halfWidth, halfExposure) - max(in.offset.x - halfWidth, -halfExposure)) / (2.0 * halfExposure),
      0.0,
      1.0,
    );

  // Distance to the line in the middle of the capsule gives the shape, with an edge one pixel soft.
  let toAxis = vec2f(in.offset.x - clamp(in.offset.x, -halfStreak, halfStreak), in.offset.y);
  let coverage = clamp(radius - length(toAxis) + 0.5, 0.0, 1.0);

  // Hidden behind water or rock. The depth texture holds distance along the ray, which is turned into view depth
  // first.
  let rayDir = pixel_ray(in.position.xy);
  if
    (coverage <= 0.0 || in.shape.z > textureLoad(depthTexture, vec2i(in.position.xy), 0).r * dot(
      rayDir,
      view.forward,
    ) + 0.002)
  {
    discard;
  }

  // Over the last 8 mm it melts into the water it falls on, instead of being cut off.
  let touch =
    0.25 + 0.75 * smooth_ramp(
      -0.001,
      0.008,
      textureLoad(depthTexture, vec2i(in.position.xy), 0).r * dot(rayDir, view.forward) - in.shape.z,
    );

  // Normal of a round drop: `local` is the position on its disc, `facing` how much it points at the camera.
  let local = toAxis / radius;
  let facing = sqrt(max(1.0 - dot(local, local), 0.0));
  let onScreen = in.axis * local.x + vec2f(-in.axis.y, in.axis.x) * local.y;
  let n = normalize(view.right * onScreen.x - view.up * onScreen.y - view.forward * facing);

  // Wetness and Mesh show no droplets.
  let mode = view_mode_at(in.position.xy);
  if (mode >= 3.0) {
    discard;
  }

  // Clay: plain grey with one lamp from the upper left, like the rest of that view.
  if (mode == 1.0) {
    return vec4f(vec3f(0.62 * clay_light(n)), coverage);
  }

  // Particles: orange when slow, pale yellow from 3 m/s on.
  if (mode == 2.0) {
    return
      vec4f(
        mix(vec3f(1.0, 0.30, 0.04), vec3f(1.0, 0.92, 0.55), clamp(in.shape.w / 3.0, 0.0, 1.0)) * (0.35 + 0.65 * facing),
        coverage,
      );
  }

  // Beauty. A drop is a tiny lens that shows the scene upside down, so its lower side is bright with sky.
  let skyShare = smooth_ramp(-0.2, 0.9, -n.z);

  // A few drops are much brighter than the rest, and very few flash in the sun.
  let sparkle = hash1(in.id ^ 9u);
  let glint = min(ggx(n, -rayDir, view.sunDirection, 0.2) * 0.10 + 0.05 * pow(hash1(in.id ^ 5u), 6.0), 1.5);

  // Light passing through, the sun's highlight, and sky mirrored at the rim. The first part differs from drop to
  // drop: all alike and bright, they would look like confetti.
  let color =
    vec3f(0.67, 0.76, 0.82)
      * (0.38 + 0.45 * skyShare * skyShare + 0.65 * sparkle * sparkle * sparkle)
      * (0.4 * view.skyLight + 0.6 * view.sunInWater)
      + view.sunColor * glint
      + vec3f(0.5, 0.58, 0.66) * schlick(facing, 0.03) * 0.25 * view.skyLight;

  // The middle of a drop is clearer than its rim.
  return vec4f(color, coverage * blur * in.dim * touch * (0.68 - 0.25 * facing));
}
