// Standalone dual-target SDF bytecode evaluator, sculpting brush helper, and sharp-edge QEF
// dual contouring mesher. Works without a runtime Three.js dependency and optionally converts
// extracted buffers into a caller-provided BufferGeometry class.

export interface Vec2 {
    x: number;
    y: number;
}

export interface Vec3 {
    x: number;
    y: number;
    z: number;
}

export interface Quat {
    w: number;
    x: number;
    y: number;
    z: number;
}

export const SdfOpcode = {
    Sphere: 0,
    Box: 1,
    Capsule: 2,
    Torus: 3,
    Union: 4,
    Subtract: 5,
    Intersect: 6,
    SmoothUnion: 7,
    Transform: 8,
    MaterialTag: 9,
    RoundedBox: 10,
    Cylinder: 11,
    SmoothSubtract: 12,
    SmoothIntersect: 13,
    ChamferUnion: 14,
    ChamferSubtract: 15,
    ChamferIntersect: 16,
    Bend: 17,
    Twist: 18,
    GridRepeat: 19,
    PolarRepeat: 20,
    Extrude: 21,
    Revolve: 22,
    Sweep: 23,
} as const;

export type SdfOpcodeValue = (typeof SdfOpcode)[keyof typeof SdfOpcode];

export const SdfBrushMode = {
    Add: 'add',
    Subtract: 'subtract',
    SmoothAdd: 'smoothAdd',
    SmoothSubtract: 'smoothSubtract',
} as const;

export type SdfBrushModeValue = (typeof SdfBrushMode)[keyof typeof SdfBrushMode];

export interface SdfRecord {
    opcode: SdfOpcodeValue;
    materialId: number;
    endIndex: number;
    params: [number, number, number, number];
    invQuat: [number, number, number, number];
}

export interface SdfProgram {
    records: SdfRecord[];
    profiles: Vec2[][];
    sweepPaths: Vec3[][];
}

export interface SdfEvalResult {
    distance: number;
    materialId: number;
}

export interface SdfSculptBrush {
    mode: SdfBrushModeValue;
    center: Vec3;
    radius: number;
    blendRadius?: number;
    strength?: number;
    materialId?: number;
}

export interface DualContourSettings {
    boundsMin: Vec3;
    boundsMax: Vec3;
    resolution?: number;
    qefRegularization?: number;
    clampToCellBounds?: boolean;
    rootFindIterations?: number;
    normalEpsilon?: number;
    dropDegenerateTriangles?: boolean;
    degenerateAreaEpsilon?: number;
}

export interface DualContourStats {
    activeCells: number;
    clampedVertices: number;
    emittedQuads: number;
    droppedDegenerateTriangles: number;
    droppedZeroQuads: number;
}

export interface DualContourMeshData {
    positions: Float32Array;
    normals: Float32Array;
    uvs: Float32Array;
    indices: Uint32Array;
    materialIds: Uint32Array;
    stats: DualContourStats;
}

export interface MeshTopologyStats {
    boundaryEdges: number;
    nonManifoldEdges: number;
    inconsistentEdges: number;
    degenerateTriangles: number;
    isWatertight: boolean;
}

export interface QefSample {
    position: Vec3;
    normal: Vec3;
}

export interface QefSolveResult {
    position: Vec3;
    residual: number;
    clamped: boolean;
    sampleCount: number;
}

export interface BufferAttributeLike {
    array: ArrayLike<number>;
    itemSize: number;
}

export interface BufferGeometryLike {
    setAttribute(name: string, attribute: BufferAttributeLike): unknown;
    setIndex(index: ArrayLike<number> | BufferAttributeLike): unknown;
    computeBoundingBox?(): unknown;
    computeBoundingSphere?(): unknown;
}

export interface ThreeGeometryConstructors<TGeometry extends BufferGeometryLike = BufferGeometryLike> {
    BufferGeometry: new () => TGeometry;
    BufferAttribute: new (array: Float32Array | Uint32Array, itemSize: number) => BufferAttributeLike;
}

const kTwoPi = Math.PI * 2;
const kInvSqrt2 = Math.SQRT1_2;
const kMaxEvalDepth = 64;
const kNoVertex = 0xffffffff;

const kCornerOffsets: readonly [number, number, number][] = [
    [0, 0, 0], [1, 0, 0], [0, 1, 0], [1, 1, 0],
    [0, 0, 1], [1, 0, 1], [0, 1, 1], [1, 1, 1],
];

const kCellEdges: readonly [number, number][] = [
    [0, 1], [2, 3], [4, 5], [6, 7],
    [0, 2], [1, 3], [4, 6], [5, 7],
    [0, 4], [1, 5], [2, 6], [3, 7],
];

function sanitizeFloat(value: number | undefined, fallback: number): number {
    return value !== undefined && Number.isFinite(value) ? value : fallback;
}

function clamp(value: number, minVal: number, maxVal: number): number {
    if (!Number.isFinite(value)) return minVal;
    return value < minVal ? minVal : value > maxVal ? maxVal : value;
}

function clamp01(value: number): number {
    return clamp(value, 0, 1);
}

function smoothMinPolyBlend(first: number, second: number, radius: number): [number, number] {
    if (radius <= 1e-6) {
        return [Math.min(first, second), first <= second ? 1 : 0];
    }
    const blend = clamp01(0.5 + (0.5 * (second - first)) / radius);
    return [second * (1 - blend) + first * blend - radius * blend * (1 - blend), blend];
}

function smoothMaxPoly(first: number, second: number, radius: number): number {
    return -smoothMinPolyBlend(-first, -second, radius)[0];
}

function isPrimitiveOpcode(opcode: SdfOpcodeValue): boolean {
    return (
        opcode === SdfOpcode.Sphere ||
        opcode === SdfOpcode.Box ||
        opcode === SdfOpcode.RoundedBox ||
        opcode === SdfOpcode.Capsule ||
        opcode === SdfOpcode.Cylinder ||
        opcode === SdfOpcode.Torus ||
        opcode === SdfOpcode.Extrude ||
        opcode === SdfOpcode.Revolve ||
        opcode === SdfOpcode.Sweep
    );
}

function isBinaryCsgOpcode(opcode: SdfOpcodeValue): boolean {
    return (
        opcode === SdfOpcode.Union ||
        opcode === SdfOpcode.Subtract ||
        opcode === SdfOpcode.Intersect ||
        opcode === SdfOpcode.SmoothUnion ||
        opcode === SdfOpcode.SmoothSubtract ||
        opcode === SdfOpcode.SmoothIntersect ||
        opcode === SdfOpcode.ChamferUnion ||
        opcode === SdfOpcode.ChamferSubtract ||
        opcode === SdfOpcode.ChamferIntersect
    );
}

function isDomainModifierOpcode(opcode: SdfOpcodeValue): boolean {
    return (
        opcode === SdfOpcode.Bend ||
        opcode === SdfOpcode.Twist ||
        opcode === SdfOpcode.GridRepeat ||
        opcode === SdfOpcode.PolarRepeat
    );
}

function normalizeQuatConjugate(rotation: Quat | undefined): [number, number, number, number] {
    if (!rotation) return [1, 0, 0, 0];
    const len = Math.hypot(rotation.w, rotation.x, rotation.y, rotation.z);
    if (!Number.isFinite(len) || len < 1e-8) return [1, 0, 0, 0];
    const inv = 1 / len;
    return [rotation.w * inv, -rotation.x * inv, -rotation.y * inv, -rotation.z * inv];
}

