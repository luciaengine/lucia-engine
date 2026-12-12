// The deformation of one mesh object's draws: the pose of a SkinnedMesh and the morph target
// weights of a mesh whose geometry has morph targets. A SkinnedMesh owns one engine skin, and
// every render writes the skin matrices three.js skins its vertices with
// (bindMatrixInverse * bone world matrix * inverse bind matrix * bindMatrix), mirrored like every
// other matrix. Morph weights are written when they change; the engine blends the targets.

import type { EntityId } from '../abi.js';
import type { Bridge } from '../bridge.js';
import { multiplyMatrices } from './convert.js';
import { kMaxMorphTargets } from './geometry-cache.js';
import type { ThreeObject3D, ThreeSkeleton, ThreeSkinnedMesh } from './three-types.js';

const kFloatsPerMatrix = 16;

/** The engine-space matrix S * m * S, S = diag(-1, 1, 1, 1), of a column-major `m`, into `out` at `at`. */
function writeMirrored(m: Float64Array, out: Float32Array, at: number): void {
    for (let column = 0; column < 4; ++column) {
        for (let row = 0; row < 4; ++row) {
            const value = m[4 * column + row];
            out[at + 4 * column + row] = (row === 0) !== (column === 0) ? -value : value;
        }
    }
}

export class Deformation {
    private readonly m_Bridge: Bridge;
    /** The render at which each skeleton last computed its bone matrices; shared by every object. */
    private readonly m_SkeletonStamps: WeakMap<ThreeSkeleton, number>;
    private m_Skin = 0;
    private m_Pose = new Float32Array(0);
    private readonly m_Left = new Float64Array(16);
    private readonly m_Skinned = new Float64Array(16);
    /** The skin each entity was bound to. */
    private m_BoundSkins = new Map<EntityId, number>();
    /** The weights last written, and the entities they were written to. */
    private m_Weights: number[] | null = null;
    private m_WeightedEntities = new Set<EntityId>();

    constructor(bridge: Bridge, skeletonStamps: WeakMap<ThreeSkeleton, number>) {
        this.m_Bridge = bridge;
        this.m_SkeletonStamps = skeletonStamps;
    }

    /**
     * Poses and weights the draw entities `entities` of `object` for the render `stamp`. `rebound`
     * is true when an entity was made or bound to another mesh since the last call.
     */
    sync(object: ThreeObject3D, entities: EntityId[], rebound: boolean, stamp: number): void {
        if (object.isSkinnedMesh) this.syncSkin(object as ThreeSkinnedMesh, entities, rebound, stamp);
        this.syncWeights(object, entities, rebound);
    }

    /** Ends the object's skin. */
    release(): void {
        if (this.m_Skin !== 0) this.m_Bridge.check(this.m_Bridge.abi.ge_skin_destroy(this.m_Skin), 'LuciaRenderer.render');
        this.m_Skin = 0;
    }

    private syncSkin(object: ThreeSkinnedMesh, entities: EntityId[], rebound: boolean, stamp: number): void {
        const skeleton = object.skeleton;
        if (!skeleton || skeleton.bones.length === 0) return;
        const bridge = this.m_Bridge;
        const jointCount = skeleton.bones.length;
        if (this.m_Pose.length !== jointCount * kFloatsPerMatrix) {
            this.release();
            this.m_Skin = bridge.abi.ge_skin_create(jointCount);
            if (this.m_Skin === 0) throw bridge.failure('LuciaRenderer.render');
            this.m_Pose = new Float32Array(jointCount * kFloatsPerMatrix);
            this.m_BoundSkins.clear();
        }
        const bound = new Map<EntityId, number>();
        for (const entity of entities) {
            if (rebound || this.m_BoundSkins.get(entity) !== this.m_Skin) {
                bridge.check(bridge.abi.ge_entity_set_skin(entity, this.m_Skin), 'LuciaRenderer.render');
            }
            bound.set(entity, this.m_Skin);
        }
        this.m_BoundSkins = bound;
        this.writePose(object, skeleton, stamp);
    }

    private writePose(object: ThreeSkinnedMesh, skeleton: ThreeSkeleton, stamp: number): void {
        if (this.m_SkeletonStamps.get(skeleton) !== stamp || !skeleton.boneMatrices) {
            skeleton.update();
            this.m_SkeletonStamps.set(skeleton, stamp);
        }
        const bones = skeleton.boneMatrices!;
        const pose = this.m_Pose;
        const jointCount = pose.length / kFloatsPerMatrix;
        for (let joint = 0; joint < jointCount; ++joint) {
            multiplyMatrices(object.bindMatrixInverse.elements, bones, joint * kFloatsPerMatrix, this.m_Left);
            multiplyMatrices(this.m_Left, object.bindMatrix.elements, 0, this.m_Skinned);
            writeMirrored(this.m_Skinned, pose, joint * kFloatsPerMatrix);
        }
        const bridge = this.m_Bridge;
        const pointer = bridge.scratch(pose.byteLength);
        bridge.abi.HEAPU8.set(new Uint8Array(pose.buffer, pose.byteOffset, pose.byteLength), pointer);
        bridge.check(bridge.abi.ge_skin_set_pose(this.m_Skin, pointer, jointCount), 'LuciaRenderer.render');
    }

    private syncWeights(object: ThreeObject3D, entities: EntityId[], rebound: boolean): void {
        const influences = object.morphTargetInfluences;
        const targetCount = object.geometry?.morphAttributes.position?.length ?? 0;
        if (!influences || targetCount === 0) return;
        const count = Math.min(targetCount, influences.length, kMaxMorphTargets);
        const last = this.m_Weights;
        const changed = !last || last.length !== count || last.some((weight, i) => weight !== influences[i]);
        const weights = changed ? influences.slice(0, count) : last;
        const bridge = this.m_Bridge;
        const written = new Set<EntityId>();
        for (const entity of entities) {
            if (changed || rebound || !this.m_WeightedEntities.has(entity)) {
                const pointer = bridge.scratch(4 * count);
                new Float32Array(bridge.abi.HEAPU8.buffer, pointer, count).set(weights);
                bridge.check(bridge.abi.ge_entity_set_morph_weights(entity, pointer, count), 'LuciaRenderer.render');
            }
            written.add(entity);
        }
        this.m_Weights = weights;
        this.m_WeightedEntities = written;
    }
}
