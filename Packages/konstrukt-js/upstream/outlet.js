// Fit the clear diameter across flats so a stream clears either LOD.
// Reuse the terminal ring and tangent of the pipe, including bent runs.
export function outletSection(outer, center, forward, radius, boreDiameter, run) {
  const scale = boreDiameter / (2 * radius * Math.cos(Math.PI / outer.length))
  const depth = Math.min(radius * 1.1, run * .55)
  const lip = outer.map(p => center.clone().lerp(p, scale))
  const back = lip.map(p => p.clone().addScaledVector(forward, -depth))
  return {lip, back, depth}
}
