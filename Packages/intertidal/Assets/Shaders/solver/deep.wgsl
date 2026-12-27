/*
 * Which water is deep. Used by the adaptive solver (merge.wgsl, split.wgsl).
 *
 * That solver spends its particles where they can be seen. Near the surface and next to rock there are about eight per
 * cell, as with PIC/APIC. In the deep, four of them are merged into a heavy one, which is split again as soon as the
 * surface comes close. The grid does not notice much: it receives the same mass and momentum, only from fewer places.
 */

/// Smoothed fill level of each cell, 0 air to 1 full.
@group(0) @binding(4) var<storage, read> fillLevels: array<f32>;
/// w: open fraction of a cell's volume.
@group(0) @binding(5) var<storage, read> openFractions: array<vec4f>;

/// Whether there is open air in a cell.
fn has_air(cell: vec3i) -> bool {
  let index = cell_index(vec3u(clamp(cell, vec3i(1), vec3i(params.gridSize) - 2)));
  return fillLevels[index] < 0.85 && openFractions[index].w > 0.5;
}

/// Whether water at a position is at least `reach` cells away from air and one cell from rock. Air is looked for in ten
/// directions: along the axes and towards the four upper corners.
fn is_deep(position: vec3f, reach: i32) -> bool {
  let cell = vec3i(position * params.invDx);
  if (openFractions[cell_index(vec3u(cell))].w < 0.99 || has_air(cell)) {
    return false;
  }

  let diagonal = (reach * 3 + 2) / 4;
  for (var i = 0; i < 4; i++) {
    // Along x and y this gives (1, 0), (-1, 0), (0, 1), (0, -1), and (1, 1), (-1, 1), (1, -1), (-1, -1).
    let sign = 1 - 2 * (i & 1);
    let side = select(vec2i(sign, 0), vec2i(0, sign), i > 1);
    let corner = vec2i(sign, 1 - (i & 2));
    if (has_air(cell + vec3i(side * reach, 0)) || has_air(cell + vec3i(corner, 1) * diagonal)) {
      return false;
    }
  }
  return !has_air(cell + vec3i(0, 0, reach)) && !has_air(cell - vec3i(0, 0, reach));
}
