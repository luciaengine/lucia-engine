import { auditMesh } from './landscaping-field.js';

const EDGE_FACE_NONE = 0xffffffff;
const EDGE_NON_MANIFOLD = 0xfffffffe;
const FACE_DOT_EPSILON = 1e-8;

function compactMesh(positions, indices) {
  const remap = new Int32Array(positions.length / 3).fill(-1);
  const compact = [];
  const compactIndices = new Uint32Array(indices.length);
  let next = 0;
  for (let i = 0; i < indices.length; i += 1) {
    const old = indices[i];
    if (remap[old] === -1) {
      remap[old] = next++;
      const offset = old * 3;
      compact.push(positions[offset], positions[offset + 1], positions[offset + 2]);
    }
    compactIndices[i] = remap[old];
  }
  return { positions: Float32Array.from(compact), indices: compactIndices };
}

function edgeHash(a, b, mask) {
  return (Math.imul(a, 73856093) ^ Math.imul(b, 19349663)) & mask;
}

function buildState(positions, indices) {
  const vertexCount = positions.length / 3;
  const faceCount = indices.length / 3;
  let tableSize = 1;
  while (tableSize < faceCount * 6) tableSize <<= 1;
  const edgeTable = new Uint32Array(tableSize);
  const edgeCapacity = faceCount * 3;
  const edgeA = new Uint32Array(edgeCapacity);
  const edgeB = new Uint32Array(edgeCapacity);
  const edgeFace0 = new Uint32Array(edgeCapacity);
  const edgeFace1 = new Uint32Array(edgeCapacity);
  const neighborDegree = new Uint32Array(vertexCount);
  const faceDegree = new Uint32Array(vertexCount);
  const vertexNormals = new Float64Array(vertexCount * 3);
  const faceNormals = new Float64Array(faceCount * 3);
  let edgeCount = 0;

  for (let face = 0; face < faceCount; face += 1) {
    const offset = face * 3;
    const a = indices[offset], b = indices[offset + 1], c = indices[offset + 2];
    faceDegree[a] += 1;
    faceDegree[b] += 1;
    faceDegree[c] += 1;
    const ao = a * 3, bo = b * 3, co = c * 3;
    const ux = positions[bo] - positions[ao], uy = positions[bo + 1] - positions[ao + 1], uz = positions[bo + 2] - positions[ao + 2];
    const vx = positions[co] - positions[ao], vy = positions[co + 1] - positions[ao + 1], vz = positions[co + 2] - positions[ao + 2];
    const nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
    const fn = face * 3;
    faceNormals[fn] = nx;
    faceNormals[fn + 1] = ny;
    faceNormals[fn + 2] = nz;
    vertexNormals[ao] += nx; vertexNormals[ao + 1] += ny; vertexNormals[ao + 2] += nz;
    vertexNormals[bo] += nx; vertexNormals[bo + 1] += ny; vertexNormals[bo + 2] += nz;
    vertexNormals[co] += nx; vertexNormals[co + 1] += ny; vertexNormals[co + 2] += nz;

    for (let side = 0; side < 3; side += 1) {
      const u = side === 0 ? a : side === 1 ? b : c;
      const v = side === 0 ? b : side === 1 ? c : a;
      const lo = Math.min(u, v), hi = Math.max(u, v);
      let slot = edgeHash(lo, hi, tableSize - 1);
      let edgeIndex;
      for (;;) {
        edgeIndex = edgeTable[slot] - 1;
        if (edgeIndex < 0) {
          edgeIndex = edgeCount++;
          edgeTable[slot] = edgeIndex + 1;
          edgeA[edgeIndex] = lo;
          edgeB[edgeIndex] = hi;
          edgeFace0[edgeIndex] = face;
          edgeFace1[edgeIndex] = EDGE_FACE_NONE;
          neighborDegree[lo] += 1;
          neighborDegree[hi] += 1;
          break;
        }
        if (edgeA[edgeIndex] === lo && edgeB[edgeIndex] === hi) break;
        slot = (slot + 1) & (tableSize - 1);
      }
      if (edgeFace0[edgeIndex] !== face) {
        if (edgeFace1[edgeIndex] === EDGE_FACE_NONE) edgeFace1[edgeIndex] = face;
        else edgeFace1[edgeIndex] = EDGE_NON_MANIFOLD;
      }
    }
  }

  const neighborOffsets = new Uint32Array(vertexCount + 1);
  const faceOffsets = new Uint32Array(vertexCount + 1);
  for (let v = 0; v < vertexCount; v += 1) {
    neighborOffsets[v + 1] = neighborOffsets[v] + neighborDegree[v];
    faceOffsets[v + 1] = faceOffsets[v] + faceDegree[v];
    const n = v * 3;
    const length = Math.hypot(vertexNormals[n], vertexNormals[n + 1], vertexNormals[n + 2]) || 1;
    vertexNormals[n] /= length;
    vertexNormals[n + 1] /= length;
    vertexNormals[n + 2] /= length;
  }
  const neighbors = new Uint32Array(neighborOffsets[vertexCount]);
  const incidentFaces = new Uint32Array(faceOffsets[vertexCount]);
  const neighborCursor = neighborOffsets.slice(0, vertexCount);
  const faceCursor = faceOffsets.slice(0, vertexCount);
  for (let face = 0; face < faceCount; face += 1) {
    const offset = face * 3;
    const a = indices[offset], b = indices[offset + 1], c = indices[offset + 2];
    incidentFaces[faceCursor[a]++] = face;
    incidentFaces[faceCursor[b]++] = face;
    incidentFaces[faceCursor[c]++] = face;
  }
  for (let edge = 0; edge < edgeCount; edge += 1) {
    const a = edgeA[edge], b = edgeB[edge];
    neighbors[neighborCursor[a]++] = b;
    neighbors[neighborCursor[b]++] = a;
  }

  return {
    vertexCount, faceCount, edgeCount,
    edgeA, edgeB, edgeFace0, edgeFace1,
    neighborOffsets, neighbors, faceOffsets, incidentFaces, vertexNormals, faceNormals
  };
}

