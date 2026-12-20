import { readFileSync } from 'node:fs';
import { Vector3, Box3, Ray, Triangle } from 'three';

export function readModel(path) {
    const file = readFileSync(path),
        end = 20 + file.readUInt32LE(12);
    const doc = JSON.parse(file.subarray(20, end)),
        data = file.subarray(end + 8);
    const primitive = doc.meshes[0].primitives[0];
    function array(index) {
        const a = doc.accessors[index],
            view = doc.bufferViews[a.bufferView];
        const Type = { 5123: Uint16Array, 5125: Uint32Array, 5126: Float32Array }[a.componentType];
        if (!Type || view.byteStride) throw Error('Unsupported generator mesh layout');
        const offset = (view.byteOffset || 0) + (a.byteOffset || 0);
        return new Type(
            data.buffer,
            data.byteOffset + offset,
            a.count * { SCALAR: 1, VEC2: 2, VEC3: 3 }[a.type],
        );
    }
    const position = array(primitive.attributes.POSITION);
    return {
        doc,
        data,
        position,
        normal: array(primitive.attributes.NORMAL),
        uv:
            primitive.attributes.TEXCOORD_0 === undefined
                ? undefined
                : array(primitive.attributes.TEXCOORD_0),
        indices: primitive.indices === undefined ? undefined : array(primitive.indices),
    };
}

export function packModel(doc, data) {
    const json = Buffer.from(JSON.stringify(doc));
    const padding = Buffer.alloc(-json.length & 3, 32);
    const header = Buffer.alloc(20),
        bin = Buffer.alloc(8);
    header.write('glTF');
    header.writeUInt32LE(2, 4);
    header.writeUInt32LE(28 + json.length + padding.length + data.length, 8);
    header.writeUInt32LE(json.length + padding.length, 12);
    header.write('JSON', 16);
    bin.writeUInt32LE(data.length);
    bin.write('BIN\0', 4);
    return Buffer.concat([header, json, padding, bin, data]);
}

export function bounds(position) {
    const box = new Box3().setFromArray(position);
    return { min: box.min.toArray(), max: box.max.toArray() };
}

// A radial lookup works for both closed, star-shaped boulder generators. A BVH
// keeps a dense rock from requiring a scan of all its faces per tuft vertex.
export function surfaceLookup({ position, normal, indices }) {
    const triangleCount = indices.length / 3,
        order = Uint32Array.from({ length: triangleCount }, (_, i) => i);
    const centers = new Float32Array(triangleCount * 3);
    const a = new Vector3(),
        b = new Vector3(),
        c = new Vector3(),
        hit = new Vector3(),
        ray = new Ray();
    function triangle(i) {
        a.fromArray(position, indices[3 * i] * 3);
        b.fromArray(position, indices[3 * i + 1] * 3);
        c.fromArray(position, indices[3 * i + 2] * 3);
    }
    for (let i = 0; i < triangleCount; i++) {
        triangle(i);
        hit.copy(a)
            .add(b)
            .add(c)
            .multiplyScalar(1 / 3)
            .toArray(centers, 3 * i);
    }
    function build(faces) {
        const box = new Box3();
        for (const i of faces) {
            triangle(i);
            box.expandByPoint(a).expandByPoint(b).expandByPoint(c);
        }
        if (faces.length <= 16) return { box, faces };
        const size = box.getSize(new Vector3()),
            k = size.x > size.y && size.x > size.z ? 0 : size.y > size.z ? 1 : 2;
        faces.sort((u, v) => centers[3 * u + k] - centers[3 * v + k]);
        const mid = Math.floor(faces.length / 2);
        return { box, left: build(faces.subarray(0, mid)), right: build(faces.subarray(mid)) };
    }
    const root = build(order);
    return (point) => {
        ray.direction.copy(point).normalize();
        let best = Infinity,
            face = -1;
        function visit(node) {
            if (!ray.intersectsBox(node.box)) return;
            if (!node.faces) {
                visit(node.left);
                visit(node.right);
                return;
            }
            for (const i of node.faces) {
                triangle(i);
                if (ray.intersectTriangle(a, b, c, false, hit) && hit.lengthSq() < best) {
                    best = hit.lengthSq();
                    face = i;
                }
            }
        }
        visit(root);
        if (face === -1) throw Error('Paint lies outside the radial surface of the boulder');
        triangle(face);
        const surface = ray.at(Math.sqrt(best), new Vector3());
        const weights = Triangle.getBarycoord(surface, a, b, c, new Vector3());
        const smoothNormal = new Vector3();
        for (let k = 0; k < 3; k++) {
            const index = indices[3 * face + k];
            smoothNormal.addScaledVector(a.fromArray(normal, 3 * index), weights.getComponent(k));
        }
        return { point: surface, normal: smoothNormal.normalize(), face };
    };
}
