/*
 * Step 3 of 3 of preparing the rock for the solver. Runs once, when a simulation is created.
 *
 * Cut cells: instead of calling a cell either rock or water, store which fraction of each cell face is open. Water
 * then flows along a sloping rock smoothly and does not climb a staircase of cells.
 */

/// Signed distance to the rock at the lower corner of every cell, metres, negative inside rock.
@group(0) @binding(1) var<storage, read> solidIn: array<f32>;
/// Output. xyz: open fraction, 0 to 1, of the cell's lower x, y and z face; w: open fraction of its volume.
@group(0) @binding(2) var<storage, read_write> openFractions: array<vec4f>;

/// Distance at a grid point. Points beyond the upper end of the grid take the value at its edge.
fn distance_at(point: vec3u) -> f32 {
  let inside = min(point, params.gridSize - 1u);
  return solidIn[cell_index(inside)];
}

/// Open fraction of an edge whose ends are at distances a and b from the rock. The distance is taken to change
/// linearly in between, so it crosses zero at a known point.
fn open_edge_share(a: f32, b: f32) -> f32 {
  if (a >= 0.0 && b >= 0.0) {
    return 1.0;
  }
  if (a < 0.0 && b < 0.0) {
    return 0.0;
  }
  return max(a, b) / abs(a - b);
}

/// Open fraction of a square face with corners a, b, c, d in order around it: the mean over its four edges, a cheap
/// and close estimate of the open area. Slivers below 6 % count as closed, because they make the pressure system
/// badly conditioned and let hardly any water through.
fn open_face_share(a: f32, b: f32, c: f32, d: f32) -> f32 {
  let open = 0.25 * (open_edge_share(a, b) + open_edge_share(b, c) + open_edge_share(c, d) + open_edge_share(d, a));
  return select(open, 0.0, open < 0.06);
}

/// Work out the three lower faces and the volume of one cell from the distances at its eight corners.
@compute @workgroup_size(4, 4, 8)
fn faces(@builtin(global_invocation_id) cell: vec3u) {
  if (any(cell >= params.gridSize)) {
    return;
  }

  let stepX = vec3u(1, 0, 0);
  let stepY = vec3u(0, 1, 0);
  let stepZ = vec3u(0, 0, 1);

  // Corners are named by the axes along which they are one step away from the lower corner.
  let corner = distance_at(cell);
  let cornerX = distance_at(cell + stepX);
  let cornerY = distance_at(cell + stepY);
  let cornerZ = distance_at(cell + stepZ);
  let cornerXY = distance_at(cell + stepX + stepY);
  let cornerYZ = distance_at(cell + stepY + stepZ);
  let cornerXZ = distance_at(cell + stepX + stepZ);

  // The mean of the corners is the distance at the centre of the cell.
  let middle = (corner + cornerX + cornerY + cornerZ + cornerXY + cornerYZ + cornerXZ + distance_at(cell + 1u)) / 8.0;

  // The open volume follows from how far the rock surface is from the centre, relative to half a cell either way.
  openFractions[cell_index(cell)] =
    vec4f(
      open_face_share(corner, cornerY, cornerYZ, cornerZ),
      open_face_share(corner, cornerX, cornerXZ, cornerZ),
      open_face_share(corner, cornerX, cornerXY, cornerY),
      smooth_ramp(-0.5, 0.5, middle / params.dx),
    );
}
