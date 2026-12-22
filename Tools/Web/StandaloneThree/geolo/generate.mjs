import { createHash, randomUUID } from 'node:crypto';
import { existsSync, mkdirSync, readFileSync, renameSync, writeFileSync, rmSync, statSync } from 'node:fs';
import { basename, join, relative, resolve } from 'node:path';
import { Matrix3, Quaternion, Vector3 } from 'three';
import { granite, resolutions } from './geometry.mjs';
import { bounds, packModel, readModel, surfaceLookup } from './model.mjs';

const requestFile = process.argv[2],
    q = JSON.parse(readFileSync(requestFile));
const root = resolve(q.assets),
    rocks = join(root, 'Models/GeoloJS/Generated'),
    moss = join(root, 'Models/Moss/Surfaces');
const levels = new Map(),
    lookups = new Map();
function surface(level) {
    if (!levels.has(level)) levels.set(level, level === 0 ? readModel(q.original) : granite(level));
    return levels.get(level);
}
function lookup(level, point) {
    if (!lookups.has(level)) lookups.set(level, surfaceLookup(surface(level)));
    return lookups.get(level)(point);
}
function publish(directory, prefix, bytes) {
    mkdirSync(directory, { recursive: true });
    const digest = createHash('sha256').update(bytes).digest('hex');
    const path = join(directory, prefix + digest + '.glb');
    if (!existsSync(path)) {
        const tmp = join(directory, '.' + randomUUID() + '.tmp');
        try {
            writeFileSync(tmp, bytes);
            renameSync(tmp, path);
        } finally {
            rmSync(tmp, { force: true });
        }
    }
    return path;
}
function rockModel(level) {
    if (level === 0) return q.original;
    const mesh = surface(level),
        data = [],
        views = [];
    let offset = 0;
    function put(bytes) {
        const view = views.length;
        views.push({ buffer: 0, byteOffset: offset, byteLength: bytes.length });
        const pad = Buffer.alloc(-bytes.length & 3);
        data.push(bytes, pad);
        offset += bytes.length + pad.length;
        return view;
    }
    const attributes = [mesh.position, mesh.normal, mesh.uv, mesh.indices];
    const accessors = attributes.map((a, i) => ({
        bufferView: put(Buffer.from(a.buffer, a.byteOffset, a.byteLength)),
        componentType: i === 3 ? 5125 : 5126,
        count: i === 3 ? a.length : mesh.position.length / 3,
        type: ['VEC3', 'VEC3', 'VEC2', 'SCALAR'][i],
    }));
    Object.assign(accessors[0], bounds(mesh.position));
    const images = ['color', 'normal', 'rough'].map((k) => ({
        mimeType: 'image/jpeg',
        bufferView: put(readFileSync(join(q.materials, 'Granite-' + k + '.jpg'))),
    }));
    const doc = {
        asset: { version: '2.0', generator: 'Lucia GeoloJS granite', extras: { segments: level, seed: 42 } },
        scene: 0,
        scenes: [{ nodes: [0] }],
        nodes: [{ mesh: 0 }],
        meshes: [
            {
                primitives: [
                    { attributes: { POSITION: 0, NORMAL: 1, TEXCOORD_0: 2 }, indices: 3, material: 0 },
                ],
            },
        ],
        materials: [
            {
                name: 'Granite',
                normalTexture: { index: 1 },
                pbrMetallicRoughness: {
                    baseColorTexture: { index: 0 },
                    metallicRoughnessTexture: { index: 2 },
                    metallicFactor: 0,
                },
            },
        ],
        textures: images.map((_, source) => ({ source })),
        images,
        bufferViews: views,
        buffers: [{ byteLength: offset }],
        accessors,
    };
    return publish(rocks, 'Granite-' + level + '-', packModel(doc, Buffer.concat(data)));
}
const mirror = (v) => v.setX(-v.x);
function project(point, from, to) {
    const old = lookup(from, point),
        next = lookup(to, point);
    return {
        point: point.clone().add(next.point).sub(old.point),
        rotation: new Quaternion().setFromUnitVectors(old.normal, next.normal),
    };
}
function projectPatch(patch) {
    const basis = new Matrix3().fromArray(patch.basis),
        inverse = basis.clone().invert();
    if (Math.abs(basis.determinant()) < 1e-12) throw Error('Moss patch has a singular transform');
    const current = mirror(new Vector3(...patch.position));
    const target = project(current, q.from, q.to).point;
    if (!patch.model) {
        if (!Array.isArray(patch.tufts)) return { position: mirror(target).toArray(), model: null };
        const tufts = patch.tufts.map((tuft) => {
            const point = mirror(new Vector3(...tuft.position).applyMatrix3(basis)).add(current);
            const mapped = project(point, q.from, q.to);
            const outBasis = new Array(9);
            const orientation = new Matrix3().fromArray(tuft.basis);
            for (let j = 0; j < 3; ++j) {
                const axis = new Vector3().fromArray(orientation.elements, 3 * j).applyMatrix3(basis);
                mirror(mirror(axis).applyQuaternion(mapped.rotation)).applyMatrix3(inverse).toArray(outBasis, 3 * j);
            }
            return {
                ...tuft,
                position: mirror(mapped.point.sub(target)).applyMatrix3(inverse).toArray(),
                basis: outBasis,
            };
        });
        return { position: mirror(target).toArray(), model: null, tufts };
    }
    const edited = readModel(patch.model);
    let bind = edited.doc.asset.extras?.geoloBind;
    if (bind) {
        const samePose =
            bind.placed.every((x, i) => Math.abs(x - patch.position[i]) < 1e-5) &&
            bind.basis.every((x, i) => Math.abs(x - patch.basis[i]) < 1e-6);
        if (!samePose) bind = null;
    }
    const input = bind ? resolve(root, bind.source) : resolve(patch.model);
    const file = join(moss, basename(input));
    if (!existsSync(file) || statSync(file).ino !== statSync(input).ino)
        throw Error('Unsupported painted model');
    const level = bind?.level ?? q.from,
        origin = mirror(new Vector3(...(bind?.position ?? patch.position)));
    if (q.to === level) return { model: file, position: mirror(origin).toArray(), ...(q.instanceData ? { tufts: readModel(file).doc.asset.extras?.mossTufts ?? [] } : {}) };
    const model = bind ? readModel(file) : edited;
    const center = project(origin, level, q.to).point;
    const toWorldNormal = inverse.clone().transpose(),
        toLocalNormal = basis.clone().transpose();
    const cache = new Map();
    for (let i = 0; i < model.position.length; i += 3) {
        const v = mirror(new Vector3().fromArray(model.position, i)).applyMatrix3(basis);
        mirror(v).add(origin);
        const key = v.toArray().join(',');
        let mapped = cache.get(key);
        if (!mapped) {
            mapped = project(v, level, q.to);
            cache.set(key, mapped);
        }
        mirror(mirror(mapped.point.clone().sub(center)).applyMatrix3(inverse)).toArray(model.position, i);
        const n = mirror(new Vector3().fromArray(model.normal, i)).applyMatrix3(toWorldNormal);
        mirror(n).applyQuaternion(mapped.rotation);
        mirror(mirror(n).applyMatrix3(toLocalNormal)).normalize().toArray(model.normal, i);
    }
    for (const tuft of model.doc.asset.extras?.mossTufts ?? []) {
        const point = mirror(new Vector3(...tuft.position).applyMatrix3(basis)).add(origin);
        const mapped = project(point, level, q.to);
        tuft.position = mirror(mapped.point.sub(center)).applyMatrix3(inverse).toArray();
        const orientation = new Matrix3().fromArray(tuft.basis);
        for (let j = 0; j < 3; ++j) {
            const axis = new Vector3().fromArray(orientation.elements, 3*j).applyMatrix3(basis);
            mirror(mirror(axis).applyQuaternion(mapped.rotation)).applyMatrix3(inverse).toArray(tuft.basis, 3*j);
        }
    }
    const pos = mirror(center).toArray();
    model.doc.asset.extras = {
        ...model.doc.asset.extras,
        geoloBind: {
            source: relative(root, file),
            position: bind?.position ?? patch.position,
            basis: patch.basis,
            placed: pos,
            level,
        },
    };
    const primitive = model.doc.meshes[0].primitives[0];
    Object.assign(model.doc.accessors[primitive.attributes.POSITION], bounds(model.position));
    const path = publish(moss, '', packModel(model.doc, model.data));
    return { model: path, position: pos, ...(q.instanceData ? { tufts: model.doc.asset.extras?.mossTufts ?? [] } : {}) };
}
for (const level of [q.from, q.to])
    if (level !== 0 && !resolutions.includes(level)) throw Error('Invalid generator resolution');
const model = q.paintOnly ? null : rockModel(q.to),
    patches = q.patches.map(projectPatch);
writeFileSync(requestFile, JSON.stringify({ model, patches }));
