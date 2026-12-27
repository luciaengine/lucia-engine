/*
 * Draws the bubbles that are large enough to see, as real spheres resting on the water.
 *
 * The water in front hides the part below the waterline, and the depth buffer sorts out neighbours, so what is left
 * are packed caps. A complete ball on the surface would look wrong.
 *
 * When:   while rendering, after the water and foam passes and before shading.
 * Input:  whitewater through domeList (compact.wgsl), depthTexture. `view` and its helpers come from view.wgsl.
 * Output: one texture for shade.wgsl. xyz: normal of the bubble. w: two numbers in one. The whole part is the
 *         bubble's diameter in pixels plus one, the fraction is how milky it is. w = 0 means no bubble.
 */

/// All whitewater particles.
@group(0) @binding(1) var<storage, read> whitewater: array<Whitewater>;
/// Indices of the visible bubbles, one per instance.
@group(0) @binding(2) var<storage, read> domeList: array<u32>;
/// Distance along each pixel's ray to the first visible surface, metres.
@group(0) @binding(3) var depthTexture: texture_2d<f32>;

/// What the vertex shader hands to the fragment shader.
struct VertexOut {
  @builtin(position) position: vec4f, // clip space; in the fragment shader the pixel position
  @location(0) @interpolate(flat) sphere: vec4f, // centre of the ball seen from the eye, and its radius in w; metres
  @location(1) @interpolate(flat) milkiness: f32, // 0 a clear bubble, 1 a white one
}

/// One corner of the square that covers a bubble. It also seats the bubble on the drawn surface.
@vertex
fn vs(@builtin(vertex_index) vertex: u32, @builtin(instance_index) instance: u32) -> VertexOut {
  // Start outside the picture. Returning early then draws nothing.
  var out: VertexOut;
  out.position = vec4f(2, 2, 2, 1);

  let particle = whitewater[domeList[instance]];
  var radius = dome_radius(particle.bits >> 2u, particle.life);
  let projected = project_point(particle.position); // pixel position, view depth
  if (projected.z < 0.1 || any(projected.xy < vec2f(0)) || any(projected.xy >= view.resolution)) {
    return out;
  }

  // Seat it on the surface that is drawn, which the particle itself only follows to within a cell or so.
  let rayDir = pixel_ray(projected.xy);
  let surfaceDistance = textureLoad(depthTexture, vec2i(projected.xy), 0).r;
  let surfacePoint = view.eye + rayDir * surfaceDistance;

  // Shrink it to nothing where the drawn surface is far from the particle: then something else is in front of it.
  radius *=
    (1.0 - smooth_ramp(
      0.6 * params.dx,
      1.8 * params.dx,
      abs(surfacePoint.z - particle.position.z),
    )) * (1.0 - smooth_ramp(0.03, 0.06, distance(surfacePoint, particle.position)));

  // Too small to be more than a dot. The foam speck of the same particle covers that case.
  let radiusPixels = radius / (projected.z * view.pixelSize);
  if (radiusPixels < 0.7) {
    return out;
  }

  // Slope of the water around it: two surface points next to the bubble, to the right and below on the screen.
  let probe = vec2f(max(radiusPixels, 2.0), 0);
  let lastPixel = vec2f(view.resolution) - 1.0;
  let pixelRight = clamp(projected.xy + probe.xy, vec2f(0), lastPixel);
  let pixelBelow = clamp(projected.xy + probe.yx, vec2f(0), lastPixel);
  let edgeRight = pixel_ray(pixelRight) * textureLoad(depthTexture, vec2i(pixelRight), 0).r - rayDir * surfaceDistance;
  let edgeBelow = pixel_ray(pixelBelow) * textureLoad(depthTexture, vec2i(pixelBelow), 0).r - rayDir * surfaceDistance;

  // Their cross product is the normal, turned towards the eye. If one of the points lies on another surface further
  // back, the slope would be nonsense, and straight up is used instead.
  var up = vec3f(0, 0, 1);
  if (max(length(edgeRight), length(edgeBelow)) < 6.0 * radius) {
    let normal = cross(edgeRight, edgeBelow);
    up = normalize(normal * -sign(dot(normal, rayDir)) + 1e-12);
  }

  // Sink the ball a little into the water, along that slope.
  let centre = surfacePoint - up * (0.22 * radius);
  let projectedCentre = project_point(centre);

  let uv = vec2f(f32(vertex & 1u), f32(vertex >> 1u)) * 2.0 - 1.0;
  out.sphere = vec4f(centre - view.eye, radius);
  out.milkiness = hash1((particle.bits >> 2u) ^ 0x77a1u);

  // The square is a little larger than the ball: perspective stretches a sphere, and its edge must not be cut.
  out.position =
    vec4f(
      (projectedCentre.xy + uv * (radiusPixels * 1.08 + 1.0)) / view.resolution * vec2f(2, -2) + vec2f(-1, 1),
      0.5,
      1.0,
    );
  return out;
}

/// Results of the fragment shader.
struct Out {
  @location(0) n: vec4f, // normal; diameter and milkiness (see top)
  @builtin(frag_depth) z: f32, // depth, so that the nearer of two bubbles wins
}

/// Exact intersection of the pixel's ray with the sphere.
@fragment
fn fs(in: VertexOut) -> Out {
  let rayDir = pixel_ray(in.position.xy);
  let centre = in.sphere.xyz;
  let radius = in.sphere.w;

  // `along` is the distance on the ray to the point nearest the centre. By Pythagoras, `halfChordSquared` is how far
  // the surface is from there, squared. Below zero the ray misses.
  let along = dot(centre, rayDir);
  let halfChordSquared = radius * radius - (dot(centre, centre) - along * along);
  if (halfChordSquared <= 0.0) {
    discard;
  }
  let hitDistance = along - sqrt(halfChordSquared);

  // Hidden below the waterline, or behind a wave or rock.
  let surfaceDistance = textureLoad(depthTexture, vec2i(in.position.xy), 0).r;
  if (hitDistance > surfaceDistance) {
    discard;
  }

  // The fraction stays below 1 (0.9 at most), so it cannot spill into the whole part. Depth is scaled to 60 m.
  return
    Out(
      vec4f(
        (rayDir * hitDistance - centre) / radius,
        1.0 + floor(min(2.0 * radius / (hitDistance * view.pixelSize), 100.0)) + 0.9 * in.milkiness,
      ),
      hitDistance / 60.0,
    );
}
