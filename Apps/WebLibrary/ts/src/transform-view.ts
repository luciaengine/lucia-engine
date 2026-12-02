// Position, rotation, scale and parent read the live Transform fields.
// Position writes touch only Position. Rotation and scale writes touch only Basis.

import type { Entity, TransformView } from '../opengine.js';
import {
    composeMatrix, eulerDegreesFromQuat, matrixBasis, matrixDeterminant3, matrixFromBasis, matrixMultiply, matrixRotation,
    matrixScale, matrixSolveDirection, quatFromAxisDegrees, quatFromEulerDegrees, quatMultiply, type Mat4,
    type Quat, type Vec3,
} from './math.js';
import { LiveQuaternion } from './live-quaternion.js';
import { LiveVector3 } from './live-vector3.js';

/** What the view needs from its entity. */
export interface TransformAccess {
    readPosition(): Vec3;
    writePosition(position: Vec3): void;
    readBasis(): number[];
    writeBasis(basis: number[]): void;
    readParent(): Entity | null;
    /** The entities whose parent is this one. */
    readChildren(): Entity[];
    /** The product of the parent bases, root first, with zero translation. */
    readParentWorldBasisMatrix(): Mat4;
    writeParent(parent: Entity | null): void;
}

export class TransformViewImpl implements TransformView {
    readonly position: LiveVector3;
    /** Euler degrees, the editor inspector's X, Y, Z convention. */
    readonly rotation: LiveVector3;
    readonly quaternion: LiveQuaternion;
    readonly scale: LiveVector3;
    private readonly m_Access: TransformAccess;

    constructor(access: TransformAccess) {
        this.m_Access = access;
        this.position = new LiveVector3(() => access.readPosition(), (position) => access.writePosition(position));
        this.rotation = new LiveVector3(() => eulerDegreesFromQuat(matrixRotation(this.readBasisMatrix())),
            (v) => this.writeRotation(quatFromEulerDegrees(v[0], v[1], v[2])));
        this.quaternion = new LiveQuaternion(() => matrixRotation(this.readBasisMatrix()), (q) => this.writeRotation(q));
        this.scale = new LiveVector3(() => matrixScale(this.readBasisMatrix()), (v) => this.writeScale(v));
    }

    get parent(): Entity | null {
        return this.m_Access.readParent();
    }

    set parent(parent: Entity | null) {
        this.m_Access.writeParent(parent);
    }

    get children(): Entity[] {
        return this.m_Access.readChildren();
    }

    rotateX(degrees: number): this {
        return this.rotateLocal([1, 0, 0], degrees);
    }

    rotateY(degrees: number): this {
        return this.rotateLocal([0, 1, 0], degrees);
    }

    rotateZ(degrees: number): this {
        return this.rotateLocal([0, 0, 1], degrees);
    }

    rotateWorldY(degrees: number): this {
        // Solve for world +Y in the parent's basis. A mirrored parent reverses the angle.
        // A singular parent basis has no inverse, so the turn has no effect.
        const parentWorld = this.m_Access.readParentWorldBasisMatrix();
        const [x, y, z] = matrixSolveDirection(parentWorld, [0, 1, 0]);
        const length = Math.hypot(x, y, z);
        if (!Number.isFinite(length) || length === 0) return this;
        const angle = matrixDeterminant3(parentWorld) < 0 ? -degrees : degrees;
        const turn = composeMatrix([0, 0, 0], quatFromAxisDegrees([x / length, y / length, z / length], angle), [1, 1, 1]);
        const turned = matrixMultiply(turn, this.readBasisMatrix());
        this.m_Access.writeBasis(matrixBasis(turned));
        return this;
    }

    private readBasisMatrix(): Mat4 {
        return matrixFromBasis(this.m_Access.readBasis(), [0, 0, 0]);
    }

    private rotateLocal(axis: Vec3, degrees: number): this {
        const basis = this.readBasisMatrix();
        const rotation = quatMultiply(matrixRotation(basis), quatFromAxisDegrees(axis, degrees));
        this.m_Access.writeBasis(matrixBasis(composeMatrix([0, 0, 0], rotation, matrixScale(basis))));
        return this;
    }

    private writeRotation(rotation: Quat): void {
        const scale = matrixScale(this.readBasisMatrix());
        this.m_Access.writeBasis(matrixBasis(composeMatrix([0, 0, 0], rotation, scale)));
    }

    private writeScale(scale: Vec3): void {
        const rotation = matrixRotation(this.readBasisMatrix());
        this.m_Access.writeBasis(matrixBasis(composeMatrix([0, 0, 0], rotation, scale)));
    }
}