function makeCandidates(positions, state, cut, locked) {
  let crest = -Infinity;
  for (let k = 1; k < positions.length; k += 3) crest = Math.max(crest, positions[k]);
  const pinned = new Uint8Array(state.vertexCount);
  if (locked) for (let k = 0; k < state.vertexCount; k += 1) {
    pinned[k] = [0, 1, 2].every(axis => positions[k * 3 + axis] >= locked.min[axis] && positions[k * 3 + axis] <= locked.max[axis]);
  }
  const costs = new Float64Array(state.edgeCount);
  const lengths = new Float64Array(state.edgeCount);
  let totalLength = 0, measuredEdges = 0;
  let minCost = Infinity, maxCost = -Infinity;
  for (let edge = 0; edge < state.edgeCount; edge += 1) {
    if (state.edgeFace1[edge] >= EDGE_NON_MANIFOLD) continue;
    const a = state.edgeA[edge], b = state.edgeB[edge];
    const ao = a * 3, bo = b * 3;
    if (positions[ao + 1] === crest || positions[bo + 1] === crest) continue;
    if (pinned[a] || pinned[b]) continue;
    if (cut && (Math.abs(positions[ao + 2]) < 1e-6 || Math.abs(positions[bo + 2]) < 1e-6)) continue;
    const dx = positions[ao] - positions[bo];
    const dy = positions[ao + 1] - positions[bo + 1];
    const dz = positions[ao + 2] - positions[bo + 2];
    const lengthSquared = dx * dx + dy * dy + dz * dz;
    lengths[edge] = lengthSquared;
    totalLength += Math.sqrt(lengthSquared);
    measuredEdges += 1;
    const na = ao, nb = bo;
    const normalDot = Math.max(-1, Math.min(1,
      state.vertexNormals[na] * state.vertexNormals[nb]
      + state.vertexNormals[na + 1] * state.vertexNormals[nb + 1]
      + state.vertexNormals[na + 2] * state.vertexNormals[nb + 2]
    ));
    const normalX = (state.vertexNormals[na] + state.vertexNormals[nb]) * 0.5;
    const normalY = (state.vertexNormals[na + 1] + state.vertexNormals[nb + 1]) * 0.5;
    const normalZ = (state.vertexNormals[na + 2] + state.vertexNormals[nb + 2]) * 0.5;
    const normalLength = Math.hypot(normalX, normalY, normalZ) || 1;
    const planeMotion = (dx * normalX + dy * normalY + dz * normalZ) / (2 * normalLength);
    const crease = 1 - normalDot;
    const cost = lengthSquared + 3.5 * planeMotion * planeMotion + lengthSquared * crease * 1.4;
    costs[edge] = cost;
    minCost = Math.min(minCost, cost);
    maxCost = Math.max(maxCost, cost);
  }
  const averageLength = totalLength / Math.max(1, measuredEdges);
  const maxLengthSquared = (averageLength * 2.45) ** 2;
  const buckets = 256;
  const counts = new Uint32Array(buckets);
  const range = Math.max(1e-12, maxCost - minCost);
  let candidateCount = 0;
  for (let edge = 0; edge < state.edgeCount; edge += 1) {
    if (costs[edge] === 0 && lengths[edge] === 0) continue;
    if (lengths[edge] > maxLengthSquared) continue;
    const bucket = Math.min(buckets - 1, Math.floor((costs[edge] - minCost) / range * (buckets - 1)));
    counts[bucket] += 1;
    candidateCount += 1;
  }
  const offsets = new Uint32Array(buckets + 1);
  for (let i = 0; i < buckets; i += 1) offsets[i + 1] = offsets[i] + counts[i];
  const cursor = offsets.slice(0, buckets);
  const ordered = new Uint32Array(candidateCount);
  for (let edge = 0; edge < state.edgeCount; edge += 1) {
    if (costs[edge] === 0 && lengths[edge] === 0) continue;
    if (lengths[edge] > maxLengthSquared) continue;
    const bucket = Math.min(buckets - 1, Math.floor((costs[edge] - minCost) / range * (buckets - 1)));
    ordered[cursor[bucket]++] = edge;
  }
  return ordered;
}

