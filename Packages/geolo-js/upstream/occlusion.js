const MAX_DIRECTIONS = 64;
const MAX_RESOLUTION = 512;
const DEPTH_LAYERS = 4;
const GOLDEN_ANGLE = Math.PI * (3 - Math.sqrt(5));

function optionInt(value, fallback, min, max) {
  const number = Number(value);
  if (!Number.isFinite(number)) return fallback;
  return Math.max(min, Math.min(max, Math.floor(number)));
}

function addDepth(layers, cell, depth, mergeDistance) {
  const offset = cell * DEPTH_LAYERS;
  for (let layer = 0; layer < DEPTH_LAYERS; layer += 1) {
    const current = layers[offset + layer];
    if (Math.abs(current - depth) <= mergeDistance) return;
  }
  let insert = 0;
  while (insert < DEPTH_LAYERS && depth >= layers[offset + insert]) insert += 1;
  if (insert === DEPTH_LAYERS) return;
  for (let layer = DEPTH_LAYERS - 1; layer > insert; layer -= 1) {
    layers[offset + layer] = layers[offset + layer - 1];
  }
  layers[offset + insert] = depth;
}

function groundDistance(y, dy, groundY) {
  if (groundY === null) return Infinity;
  if (y < groundY) return dy <= 0 ? 0 : (groundY - y) / dy;
  if (y > groundY) return dy >= 0 ? Infinity : (groundY - y) / dy;
  return dy < 0 ? 0 : Infinity;
}

function storeTriangleDepths(layers, side, cellSize, u, v, depth, ia, ib, ic, triangleCount) {
  const ax = u[ia], ay = v[ia], ad = depth[ia];
  const bx = u[ib], by = v[ib], bd = depth[ib];
  const cx = u[ic], cy = v[ic], cd = depth[ic];
  // Bound pixel centres directly. Most projected tetrahedron facets are
  // subpixel and touch no sample at all, especially on the back of a wall.
  const minX = Math.max(0, Math.ceil(Math.min(ax, bx, cx) - .50001));
  const maxX = Math.min(side - 1, Math.floor(Math.max(ax, bx, cx) - .49999));
  if (minX > maxX) return;
  const minY = Math.max(0, Math.ceil(Math.min(ay, by, cy) - .50001));
  const maxY = Math.min(side - 1, Math.floor(Math.max(ay, by, cy) - .49999));
  if (minY > maxY) return;

  const area = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
  if (Math.abs(area) < 1e-7) return;

  const boxArea = (maxX - minX + 1) * (maxY - minY + 1);
  const maxPixels = Math.max(8, Math.floor(1_600_000 / triangleCount));
  const stride = boxArea <= maxPixels ? 1 : Math.ceil(Math.sqrt(boxArea / maxPixels));
  const invArea = 1 / area;
  const mergeDistance = cellSize * 0.025;
  for (let y = minY; y <= maxY; y += stride) {
    const py = y + 0.5;
    for (let x = minX; x <= maxX; x += stride) {
      const px = x + 0.5;
      const wb = ((px - ax) * (cy - ay) - (py - ay) * (cx - ax)) * invArea;
      const wc = ((bx - ax) * (py - ay) - (by - ay) * (px - ax)) * invArea;
      const wa = 1 - wb - wc;
      if (wa < -1e-5 || wb < -1e-5 || wc < -1e-5) continue;
      const cell = x + side * y;
      addDepth(layers, cell, wa * ad + wb * bd + wc * cd, mergeDistance);
    }
  }
}

/**
 * Bake sky accessibility for indexed world-space geometry.
 * Fixed orthographic depth maps keep the work bounded by the mesh and map size.
 * The upper-sky term gives downward-facing surfaces their natural outdoor darkening.
 */
