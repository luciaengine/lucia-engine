// The connected-surface walker, biomass, relief and tuft placement are upstream
// WeedsJS. See upstream/LICENSE.txt. This adapter serializes its near tier.
import { readFileSync, writeFileSync, mkdirSync, existsSync, renameSync } from 'node:fs';
import { basename, join } from 'node:path';
import { createHash } from 'node:crypto';
import { BufferGeometry, Float32BufferAttribute, Vector3, Matrix3, Matrix4, Box3, MathUtils, Triangle } from 'three';
import { cellSeed } from './upstream/seed.js';
import { createSurfaceField } from './upstream/surface-field.js';
import { getSurfaceData } from './upstream/surface-geometry.js';
import { surfacePixels } from './upstream/surface-map.js';
import { CoatCharts, encodePatch } from './surface-glb.mjs';

const [requestPath, directory] = process.argv.slice(2);
const input = JSON.parse(readFileSync(requestPath, 'utf8'));
const meshData = input.meshFile ? JSON.parse(readFileSync(input.meshFile, 'utf8')) : input;
const geometry = new BufferGeometry();
geometry.setAttribute('position', new Float32BufferAttribute(meshData.position, 3));
geometry.setIndex(meshData.indices);
const bounds = new Box3(),
    species = ['cushionMoss', 'featherMoss', 'starMoss', 'goldenLichen', 'silverLichen'];