function rotateByRawQuat(quat: readonly [number, number, number, number], point: Vec3): Vec3 {
    const ux = quat[1];
    const uy = quat[2];
    const uz = quat[3];
    const w = quat[0];
    const crossX = uy * point.z - uz * point.y;
    const crossY = uz * point.x - ux * point.z;
    const crossZ = ux * point.y - uy * point.x;
    const doubleX = uy * crossZ - uz * crossY + w * crossX;
    const doubleY = uz * crossX - ux * crossZ + w * crossY;
    const doubleZ = ux * crossY - uy * crossX + w * crossZ;
    return {
        x: point.x + doubleX * 2,
        y: point.y + doubleY * 2,
        z: point.z + doubleZ * 2,
    };
}

function pointSegmentDistSq2D(point: Vec2, start: Vec2, end: Vec2): number {
    const dx = end.x - start.x;
    const dy = end.y - start.y;
    const lenSq = dx * dx + dy * dy;
    const proj = lenSq > 1e-10 ? clamp01(((point.x - start.x) * dx + (point.y - start.y) * dy) / lenSq) : 0;
    const rx = point.x - (start.x + dx * proj);
    const ry = point.y - (start.y + dy * proj);
    return rx * rx + ry * ry;
}

function pointSegmentDistSq3D(point: Vec3, start: Vec3, end: Vec3): number {
    const dx = end.x - start.x;
    const dy = end.y - start.y;
    const dz = end.z - start.z;
    const lenSq = dx * dx + dy * dy + dz * dz;
    const proj = lenSq > 1e-10
        ? clamp01(((point.x - start.x) * dx + (point.y - start.y) * dy + (point.z - start.z) * dz) / lenSq)
        : 0;
    const rx = point.x - (start.x + dx * proj);
    const ry = point.y - (start.y + dy * proj);
    const rz = point.z - (start.z + dz * proj);
    return rx * rx + ry * ry + rz * rz;
}

function evaluatePolygon2DSdf(polygon: readonly Vec2[], point: Vec2): number {
    const count = polygon.length;
    if (count === 0) return 1e6;
    if (count === 1) return Math.hypot(point.x - polygon[0].x, point.y - polygon[0].y);
    if (count === 2) return Math.sqrt(Math.max(pointSegmentDistSq2D(point, polygon[0], polygon[1]), 0));

    let inside = false;
    let minDistSq = Number.POSITIVE_INFINITY;
    for (let edgeIndex = 0, prevIndex = count - 1; edgeIndex < count; prevIndex = edgeIndex++) {
        const vertA = polygon[edgeIndex];
        const vertB = polygon[prevIndex];
        const distSq = pointSegmentDistSq2D(point, vertA, vertB);
        if (distSq < minDistSq) minDistSq = distSq;
        const crossesY = (vertA.y > point.y) !== (vertB.y > point.y);
        if (crossesY) {
            const crossX = ((vertB.x - vertA.x) * (point.y - vertA.y)) / (vertB.y - vertA.y) + vertA.x;
            if (point.x < crossX) inside = !inside;
        }
    }
    const dist = Math.sqrt(Math.max(minDistSq, 0));
    return inside ? -dist : dist;
}

function tryReadIndex(rawValue: number, limit: number): number | null {
    if (!Number.isFinite(rawValue) || rawValue < 0) return null;
    const index = Math.floor(rawValue + 0.5);
    return index < limit ? index : null;
}

function evaluatePrimitive(program: SdfProgram, record: SdfRecord, point: Vec3): number {
    switch (record.opcode) {
        case SdfOpcode.Sphere:
            return Math.hypot(point.x, point.y, point.z) - Math.max(record.params[0], 0);
        case SdfOpcode.Box: {
            const ox = Math.abs(point.x) - Math.max(record.params[0], 0);
            const oy = Math.abs(point.y) - Math.max(record.params[1], 0);
            const oz = Math.abs(point.z) - Math.max(record.params[2], 0);
            const outside = Math.hypot(Math.max(ox, 0), Math.max(oy, 0), Math.max(oz, 0));
            const inside = Math.min(Math.max(ox, oy, oz), 0);
            return outside + inside;
        }
        case SdfOpcode.RoundedBox: {
            const radius = Math.max(record.params[3], 0);
            const ox = Math.abs(point.x) - Math.max(record.params[0] - radius, 0);
            const oy = Math.abs(point.y) - Math.max(record.params[1] - radius, 0);
            const oz = Math.abs(point.z) - Math.max(record.params[2] - radius, 0);
            const outside = Math.hypot(Math.max(ox, 0), Math.max(oy, 0), Math.max(oz, 0));
            const inside = Math.min(Math.max(ox, oy, oz), 0);
            return outside + inside - radius;
        }
        case SdfOpcode.Capsule: {
            const halfHeight = Math.max(record.params[0], 0);
            const radius = Math.max(record.params[1], 0);
            const clampedY = clamp(point.y, -halfHeight, halfHeight);
            return Math.hypot(point.x, point.y - clampedY, point.z) - radius;
        }
        case SdfOpcode.Cylinder: {
            const bevel = Math.max(record.params[2], 0);
            const radialDist = Math.hypot(point.x, point.z) - Math.max(record.params[1] - bevel, 0);
            const axialDist = Math.abs(point.y) - Math.max(record.params[0] - bevel, 0);
            const outside = Math.hypot(Math.max(radialDist, 0), Math.max(axialDist, 0));
            const inside = Math.min(Math.max(radialDist, axialDist), 0);
            return outside + inside - bevel;
        }
        case SdfOpcode.Torus: {
            const radialXZ = Math.hypot(point.x, point.z) - Math.max(record.params[0], 0);
            return Math.hypot(radialXZ, point.y) - Math.max(record.params[1], 0);
        }
        case SdfOpcode.Extrude: {
            const profileIndex = tryReadIndex(record.params[2], program.profiles.length);
            if (profileIndex === null) return 1e6;
            const halfDepth = Math.max(record.params[0], 0);
            const bevel = Math.max(record.params[1], 0);
            const profileDist = evaluatePolygon2DSdf(program.profiles[profileIndex], { x: point.x, y: point.y });
            const depthDist = Math.abs(point.z) - halfDepth;
            const outside = Math.hypot(Math.max(profileDist, 0), Math.max(depthDist, 0));
            const inside = Math.min(Math.max(profileDist, depthDist), 0);
            return outside + inside - bevel;
        }
        case SdfOpcode.Revolve: {
            const profileIndex = tryReadIndex(record.params[2], program.profiles.length);
            if (profileIndex === null) return 1e6;
            const radialOffset = sanitizeFloat(record.params[0], 0);
            const bevel = Math.max(record.params[1], 0);
            return evaluatePolygon2DSdf(program.profiles[profileIndex], {
                x: Math.hypot(point.x, point.z) - radialOffset,
                y: point.y,
            }) - bevel;
        }
        case SdfOpcode.Sweep: {
            const pathIndex = tryReadIndex(record.params[2], program.sweepPaths.length);
            if (pathIndex === null) return 1e6;
            const pathPoints = program.sweepPaths[pathIndex];
            if (pathPoints.length < 2) return 1e6;
            const closed = record.params[1] > 0.5 && pathPoints.length >= 3;
            const segCount = closed ? pathPoints.length : pathPoints.length - 1;
            let minDistSq = Number.POSITIVE_INFINITY;
            for (let segIndex = 0; segIndex < segCount; ++segIndex) {
                const distSq = pointSegmentDistSq3D(
                    point,
                    pathPoints[segIndex],
                    pathPoints[(segIndex + 1) % pathPoints.length],
                );
                if (distSq < minDistSq) minDistSq = distSq;
            }
            return Math.sqrt(Math.max(minDistSq, 0)) - Math.max(record.params[0], 0);
        }
        default:
            return 1e6;
    }
}

