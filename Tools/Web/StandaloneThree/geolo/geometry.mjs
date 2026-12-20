import { fragment } from './fragment.mjs';

export const resolutions = [8, 16, 24, 32, 48, 64, 96, 128];
export function granite(segments) {
    if (!resolutions.includes(segments)) throw new RangeError('Unsupported granite resolution');
    const size = [2, 1.3, 1.6];
    const spec = {
        size,
        id: 'lucia-boulder',
        seed: 42,
        rock: 'granite',
        kind: 'boulder',
        weathering: 0.3,
        age: 0.3,
        transport: 0,
    };
    const { positions, indices, rays } = fragment(spec, segments, 'near', size);
    const normals = new Float32Array(positions.length);
    for (let i = 0; i < indices.length; i += 3) {
        const a = 3 * indices[i],
            b = 3 * indices[i + 1],
            c = 3 * indices[i + 2];
        for (let k = 0; k < 3; k++) {
            const j = (k + 1) % 3,
                l = (k + 2) % 3;
            const cross =
                (positions[b + j] - positions[a + j]) * (positions[c + l] - positions[a + l]) -
                (positions[b + l] - positions[a + l]) * (positions[c + j] - positions[a + j]);
            for (const v of [a, b, c]) normals[v + k] += cross;
        }
    }
    const p = [],
        n = [],
        uv = [],
        faces = [];
    // Six metric charts share their positions and smooth normals across texture seams.
    for (let chart = 0; chart < 6; chart++) {
        const vertices = new Map(),
            axis = chart >> 1;
        const start = chart * segments * segments * 6;
        for (const v of indices.subarray(start, start + segments * segments * 6)) {
            if (!vertices.has(v)) {
                vertices.set(v, p.length / 3);
                p.push(...positions.subarray(v * 3, v * 3 + 3));
                const normal = normals.subarray(v * 3, v * 3 + 3),
                    len = Math.hypot(...normal);
                n.push(...normal.map((x) => x / len));
                const u = (rays[v][(axis + 1) % 3] + 1) / 2,
                    t = (rays[v][(axis + 2) % 3] + 1) / 2;
                uv.push(
                    ((chart % 3) * 768 + 2 + 764 * u) / 2304,
                    (Math.floor(chart / 3) * 768 + 2 + 764 * t) / 1536,
                );
            }
            faces.push(vertices.get(v));
        }
    }
    return {
        position: new Float32Array(p),
        normal: new Float32Array(n),
        uv: new Float32Array(uv),
        indices: new Uint32Array(faces),
    };
}
