/*
 * The last pass of a frame: turns the picture from linear light into what the screen shows.
 *
 * In order: tone mapping, edge smoothing, sharpening of foam, bloom, darker corners, and a little noise against
 * banding. It runs at the size of the canvas and scales the picture up if it was drawn at a lower resolution.
 *
 * Tone mapping, sharpening and bloom belong to the Beauty view. The other views show plain colours, so they skip
 * them. With the comparison split, both kinds of pixels occur in one picture.
 */

/// The shaded picture in linear light, without an upper limit. Alpha holds how much foam covers the pixel.
@group(0) @binding(0) var hdr: texture_2d<f32>;

/// Highlights of the picture, blurred, at a quarter of the size (see blur.wgsl).
@group(0) @binding(1) var bloom: texture_2d<f32>;

/// Bilinear sampler that clamps at the edges.
@group(0) @binding(2) var linearSampler: sampler;

/// Settings of this pass, written every frame by render/renderer.ts.
struct Post {
  /// Size of the canvas in pixels.
  resolution: vec2f,
  /// The chosen view: 0 Beauty, 1 Clay, 2 Particles, 3 Wetness, 4 Mesh.
  mode: f32,
  /// Where the comparison line crosses the middle of the picture, from 0 (left edge) to 1 (right edge).
  split: f32,
  /// Lean of that line: how far it moves sideways per unit of height.
  slope: f32,
}

/// Settings of this pass.
@group(0) @binding(3) var<uniform> post: Post;

/// Whether a point of the picture shows Beauty: everywhere in that view, else left of the comparison line.
fn beauty(uv: vec2f) -> bool {
  return post.mode == 0.0 || uv.x < post.split + (0.5 - uv.y) * post.slope * post.resolution.y / post.resolution.x;
}

/// Converts linear light to screen values from 0 to 1.
///
/// Beauty first goes through a film-like curve that rolls highlights off softly instead of cutting them. It is the
/// known fit to the ACES curve by Krzysztof Narkowicz. The power of 1 / 2.2 then approximates the screen's gamma.
fn tone(linearColor: vec3f, uv: vec2f) -> vec3f {
  var color = linearColor;
  if (beauty(uv)) {
    color *= 1.02;
    color = (color * (2.51 * color + 0.03)) / (color * (2.43 * color + 0.59) + 0.14);
  }
  return pow(clamp(color, vec3f(0), vec3f(1)), vec3f(1.0 / 2.2));
}

/// The picture at a point, as screen values. Smoothing works on these, because edges matter as the eye sees them.
fn screen_color(uv: vec2f) -> vec3f {
  return tone(textureSampleLevel(hdr, linearSampler, uv, 0.0).rgb, uv);
}

/// How much foam covers a point, 0 outside of Beauty. Foam is all small edges: there the smoothing is eased off, and
/// the detail that scaling up softens is brought back.
fn foam_at(uv: vec2f) -> f32 {
  return select(0.0, textureSampleLevel(hdr, linearSampler, uv, 0.0).a, beauty(uv));
}

/// Brightness of a colour as the eye weighs it (the luma weights of BT.601).
fn luminance(color: vec3f) -> f32 {
  return dot(color, vec3f(0.299, 0.587, 0.114));
}

/// One pixel of the final picture.
@fragment
fn main(@builtin(position) fragCoord: vec4f) -> @location(0) vec4f {
  let uv = fragCoord.xy / post.resolution;

  // One pixel of the picture as drawn, which may be larger than a pixel of the canvas.
  let texel = 1.0 / vec2f(textureDimensions(hdr));
  let center = screen_color(uv);

  // Edge smoothing with a compact form of FXAA. Compare the brightness of the pixel and its four diagonal neighbours.
  let lumaTopLeft = luminance(screen_color(uv + texel * vec2f(-1, -1)));
  let lumaTopRight = luminance(screen_color(uv + texel * vec2f(1, -1)));
  let lumaBottomLeft = luminance(screen_color(uv + texel * vec2f(-1, 1)));
  let lumaBottomRight = luminance(screen_color(uv + texel * vec2f(1, 1)));
  let lumaCenter = luminance(center);
  let darkest = min(lumaCenter, min(min(lumaTopLeft, lumaTopRight), min(lumaBottomLeft, lumaBottomRight)));
  let brightest = max(lumaCenter, max(max(lumaTopLeft, lumaTopRight), max(lumaBottomLeft, lumaBottomRight)));

  // Only where the contrast is high enough to show as a jagged edge.
  var color = center;
  if (brightest - darkest > max(0.04, brightest * 0.12)) {
    // Direction along the edge: at right angles to the change in brightness. Up to 6 pixels long.
    var edgeDirection =
      vec2f(
        -((lumaTopLeft + lumaTopRight) - (lumaBottomLeft + lumaBottomRight)),
        (lumaTopLeft + lumaBottomLeft) - (lumaTopRight + lumaBottomRight),
      );
    edgeDirection =
      clamp(edgeDirection / (min(abs(edgeDirection.x), abs(edgeDirection.y)) + 0.03), vec2f(-6), vec2f(6)) * texel;

    // Average along the edge: a short stretch with two samples, and a longer one with four.
    let shortBlur =
      0.5 * (screen_color(uv + edgeDirection * (1.0 / 3.0 - 0.5)) + screen_color(
        uv + edgeDirection * (2.0 / 3.0 - 0.5),
      ));
    let longBlur =
      shortBlur * 0.5 + 0.25 * (screen_color(uv - edgeDirection * 0.5) + screen_color(uv + edgeDirection * 0.5));

    // If the long one leaves the range of the neighbours, it has reached something else. Then use the short one.
    let lumaLong = luminance(longBlur);
    color = mix(center, select(longBlur, shortBlur, lumaLong < darkest || lumaLong > brightest), 0.8);
  }

  // Foam: take back part of the smoothing, and add the difference to the surroundings, which sharpens.
  let foam = foam_at(uv);
  if (foam > 0.0) {
    let surroundings =
      0.25 * (screen_color(uv + texel * vec2f(-0.8, 0))
        + screen_color(uv + texel * vec2f(0.8, 0))
        + screen_color(uv + texel * vec2f(0, -0.8))
        + screen_color(uv + texel * vec2f(0, 0.8)));

    // 0 at full resolution, 1 when scaled up from 75 % or less.
    let upscaling = clamp((post.resolution.x * texel.x - 1.0) * 3.0, 0.0, 1.0);
    color =
      clamp(
        mix(color, center, 0.45 * foam * upscaling) + (center - surroundings) * (mix(0.35, 1.0, upscaling) * foam),
        vec3f(0),
        vec3f(1),
      );
  }

  // Bloom: a faint glow around highlights. The "screen" formula brightens without ever going above 1.
  if (beauty(uv)) {
    color = 1.0 - (1.0 - color) * (1.0 - min(textureSampleLevel(bloom, linearSampler, uv, 0.0).rgb * 0.12, vec3f(1)));
  }

  // Vignette: darken towards the corners, by 14 % at most.
  let fromCenter = uv - 0.5;
  color *= 1.0 - 0.28 * dot(fromCenter, fromCenter);

  // Dither: random noise of half a brightness step either way, which hides bands in smooth gradients on 8-bit
  // screens.
  let dither = fract(sin(dot(fragCoord.xy, vec2f(12.9898, 78.233))) * 43758.5453) - 0.5;
  return vec4f(color + dither / 255.0, 1);
}