function applyDomainModifier(record: SdfRecord, point: Vec3): Vec3 {
    switch (record.opcode) {
        case SdfOpcode.Bend: {
            const curvature = record.params[0];
            if (Math.abs(curvature) <= 1e-4) return point;
            const sign = curvature >= 0 ? 1 : -1;
            const bendRadius = 1 / Math.abs(curvature);
            const offsetY = bendRadius - sign * point.y;
            const angle = Math.atan2(point.x, offsetY);
            const radial = Math.hypot(point.x, offsetY);
            return { x: angle * bendRadius, y: sign * (bendRadius - radial), z: point.z };
        }
        case SdfOpcode.Twist: {
            const angle = record.params[0] * point.y;
            const cosAngle = Math.cos(angle);
            const sinAngle = Math.sin(angle);
            return {
                x: cosAngle * point.x - sinAngle * point.z,
                y: point.y,
                z: sinAngle * point.x + cosAngle * point.z,
            };
        }
        case SdfOpcode.GridRepeat: {
            const coords: [number, number, number] = [point.x, point.y, point.z];
            for (let axis = 0; axis < 3; ++axis) {
                const period = record.params[axis];
                if (period <= 1e-4) continue;
                let cellCoord = Math.round(coords[axis] / period);
                const halfLimit = Math.floor(Math.max(record.invQuat[axis], 0));
                if (halfLimit > 0) cellCoord = clamp(cellCoord, -halfLimit, halfLimit);
                coords[axis] -= period * cellCoord;
            }
            return { x: coords[0], y: coords[1], z: coords[2] };
        }
        case SdfOpcode.PolarRepeat: {
            const sectors = Math.max(Math.floor(record.params[0] + 0.5), 1);
            if (sectors <= 1) return point;
            const sectorAngle = kTwoPi / sectors;
            const angle = Math.atan2(point.z, point.x);
            const wrapped = angle - sectorAngle * Math.round(angle / sectorAngle);
            const radial = Math.hypot(point.x, point.z);
            return { x: radial * Math.cos(wrapped), y: point.y, z: radial * Math.sin(wrapped) };
        }
        default:
            return point;
    }
}

function combineCsg(opcode: SdfOpcodeValue, smoothParam: number, first: SdfEvalResult, second: SdfEvalResult): SdfEvalResult {
    const radius = Math.max(smoothParam, 0);
    switch (opcode) {
        case SdfOpcode.Union:
            return first.distance <= second.distance ? first : second;
        case SdfOpcode.Subtract: {
            const negSecond = -second.distance;
            return negSecond > first.distance ? { distance: negSecond, materialId: second.materialId } : first;
        }
        case SdfOpcode.Intersect:
            return first.distance >= second.distance ? first : second;
        case SdfOpcode.SmoothUnion: {
            const [distance, blend] = smoothMinPolyBlend(first.distance, second.distance, radius);
            return { distance, materialId: blend >= 0.5 ? first.materialId : second.materialId };
        }
        case SdfOpcode.SmoothSubtract: {
            const negSecond = -second.distance;
            return {
                distance: smoothMaxPoly(first.distance, negSecond, radius),
                materialId: negSecond >= first.distance ? second.materialId : first.materialId,
            };
        }
        case SdfOpcode.SmoothIntersect:
            return {
                distance: smoothMaxPoly(first.distance, second.distance, radius),
                materialId: second.distance > first.distance ? second.materialId : first.materialId,
            };
        case SdfOpcode.ChamferUnion: {
            const baseDist = Math.min(first.distance, second.distance);
            const materialId = first.distance <= second.distance ? first.materialId : second.materialId;
            if (radius <= 1e-6) return { distance: baseDist, materialId };
            return { distance: Math.min(baseDist, (first.distance + second.distance - radius) * kInvSqrt2), materialId };
        }
        case SdfOpcode.ChamferSubtract: {
            const negSecond = -second.distance;
            const baseDist = Math.max(first.distance, negSecond);
            const materialId = negSecond > first.distance ? second.materialId : first.materialId;
            if (radius <= 1e-6) return { distance: baseDist, materialId };
            return { distance: Math.max(baseDist, (first.distance + negSecond + radius) * kInvSqrt2), materialId };
        }
        case SdfOpcode.ChamferIntersect: {
            const baseDist = Math.max(first.distance, second.distance);
            const materialId = second.distance > first.distance ? second.materialId : first.materialId;
            if (radius <= 1e-6) return { distance: baseDist, materialId };
            return { distance: Math.max(baseDist, (first.distance + second.distance + radius) * kInvSqrt2), materialId };
        }
        default:
            return first;
    }
}

export class SdfSceneBuilder {
    private readonly m_Program: SdfProgram = { records: [], profiles: [], sweepPaths: [] };
    private readonly m_OpenScopes: number[] = [];

    sphere(radius: number, materialId = 0): this {
        return this.pushLeaf(SdfOpcode.Sphere, materialId, [Math.max(radius, 0), 0, 0, 1]);
    }

    box(halfExtents: Vec3, materialId = 0): this {
        return this.pushLeaf(SdfOpcode.Box, materialId, [
            Math.max(halfExtents.x, 0),
            Math.max(halfExtents.y, 0),
            Math.max(halfExtents.z, 0),
            1,
        ]);
    }

    roundedBox(halfExtents: Vec3, cornerRadius: number, materialId = 0): this {
        return this.pushLeaf(SdfOpcode.RoundedBox, materialId, [
            Math.max(halfExtents.x, 0),
            Math.max(halfExtents.y, 0),
            Math.max(halfExtents.z, 0),
            Math.max(cornerRadius, 0),
        ]);
    }

    capsule(halfHeight: number, radius: number, materialId = 0): this {
        return this.pushLeaf(SdfOpcode.Capsule, materialId, [Math.max(halfHeight, 0), Math.max(radius, 0), 0, 1]);
    }

    cylinder(halfHeight: number, radius: number, bevelRadius = 0, materialId = 0): this {
        return this.pushLeaf(SdfOpcode.Cylinder, materialId, [
            Math.max(halfHeight, 0),
            Math.max(radius, 0),
            Math.max(bevelRadius, 0),
            1,
        ]);
    }

    torus(majorRadius: number, minorRadius: number, materialId = 0): this {
        return this.pushLeaf(SdfOpcode.Torus, materialId, [
            Math.max(majorRadius, 0),
            Math.max(minorRadius, 0),
            0,
            1,
        ]);
    }

    extrude(profile: readonly Vec2[], halfDepth: number, bevelRadius = 0, materialId = 0): this {
        const profileIndex = this.m_Program.profiles.length;
        this.m_Program.profiles.push(profile.map((vertex) => ({ x: vertex.x, y: vertex.y })));
        return this.pushLeaf(SdfOpcode.Extrude, materialId, [
            Math.max(halfDepth, 0),
            Math.max(bevelRadius, 0),
            profileIndex,
            0,
        ]);
    }

    revolve(profile: readonly Vec2[], radialOffset = 0, bevelRadius = 0, materialId = 0): this {
        const profileIndex = this.m_Program.profiles.length;
        this.m_Program.profiles.push(profile.map((vertex) => ({ x: vertex.x, y: vertex.y })));
        return this.pushLeaf(SdfOpcode.Revolve, materialId, [
            sanitizeFloat(radialOffset, 0),
            Math.max(bevelRadius, 0),
            profileIndex,
            0,
        ]);
    }

    sweep(pathPoints: readonly Vec3[], radius: number, closed = false, materialId = 0): this {
        const pathIndex = this.m_Program.sweepPaths.length;
        this.m_Program.sweepPaths.push(pathPoints.map((vertex) => ({ x: vertex.x, y: vertex.y, z: vertex.z })));
        return this.pushLeaf(SdfOpcode.Sweep, materialId, [
            Math.max(radius, 0),
            closed ? 1 : 0,
            pathIndex,
            -1,
        ]);
    }

    beginUnion(): this {
        return this.beginScope(SdfOpcode.Union, 0, [0, 0, 0, 1]);
    }

