// BufferGeometry to engine meshes: one engine mesh per draw group of a geometry, shared by every
// object that draws the geometry. A geometry uploads again when an attribute's or the index's
// version changes, and its meshes go when three.js disposes it.

import type { Bridge } from '../bridge.js';
import { mirrorTangents, mirrorTriangles, mirrorVectors } from './convert.js';
import type { ThreeBufferAttribute, ThreeBufferGeometry } from './three-types.js';

/** One drawable part of a geometry: an engine mesh and the material slot it draws with. */
export interface GeometryPart {
    mesh: number;
    /** The index into an object's material array; 0 for a single material. */
    materialIndex: number;
}

interface Entry {
    signature: string;
    parts: GeometryPart[];
    onDispose: () => void;
}

function attributeVersion(attribute: ThreeBufferAttribute | null | undefined): number {
    if (!attribute) return -1;
    return attribute.isInterleavedBufferAttribute ? attribute.data!.version : attribute.version ?? 0;
}

/** What a geometry's upload depends on. */
function signatureOf(geometry: ThreeBufferGeometry): string {
    const a = geometry.attributes;
    const groups = geometry.groups.map((g) => `${g.start}:${g.count}:${g.materialIndex ?? 0}`).join(',');
    return [a.position, a.normal, a.uv, a.tangent, a.color].map(attributeVersion).join('/') +
        `|${attributeVersion(geometry.index)}|${groups}`;
}

/** The attribute as `width` floats per vertex, read through three.js accessors when it is not a plain float array. */
function floatsOf(attribute: ThreeBufferAttribute, width: number): ArrayLike<number> {
    const plain = attribute.array instanceof Float32Array && !attribute.isInterleavedBufferAttribute &&
        !attribute.normalized && attribute.itemSize === width;
    if (plain) return attribute.array;
    const out = new Float32Array(attribute.count * width);
    const getters = [attribute.getX, attribute.getY, attribute.getZ, attribute.getW];
    for (let i = 0; i < attribute.count; ++i) {
        for (let c = 0; c < width; ++c) out[i * width + c] = c < attribute.itemSize ? getters[c].call(attribute, i) : c === 3 ? 1 : 0;
    }
    return out;
}

export class GeometryCache {
    private readonly m_Bridge: Bridge;
    private readonly m_Entries = new Map<ThreeBufferGeometry, Entry>();
    private readonly m_ReportedNoPosition = new WeakSet<ThreeBufferGeometry>();

    constructor(bridge: Bridge) {
        this.m_Bridge = bridge;
    }

    /** The geometry's engine meshes, uploaded or uploaded again as needed; empty when it has no triangles. */
    parts(geometry: ThreeBufferGeometry): GeometryPart[] {
        const signature = signatureOf(geometry);
        const existing = this.m_Entries.get(geometry);
        if (existing && existing.signature === signature) return existing.parts;
        if (existing) this.releaseMeshes(existing);
        const parts = this.upload(geometry);
        if (existing) {
            existing.signature = signature;
            existing.parts = parts;
        } else {
            const onDispose = () => this.release(geometry);
            geometry.addEventListener('dispose', onDispose);
            this.m_Entries.set(geometry, { signature, parts, onDispose });
        }
        return parts;
    }

    release(geometry: ThreeBufferGeometry): void {
        const entry = this.m_Entries.get(geometry);
        if (!entry) return;
        geometry.removeEventListener('dispose', entry.onDispose);
        this.releaseMeshes(entry);
        this.m_Entries.delete(geometry);
    }

    /** Forgets every mesh without releasing it: the engine is gone. */
    clear(): void {
        for (const [geometry, entry] of this.m_Entries) geometry.removeEventListener('dispose', entry.onDispose);
        this.m_Entries.clear();
    }

    private releaseMeshes(entry: Entry): void {
        for (const part of entry.parts) this.m_Bridge.check(this.m_Bridge.abi.ge_mesh_destroy(part.mesh), 'geometry.dispose');
        entry.parts = [];
    }

    private upload(geometry: ThreeBufferGeometry): GeometryPart[] {
        const position = geometry.attributes.position;
        if (!position) {
            if (!this.m_ReportedNoPosition.has(geometry)) {
                this.m_ReportedNoPosition.add(geometry);
                console.warn(`LuciaRenderer: geometry ${geometry.id} has no position attribute and draws nothing.`);
            }
            return [];
        }
        let source = geometry;
        if (!source.attributes.normal) {
            source = geometry.clone();
            source.computeVertexNormals();
        }
        const a = source.attributes;
        const vertexCount = position.count;
        const positions = mirrorVectors(floatsOf(a.position!, 3), new Float32Array(vertexCount * 3));
        const normals = mirrorVectors(floatsOf(a.normal!, 3), new Float32Array(vertexCount * 3));
        const uvs = a.uv ? Float32Array.from(floatsOf(a.uv, 2)) : null;
        const tangents = a.tangent ? mirrorTangents(floatsOf(a.tangent, 4), new Float32Array(vertexCount * 4)) : null;
        const colors = a.color ? Float32Array.from(floatsOf(a.color, 4)) : null;

        const index = geometry.index ? geometry.index.array : null;
        const cornerCount = geometry.index ? geometry.index.count : vertexCount;
        const groups = geometry.groups.length > 0
            ? geometry.groups
            : [{ start: 0, count: cornerCount, materialIndex: 0 }];
        const parts: GeometryPart[] = [];
        for (const group of groups) {
            const start = Math.max(0, group.start);
            const count = Math.min(group.count, cornerCount - start);
            const corners = mirrorTriangles(index, start, count);
            if (corners.length === 0) continue;
            const mesh = this.createMesh(positions, normals, uvs, tangents, colors, vertexCount, corners);
            parts.push({ mesh, materialIndex: group.materialIndex ?? 0 });
        }
        return parts;
    }

    private createMesh(positions: Float32Array, normals: Float32Array, uvs: Float32Array | null, tangents: Float32Array | null,
        colors: Float32Array | null, vertexCount: number, indices: Uint32Array): number {
        const abi = this.m_Bridge.abi;
        const arrays = [positions, normals, uvs, tangents, colors, indices];
        const pointers = arrays.map((array) => (array ? abi._malloc(array.byteLength) : 0));
        try {
            // Every malloc can grow the heap: copy once all are made.
            arrays.forEach((array, i) => { if (array) abi.HEAPU8.set(new Uint8Array(array.buffer, array.byteOffset, array.byteLength), pointers[i]); });
            const mesh = abi.ge_mesh_create(pointers[0], pointers[1], pointers[2], pointers[3], pointers[4], vertexCount,
                pointers[5], indices.length);
            if (mesh === 0) throw this.m_Bridge.failure('LuciaRenderer.render');
            return mesh;
        } finally {
            for (const pointer of pointers) if (pointer !== 0) abi._free(pointer);
        }
    }
}
