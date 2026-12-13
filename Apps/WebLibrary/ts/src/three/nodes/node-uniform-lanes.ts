// The per-render values of a node material's `// @property` lanes. Each render runs three.js's
// NodeFrame updates on the material's update nodes (time, material references, onRenderUpdate
// callbacks), then writes each uniform's value into one flat float array at the offsets the engine
// gave for the program. Only a changed range goes to the engine.

import type { NodeProgram, NodeProperty } from './lucia-node-builder.js';

/** three.js's NodeFrame, as the lanes drive it; the caller sets its material, object, camera and scene, as three.js's renderer does per object. */
export interface NodeFrameLike {
    updateBeforeNode(node: object): void;
    updateNode(node: object): void;
}

/** A half-open float range of the lane array. */
export interface DirtyRange {
    readonly first: number;
    readonly end: number;
}

interface VectorValue { x?: number; y?: number; z?: number; w?: number; r?: number; g?: number; b?: number; elements?: ArrayLike<number> }

const kComponentCounts: Readonly<Record<NodeProperty['type'], number>> = { float: 1, int: 1, bool: 1, vec2: 2, vec3: 3, vec4: 4 };

/** Writes one property's value at `offset`; returns true when a float changed. */
function writeProperty(values: Float32Array, offset: number, property: NodeProperty): boolean {
    const count = kComponentCounts[property.type];
    const value = property.uniform.value;
    let components: ArrayLike<number>;
    if (typeof value === 'number') components = [value];
    else if (typeof value === 'boolean') components = [value ? 1 : 0];
    else {
        const vector = value as VectorValue;
        if (vector.elements) {
            components = Array.prototype.slice.call(vector.elements, property.column * count, property.column * count + count) as number[];
        } else if (vector.r !== undefined) {
            components = [vector.r, vector.g ?? 0, vector.b ?? 0];
        } else {
            components = [vector.x ?? 0, vector.y ?? 0, vector.z ?? 0, vector.w ?? 0];
        }
    }
    let changed = false;
    for (let i = 0; i < count; ++i) {
        const next = Math.fround(components[i] ?? 0);
        if (values[offset + i] !== next) {
            values[offset + i] = next;
            changed = true;
        }
    }
    return changed;
}

export class NodeUniformLanes {
    /** The lane values, `floatCount` floats, as the engine's property block holds them. */
    readonly values: Float32Array;
    private readonly m_Program: NodeProgram;
    private readonly m_Offsets: ReadonlyArray<number>;
    /** True until the first update: every property goes to the engine once. */
    private m_Fresh = true;

    /** `offsets` maps each property name to its float offset in the program's lanes. */
    constructor(program: NodeProgram, offsets: ReadonlyMap<string, number>, floatCount: number) {
        this.m_Program = program;
        this.values = new Float32Array(floatCount);
        this.m_Offsets = program.properties.map((property) => {
            const offset = offsets.get(property.name);
            if (offset === undefined || offset + kComponentCounts[property.type] > floatCount) {
                throw new RangeError(`the lane layout has no room for the property ${property.name}`);
            }
            return offset;
        });
    }

    /** Runs this render's node updates and writes the values; returns the changed range, or null. */
    update(frame: NodeFrameLike): DirtyRange | null {
        for (const node of this.m_Program.updateBeforeNodes) frame.updateBeforeNode(node);
        for (const node of this.m_Program.updateNodes) frame.updateNode(node);
        let first = Number.POSITIVE_INFINITY;
        let end = 0;
        this.m_Program.properties.forEach((property, index) => {
            const offset = this.m_Offsets[index];
            if (!writeProperty(this.values, offset, property) && !this.m_Fresh) return;
            first = Math.min(first, offset);
            end = Math.max(end, offset + kComponentCounts[property.type]);
        });
        this.m_Fresh = false;
        return end > 0 ? { first, end } : null;
    }
}