    beginSubtract(): this {
        return this.beginScope(SdfOpcode.Subtract, 0, [0, 0, 0, 1]);
    }

    beginIntersect(): this {
        return this.beginScope(SdfOpcode.Intersect, 0, [0, 0, 0, 1]);
    }

    beginSmoothUnion(blendRadiusK: number): this {
        return this.beginScope(SdfOpcode.SmoothUnion, 0, [Math.max(blendRadiusK, 0), 0, 0, 1]);
    }

    beginSmoothSubtract(blendRadiusK: number): this {
        return this.beginScope(SdfOpcode.SmoothSubtract, 0, [Math.max(blendRadiusK, 0), 0, 0, 1]);
    }

    beginSmoothIntersect(blendRadiusK: number): this {
        return this.beginScope(SdfOpcode.SmoothIntersect, 0, [Math.max(blendRadiusK, 0), 0, 0, 1]);
    }

    beginChamferUnion(chamferSize: number): this {
        return this.beginScope(SdfOpcode.ChamferUnion, 0, [Math.max(chamferSize, 0), 0, 0, 1]);
    }

    beginChamferSubtract(chamferSize: number): this {
        return this.beginScope(SdfOpcode.ChamferSubtract, 0, [Math.max(chamferSize, 0), 0, 0, 1]);
    }

    beginChamferIntersect(chamferSize: number): this {
        return this.beginScope(SdfOpcode.ChamferIntersect, 0, [Math.max(chamferSize, 0), 0, 0, 1]);
    }

    beginTransform(translation: Vec3, rotation?: Quat, uniformScale = 1): this {
        const safeScale = Math.max(sanitizeFloat(uniformScale, 1), 1e-4);
        return this.beginScope(
            SdfOpcode.Transform,
            0,
            [sanitizeFloat(translation.x, 0), sanitizeFloat(translation.y, 0), sanitizeFloat(translation.z, 0), safeScale],
            normalizeQuatConjugate(rotation),
        );
    }

    beginMaterialTag(materialId: number): this {
        return this.beginScope(SdfOpcode.MaterialTag, materialId, [materialId, 0, 0, 1]);
    }

    beginBend(curvaturePerMeter: number): this {
        return this.beginScope(SdfOpcode.Bend, 0, [sanitizeFloat(curvaturePerMeter, 0), 0, 0, 1]);
    }

    beginTwist(radiansPerMeter: number): this {
        return this.beginScope(SdfOpcode.Twist, 0, [sanitizeFloat(radiansPerMeter, 0), 0, 0, 1]);
    }

    beginGridRepeat(period: Vec3, halfRepeatCount: Vec3 = { x: 0, y: 0, z: 0 }): this {
        return this.beginScope(
            SdfOpcode.GridRepeat,
            0,
            [Math.max(sanitizeFloat(period.x, 0), 0), Math.max(sanitizeFloat(period.y, 0), 0), Math.max(sanitizeFloat(period.z, 0), 0), 0],
            [
                Math.max(Math.floor(sanitizeFloat(halfRepeatCount.x, 0)), 0),
                Math.max(Math.floor(sanitizeFloat(halfRepeatCount.y, 0)), 0),
                Math.max(Math.floor(sanitizeFloat(halfRepeatCount.z, 0)), 0),
                0,
            ],
        );
    }

    beginPolarRepeat(sectorCount: number): this {
        return this.beginScope(SdfOpcode.PolarRepeat, 0, [Math.max(Math.floor(sectorCount), 1), 0, 0, 1]);
    }

    end(): this {
        const openIndex = this.m_OpenScopes.pop();
        if (openIndex !== undefined) {
            this.m_Program.records[openIndex].endIndex = this.m_Program.records.length;
        }
        return this;
    }

    build(): SdfProgram {
        while (this.m_OpenScopes.length > 0) {
            this.end();
        }
        finalizeSdfProgram(this.m_Program);
        return {
            records: this.m_Program.records.map((rec) => ({
                opcode: rec.opcode,
                materialId: rec.materialId,
                endIndex: rec.endIndex,
                params: [...rec.params] as [number, number, number, number],
                invQuat: [...rec.invQuat] as [number, number, number, number],
            })),
            profiles: this.m_Program.profiles.map((poly) => poly.map((vertex) => ({ x: vertex.x, y: vertex.y }))),
            sweepPaths: this.m_Program.sweepPaths.map((path) => path.map((vertex) => ({ x: vertex.x, y: vertex.y, z: vertex.z }))),
        };
    }

    private pushLeaf(opcode: SdfOpcodeValue, materialId: number, params: [number, number, number, number]): this {
        const index = this.m_Program.records.length;
        this.m_Program.records.push({ opcode, materialId, endIndex: index + 1, params, invQuat: [1, 0, 0, 0] });
        return this;
    }

    private beginScope(
        opcode: SdfOpcodeValue,
        materialId: number,
        params: [number, number, number, number],
        invQuat: [number, number, number, number] = [1, 0, 0, 0],
    ): this {
        const index = this.m_Program.records.length;
        this.m_Program.records.push({ opcode, materialId, endIndex: index + 1, params, invQuat });
        this.m_OpenScopes.push(index);
        return this;
    }
}

export function finalizeSdfProgram(program: SdfProgram): void {
    const total = program.records.length;
    for (let index = 0; index < total; ++index) {
        const rec = program.records[index];
        if (isPrimitiveOpcode(rec.opcode)) {
            rec.endIndex = index + 1;
        } else if (rec.endIndex <= index || rec.endIndex > total) {
            rec.endIndex = total;
        }
    }
}

export function isSdfProgramValid(program: SdfProgram): boolean {
    const total = program.records.length;
    if (total === 0) return false;
    for (let index = 0; index < total; ++index) {
        const rec = program.records[index];
        if (rec.endIndex <= index || rec.endIndex > total) return false;
        if (isPrimitiveOpcode(rec.opcode) && rec.endIndex !== index + 1) return false;
        if (rec.opcode === SdfOpcode.Extrude || rec.opcode === SdfOpcode.Revolve) {
            const profileIndex = tryReadIndex(rec.params[2], program.profiles.length);
            if (profileIndex === null || program.profiles[profileIndex].length === 0) return false;
        } else if (rec.opcode === SdfOpcode.Sweep) {
            const pathIndex = tryReadIndex(rec.params[2], program.sweepPaths.length);
            if (pathIndex === null || program.sweepPaths[pathIndex].length < 2) return false;
        }
    }
    return true;
}

interface EvalFrame {
    opcode: SdfOpcodeValue;
    endIndex: number;
    smoothK: number;
    prevMaterial: number;
    tagMaterial: number;
    hasTagOverride: boolean;
    hasFirstValue: boolean;
    firstValue: SdfEvalResult;
    prevPoint: Vec3;
    prevScale: number;
}

