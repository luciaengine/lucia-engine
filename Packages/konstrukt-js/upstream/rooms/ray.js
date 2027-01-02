// The same expressions run on TSL nodes and on numbers in the box tests.
// dx/dy are screen derivatives, with position measured in view-space metres.
// Invert the UV Jacobian *before* normalising. Its columns contain the two
// different pane dimensions, including any instance and parent transforms.
export function paneFrame({ sub, mul, div, abs, max, sign, length, normalize, cross, dot }, dx, dy, du, dv) {
  const det = sub(mul(du.x, dv.y), mul(du.y, dv.x))
  const inverse = div(sign(det), max(abs(det), 1e-16))
  const x = mul(sub(mul(dx, dv.y), mul(dy, du.y)), inverse)
  const y = mul(sub(mul(dy, du.x), mul(dx, dv.x)), inverse)
  // Use the dual basis for projection. A rotated pane under non-uniform
  // parent scale (or a sloping sill) need not have perpendicular axes.
  const right = normalize(x), up = normalize(y), n = cross(right, up)
  const dual = mul(n, div(1, max(dot(n, n), 1e-10)))
  return { right: cross(up, dual), up: cross(dual, right), normal: normalize(n), width: length(x), height: length(y) }
}

// Coordinates in the room start at the centre of the sill. +z goes inside.
// The ray starts on the open front face, so only three exit distances compete.
// Use depth as the parameter so the two cutouts can use exactly the same ray.
export function roomRay({ abs, add, div, dot, max, min, mul, step, sub }, frame, view, uv, width, sill, height, depth) {
  const forward = max(abs(dot(frame.normal, view)), 1e-6)
  const sx = div(mul(dot(frame.right, view), -1), forward)
  const sy = div(mul(dot(frame.up, view), -1), forward)
  const x = mul(sub(uv.x, .5), frame.width), y = add(mul(uv.y, frame.height), sill)
  const exit = (a, slope, span) => div(abs(sub(mul(step(0, slope), span), a)), max(abs(slope), 1e-8))
  const side = exit(add(x, mul(width, .5)), sx, width), horizontal = exit(y, sy, height)
  const z = min(depth, min(side, horizontal))
  const at = distance => ({ x: add(x, mul(sx, distance)), y: add(y, mul(sy, distance)) })
  return { ...at(z), z, side, horizontal, at }
}