const stamps = input.stamps.map((s) => {
    const basis = new Matrix3().fromArray(s.basis),
        center = new Vector3(...s.position);
    const radius = new Vector3().fromArray(s.basis).length() / 2;
    const rawDensity = s.density === undefined ? 1 : Number(s.density);
    const density = Number.isFinite(rawDensity) ? Math.max(0, rawDensity) : 1;
    bounds.union(new Box3(center.clone(), center.clone()).expandByScalar(radius + 0.09));
    return {
        ...s,
        density,
        mossOnly: Boolean(s.mossOnly),
        center,
        radius,
        inverse: basis.clone().invert(),
        toLocalNormal: basis.clone().transpose(),
        triangles: []
    };
});
const options = { geometry, spacing: 0.034, coverage: 0, seed: 713 };
// Author locally upfront on dense meshes instead of walking the full mesh before overflowing budget.
let field;
if (geometry.attributes.position.count > 4500 && !bounds.isEmpty()) {
    field = createSurfaceField({ ...options, bounds });
} else {
    try {
        field = createSurfaceField(options);
    } catch (error) {
        if (!(error instanceof RangeError) || !error.message.includes('Surface sample budget exceeded')) throw error;
        field = createSurfaceField({ ...options, bounds });
    }
}
const targets = stamps.filter(s => s.bake !== false);
const coatStamps = stamps.filter((s) => !s.mossOnly);
const coatTargets = targets.filter((s) => !s.mossOnly);
const hasMossOnly = stamps.some((s) => s.mossOnly);
const initialFieldState = hasMossOnly && coatTargets.length ? field.snapshot() : null;
for (const s of stamps) {
    if (s.bake === false && !targets.some(t => t.center.distanceTo(s.center) <= t.radius + s.radius + .18)) continue;
    // Brush history is stored in scene entities. Replay in authored order on one
    // field so two overlapping dabs take the upstream maximum and blend once.
    field.paint(s.center, {
        faceIndex: s.face,
        radius: s.radius,
        species: species[s.preset],
        strength: s.opacity
    });
}
const maxDensity = stamps.reduce((best, s) => Math.max(best, s.density), 0);
const detailDensity = Math.max(0, 2074 * maxDensity);
const maxTufts = Math.min(100000, Math.max(0, Math.round(Math.max(4240, field.net.surfaceArea * 2074) * maxDensity)));
const { index, attributes, tufts } = getSurfaceData(field, {
    lod: 'near',
    maxTufts,
    detailDensity
});
const grain = surfacePixels();
// Adapted from WeedsJS surfacePrint and the near coat material in surface-cover.js (MIT).
// Sample the print inside each atlas texel, where the shader would evaluate it.
function surfaceInk(vertices, weights) {
    const p = [0, 0, 0],
        n = [0, 0, 0],
        surfaceNormal = new Vector3(),
        color = [0, 0, 0];
    let mass = 0,
        crust = 0,
        moisture = 0;
    for (let i = 0; i < 3; ++i) {
        const v = vertices[i],
            w = weights[i];
        for (let k = 0; k < 3; ++k) {
            p[k] += v.print.getComponent(k) * w;
            n[k] += v.axis.getComponent(k) * w;
            color[k] += v.rgba[k] * w;
        }
        surfaceNormal.addScaledVector(v.n, w);
        moisture += v.moisture * w;
        mass += v.mass * w;
        crust += v.crust * w;
    }
    const weights3 = n.map((x) => x ** 4);
    const sum = Math.max(0.001, weights3[0] + weights3[1] + weights3[2]);
    function sample(u, v, ch, period = 0.175) {
        const repeat = (x) => ((x % grain.width) + grain.width) % grain.width;
        const x = (u * grain.width) / period - 0.5,
            y = (v * grain.height) / period - 0.5;
        const i = Math.floor(x),
            j = Math.floor(y);
        const byte = (a, b) => grain.data[4 * (repeat(b) * grain.width + repeat(a)) + ch] / 255;
        return MathUtils.lerp(
            MathUtils.lerp(byte(i, j), byte(i + 1, j), x - i),
            MathUtils.lerp(byte(i, j + 1), byte(i + 1, j + 1), x - i),
            y - j
        );
    }
    const axesUV = [
        [p[2], p[1]],
        [p[0], p[2]],
        [p[0], p[1]]
    ];
    const channel = (axis, ch, period = 0.175) => (sample(...axesUV[axis], ch, period) * weights3[axis]) / sum;
    const project = (ch, period = 0.175) =>
        channel(0, ch, period) + channel(1, ch, period) + channel(2, ch, period);
    const green = project(1),
        weave = MathUtils.lerp(project(0), green, crust) - 0.493;
    const macro = MathUtils.lerp(project(0, 0.46), project(1, 0.46), crust) - 0.493;
    const breakup =
        (weave * 0.36 + macro * 0.24 + (green - 0.5) * 0.11) * MathUtils.smoothstep(mass, 0.036, 0.32);
    const grad = (axis, ch) => channel(axis, ch) - ((128 / 255) * weights3[axis]) / sum;
    const slope = new Vector3(grad(1, 2) + grad(2, 2), grad(0, 3) + grad(2, 3), grad(0, 2) + grad(1, 3));
    const axis = surfaceNormal.normalize();
    slope.addScaledVector(axis, -slope.dot(axis));
    const normal = axis.addScaledVector(slope, -Math.min(1.71, 0.221 / 0.175)).normalize();
    return {
        rgba: [
            ...color.map((x) => x * Math.max(0.197, 1 + 1.419 * weave)),
            MathUtils.smoothstep(mass + breakup, 0.075, 0.52)
        ],
        normal,
        roughness: MathUtils.clamp(0.956 - moisture * 0.289 - 0.135 * weave, 0.48, 0.993)
    };
}
const v = () => new Vector3();
// Partition only the exported triangles. They retain the same positions, pigment
// and normals on both sides of each ownership boundary.
function closest(p, candidates = stamps) {
    let owner = candidates[0],
        best = Infinity;
    for (const s of candidates) {
        const d = p.distanceToSquared(s.center) / (s.radius * s.radius);
        if (d < best) {
            best = d;
            owner = s;
        }
    }
    return owner;
}
function buildRootProjector(surfaceIndex, surfaceAttributes) {
    const cellSize = 0.06;
    const grid = new Map();
    const cellKey = (x, y, z) => `${x},${y},${z}`;
    const tris = [];
    for (let t = 0; t < surfaceIndex.length; t += 3) {
        const i0 = surfaceIndex[t],
            i1 = surfaceIndex[t + 1],
            i2 = surfaceIndex[t + 2];
        const a = v().fromArray(surfaceAttributes.position, 3 * i0);
        const b = v().fromArray(surfaceAttributes.position, 3 * i1);
        const c = v().fromArray(surfaceAttributes.position, 3 * i2);
        const tri = {
            a,
            b,
            c,
            triangle: new Triangle(a, b, c),
            ra: v().fromArray(surfaceAttributes.root, 3 * i0),
            rb: v().fromArray(surfaceAttributes.root, 3 * i1),
            rc: v().fromArray(surfaceAttributes.root, 3 * i2),
            na: v().fromArray(surfaceAttributes.baseNormal, 3 * i0),
            nb: v().fromArray(surfaceAttributes.baseNormal, 3 * i1),
            nc: v().fromArray(surfaceAttributes.baseNormal, 3 * i2)
        };
        const minX = Math.floor(Math.min(a.x, b.x, c.x) / cellSize);
        const maxX = Math.floor(Math.max(a.x, b.x, c.x) / cellSize);
        const minY = Math.floor(Math.min(a.y, b.y, c.y) / cellSize);
        const maxY = Math.floor(Math.max(a.y, b.y, c.y) / cellSize);
        const minZ = Math.floor(Math.min(a.z, b.z, c.z) / cellSize);
        const maxZ = Math.floor(Math.max(a.z, b.z, c.z) / cellSize);
        const id = tris.length;
        tris.push(tri);
        for (let x = minX; x <= maxX; ++x)
            for (let y = minY; y <= maxY; ++y)
                for (let z = minZ; z <= maxZ; ++z) {
                    const key = cellKey(x, y, z);
                    let bucket = grid.get(key);
                    if (!bucket) {
                        bucket = [];
                        grid.set(key, bucket);
                    }
                    bucket.push(id);
                }
    }
    const candidatePt = v(),
        bestPt = v(),
        bary = v(),
        baseNormal = v();
    return function projectToRoot(point) {
        const cx = Math.floor(point.x / cellSize),
            cy = Math.floor(point.y / cellSize),
            cz = Math.floor(point.z / cellSize);
        let bestTri = null,
            bestDistSq = Infinity;
        for (let dx = -1; dx <= 1; ++dx)
            for (let dy = -1; dy <= 1; ++dy)
                for (let dz = -1; dz <= 1; ++dz) {
                    const bucket = grid.get(cellKey(cx + dx, cy + dy, cz + dz));
                    if (!bucket) continue;
                    for (const id of bucket) {
                        const tri = tris[id];
                        tri.triangle.closestPointToPoint(point, candidatePt);
                        const d2 = candidatePt.distanceToSquared(point);
                        if (d2 < bestDistSq) {
                            bestDistSq = d2;
                            bestTri = tri;
                            bestPt.copy(candidatePt);
                        }
                    }
                }
        if (!bestTri) return point;
        Triangle.getBarycoord(bestPt, bestTri.a, bestTri.b, bestTri.c, bary);
        baseNormal
            .set(0, 0, 0)
            .addScaledVector(bestTri.na, bary.x)
            .addScaledVector(bestTri.nb, bary.y)
            .addScaledVector(bestTri.nc, bary.z)
            .normalize();
        return point
            .set(0, 0, 0)
            .addScaledVector(bestTri.ra, bary.x)
            .addScaledVector(bestTri.rb, bary.y)
            .addScaledVector(bestTri.rc, bary.z)
            .addScaledVector(baseNormal, 0.0005);
    };
}
const projectToRoot = targets.some((s) => s.mossOnly) ? buildRootProjector(index, attributes) : null;
mkdirSync(directory, { recursive: true });
function publish(bytes, prefix = '') {
    const file = prefix + createHash('sha256').update(bytes).digest('hex') + '.glb';
    if (!existsSync(join(directory, file))) {
        const temporary = join(directory, '.' + file + '.' + process.pid + '.tmp');
        writeFileSync(temporary, bytes);
        renameSync(temporary, join(directory, file));
    }
    return file;
}
for (const batch of tufts) {
    const { template } = batch;
    let templateScale = 1;
    for (let j = 0; j < template.color.length; ++j)
        if (Number.isFinite(template.color[j]) && template.color[j] > templateScale)
            templateScale = template.color[j];
    let file;
    for (let i = 0; i < batch.count; ++i) {
        const matrix = new Matrix4().fromArray(batch.matrix, 16 * i);
        const center = v().setFromMatrixPosition(matrix);
        const owner = closest(center);
        if (owner.bake === false) continue;
        if (maxDensity > 0 && owner.density < maxDensity) {
            const hash = cellSeed(
                713,
                Math.round(center.x * 1e4),
                Math.round(center.y * 1e4) ^ Math.imul(Math.round(center.z * 1e4), 0x9e3779b1)
            );
            if ((hash >>> 0) / 4294967296 >= owner.density / maxDensity) continue;
        }
        if (owner.mossOnly && projectToRoot) projectToRoot(center);
        if (!file) {
            const vertices = [];
            for (let j = 0; j < template.position.length; j += 3)
                vertices.push({
                    p: v().fromArray(template.position, j),
                    n: v().fromArray(template.normal, j),
                    rgba: [...template.color.slice(j, j + 3)].map(x => x / templateScale).concat(1)
                });
            const triangles = [];
            for (let j = 0; j < template.index.length; j += 3)
                triangles.push([vertices[template.index[j]], vertices[template.index[j+1]], vertices[template.index[j+2]]]);
            const identity = { center: v(), inverse: new Matrix3(), toLocalNormal: new Matrix3() };
            file = publish(encodePatch(triangles, identity, surfaceInk), 'Tuft-');
        }
        const rawColor = [
            batch.color[3 * i] * templateScale,
            batch.color[3 * i + 1] * templateScale,
            batch.color[3 * i + 2] * templateScale
        ].map((x) => (Number.isFinite(x) ? Math.max(0, x) : 0));
        const maxChannel = Math.max(rawColor[0], rawColor[1], rawColor[2]);
        const color = maxChannel > 1 ? rawColor.map((x) => x / maxChannel) : rawColor;
        const instances = owner.tufts ??= [];
        const basis = new Matrix3().setFromMatrix4(matrix).premultiply(owner.inverse);
        instances.push({ model: file, position: center.sub(owner.center).applyMatrix3(owner.inverse).toArray(),
            basis: basis.toArray(), color });
    }
}
if (coatTargets.length) {
    let coatIndex = index,
        coatAttributes = attributes;
    if (hasMossOnly) {
        field.restore(initialFieldState);
        for (const s of coatStamps) {
            if (s.bake === false && !coatTargets.some((t) => t.center.distanceTo(s.center) <= t.radius + s.radius + 0.18))
                continue;
            field.paint(s.center, {
                faceIndex: s.face,
                radius: s.radius,
                species: species[s.preset],
                strength: s.opacity
            });
        }
        ({ index: coatIndex, attributes: coatAttributes } = getSurfaceData(field, {
            lod: 'near',
            maxTufts: 0,
            detailDensity: 0
        }));
    }
    const vertices = new Map();
    function coatVertex(i) {
        if (!vertices.has(i)) {
            const p = v().fromArray(coatAttributes.position, 3 * i),
                n = v().fromArray(coatAttributes.normal, 3 * i);
            vertices.set(i, {
                p,
                n,
                print: v()
                    .fromArray(coatAttributes.root, 3 * i)
                    .lerp(p, 0.782),
                axis: v()
                    .fromArray(coatAttributes.baseNormal, 3 * i)
                    .lerp(n, 0.842),
                mass: coatAttributes.layer[4 * i],
                moisture: coatAttributes.layer[4 * i + 1],
                crust: coatAttributes.layer[4 * i + 2],
                rgba: [...coatAttributes.color.subarray(i * 3, i * 3 + 3), 1]
            });
        }
        return vertices.get(i);
    }
    for (let t = 0; t < coatIndex.length; t += 3) {
        const triangle = [coatVertex(coatIndex[t]), coatVertex(coatIndex[t + 1]), coatVertex(coatIndex[t + 2])];
        if (triangle.every((a) => a.mass <= 0.036)) continue;
        const owner = closest(
            v().add(triangle[0].p).add(triangle[1].p).add(triangle[2].p).divideScalar(3),
            coatStamps
        );
        if (owner.bake !== false) owner.triangles.push(triangle);
    }
}
const charts = new CoatCharts();
for (const s of coatTargets) {
    if (!s.previous || s.previous !== basename(s.previous) || !s.previous.endsWith('.glb')) continue;
    const path = join(directory, s.previous);
    if (existsSync(path)) {
        try {
            charts.load(readFileSync(path));
        } catch {
            // Previous charts are a cache. Rebuild them from the authored field.
        }
    }
}
const output = stamps.map(s => {
    if (s.bake === false || s.mossOnly || !s.triangles.length) return null;
    return publish(encodePatch(s.triangles, s, surfaceInk, s.tufts, charts));
});
writeFileSync(requestPath, JSON.stringify(input.instanceData ? output.map((model, i) => ({ model, tufts: stamps[i].tufts ?? [] })) : output));