export function evaluateSdfProgram(program: SdfProgram, point: Vec3): SdfEvalResult {
    const total = program.records.length;
    if (total === 0) return { distance: 1e6, materialId: 0 };

    const stack: EvalFrame[] = [];
    let localPoint: Vec3 = { x: point.x, y: point.y, z: point.z };
    let currentScale = 1;
    let activeMaterial = 0;
    let hasMaterialOverride = false;
    let lastResult: SdfEvalResult = { distance: 1e6, materialId: 0 };
    let hasLastResult = false;

    const feedResultToTop = (value: SdfEvalResult): void => {
        if (stack.length === 0) {
            lastResult = value;
            hasLastResult = true;
            return;
        }
        const top = stack[stack.length - 1];
        if (isBinaryCsgOpcode(top.opcode)) {
            if (!top.hasFirstValue) {
                top.firstValue = value;
                top.hasFirstValue = true;
            } else {
                top.firstValue = combineCsg(top.opcode, top.smoothK, top.firstValue, value);
            }
        } else if (top.opcode === SdfOpcode.MaterialTag) {
            top.firstValue = { distance: value.distance, materialId: top.tagMaterial };
            top.hasFirstValue = true;
        } else {
            top.firstValue = value;
            top.hasFirstValue = true;
        }
    };

    const popFinishedFrames = (nextIndex: number): void => {
        while (stack.length > 0 && nextIndex >= stack[stack.length - 1].endIndex) {
            const completed = stack.pop()!;
            if (completed.opcode === SdfOpcode.Transform || isDomainModifierOpcode(completed.opcode)) {
                localPoint = completed.prevPoint;
                currentScale = completed.prevScale;
            } else if (completed.opcode === SdfOpcode.MaterialTag) {
                activeMaterial = completed.prevMaterial;
                hasMaterialOverride = completed.hasTagOverride;
            }
            if (completed.hasFirstValue) {
                feedResultToTop(
                    completed.opcode === SdfOpcode.MaterialTag
                        ? { distance: completed.firstValue.distance, materialId: completed.tagMaterial }
                        : completed.firstValue,
                );
            }
        }
    };

    let index = 0;
    while (index < total) {
        const rec = program.records[index];
        if (isPrimitiveOpcode(rec.opcode)) {
            const distance = evaluatePrimitive(program, rec, localPoint) * currentScale;
            feedResultToTop({ distance, materialId: hasMaterialOverride ? activeMaterial : rec.materialId });
            ++index;
            popFinishedFrames(index);
        } else if (rec.opcode === SdfOpcode.Transform || isDomainModifierOpcode(rec.opcode)) {
            const safeEnd = rec.endIndex > index && rec.endIndex <= total ? rec.endIndex : index + 1;
            if (stack.length < kMaxEvalDepth) {
                stack.push({
                    opcode: rec.opcode,
                    endIndex: safeEnd,
                    smoothK: 0,
                    prevMaterial: activeMaterial,
                    tagMaterial: 0,
                    hasTagOverride: hasMaterialOverride,
                    hasFirstValue: false,
                    firstValue: { distance: 1e6, materialId: 0 },
                    prevPoint: localPoint,
                    prevScale: currentScale,
                });
                if (rec.opcode === SdfOpcode.Transform) {
                    const safeScale = Math.max(rec.params[3], 1e-4);
                    const invScale = 1 / safeScale;
                    const rotated = rotateByRawQuat(rec.invQuat, {
                        x: localPoint.x - rec.params[0],
                        y: localPoint.y - rec.params[1],
                        z: localPoint.z - rec.params[2],
                    });
                    localPoint = { x: rotated.x * invScale, y: rotated.y * invScale, z: rotated.z * invScale };
                    currentScale *= safeScale;
                } else {
                    localPoint = applyDomainModifier(rec, localPoint);
                }
                ++index;
                popFinishedFrames(index);
            } else {
                index = safeEnd;
                popFinishedFrames(index);
            }
        } else if (rec.opcode === SdfOpcode.MaterialTag) {
            const safeEnd = rec.endIndex > index && rec.endIndex <= total ? rec.endIndex : index + 1;
            if (stack.length < kMaxEvalDepth) {
                stack.push({
                    opcode: rec.opcode,
                    endIndex: safeEnd,
                    smoothK: 0,
                    prevMaterial: activeMaterial,
                    tagMaterial: rec.materialId,
                    hasTagOverride: hasMaterialOverride,
                    hasFirstValue: false,
                    firstValue: { distance: 1e6, materialId: 0 },
                    prevPoint: localPoint,
                    prevScale: currentScale,
                });
                activeMaterial = rec.materialId;
                hasMaterialOverride = true;
                ++index;
                popFinishedFrames(index);
            } else {
                index = safeEnd;
                popFinishedFrames(index);
            }
        } else if (isBinaryCsgOpcode(rec.opcode)) {
            const safeEnd = rec.endIndex > index && rec.endIndex <= total ? rec.endIndex : index + 1;
            if (stack.length < kMaxEvalDepth) {
                stack.push({
                    opcode: rec.opcode,
                    endIndex: safeEnd,
                    smoothK: rec.params[0],
                    prevMaterial: activeMaterial,
                    tagMaterial: 0,
                    hasTagOverride: hasMaterialOverride,
                    hasFirstValue: false,
                    firstValue: { distance: 1e6, materialId: 0 },
                    prevPoint: localPoint,
                    prevScale: currentScale,
                });
                ++index;
                popFinishedFrames(index);
            } else {
                index = safeEnd;
                popFinishedFrames(index);
            }
        } else {
            ++index;
            popFinishedFrames(index);
        }
    }

    popFinishedFrames(total);
    return hasLastResult ? lastResult : { distance: 1e6, materialId: 0 };
}

export function estimateSdfNormal(program: SdfProgram, point: Vec3, epsilon = 1e-3): Vec3 {
    const step = Math.max(sanitizeFloat(epsilon, 1e-3), 1e-5);
    const dx =
        evaluateSdfProgram(program, { x: point.x + step, y: point.y, z: point.z }).distance -
        evaluateSdfProgram(program, { x: point.x - step, y: point.y, z: point.z }).distance;
    const dy =
        evaluateSdfProgram(program, { x: point.x, y: point.y + step, z: point.z }).distance -
        evaluateSdfProgram(program, { x: point.x, y: point.y - step, z: point.z }).distance;
    const dz =
        evaluateSdfProgram(program, { x: point.x, y: point.y, z: point.z + step }).distance -
        evaluateSdfProgram(program, { x: point.x, y: point.y, z: point.z - step }).distance;
    const len = Math.hypot(dx, dy, dz);
    if (!Number.isFinite(len) || len < 1e-12) return { x: 0, y: 1, z: 0 };
    return { x: dx / len, y: dy / len, z: dz / len };
}

