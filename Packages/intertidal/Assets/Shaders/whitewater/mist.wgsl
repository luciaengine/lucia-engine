/*
 * Draws the fine spray (drift.wgsl): every droplet as a faint streak, about one pixel wide, along its path.
 *
 * There is no haze between the droplets on purpose. Soft puffs of mist were tried, and at this scale they look like
 * smoke or steam.
 *
 * When:   while rendering, after the picture is shaded and before the larger droplets (drops.wgsl).
 * Input:  mist, depthTexture. The result is premultiplied by alpha.
 */

/// The pool of fine droplets, one per instance.
@group(0) @binding(0) var<storage, read> mist: array<Mist>;
/// Distance along each pixel's ray to the first visible surface, metres.
@group(0) @binding(1) var depthTexture: texture_2d<f32>;

/// What the vertex shader hands to the fragment shader.
struct VertexOut {
  @builtin(position) position: vec4f, // clip space; in the fragment shader the pixel position
  @location(0) offset: vec2f, // position on the streak: -1 to 1 along it and across it
  @location(1) @interpolate(flat) depth: f32, // view depth, metres
  @location(2) @interpolate(flat) alpha: f32, // opacity in the middle
}

/// One corner of the rectangle around a streak.
@vertex
fn vs(@builtin(vertex_index) vertex: u32, @builtin(instance_index) instance: u32) -> VertexOut {
  var out: VertexOut;
  let drop = mist[instance];
  let projected = project_point(drop.position); // pixel position, view depth

  // Free slot, or too close to the camera: leave it out of the picture.
  if (drop.life <= 0.0 || projected.z < 0.15) {
    out.position = vec4f(2, 2, 2, 1);
    return out;
  }

  // True radius in pixels, with a margin for the soft edge.
  let pixelsPerMetre = 1.0 / (projected.z * view.pixelSize);
  let diameter = droplet_diameter(drop.id);
  let radius = diameter * 0.0005 * view.dropScale * pixelsPerMetre + 0.7;

  // Half the way on the screen during an exposure of 1.8 ms (simulated time).
  let path = vec2f(dot(drop.velocity, view.right), -dot(drop.velocity, view.up)) * 0.0009 * pixelsPerMetre;
  let stretch = length(path);
  let axis = select(vec2f(1, 0), path / stretch, stretch > 1e-3);

  let uv = vec2f(f32(vertex & 1u), f32(vertex >> 1u)) * 2.0 - 1.0;
  let shift = axis * uv.x * (radius + stretch) + vec2f(-axis.y, axis.x) * uv.y * radius;
  out.position = vec4f((projected.xy + shift) / view.resolution * vec2f(2, -2) + vec2f(-1, 1), 0.5, 1);
  out.offset = uv;
  out.depth = projected.z;

  // Larger droplets show more. Old ones fade out.
  out.alpha = min(0.08 + 0.40 * diameter, 0.5) * smooth_ramp(0.0, 0.25, drop.life);
  return out;
}

/// Shade one pixel of a streak.
@fragment
fn fs(in: VertexOut) -> @location(0) vec4f {
  let rayDir = pixel_ray(in.position.xy);
  let mode = view_mode_at(in.position.xy);

  // Hidden behind water or rock. Wetness and Mesh show no droplets.
  if (mode >= 3.0 || in.depth > textureLoad(depthTexture, vec2i(in.position.xy), 0).r * dot(rayDir, view.forward)) {
    discard;
  }
  let coverage = clamp(1.3 - dot(in.offset, in.offset) * 1.3, 0.0, 1.0);

  // Particles: orange, like the larger spray. Clay: plain grey.
  if (mode == 2.0) {
    return vec4f(vec3f(1.0, 0.55, 0.18), 1.0) * (0.65 * coverage);
  }
  if (mode == 1.0) {
    return vec4f(vec3f(0.62), 1.0) * (in.alpha * coverage);
  }

  // Beauty. Droplets scatter light mostly forward, so they glow when they are between the camera and the sun: a
  // Henyey-Greenstein phase function, on top of light from the sky.
  let g = 0.7;
  let forward = (1.0 - g * g) / pow(1.0 + g * g - 2.0 * g * dot(rayDir, view.sunDirection), 1.5);
  let color = vec3f(0.72, 0.85, 0.94) * (0.55 * view.skyLight + (0.40 + 0.20 * min(forward, 4.0)) * view.sunInWater);
  return vec4f(color, 1.0) * (in.alpha * coverage);
}
