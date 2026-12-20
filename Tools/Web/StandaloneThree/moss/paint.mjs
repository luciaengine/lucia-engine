// The connected-surface walker, biomass, relief and tuft placement are upstream
// WeedsJS. See upstream/LICENSE.txt. This adapter serializes its near tier.
import { readFileSync, writeFileSync, mkdirSync, existsSync, renameSync } from 'node:fs';
import { basename, join } from 'node:path';
import { createHash } from 'node:crypto';
import { BufferGeometry, Float32BufferAttribute, Vector3, Matrix3, Matrix4, Box3, MathUtils } from 'three';
import { createSurfaceField } from './upstream/surface-field.js';
import { getSurfaceData } from './upstream/surface-geometry.js';
import { surfacePixels } from './upstream/surface-map.js';
import { CoatCharts, encodePatch } from './surface-glb.mjs';

const [requestPath, directory] = process.argv.slice(2);
const input = JSON.parse(readFileSync(requestPath, 'utf8'));
const geometry = new BufferGeometry();
geometry.setAttribute('position', new Float32BufferAttribute(input.position, 3));
geometry.setIndex(input.indices);
const bounds = new Box3(),
    species = ['cushionMoss', 'featherMoss', 'starMoss', 'goldenLichen', 'silverLichen'];
const stamps = input.stamps.map((s) => {
    const basis = new Matrix3().fromArray(s.basis),
        center = new Vector3(...s.position);
    const radius = new Vector3().fromArray(s.basis).length() / 2;
    bounds.union(new Box3(center.clone(), center.clone()).expandByScalar(radius + 0.09));
    return {
        ...s,
        center,
        radius,
        inverse: basis.clone().invert(),
        toLocalNormal: basis.clone().transpose(),
        triangles: []
    };
});
const options = { geometry, spacing: 0.034, coverage: 0, seed: 713 };
// Keep the host sampling network and detail anchors stable as the brush moves.
// Upstream's bounded sampler can also author a local region of a dense scan.
let field;
try {
    field = createSurfaceField(options);
} catch (error) {
    if (!(error instanceof RangeError) || !error.message.includes('Surface sample budget exceeded')) throw error;
    field = createSurfaceField({ ...options, bounds });
}
const targets = stamps.filter(s => s.bake !== false);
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
const { index, attributes, tufts } = getSurfaceData(field, {
    lod: 'near',
    maxTufts: 4240,
    detailDensity: 2074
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
    function sample(u, v, ch) {
        const repeat = (x) => ((x % grain.width) + grain.width) % grain.width;
        const x = (u * grain.width) / 0.175 - 0.5,
            y = (v * grain.height) / 0.175 - 0.5;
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
    const channel = (axis, ch) => (sample(...axesUV[axis], ch) * weights3[axis]) / sum;
    const project = (ch) => channel(0, ch) + channel(1, ch) + channel(2, ch);
    const green = project(1),
        weave = MathUtils.lerp(project(0), green, crust) - 0.493;
    const breakup = (weave * 0.33 + (green - 0.5) * 0.094) * MathUtils.smoothstep(mass, 0.036, 0.202);
    const grad = (axis, ch) => channel(axis, ch) - ((128 / 255) * weights3[axis]) / sum;
    const slope = new Vector3(grad(1, 2) + grad(2, 2), grad(0, 3) + grad(2, 3), grad(0, 2) + grad(1, 3));
    const axis = surfaceNormal.normalize();
    slope.addScaledVector(axis, -slope.dot(axis));
    const normal = axis.addScaledVector(slope, -Math.min(1.71, 0.221 / 0.175)).normalize();
    return {
        rgba: [
            ...color.map((x) => x * Math.max(0.197, 1 + 1.419 * weave)),
            MathUtils.smoothstep(mass + breakup, 0.119, 0.293)
        ],
        normal,
        roughness: MathUtils.clamp(0.956 - moisture * 0.289 - 0.135 * weave, 0.48, 0.993)
    };
}
const v = () => new Vector3();
const vertices = new Map();
function coatVertex(i) {
    if (!vertices.has(i)) {
        const p = v().fromArray(attributes.position, 3 * i),
            n = v().fromArray(attributes.normal, 3 * i);
        vertices.set(i, {
            p,
            n,
            print: v()
                .fromArray(attributes.root, 3 * i)
                .lerp(p, 0.782),
            axis: v()
                .fromArray(attributes.baseNormal, 3 * i)
                .lerp(n, 0.842),
            mass: attributes.layer[4 * i],
            moisture: attributes.layer[4 * i + 1],
            crust: attributes.layer[4 * i + 2],
            rgba: [...attributes.color.subarray(i * 3, i * 3 + 3), 1]
        });
    }
    return vertices.get(i);
}
// Partition only the exported triangles. They retain the same positions, pigment
// and normals on both sides of each ownership boundary.
function closest(p) {
    let owner = stamps[0],
        best = Infinity;
    for (const s of stamps) {
        const d = p.distanceToSquared(s.center) / (s.radius * s.radius);
        if (d < best) {
            best = d;
            owner = s;
        }
    }
    return owner;
}
for (let t = 0; t < index.length; t += 3) {
    const triangle = [coatVertex(index[t]), coatVertex(index[t + 1]), coatVertex(index[t + 2])];
    if (triangle.every((a) => a.mass <= 0.036)) continue;
    const owner = closest(v().add(triangle[0].p).add(triangle[1].p).add(triangle[2].p).divideScalar(3));
    if (owner.bake !== false) owner.triangles.push(triangle);
}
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
    let file;
    for (let i = 0; i < batch.count; ++i) {
        const matrix = new Matrix4().fromArray(batch.matrix, 16 * i);
        const center = v().setFromMatrixPosition(matrix);
        const owner = closest(center);
        if (owner.bake === false) continue;
        if (!file) {
            const vertices = [];
            for (let j = 0; j < template.position.length; j += 3)
                vertices.push({
                    p: v().fromArray(template.position, j),
                    n: v().fromArray(template.normal, j),
                    rgba: [...template.color.slice(j, j + 3)].map(x => x / 4).concat(1)
                });
            const triangles = [];
            for (let j = 0; j < template.index.length; j += 3)
                triangles.push([vertices[template.index[j]], vertices[template.index[j+1]], vertices[template.index[j+2]]]);
            const identity = { center: v(), inverse: new Matrix3(), toLocalNormal: new Matrix3() };
            file = publish(encodePatch(triangles, identity, surfaceInk), 'Tuft-');
        }
        const instances = owner.tufts ??= [];
        const basis = new Matrix3().setFromMatrix4(matrix).premultiply(owner.inverse);
        instances.push({ model: file, position: center.sub(owner.center).applyMatrix3(owner.inverse).toArray(),
            basis: basis.toArray(), color: [...batch.color.slice(3*i, 3*i+3)].map(x => 4*x) });
    }
}
const charts = new CoatCharts();
for (const s of targets) {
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
    if (s.bake === false || !s.triangles.length) return null;
    return publish(encodePatch(s.triangles, s, surfaceInk, s.tufts, charts));
});
writeFileSync(requestPath, JSON.stringify(input.instanceData ? output.map((model, i) => ({ model, tufts: stamps[i].tufts ?? [] })) : output));