export function applySculptBrush(baseProgram: SdfProgram, brush: SdfSculptBrush): SdfProgram {
    const safeStrength = Math.max(sanitizeFloat(brush.strength, 1), 0);
    const effectiveRadius = Math.max(sanitizeFloat(brush.radius, 0.25), 0) * safeStrength;
    if (effectiveRadius <= 1e-5) {
        return {
            records: baseProgram.records.map((rec) => ({ ...rec, params: [...rec.params] as [number, number, number, number], invQuat: [...rec.invQuat] as [number, number, number, number] })),
            profiles: baseProgram.profiles.map((poly) => poly.map((v) => ({ ...v }))),
            sweepPaths: baseProgram.sweepPaths.map((path) => path.map((v) => ({ ...v }))),
        };
    }

    let targetOp: SdfOpcodeValue = SdfOpcode.SmoothUnion;
    let blendRadius = Math.max(sanitizeFloat(brush.blendRadius, 0.1), 0);
    let isSubtractive = false;
    switch (brush.mode) {
        case SdfBrushMode.Add:
            targetOp = SdfOpcode.Union;
            blendRadius = 0;
            break;
        case SdfBrushMode.Subtract:
            targetOp = SdfOpcode.Subtract;
            blendRadius = 0;
            isSubtractive = true;
            break;
        case SdfBrushMode.SmoothAdd:
            targetOp = SdfOpcode.SmoothUnion;
            break;
        case SdfBrushMode.SmoothSubtract:
            targetOp = SdfOpcode.SmoothSubtract;
            isSubtractive = true;
            break;
    }

    const materialId = brush.materialId ?? 0;
    if (baseProgram.records.length === 0) {
        if (isSubtractive) return { records: [], profiles: [], sweepPaths: [] };
        return new SdfSceneBuilder().beginTransform(brush.center).sphere(effectiveRadius, materialId).end().build();
    }

    const copiedRecords = baseProgram.records.map((rec) => ({
        opcode: rec.opcode,
        materialId: rec.materialId,
        endIndex: rec.endIndex,
        params: [...rec.params] as [number, number, number, number],
        invQuat: [...rec.invQuat] as [number, number, number, number],
    }));
    const profiles = baseProgram.profiles.map((poly) => poly.map((v) => ({ ...v })));
    const sweepPaths = baseProgram.sweepPaths.map((path) => path.map((v) => ({ ...v })));

    const root = copiedRecords[0];
    const canAppendFlat =
        root.opcode === targetOp &&
        root.endIndex === copiedRecords.length &&
        Math.abs(root.params[0] - blendRadius) <= 1e-5;

    let records: SdfRecord[];
    if (canAppendFlat) {
        const newEnd = copiedRecords.length + 2;
        copiedRecords[0].endIndex = newEnd;
        records = [
            ...copiedRecords,
            {
                opcode: SdfOpcode.Transform,
                materialId: 0,
                endIndex: newEnd,
                params: [sanitizeFloat(brush.center.x, 0), sanitizeFloat(brush.center.y, 0), sanitizeFloat(brush.center.z, 0), 1],
                invQuat: [1, 0, 0, 0],
            },
            {
                opcode: SdfOpcode.Sphere,
                materialId,
                endIndex: newEnd,
                params: [effectiveRadius, 0, 0, 1],
                invQuat: [1, 0, 0, 0],
            },
        ];
    } else {
        const newEnd = copiedRecords.length + 3;
        for (const rec of copiedRecords) rec.endIndex += 1;
        records = [
            { opcode: targetOp, materialId: 0, endIndex: newEnd, params: [blendRadius, 0, 0, 1], invQuat: [1, 0, 0, 0] },
            ...copiedRecords,
            {
                opcode: SdfOpcode.Transform,
                materialId: 0,
                endIndex: newEnd,
                params: [sanitizeFloat(brush.center.x, 0), sanitizeFloat(brush.center.y, 0), sanitizeFloat(brush.center.z, 0), 1],
                invQuat: [1, 0, 0, 0],
            },
            {
                opcode: SdfOpcode.Sphere,
                materialId,
                endIndex: newEnd,
                params: [effectiveRadius, 0, 0, 1],
                invQuat: [1, 0, 0, 0],
            },
        ];
    }

    const result: SdfProgram = { records, profiles, sweepPaths };
    finalizeSdfProgram(result);
    return result;
}

export function solveHermiteQef(
    samples: readonly QefSample[],
    cellMin: Vec3,
    cellMax: Vec3,
    regularization = 0.02,
    clampToCellBounds = true,
): QefSolveResult {
    const ata = [
        [0, 0, 0],
        [0, 0, 0],
        [0, 0, 0],
    ];
    let atbX = 0;
    let atbY = 0;
    let atbZ = 0;
    let massX = 0;
    let massY = 0;
    let massZ = 0;
    let btb = 0;
    let count = 0;

    for (const sample of samples) {
        const { position, normal } = sample;
        if (!Number.isFinite(position.x) || !Number.isFinite(position.y) || !Number.isFinite(position.z)) continue;
        const normLen = Math.hypot(normal.x, normal.y, normal.z);
        if (!Number.isFinite(normLen) || normLen < 1e-5) continue;
        const nx = normal.x / normLen;
        const ny = normal.y / normLen;
        const nz = normal.z / normLen;
        const offset = nx * position.x + ny * position.y + nz * position.z;

        ata[0][0] += nx * nx; ata[0][1] += nx * ny; ata[0][2] += nx * nz;
        ata[1][0] += ny * nx; ata[1][1] += ny * ny; ata[1][2] += ny * nz;
        ata[2][0] += nz * nx; ata[2][1] += nz * ny; ata[2][2] += nz * nz;
        atbX += nx * offset;
        atbY += ny * offset;
        atbZ += nz * offset;
        massX += position.x;
        massY += position.y;
        massZ += position.z;
        btb += offset * offset;
        ++count;
    }

    if (count === 0) {
        return {
            position: {
                x: (cellMin.x + cellMax.x) * 0.5,
                y: (cellMin.y + cellMax.y) * 0.5,
                z: (cellMin.z + cellMax.z) * 0.5,
            },
            residual: 0,
            clamped: false,
            sampleCount: 0,
        };
    }

    const invCount = 1 / count;
    massX *= invCount;
    massY *= invCount;
    massZ *= invCount;

    const rhsX = atbX - (ata[0][0] * massX + ata[0][1] * massY + ata[0][2] * massZ);
    const rhsY = atbY - (ata[1][0] * massX + ata[1][1] * massY + ata[1][2] * massZ);
    const rhsZ = atbZ - (ata[2][0] * massX + ata[2][1] * massY + ata[2][2] * massZ);

    const vals = [
        [ata[0][0], ata[0][1], ata[0][2]],
        [ata[1][0], ata[1][1], ata[1][2]],
        [ata[2][0], ata[2][1], ata[2][2]],
    ];
    const vecs = [
        [1, 0, 0],
        [0, 1, 0],
        [0, 0, 1],
    ];

    for (let sweep = 0; sweep < 16; ++sweep) {
        let p = 0;
        let q = 1;
        let maxOff = Math.abs(vals[0][1]);
        if (Math.abs(vals[0][2]) > maxOff) { p = 0; q = 2; maxOff = Math.abs(vals[0][2]); }
        if (Math.abs(vals[1][2]) > maxOff) { p = 1; q = 2; maxOff = Math.abs(vals[1][2]); }
        if (maxOff < 1e-7) break;

        const diagP = vals[p][p];
        const diagQ = vals[q][q];
        const offPQ = vals[p][q];
        const tau = (diagQ - diagP) / (2 * offPQ);
        const tangent = tau >= 0 ? 1 / (tau + Math.sqrt(1 + tau * tau)) : -1 / (-tau + Math.sqrt(1 + tau * tau));
        const cosTheta = 1 / Math.sqrt(1 + tangent * tangent);
        const sinTheta = tangent * cosTheta;

        vals[p][p] = diagP - tangent * offPQ;
        vals[q][q] = diagQ + tangent * offPQ;
        vals[p][q] = 0;
        vals[q][p] = 0;

        for (let row = 0; row < 3; ++row) {
            if (row === p || row === q) continue;
            const rp = vals[row][p];
            const rq = vals[row][q];
            vals[row][p] = cosTheta * rp - sinTheta * rq;
            vals[p][row] = vals[row][p];
            vals[row][q] = sinTheta * rp + cosTheta * rq;
            vals[q][row] = vals[row][q];
        }
        for (let row = 0; row < 3; ++row) {
            const vp = vecs[row][p];
            const vq = vecs[row][q];
            vecs[row][p] = cosTheta * vp - sinTheta * vq;
            vecs[row][q] = sinTheta * vp + cosTheta * vq;
        }
    }

    const maxEigen = Math.max(vals[0][0], vals[1][1], vals[2][2]);
    const reg = clamp(regularization, 0, 1);
    const regSq = reg * reg;
    const cutoff = Math.max(maxEigen * 1e-3, 1e-5);

    let deltaX = 0;
    let deltaY = 0;
    let deltaZ = 0;
    for (let mode = 0; mode < 3; ++mode) {
        const eigenVal = vals[mode][mode];
        if (eigenVal <= cutoff) continue;
        const proj = vecs[0][mode] * rhsX + vecs[1][mode] * rhsY + vecs[2][mode] * rhsZ;
        const weight = eigenVal / (eigenVal * eigenVal + regSq);
        const scale = proj * weight;
        deltaX += vecs[0][mode] * scale;
        deltaY += vecs[1][mode] * scale;
        deltaZ += vecs[2][mode] * scale;
    }

    let x = massX + deltaX;
    let y = massY + deltaY;
    let z = massZ + deltaZ;
    let clamped = false;
    if (!Number.isFinite(x) || !Number.isFinite(y) || !Number.isFinite(z)) {
        x = massX; y = massY; z = massZ;
        clamped = true;
    }
    if (clampToCellBounds) {
        const cx = clamp(x, cellMin.x, cellMax.x);
        const cy = clamp(y, cellMin.y, cellMax.y);
        const cz = clamp(z, cellMin.z, cellMax.z);
        if (cx !== x || cy !== y || cz !== z) clamped = true;
        x = cx; y = cy; z = cz;
    }

    const ax = ata[0][0] * x + ata[0][1] * y + ata[0][2] * z;
    const ay = ata[1][0] * x + ata[1][1] * y + ata[1][2] * z;
    const az = ata[2][0] * x + ata[2][1] * y + ata[2][2] * z;
    const residual = Math.max(x * ax + y * ay + z * az - 2 * (x * atbX + y * atbY + z * atbZ) + btb, 0);

    return { position: { x, y, z }, residual, clamped, sampleCount: count };
}

