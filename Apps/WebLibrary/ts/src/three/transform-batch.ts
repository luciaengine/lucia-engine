// The engine transforms one render writes, sent in one ge_transforms_set call. An instanced mesh
// writes one transform per instance, so a call per entity would cost a crossing into the module
// per instance.

import type { EntityId } from '../abi.js';
import type { Bridge } from '../bridge.js';
import type { EngineTransform } from './convert.js';

const kInitialCapacity = 64;

export class TransformBatch {
    private m_Count = 0;
    private m_Entities = new BigUint64Array(kInitialCapacity);
    private m_Positions = new Float64Array(kInitialCapacity * 3);
    private m_Bases = new Float32Array(kInitialCapacity * 9);

    /** Queues the transform of `entity`; the last one queued for an entity wins. */
    add(entity: EntityId, transform: EngineTransform): void {
        if (this.m_Count === this.m_Entities.length) this.grow();
        const i = this.m_Count++;
        this.m_Entities[i] = entity;
        this.m_Positions.set(transform.position, 3 * i);
        this.m_Bases.set(transform.basis, 9 * i);
    }

    /** Queues a three.js column-major 4x4 world matrix directly with zero allocations. */
    addMatrix(entity: EntityId, m: ArrayLike<number>): void {
        if (this.m_Count === this.m_Entities.length) this.grow();
        const i = this.m_Count++;
        this.m_Entities[i] = entity;
        const p = 3 * i;
        this.m_Positions[p] = -m[12];
        this.m_Positions[p + 1] = m[13];
        this.m_Positions[p + 2] = m[14];
        const b = 9 * i;
        this.m_Bases[b] = m[0];
        this.m_Bases[b + 1] = -m[1];
        this.m_Bases[b + 2] = -m[2];
        this.m_Bases[b + 3] = -m[4];
        this.m_Bases[b + 4] = m[5];
        this.m_Bases[b + 5] = m[6];
        this.m_Bases[b + 6] = -m[8];
        this.m_Bases[b + 7] = m[9];
        this.m_Bases[b + 8] = m[10];
    }

    /** Writes every queued transform to the engine and empties the batch. */
    flush(bridge: Bridge): void {
        const count = this.m_Count;
        if (count === 0) return;
        this.m_Count = 0;
        // The 64-bit ids, then the positions, then the bases.
        const positionsAt = 8 * count;
        const basesAt = positionsAt + 24 * count;
        const pointer = bridge.scratch(basesAt + 36 * count);
        const buffer = bridge.abi.HEAPU8.buffer;
        new BigUint64Array(buffer, pointer, count).set(this.m_Entities.subarray(0, count));
        new Float64Array(buffer, pointer + positionsAt, 3 * count).set(this.m_Positions.subarray(0, 3 * count));
        new Float32Array(buffer, pointer + basesAt, 9 * count).set(this.m_Bases.subarray(0, 9 * count));
        bridge.check(bridge.abi.ge_transforms_set(pointer, count, pointer + positionsAt, pointer + basesAt), 'LuciaRenderer.render');
    }

    private grow(): void {
        const capacity = this.m_Entities.length * 2;
        const entities = new BigUint64Array(capacity);
        entities.set(this.m_Entities);
        const positions = new Float64Array(capacity * 3);
        positions.set(this.m_Positions);
        const bases = new Float32Array(capacity * 9);
        bases.set(this.m_Bases);
        this.m_Entities = entities;
        this.m_Positions = positions;
        this.m_Bases = bases;
    }
}
