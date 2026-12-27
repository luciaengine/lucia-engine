/*
 * Camera, light and sky, shared by all render passes.
 *
 * The first part of the block is written by Renderer.frame() in renderer.ts; the look of the water and the light come
 * from lookBlock() and lightBlock() in settings.ts. The order of the fields must stay in step with those.
 *
 * Each vec3f is followed by an f32 because a vec3f takes up 16 bytes in a uniform buffer. The spare f32 holds a value
 * where there is one to store, and padding otherwise.
 */

struct View {
  // ---- Camera ----

  /// Position of the camera in metres.
  eye: vec3f,
  /// Simulated time in seconds.
  time: f32,
  /// Unit vector the camera looks along.
  forward: vec3f,
  /// Chosen view: 0 Beauty, 1 Clay, 2 Particles, 3 Wetness, 4 Mesh.
  mode: f32,
  /// Unit vector to the right in the picture.
  right: vec3f,
  /// Size of a pixel at a distance of 1 m along the view axis. Times a distance it gives a pixel's size in metres.
  pixelSize: f32,
  /// Unit vector to the top of the picture.
  up: vec3f,
  /// Samples per pixel the rock picture has gathered since the camera came to rest; 0 while it moves.
  samples: f32,
  /// Size of the render targets in pixels.
  resolution: vec2f,
  /// Offset within the pixel for this frame's rock sample, -0.5 to 0.5.
  jitter: vec2f,
  /// Radius of a speck of foam in metres.
  foamRadius: f32,
  /// Factor on the drawn size of droplets.
  dropScale: f32,
  // ---- Comparison divider ----

  /// Where the divider crosses the middle of the picture, in pixels from the left.
  split: f32,
  /// Lean of the divider: horizontal pixels per vertical pixel.
  splitSlope: f32,
  // ---- Camera of the kept rock picture, to find a point of the rock again after the view has moved ----

  prevEye: vec3f,
  /// How many samples the kept picture is taken to be worth.
  history: f32,
  prevForward: vec3f,
  /// Which of the tiles have their turn to be shaded in this frame (see rock.wgsl).
  tilePhase: f32,
  prevRight: vec3f,
  prevUp: vec3f,
  /// How many sets the rock tiles are divided into: 8, or 16 or 32 on slow graphics chips.
  tileTurns: f32,
  // ---- Look of water and foam (panel settings) ----

  /// Light scattered back by the water, red, green and blue.
  scatter: vec3f,
  /// Strength of the fine ripples.
  rippleStrength: f32,
  /// Light absorbed per metre of water, red, green and blue. Red goes first, which is why deep water is teal.
  absorb: vec3f,
  /// Strength of reflections.
  reflectivity: f32,
  /// Colour of foam relative to the default colour.
  foamTint: vec3f,
  /// How opaque foam is.
  foamCover: f32,
  /// What the picked water colour adds to pale things such as thin foam. Zero at the default colour.
  paleTint: vec3f,
  /// Brightness of the bubble clouds under water.
  bubbleBrightness: f32,
  // ---- Light ----

  /// Unit vector towards the sun.
  sunDirection: vec3f,
  /// Colour and strength of direct sunlight.
  sunColor: vec3f,
  /// Light of the sky, relative to the default.
  skyLight: vec3f,
  /// Sunlight that enters the water, relative to the default. A low sun enters at a slant and gives less.
  sunInWater: vec3f,
  /// Warm glow around a low sun. Zero while the sun is high.
  duskGlow: vec3f,
}

/// Camera, look and light of this frame.
@group(1) @binding(0) var<uniform> view: View;
/// Linear filtering, clamped at the edges. Used for all filtered lookups.
@group(1) @binding(1) var linearSampler: sampler;

// ---- Camera --------------------------------------------------------------------------------------------------------

/// View mode at a pixel. Left of the divider it is always Beauty, right of it the chosen mode. The divider leans, so
/// its position depends on the height in the picture.
fn view_mode_at(pixel: vec2f) -> f32 {
  return select(view.mode, 0.0, pixel.x < view.split + (0.5 * view.resolution.y - pixel.y) * view.splitSlope);
}

/// Unit direction from the eye through a pixel. Pixel coordinates grow downwards, hence the minus for the up vector.
fn pixel_ray(pixel: vec2f) -> vec3f {
  let offset = (pixel - view.resolution * 0.5) * view.pixelSize;
  return normalize(view.forward + view.right * offset.x - view.up * offset.y);
}

/// The opposite of pixel_ray: where a point in space lands in the picture. xy is the pixel position, z the depth
/// along the view axis in metres. Points behind the camera have a depth below zero, so callers must check it.
fn project_point(p: vec3f) -> vec3f {
  let fromEye = p - view.eye;
  let depth = dot(fromEye, view.forward);
  return
    vec3f(
      vec2f(dot(fromEye, view.right), -dot(fromEye, view.up)) / (depth * view.pixelSize) + view.resolution * 0.5,
      depth,
    );
}

// ---- Sky and surrounding light -------------------------------------------------------------------------------------