function isLinkValid(edge, state, indices, marks, token) {
  const a = state.edgeA[edge], b = state.edgeB[edge];
  const f0 = state.edgeFace0[edge], f1 = state.edgeFace1[edge];
  if (f1 >= EDGE_NON_MANIFOLD) return false;
  const c0 = indices[f0 * 3], c1 = indices[f0 * 3 + 1], c2 = indices[f0 * 3 + 2];
  const d0 = indices[f1 * 3], d1 = indices[f1 * 3 + 1], d2 = indices[f1 * 3 + 2];
  const c = c0 !== a && c0 !== b ? c0 : c1 !== a && c1 !== b ? c1 : c2;
  const d = d0 !== a && d0 !== b ? d0 : d1 !== a && d1 !== b ? d1 : d2;
  if (c === d) return false;
  for (let i = state.neighborOffsets[a]; i < state.neighborOffsets[a + 1]; i += 1) marks[state.neighbors[i]] = token;
  let common = 0;
  for (let i = state.neighborOffsets[b]; i < state.neighborOffsets[b + 1]; i += 1) {
    const v = state.neighbors[i];
    if (marks[v] === token) {
      if (v !== c && v !== d) return false;
      common += 1;
    }
  }
  return common === 2;
}

function doesNotFlip(edge, x, y, z, positions, indices, state, faceMarks, token) {
  const a = state.edgeA[edge], b = state.edgeB[edge];
  const checkFace = face => {
    if (faceMarks[face] === token) return true;
    faceMarks[face] = token;
    if (face === state.edgeFace0[edge] || face === state.edgeFace1[edge]) return true;
    const offset = face * 3;
    const va = indices[offset], vb = indices[offset + 1], vc = indices[offset + 2];
    const a0 = va === a || va === b ? x : positions[va * 3];
    const a1 = va === a || va === b ? y : positions[va * 3 + 1];
    const a2 = va === a || va === b ? z : positions[va * 3 + 2];
    const b0 = vb === a || vb === b ? x : positions[vb * 3];
    const b1 = vb === a || vb === b ? y : positions[vb * 3 + 1];
    const b2 = vb === a || vb === b ? z : positions[vb * 3 + 2];
    const c0 = vc === a || vc === b ? x : positions[vc * 3];
    const c1 = vc === a || vc === b ? y : positions[vc * 3 + 1];
    const c2 = vc === a || vc === b ? z : positions[vc * 3 + 2];
    const ux = b0 - a0, uy = b1 - a1, uz = b2 - a2;
    const vx = c0 - a0, vy = c1 - a1, vz = c2 - a2;
    const nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
    const fn = face * 3;
    const oldX = state.faceNormals[fn], oldY = state.faceNormals[fn + 1], oldZ = state.faceNormals[fn + 2];
    const oldSquared = oldX * oldX + oldY * oldY + oldZ * oldZ;
    const newSquared = nx * nx + ny * ny + nz * nz;
    const dot = oldX * nx + oldY * ny + oldZ * nz;
    return newSquared > oldSquared * 1e-5 && dot > oldSquared * FACE_DOT_EPSILON;
  };
  for (let i = state.faceOffsets[a]; i < state.faceOffsets[a + 1]; i += 1) if (!checkFace(state.incidentFaces[i])) return false;
  for (let i = state.faceOffsets[b]; i < state.faceOffsets[b + 1]; i += 1) if (!checkFace(state.incidentFaces[i])) return false;
  return true;
}

