/*
 * Vertex stage of every pass that covers the whole picture. gpu.ts adds it to shaders without a vertex stage of their
 * own.
 */

/// One triangle that is larger than the screen, from (-1, -1) to (3, -1) and (-1, 3) in clip space. It needs no
/// vertex buffer, and unlike two triangles it has no diagonal along which pixels would be shaded twice.
@vertex
fn vs(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f {
  return vec4f(f32((i << 1u) & 2u) * 2.0 - 1.0, f32(i & 2u) * 2.0 - 1.0, 0, 1);
}