/// Colour of the sky in direction d, as seen in reflections: a blue gradient with a soft layer of cloud and a wide
/// glow around the sun. The sun itself is not in it; its glints are computed from the sun direction. Tuned by eye.
fn sky_color(d: vec3f) -> vec3f {
  let height = max(d.z, 0.0);

  // Pale at the horizon, deeper blue overhead.
  let base = mix(vec3f(0.42, 0.52, 0.62), vec3f(0.13, 0.22, 0.36), smooth_ramp(0.0, 0.7, height));

  // Clouds lie in a flat layer: dividing by the height makes them smaller and closer together towards the horizon.
  let cloud = smooth_ramp(-0.12, 0.38, fbm(vec3f(d.xy / (height + 0.25), 0.0) * 1.3 + 4.0, 3));

  let towardsSun = max(dot(d, view.sunDirection), 0.0);
  let light =
    mix(base, vec3f(0.86, 0.90, 0.95), 0.75 * cloud) + vec3f(1.0, 0.92, 0.8)
      * (0.5 * pow(towardsSun, 24.0))
      * view.sunInWater;

  // Below the horizon there is dark sea and rock instead of sky, so rays that point down see less and less light.
  return
    (light * view.skyLight + view.duskGlow * (pow(towardsSun, 5.0) * exp(-4.0 * height))) * select(
      1.0,
      max(1.0 + d.z * 3.0, 0.12),
      d.z < 0.0,
    );
}

/// Haze that sky and distant sea both fade into, so the horizon has no seam. A little warmer on the side of the sun.
fn haze_color(d: vec3f) -> vec3f {
  let sunSide = 0.5 + 0.5 * dot(normalize(d.xy + 1e-5), normalize(view.sunDirection.xy));
  return
    mix(vec3f(0.52, 0.60, 0.67), vec3f(0.66, 0.70, 0.73), sunSide) * view.skyLight + view.duskGlow * (sunSide
      * sunSide
      * sunSide
      * 0.7);
}

/// What the camera sees where a ray hits nothing: haze at the horizon that opens into the sky above it.
fn backdrop(d: vec3f) -> vec3f {
  return mix(haze_color(d), sky_color(vec3f(d.xy, max(d.z, 0.0))), smooth_ramp(0.0, 0.22, d.z));
}

/// Light that reaches a surface with normal n from everywhere but the sun: blue from the sky above, dim and grey from
/// below.
fn ambient_light(n: vec3f) -> vec3f {
  return view.skyLight * mix(vec3f(0.10, 0.12, 0.13), vec3f(0.44, 0.51, 0.60), 0.5 + 0.5 * n.z);
}

// ---- Reflection models ---------------------------------------------------------------------------------------------

/// Highlight of a rough surface: the GGX (Trowbridge-Reitz) distribution with Schlick's form of the Smith shadowing
/// term, already multiplied by the cosine between normal and light. Fresnel reflectance is left to the caller.
/// n: normal; v: towards the viewer; l: towards the light; alpha: roughness, small is glossy.
fn ggx(n: vec3f, v: vec3f, l: vec3f, alpha: f32) -> f32 {
  // The half vector: a microfacet that mirrors the light towards the viewer must face this way.
  let h = normalize(v + l);
  let nDotH = max(dot(n, h), 0.0);
  let nDotL = max(dot(n, l), 0.0);
  let nDotV = max(dot(n, v), 0.02);

  // Share of facets that face along h: alpha^2 / (pi * d^2).
  let alpha2 = alpha * alpha;
  let d = nDotH * nDotH * (alpha2 - 1.0) + 1.0;

  // Facets that hide each other from the light or from the viewer.
  let k = alpha * 0.5;
  return alpha2 / (3.1416 * d * d) * nDotL / (4.0 * (nDotL * (1.0 - k) + k) * (nDotV * (1.0 - k) + k));
}

/// Schlick's approximation of Fresnel reflectance: f0 when looking straight at the surface, 1 at a grazing angle,
/// with (1 - cosine)^5 in between. Water has an f0 of about 0.02.
fn schlick(cosine: f32, f0: f32) -> f32 {
  let x = 1.0 - clamp(cosine, 0.0, 1.0);
  let x2 = x * x;
  return f0 + (1.0 - f0) * x2 * x2 * x;
}

// ---- Rays and boxes ------------------------------------------------------------------------------------------------

/// Where a ray enters (x) and leaves (y) an axis-aligned box, as distances along the ray. It misses if x > y.
/// Slab method: intersect with the two planes of each axis; the ray is inside while it is between all three pairs.
/// invDir is 1 / direction, see safe_inverse.
fn ray_box(origin: vec3f, invDir: vec3f, boxMin: vec3f, boxMax: vec3f) -> vec2f {
  let toMin = (boxMin - origin) * invDir;
  let toMax = (boxMax - origin) * invDir;
  let nearest = min(toMin, toMax);
  let farthest = max(toMin, toMax);
  return vec2f(max(nearest.x, max(nearest.y, nearest.z)), min(farthest.x, min(farthest.y, farthest.z)));
}

/// 1 / d per component, with components close to zero replaced by a tiny number, so nothing becomes infinite.
fn safe_inverse(d: vec3f) -> vec3f {
  return 1.0 / select(d, vec3f(1e-6), abs(d) < vec3f(1e-6));
}

/// Brightness of a plain grey surface, for the clay view: a little light from above and a lamp from the side.
fn clay_light(n: vec3f) -> f32 {
  return 0.50 + 0.22 * n.z + 0.62 * max(dot(n, normalize(vec3f(-0.55, -0.25, 0.80))), 0.0);
}
