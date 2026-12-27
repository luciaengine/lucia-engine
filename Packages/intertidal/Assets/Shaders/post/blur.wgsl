/*
 * Two small image filters, used for the wide foam map and for bloom.
 *
 * `down` shrinks a picture to a quarter of its width and height. `main` blurs the small picture, first across and
 * then down. Blurring small pictures is cheap, and the result is smooth enough to be scaled up again without anyone
 * noticing.
 *
 * Where it runs: after the foam pass on the foam map, and after the shading on the finished picture for bloom.
 * render/renderer.ts builds one pipeline per use and sets the two switches below.
 */

/// Direction of the blur: 0 across, 1 down. A 2D Gaussian equals two 1D ones, which needs 9 + 9 instead of 81
/// samples.
override AXIS: u32 = 0u;

/// Keep only what is brighter than 1. Set for bloom, where nothing but highlights should glow.
override BRIGHT: bool = false;

/// The picture to filter.
@group(0) @binding(0) var src: texture_2d<f32>;

/// Bilinear sampler that clamps at the edges.
@group(0) @binding(1) var linearSampler: sampler;

/// A Gaussian blur over 9 pixels along one axis.
@fragment
fn main(@builtin(position) fragCoord: vec4f) -> @location(0) vec4f {
  // One pixel of the source along the chosen axis, in texture coordinates.
  let sourceSize = vec2f(textureDimensions(src));
  let pixelStep = select(vec2f(0, 1), vec2f(1, 0), AXIS == 0u) / sourceSize;

  var sum = vec4f(0);
  var totalWeight = 0.0;
  for (var i = -4; i <= 4; i++) {
    // exp(-i^2 / (2 sigma^2)) with 2 sigma^2 = 7, so sigma is about 1.9 pixels.
    let weight = exp(-f32(i * i) / 7.0);
    sum += textureSampleLevel(src, linearSampler, fragCoord.xy / sourceSize + pixelStep * f32(i), 0.0) * weight;
    totalWeight += weight;
  }
  return sum / totalWeight;
}

/// Averages 4 x 4 source pixels into one, and optionally keeps only their highlights.
///
/// Each of the four lookups lies exactly between four pixels, so the sampler averages those, and all 16 count
/// equally.
@fragment
fn down(@builtin(position) fragCoord: vec4f) -> @location(0) vec4f {
  let sourceSize = vec2f(textureDimensions(src));
  var sum = vec4f(0);
  for (var i = 0; i < 4; i++) {
    let average =
      textureSampleLevel(
        src,
        linearSampler,
        (fragCoord.xy * 4.0 - 2.0 + vec2f(f32(i & 1), f32(i >> 1)) * 2.0 + 1.0) / sourceSize,
        0.0,
      );
    sum += select(average, max(average - 1.0, vec4f(0)), BRIGHT);
  }
  return sum * 0.25;
}