function refineCrossing(
    program: SdfProgram,
    start: Vec3,
    end: Vec3,
    startVal: number,
    endVal: number,
    iterations: number,
): Vec3 {
    const span = endVal - startVal;
    const linearT = Math.abs(span) > 1e-8 ? clamp01(-startVal / span) : 0.5;
    const lerpAt = (t: number): Vec3 => ({
        x: start.x + (end.x - start.x) * t,
        y: start.y + (end.y - start.y) * t,
        z: start.z + (end.z - start.z) * t,
    });
    if (iterations <= 0) return lerpAt(linearT);

    let negT = startVal < 0 ? 0 : 1;
    let posT = startVal < 0 ? 1 : 0;
    let best = lerpAt(linearT);
    const linearVal = evaluateSdfProgram(program, best).distance;
    if (Number.isFinite(linearVal)) {
        if (linearVal < 0) negT = linearT;
        else posT = linearT;
    }

    for (let step = 0; step < iterations; ++step) {
        const midT = 0.5 * (negT + posT);
        best = lerpAt(midT);
        const midVal = evaluateSdfProgram(program, best).distance;
        if (!Number.isFinite(midVal) || Math.abs(midVal) <= 1e-6) break;
        if (midVal < 0) negT = midT;
        else posT = midT;
    }
    return best;
}

function triangleCrossLenSq(verts: readonly number[], i0: number, i1: number, i2: number): number {
    const a0 = i0 * 3;
    const b0 = i1 * 3;
    const c0 = i2 * 3;
    const e1x = verts[b0] - verts[a0];
    const e1y = verts[b0 + 1] - verts[a0 + 1];
    const e1z = verts[b0 + 2] - verts[a0 + 2];
    const e2x = verts[c0] - verts[a0];
    const e2y = verts[c0 + 1] - verts[a0 + 1];
    const e2z = verts[c0 + 2] - verts[a0 + 2];
    const cx = e1y * e2z - e1z * e2y;
    const cy = e1z * e2x - e1x * e2z;
    const cz = e1x * e2y - e1y * e2x;
    return cx * cx + cy * cy + cz * cz;
}