function collectBatch(candidates, state, positions, indices, maxCollapses, radius) {
  const blocked = new Uint8Array(state.vertexCount);
  const marks = new Int32Array(state.vertexCount);
  const faceMarks = new Int32Array(state.faceCount);
  const chosen = [];
  let token = 1;
  for (let candidateIndex = 0; candidateIndex < candidates.length; candidateIndex += 1) {
    if (chosen.length >= maxCollapses) break;
    const edge = candidates[candidateIndex];
    const a = state.edgeA[edge], b = state.edgeB[edge];
    if (blocked[a] || blocked[b]) continue;
    if (!isLinkValid(edge, state, indices, marks, token++)) continue;
    const x = (positions[a * 3] + positions[b * 3]) * 0.5;
    const y = (positions[a * 3 + 1] + positions[b * 3 + 1]) * 0.5;
    const z = (positions[a * 3 + 2] + positions[b * 3 + 2]) * 0.5;
    if (!doesNotFlip(edge, x, y, z, positions, indices, state, faceMarks, token++)) continue;
    chosen.push({ edge, a, b, x, y, z });
    blocked[a] = 1;
    blocked[b] = 1;
    if (radius > 0) {
      for (let i = state.neighborOffsets[a]; i < state.neighborOffsets[a + 1]; i += 1) blocked[state.neighbors[i]] = 1;
      for (let i = state.neighborOffsets[b]; i < state.neighborOffsets[b + 1]; i += 1) blocked[state.neighbors[i]] = 1;
    }
  }
  return chosen;
}

function applyBatch(positions, indices, batch, state) {
  const vertexCount = positions.length / 3;
  const remap = new Int32Array(vertexCount);
  for (let i = 0; i < vertexCount; i += 1) remap[i] = i;
  const moved = Float64Array.from(positions);
  const changed = new Uint8Array(vertexCount);
  for (const item of batch) {
    remap[item.b] = item.a;
    moved[item.a * 3] = item.x;
    moved[item.a * 3 + 1] = item.y;
    moved[item.a * 3 + 2] = item.z;
    changed[item.a] = 1;
    changed[item.b] = 1;
  }
  const out = new Uint32Array(indices.length);
  let cursor = 0;
  for (let i = 0; i < indices.length; i += 3) {
    const oldA = indices[i], oldB = indices[i + 1], oldC = indices[i + 2];
    const a = remap[oldA], b = remap[oldB], c = remap[oldC];
    if (a === b || b === c || c === a) continue;
    if (changed[oldA] || changed[oldB] || changed[oldC]) {
      const face = i / 3, fn = face * 3;
      const oldX = state.faceNormals[fn], oldY = state.faceNormals[fn + 1], oldZ = state.faceNormals[fn + 2];
      const ao = a * 3, bo = b * 3, co = c * 3;
      const ux = moved[bo] - moved[ao], uy = moved[bo + 1] - moved[ao + 1], uz = moved[bo + 2] - moved[ao + 2];
      const vx = moved[co] - moved[ao], vy = moved[co + 1] - moved[ao + 1], vz = moved[co + 2] - moved[ao + 2];
      const nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
      const oldSquared = oldX * oldX + oldY * oldY + oldZ * oldZ;
      const newSquared = nx * nx + ny * ny + nz * nz;
      const dot = oldX * nx + oldY * ny + oldZ * nz;
      if (newSquared <= oldSquared * 1e-5 || dot <= oldSquared * FACE_DOT_EPSILON) return null;
    }
    out[cursor++] = a;
    out[cursor++] = b;
    out[cursor++] = c;
  }
  return compactMesh(moved, out.subarray(0, cursor));
}

function acceptable(mesh) {
  const audit = auditMesh(mesh.positions, mesh.indices);
  return audit.boundaryEdges === 0
    && audit.degenerateTriangles === 0
    && audit.windingConflicts === 0
    && audit.signedVolume > 0;
}

export function reduceWall(positions, indices, targetTriangles, { cut = false, locked } = {}) {
  if (!positions || positions.length % 3 !== 0) throw new TypeError('positions must contain xyz triples');
  if (!indices || indices.length % 3 !== 0) throw new TypeError('indices must contain triangle triples');
  const vertexCount = positions.length / 3;
  for (const index of indices) if (!Number.isInteger(index) || index < 0 || index >= vertexCount) {
    throw new RangeError('indices contain an out-of-range vertex');
  }
  const requested = Math.max(0, Math.floor(Number(targetTriangles) || 0));
  const original = compactMesh(positions, indices);
  if (requested === 0 || original.indices.length / 3 <= requested || original.indices.length === 0) return original;

  let current = original;
  let rounds = 0;
  while (current.indices.length / 3 > requested && rounds < 12) {
    const state = buildState(current.positions, current.indices);
    const candidates = makeCandidates(current.positions, state, cut === true, locked);
    if (!candidates.length) break;
    const needed = Math.ceil((current.indices.length / 3 - requested) / 2);
    const batch = collectBatch(candidates, state, current.positions, current.indices, needed, 1);
    const next = batch.length ? applyBatch(current.positions, current.indices, batch, state) : null;
    if (!next || next.indices.length / 3 >= current.indices.length / 3) break;
    current = next;
    rounds += 1;
  }
  if (!acceptable(current)) return original;
  return current;
}
