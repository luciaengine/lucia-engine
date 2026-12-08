// One engine mesh from engine-space arrays, through ge_mesh_create (PageMeshData,
// PageRenderResources.h). The geometry cache and the point quads both upload through it.

import type { Bridge } from '../bridge.js';

/** How the engine joins a mesh's corners (MeshPrimitiveTopology): the ABI's numbers. */
export enum MeshTopology {
    Triangles = 0,
    Lines = 1,
    Points = 2,
}

/** The size of the mesh block ge_mesh_create reads: ten pointers, three counts and the topology. */
const kMeshBlockBytes = 56;

/** The engine-space arrays of one mesh upload; null for an array the mesh does not have. */
export interface MeshArrays {
    positions: Float32Array;
    normals: Float32Array;
    uvs: Float32Array | null;
    tangents: Float32Array | null;
    colors: Float32Array | null;
    joints: Uint16Array | null;
    weights: Float32Array | null;
    morphPositions: Float32Array | null;
    morphNormals: Float32Array | null;
    vertexCount: number;
    morphCount: number;
}

/** Registers a mesh of `arrays` that draws `corners` as `topology`; its handle. Throws on failure. */
export function createEngineMesh(bridge: Bridge, arrays: MeshArrays, corners: Uint32Array, topology: MeshTopology): number {
    const abi = bridge.abi;
    const buffers = [arrays.positions, arrays.normals, arrays.uvs, arrays.tangents, arrays.colors, arrays.joints,
        arrays.weights, arrays.morphPositions, arrays.morphNormals, corners];
    const pointers = buffers.map((array) => (array ? abi._malloc(array.byteLength) : 0));
    const block = abi._malloc(kMeshBlockBytes);
    try {
        // Every malloc can grow the heap: copy once all are made.
        buffers.forEach((array, i) => { if (array) abi.HEAPU8.set(new Uint8Array(array.buffer, array.byteOffset, array.byteLength), pointers[i]); });
        const fields = new Uint32Array(abi.HEAPU8.buffer, block, kMeshBlockBytes / 4);
        fields.set(pointers);
        fields.set([arrays.vertexCount, corners.length, arrays.morphCount, topology], pointers.length);
        const mesh = abi.ge_mesh_create(block);
        if (mesh === 0) throw bridge.failure('LuciaRenderer.render');
        return mesh;
    } finally {
        for (const pointer of pointers) if (pointer !== 0) abi._free(pointer);
        abi._free(block);
    }
}