export function bakeOcclusion(
  { positions, indices, normals },
  { resolution = 256, directions = 16, radius = 1.5, groundY = null } = {}
) {
  if (!positions || !indices || !normals) throw new TypeError('positions, indices, and normals are required');
  if (positions.length % 3 !== 0 || normals.length !== positions.length || indices.length % 3 !== 0) {
    throw new RangeError('positions and normals must be xyz triples and indices must be triangle triples');
  }

  const vertexCount = positions.length / 3;
  const triangleCount = indices.length / 3;
  const result = new Float32Array(vertexCount);
  if (vertexCount === 0) return result;

  const sampleCount = optionInt(directions, 16, 4, MAX_DIRECTIONS);
  const mapResolution = optionInt(resolution, 256, 16, MAX_RESOLUTION);
  const maxDistance = Number(radius);
  if (!Number.isFinite(maxDistance) || maxDistance < 0) throw new RangeError('radius must be a finite non-negative number');
  if (groundY !== null && !Number.isFinite(Number(groundY))) throw new RangeError('groundY must be finite or null');
  const floorY = groundY === null ? null : Number(groundY);

  const bounds = { minX: Infinity, minY: Infinity, minZ: Infinity, maxX: -Infinity, maxY: -Infinity, maxZ: -Infinity };
  for (let i = 0; i < positions.length; i += 3) {
    const x = Number(positions[i]), y = Number(positions[i + 1]), z = Number(positions[i + 2]);
    if (!Number.isFinite(x) || !Number.isFinite(y) || !Number.isFinite(z)) throw new RangeError(`Non-finite position at vertex ${i / 3}`);
    if (!Number.isFinite(Number(normals[i])) || !Number.isFinite(Number(normals[i + 1])) || !Number.isFinite(Number(normals[i + 2]))) {
      throw new RangeError(`Non-finite normal at vertex ${i / 3}`);
    }
    bounds.minX = Math.min(bounds.minX, x); bounds.maxX = Math.max(bounds.maxX, x);
    bounds.minY = Math.min(bounds.minY, y); bounds.maxY = Math.max(bounds.maxY, y);
    bounds.minZ = Math.min(bounds.minZ, z); bounds.maxZ = Math.max(bounds.maxZ, z);
  }

  for (let i = 0; i < indices.length; i += 1) {
    const index = Number(indices[i]);
    if (!Number.isInteger(index) || index < 0 || index >= vertexCount) throw new RangeError(`Triangle index out of range at offset ${i}`);
  }

  const normalX = new Float32Array(vertexCount);
  const normalY = new Float32Array(vertexCount);
  const normalZ = new Float32Array(vertexCount);
  const weightSum = new Float32Array(vertexCount);
  for (let vertex = 0; vertex < vertexCount; vertex += 1) {
    const i = vertex * 3;
    const x = Number(normals[i]), y = Number(normals[i + 1]), z = Number(normals[i + 2]);
    const length = Math.hypot(x, y, z);
    if (length > 1e-12) {
      normalX[vertex] = x / length;
      normalY[vertex] = y / length;
      normalZ[vertex] = z / length;
    } else {
      normalY[vertex] = 1;
    }
  }

  const extentX = bounds.maxX - bounds.minX;
  const extentY = bounds.maxY - bounds.minY;
  const extentZ = bounds.maxZ - bounds.minZ;
  const diagonal = Math.max(Math.hypot(extentX, extentY, extentZ), maxDistance, 1e-6);
  if (maxDistance === 0 || triangleCount === 0) {
    for (let vertex = 0; vertex < vertexCount; vertex += 1) result[vertex] = (normalY[vertex] + 1) * 0.5;
    return result;
  }

  const cellSize = Math.max(maxDistance / 12, diagonal / mapResolution);
  const side = Math.max(2, Math.ceil(diagonal / cellSize) + 1);
  const depthLayers = new Float32Array(side * side * DEPTH_LAYERS);
  const projectedU = new Float32Array(vertexCount);
  const projectedV = new Float32Array(vertexCount);
  const projectedDepth = new Float32Array(vertexCount);
  const dirX = new Float32Array(sampleCount);
  const dirY = new Float32Array(sampleCount);
  const dirZ = new Float32Array(sampleCount);
  for (let direction = 0; direction < sampleCount; direction += 1) {
    const y = 1 - 2 * (direction + 0.5) / sampleCount;
    const radial = Math.sqrt(Math.max(0, 1 - y * y));
    const angle = direction * GOLDEN_ANGLE;
    dirX[direction] = radial * Math.cos(angle);
    dirY[direction] = y;
    dirZ[direction] = radial * Math.sin(angle);
  }

  const centerX = (bounds.minX + bounds.maxX) * 0.5;
  const centerY = (bounds.minY + bounds.maxY) * 0.5;
  const centerZ = (bounds.minZ + bounds.maxZ) * 0.5;
  const halfDiagonal = diagonal * 0.5;
  const mergeDistance = cellSize * 0.025;

  for (let direction = 0; direction < sampleCount; direction += 1) {
    const dx = dirX[direction], dy = dirY[direction], dz = dirZ[direction];
    let ux, uy, uz;
    if (Math.abs(dy) < 0.999) {
      ux = dz; uy = 0; uz = -dx;
      const length = Math.hypot(ux, uz) || 1;
      ux /= length; uz /= length;
    } else {
      ux = 1; uy = 0; uz = 0;
    }
    const vx = dy * uz - dz * uy;
    const vy = dz * ux - dx * uz;
    const vz = dx * uy - dy * ux;
    depthLayers.fill(Infinity);

    for (let vertex = 0; vertex < vertexCount; vertex += 1) {
      const i = vertex * 3;
      const x = Number(positions[i]), y = Number(positions[i + 1]), z = Number(positions[i + 2]);
      const rx = x - centerX, ry = y - centerY, rz = z - centerZ;
      const u = (rx * ux + ry * uy + rz * uz + halfDiagonal) / cellSize;
      const v = (rx * vx + ry * vy + rz * vz + halfDiagonal) / cellSize;
      const depth = rx * dx + ry * dy + rz * dz;
      projectedU[vertex] = u;
      projectedV[vertex] = v;
      projectedDepth[vertex] = depth;
      const cellX = Math.floor(u), cellY = Math.floor(v);
      if (cellX >= 0 && cellX < side && cellY >= 0 && cellY < side) {
        const nx = normalX[vertex], ny = normalY[vertex], nz = normalZ[vertex];
        const cosine = nx * dx + ny * dy + nz * dz;
        if (Math.abs(cosine) > 0.15) {
          const pixelU = (cellX + 0.5 - u) * cellSize;
          const pixelV = (cellY + 0.5 - v) * cellSize;
          const normalU = nx * ux + ny * uy + nz * uz;
          const normalV = nx * vx + ny * vy + nz * vz;
          const depthAtPixel = depth - (normalU * pixelU + normalV * pixelV) / cosine;
          addDepth(depthLayers, cellX + side * cellY, depthAtPixel, mergeDistance);
        }
      }
    }

    for (let i = 0; i < indices.length; i += 3) {
      storeTriangleDepths(depthLayers, side, cellSize, projectedU, projectedV, projectedDepth,
        indices[i], indices[i + 1], indices[i + 2], triangleCount);
    }

    for (let vertex = 0; vertex < vertexCount; vertex += 1) {
      const i = vertex * 3;
      const py = Number(positions[i + 1]);
      const nx = normalX[vertex], ny = normalY[vertex], nz = normalZ[vertex];
      const u = projectedU[vertex], v = projectedV[vertex], ownDepth = projectedDepth[vertex];
      let cosine = nx * dx + ny * dy + nz * dz;
      if (cosine <= 1e-5) continue;
      if (cosine > 1) cosine = 1;
      weightSum[vertex] += cosine;

      const cellX = Math.floor(u), cellY = Math.floor(v);
      let nearest = Infinity;
      if (cellX >= 0 && cellX < side && cellY >= 0 && cellY < side) {
        const offset = (cellX + side * cellY) * DEPTH_LAYERS;
        const pixelU = (cellX + 0.5 - u) * cellSize;
        const pixelV = (cellY + 0.5 - v) * cellSize;
        const normalU = nx * ux + ny * uy + nz * uz;
        const normalV = nx * vx + ny * vy + nz * vz;
        const expectedSurfaceDepth = ownDepth - (normalU * pixelU + normalV * pixelV) / cosine;
        for (let layer = 0; layer < DEPTH_LAYERS; layer += 1) {
          const candidateDepth = depthLayers[offset + layer];
          const delta = candidateDepth - expectedSurfaceDepth;
          if (delta <= cellSize * 0.04) continue;
          if (delta < nearest) nearest = delta;
        }
      }

      let obstruction = nearest < maxDistance ? 1 - nearest / maxDistance : 0;
      const floorDistance = groundDistance(py, dy, floorY);
      if (floorDistance < maxDistance) obstruction = Math.max(obstruction, 1 - Math.max(0, floorDistance) / maxDistance);
      if (obstruction > 0) result[vertex] += cosine * obstruction;
    }
  }

  // Recover weighted visibility; direction weights depend on each normal.
  for (let vertex = 0; vertex < vertexCount; vertex += 1) {
    const ny = normalY[vertex];
    const skyFacing = (ny + 1) * 0.5;
    const occlusion = weightSum[vertex] > 0 ? result[vertex] / weightSum[vertex] : 0;
    result[vertex] = skyFacing * Math.max(0, Math.min(1, 1 - occlusion));
  }
  return result;
}