export function extractDualContourMesh(program: SdfProgram, rawSettings: DualContourSettings): DualContourMeshData {
    const stats: DualContourStats = {
        activeCells: 0,
        clampedVertices: 0,
        emittedQuads: 0,
        droppedDegenerateTriangles: 0,
        droppedZeroQuads: 0,
    };
    if (!isSdfProgramValid(program)) {
        return {
            positions: new Float32Array(0),
            normals: new Float32Array(0),
            uvs: new Float32Array(0),
            indices: new Uint32Array(0),
            materialIds: new Uint32Array(0),
            stats,
        };
    }

    const resolution = Math.floor(clamp(rawSettings.resolution ?? 24, 4, 96));
    const qefRegularization = clamp(rawSettings.qefRegularization ?? 0.02, 0, 1);
    const clampToCellBounds = rawSettings.clampToCellBounds ?? true;
    const rootFindIterations = Math.floor(clamp(rawSettings.rootFindIterations ?? 6, 0, 12));
    const normalEpsilon = clamp(rawSettings.normalEpsilon ?? 1e-3, 1e-5, 0.1);
    const dropDegenerateTriangles = rawSettings.dropDegenerateTriangles ?? true;
    const degenerateAreaEpsilon = clamp(rawSettings.degenerateAreaEpsilon ?? 1e-12, 0, 1e-4);

    const boundsMin = rawSettings.boundsMin;
    const sizeX = Math.max(rawSettings.boundsMax.x - boundsMin.x, 1e-3);
    const sizeY = Math.max(rawSettings.boundsMax.y - boundsMin.y, 1e-3);
    const sizeZ = Math.max(rawSettings.boundsMax.z - boundsMin.z, 1e-3);
    const stepX = sizeX / resolution;
    const stepY = sizeY / resolution;
    const stepZ = sizeZ / resolution;
    const sampleDim = resolution + 1;

    const sampleIndex = (x: number, y: number, z: number): number => x + y * sampleDim + z * sampleDim * sampleDim;
    const cellIndex = (x: number, y: number, z: number): number => x + y * resolution + z * resolution * resolution;

    const field = new Float32Array(sampleDim * sampleDim * sampleDim);
    for (let z = 0; z < sampleDim; ++z) {
        for (let y = 0; y < sampleDim; ++y) {
            for (let x = 0; x < sampleDim; ++x) {
                const dist = evaluateSdfProgram(program, {
                    x: boundsMin.x + x * stepX,
                    y: boundsMin.y + y * stepY,
                    z: boundsMin.z + z * stepZ,
                }).distance;
                field[sampleIndex(x, y, z)] = Number.isFinite(dist) ? dist : 1e6;
            }
        }
    }

    const cellToVertex = new Uint32Array(resolution * resolution * resolution);
    cellToVertex.fill(kNoVertex);

    const positions: number[] = [];
    const normals: number[] = [];
    const uvs: number[] = [];
    const indices: number[] = [];
    const materialIds: number[] = [];

    for (let cellZ = 0; cellZ < resolution; ++cellZ) {
        for (let cellY = 0; cellY < resolution; ++cellY) {
            for (let cellX = 0; cellX < resolution; ++cellX) {
                let insideMask = 0;
                const cornerValues = new Array<number>(8);
                for (let c = 0; c < 8; ++c) {
                    const [ox, oy, oz] = kCornerOffsets[c];
                    const dist = field[sampleIndex(cellX + ox, cellY + oy, cellZ + oz)];
                    cornerValues[c] = dist;
                    if (dist < 0) insideMask |= 1 << c;
                }
                if (insideMask === 0 || insideMask === 0xff) continue;

                const cellMin: Vec3 = {
                    x: boundsMin.x + cellX * stepX,
                    y: boundsMin.y + cellY * stepY,
                    z: boundsMin.z + cellZ * stepZ,
                };
                const cellMax: Vec3 = { x: cellMin.x + stepX, y: cellMin.y + stepY, z: cellMin.z + stepZ };
                const samples: QefSample[] = [];
                for (const [cornerA, cornerB] of kCellEdges) {
                    const valA = cornerValues[cornerA];
                    const valB = cornerValues[cornerB];
                    if ((valA < 0) === (valB < 0)) continue;
                    const [ax, ay, az] = kCornerOffsets[cornerA];
                    const [bx, by, bz] = kCornerOffsets[cornerB];
                    const posA: Vec3 = { x: cellMin.x + ax * stepX, y: cellMin.y + ay * stepY, z: cellMin.z + az * stepZ };
                    const posB: Vec3 = { x: cellMin.x + bx * stepX, y: cellMin.y + by * stepY, z: cellMin.z + bz * stepZ };
                    const crossing = refineCrossing(program, posA, posB, valA, valB, rootFindIterations);
                    samples.push({ position: crossing, normal: estimateSdfNormal(program, crossing, normalEpsilon) });
                }
                if (samples.length === 0) continue;

                const solved = solveHermiteQef(samples, cellMin, cellMax, qefRegularization, clampToCellBounds);
                if (solved.clamped) ++stats.clampedVertices;

                const evalRes = evaluateSdfProgram(program, solved.position);
                const vertexNormal = estimateSdfNormal(program, solved.position, normalEpsilon);
                const vertexId = positions.length / 3;
                positions.push(solved.position.x, solved.position.y, solved.position.z);
                normals.push(vertexNormal.x, vertexNormal.y, vertexNormal.z);

                const absX = Math.abs(vertexNormal.x);
                const absY = Math.abs(vertexNormal.y);
                const absZ = Math.abs(vertexNormal.z);
                if (absX >= absY && absX >= absZ) {
                    uvs.push((solved.position.z - boundsMin.z) / sizeZ, (solved.position.y - boundsMin.y) / sizeY);
                } else if (absZ >= absY) {
                    uvs.push((solved.position.x - boundsMin.x) / sizeX, (solved.position.y - boundsMin.y) / sizeY);
                } else {
                    uvs.push((solved.position.x - boundsMin.x) / sizeX, (solved.position.z - boundsMin.z) / sizeZ);
                }
                materialIds.push(evalRes.materialId);
                cellToVertex[cellIndex(cellX, cellY, cellZ)] = vertexId;
                ++stats.activeCells;
            }
        }
    }

    const emitTriangle = (i0: number, i1: number, i2: number): boolean => {
        if (i0 === i1 || i1 === i2 || i2 === i0) {
            ++stats.droppedDegenerateTriangles;
            return false;
        }
        if (dropDegenerateTriangles && triangleCrossLenSq(positions, i0, i1, i2) <= degenerateAreaEpsilon) {
            ++stats.droppedDegenerateTriangles;
            return false;
        }
        indices.push(i0, i1, i2);
        return true;
    };

    const emitQuad = (v0: number, v1: number, v2: number, v3: number, flip: boolean): void => {
        if (v0 === kNoVertex || v1 === kNoVertex || v2 === kNoVertex || v3 === kNoVertex) return;
        const q0 = v0;
        const q1 = flip ? v3 : v1;
        const q2 = v2;
        const q3 = flip ? v1 : v3;

        const minDiag02 = Math.min(triangleCrossLenSq(positions, q0, q1, q2), triangleCrossLenSq(positions, q0, q2, q3));
        const minDiag13 = Math.min(triangleCrossLenSq(positions, q1, q2, q3), triangleCrossLenSq(positions, q1, q3, q0));
        let emitted = false;
        if (minDiag13 > minDiag02) {
            emitted = emitTriangle(q1, q2, q3) || emitted;
            emitted = emitTriangle(q1, q3, q0) || emitted;
        } else {
            emitted = emitTriangle(q0, q1, q2) || emitted;
            emitted = emitTriangle(q0, q2, q3) || emitted;
        }
        if (emitted) ++stats.emittedQuads;
        else ++stats.droppedZeroQuads;
    };

    for (let axis = 0; axis < 3; ++axis) {
        const uAxis = (axis + 1) % 3;
        const vAxis = (axis + 2) % 3;
        for (let z = 0; z < sampleDim; ++z) {
            for (let y = 0; y < sampleDim; ++y) {
                for (let x = 0; x < sampleDim; ++x) {
                    const edgeStart: [number, number, number] = [x, y, z];
                    if (edgeStart[axis] >= resolution) continue;
                    if (edgeStart[uAxis] === 0 || edgeStart[uAxis] >= resolution) continue;
                    if (edgeStart[vAxis] === 0 || edgeStart[vAxis] >= resolution) continue;
                    const edgeEnd: [number, number, number] = [x, y, z];
                    edgeEnd[axis] += 1;

                    const startDist = field[sampleIndex(edgeStart[0], edgeStart[1], edgeStart[2])];
                    const endDist = field[sampleIndex(edgeEnd[0], edgeEnd[1], edgeEnd[2])];
                    if ((startDist < 0) === (endDist < 0)) continue;

                    const adj0: [number, number, number] = [x, y, z]; adj0[uAxis] -= 1; adj0[vAxis] -= 1;
                    const adj1: [number, number, number] = [x, y, z]; adj1[vAxis] -= 1;
                    const adj2: [number, number, number] = [x, y, z];
                    const adj3: [number, number, number] = [x, y, z]; adj3[uAxis] -= 1;

                    emitQuad(
                        cellToVertex[cellIndex(adj0[0], adj0[1], adj0[2])],
                        cellToVertex[cellIndex(adj1[0], adj1[1], adj1[2])],
                        cellToVertex[cellIndex(adj2[0], adj2[1], adj2[2])],
                        cellToVertex[cellIndex(adj3[0], adj3[1], adj3[2])],
                        startDist >= 0,
                    );
                }
            }
        }
    }

    return {
        positions: new Float32Array(positions),
        normals: new Float32Array(normals),
        uvs: new Float32Array(uvs),
        indices: new Uint32Array(indices),
        materialIds: new Uint32Array(materialIds),
        stats,
    };
}

export function analyzeMeshTopology(mesh: Pick<DualContourMeshData, 'positions' | 'indices'>): MeshTopologyStats {
    const edgeCounts = new Map<string, { forward: number; backward: number }>();
    let degenerateTriangles = 0;
    const triCount = Math.floor(mesh.indices.length / 3);
    const verts = Array.from(mesh.positions);

    for (let t = 0; t < triCount; ++t) {
        const i0 = mesh.indices[t * 3];
        const i1 = mesh.indices[t * 3 + 1];
        const i2 = mesh.indices[t * 3 + 2];
        if (triangleCrossLenSq(verts, i0, i1, i2) <= 1e-12) ++degenerateTriangles;
        const tri = [i0, i1, i2];
        for (let k = 0; k < 3; ++k) {
            const a = tri[k];
            const b = tri[(k + 1) % 3];
            if (a === b) continue;
            const lo = a < b ? a : b;
            const hi = a < b ? b : a;
            const key = `${lo}:${hi}`;
            let entry = edgeCounts.get(key);
            if (!entry) {
                entry = { forward: 0, backward: 0 };
                edgeCounts.set(key, entry);
            }
            if (a < b) ++entry.forward;
            else ++entry.backward;
        }
    }

    let boundaryEdges = 0;
    let nonManifoldEdges = 0;
    let inconsistentEdges = 0;
    for (const entry of edgeCounts.values()) {
        const total = entry.forward + entry.backward;
        if (total === 1) ++boundaryEdges;
        else if (total > 2) ++nonManifoldEdges;
        else if (entry.forward !== 1 || entry.backward !== 1) ++inconsistentEdges;
    }

    return {
        boundaryEdges,
        nonManifoldEdges,
        inconsistentEdges,
        degenerateTriangles,
        isWatertight: boundaryEdges === 0 && nonManifoldEdges === 0 && inconsistentEdges === 0,
    };
}

export function createThreeBufferGeometry<TGeometry extends BufferGeometryLike>(
    mesh: DualContourMeshData,
    constructors: ThreeGeometryConstructors<TGeometry>,
): TGeometry {
    const geometry = new constructors.BufferGeometry();
    geometry.setAttribute('position', new constructors.BufferAttribute(mesh.positions, 3));
    geometry.setAttribute('normal', new constructors.BufferAttribute(mesh.normals, 3));
    geometry.setAttribute('uv', new constructors.BufferAttribute(mesh.uvs, 2));
    geometry.setIndex(new constructors.BufferAttribute(mesh.indices, 1));
    geometry.computeBoundingBox?.();
    geometry.computeBoundingSphere?.();
    return geometry;
}
