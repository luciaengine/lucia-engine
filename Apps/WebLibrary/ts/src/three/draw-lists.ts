// The engine draws of one three.js mesh object, one engine entity each. A Mesh draws once per
// geometry part. An InstancedMesh draws each part once per instance. A BatchedMesh draws each
// visible instance with the mesh of that instance's geometry. All draws of a mesh, geometry and
// material share one engine batch.

import { multiplyMatrices } from './convert.js';
import { GeometryFaces, type GeometryCache } from './geometry-cache.js';
import { kThreeBackSide, type ThreeArrayTarget, type ThreeBatchedMesh, type ThreeInstancedMesh,
    type ThreeMaterial } from './three-types.js';

/** The engine mesh and material of one geometry part. */
export interface DrawBinding {
    mesh: number;
    material: number;
}

export interface DrawList {
    readonly count: number;
    /**
     * Changes when a draw's matrix or color can change apart from the object's world matrix; null
     * when the list cannot tell, so every draw is compared each render.
     */
    readonly key: string | null;
    /** True when the draws carry per-instance colors. */
    readonly colored: boolean;
    binding(draw: number): DrawBinding;
    /** The draw's three.js world matrix, from the object's world matrix `world`, into `out`. */
    matrix(draw: number, world: ArrayLike<number>, out: Float64Array): Float64Array;
    /** The draw's linear RGB color into `out`. */
    color(draw: number, out: number[]): void;
}

/** A Mesh: one draw per part at the object's world matrix. */
export class MeshDraws implements DrawList {
    readonly key = '';
    readonly colored = false;
    private readonly m_Bindings: DrawBinding[];

    constructor(bindings: DrawBinding[]) {
        this.m_Bindings = bindings;
    }

    get count(): number {
        return this.m_Bindings.length;
    }

    binding(draw: number): DrawBinding {
        return this.m_Bindings[draw];
    }

    matrix(_draw: number, world: ArrayLike<number>, out: Float64Array): Float64Array {
        out.set(Array.from(world));
        return out;
    }

    color(): void {}
}

/** An InstancedMesh: draw `part * count + instance` is the part at the instance's matrix. */
export class InstancedDraws implements DrawList {
    readonly key: string;
    readonly colored: boolean;
    private readonly m_Bindings: DrawBinding[];
    private readonly m_Object: ThreeInstancedMesh;

    constructor(object: ThreeInstancedMesh, bindings: DrawBinding[]) {
        this.m_Object = object;
        this.m_Bindings = bindings;
        this.colored = object.instanceColor !== null;
        this.key = `${object.count}/${object.instanceMatrix.version}/${object.instanceColor?.version ?? -1}`;
    }

    get count(): number {
        return this.m_Bindings.length * this.m_Object.count;
    }

    binding(draw: number): DrawBinding {
        return this.m_Bindings[Math.floor(draw / this.m_Object.count)];
    }

    matrix(draw: number, world: ArrayLike<number>, out: Float64Array): Float64Array {
        const instance = draw % this.m_Object.count;
        return multiplyMatrices(world, this.m_Object.instanceMatrix.array, 16 * instance, out);
    }

    color(draw: number, out: number[]): void {
        const colors = this.m_Object.instanceColor!.array;
        const at = 3 * (draw % this.m_Object.count);
        out[0] = colors[at];
        out[1] = colors[at + 1];
        out[2] = colors[at + 2];
    }
}

/** Copies what BatchedMesh's getMatrixAt and getColorAt hand to `fromArray`. */
class ArrayTarget implements ThreeArrayTarget {
    readonly values: Float64Array;

    constructor(width: number) {
        this.values = new Float64Array(width);
    }

    fromArray(array: ArrayLike<number>, offset: number): this {
        for (let i = 0; i < this.values.length; ++i) this.values[i] = array[offset + i];
        return this;
    }
}

/** A BatchedMesh: one draw per visible instance, with its geometry's mesh. */
export class BatchedDraws implements DrawList {
    readonly key = null;
    readonly colored: boolean;
    private readonly m_Object: ThreeBatchedMesh;
    private readonly m_Material: number;
    /** The instance id and the engine mesh of each draw. */
    private readonly m_Instances: number[] = [];
    private readonly m_Meshes: number[] = [];
    private readonly m_Matrix = new ArrayTarget(16);
    private readonly m_Color = new ArrayTarget(4);

    constructor(object: ThreeBatchedMesh, material: ThreeMaterial, materialHandle: number, geometries: GeometryCache) {
        this.m_Object = object;
        this.m_Material = materialHandle;
        this.colored = object._colorsTexture !== null;
        const faces = material.side === kThreeBackSide ? GeometryFaces.Back : GeometryFaces.Front;
        for (let instance = 0; instance < object.maxInstanceCount; ++instance) {
            const geometryId = object.getGeometryIdAt(instance);
            if (geometryId < 0 || !object.getVisibleAt(instance)) continue;
            const range = object.getGeometryRangeAt(geometryId);
            const part = range && object.geometry ? geometries.rangePart(object.geometry, geometryId, range, faces) : null;
            if (!part) continue;
            this.m_Instances.push(instance);
            this.m_Meshes.push(part.mesh);
        }
    }

    get count(): number {
        return this.m_Instances.length;
    }

    binding(draw: number): DrawBinding {
        return { mesh: this.m_Meshes[draw], material: this.m_Material };
    }

    matrix(draw: number, world: ArrayLike<number>, out: Float64Array): Float64Array {
        this.m_Object.getMatrixAt(this.m_Instances[draw], this.m_Matrix);
        return multiplyMatrices(world, this.m_Matrix.values, 0, out);
    }

    color(draw: number, out: number[]): void {
        this.m_Object.getColorAt(this.m_Instances[draw], this.m_Color);
        out[0] = this.m_Color.values[0];
        out[1] = this.m_Color.values[1];
        out[2] = this.m_Color.values[2];
    }
}
