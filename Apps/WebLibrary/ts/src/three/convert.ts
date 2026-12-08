// three.js values to engine values. three.js is right-handed; the engine is left-handed, +Y up,
// +Z forward. The bridge mirrors X, as the engine's glTF import does (GltfAxisConversion.h), so a
// mesh the bridge uploads and a model scene.load imports agree. The mirror reverses triangle
// winding and bitangent handedness.

/** A 4x4 matrix as three.js stores it: column-major, 16 numbers. */
export type Matrix4Elements = ArrayLike<number>;

/** An engine transform: the position and the column-major 3x3 basis (rotation times scale). */
export interface EngineTransform {
    position: [number, number, number];
    basis: number[];
}

/**
 * The engine transform of a three.js world matrix: S * M * S with S = diag(-1, 1, 1). Every
 * matrix converts, sheared and mirrored ones included.
 */
export function engineTransformOf(m: Matrix4Elements): EngineTransform {
    return {
        position: [-m[12], m[13], m[14]],
        basis: [
            m[0], -m[1], -m[2],
            -m[4], m[5], m[6],
            -m[8], m[9], m[10],
        ],
    };
}

/**
 * The engine transform of a three.js camera's world matrix. A three.js camera looks down its
 * local -Z and an engine camera down its local +Z, so the mirrored basis also turns 180 degrees
 * about the camera's local Y: the X and Z columns change sign.
 */
export function engineCameraTransformOf(elements: Matrix4Elements): EngineTransform {
    const transform = engineTransformOf(elements);
    const basis = transform.basis;
    for (const i of [0, 1, 2, 6, 7, 8]) basis[i] = -basis[i];
    return transform;
}

/** The product a * b of two column-major 4x4 matrices, b's at `bOffset`, into `out`. */
export function multiplyMatrices(a: Matrix4Elements, b: ArrayLike<number>, bOffset: number, out: Float64Array): Float64Array {
    for (let column = 0; column < 4; ++column) {
        const b0 = b[bOffset + 4 * column], b1 = b[bOffset + 4 * column + 1];
        const b2 = b[bOffset + 4 * column + 2], b3 = b[bOffset + 4 * column + 3];
        for (let row = 0; row < 4; ++row) {
            out[4 * column + row] = a[row] * b0 + a[4 + row] * b1 + a[8 + row] * b2 + a[12 + row] * b3;
        }
    }
    return out;
}

/** The length of column `column` (0 to 2) of a column-major 4x4 matrix's 3x3 part. */
export function columnLength(m: Matrix4Elements, column: number): number {
    return Math.hypot(m[4 * column], m[4 * column + 1], m[4 * column + 2]);
}

/** Column `column` (0 to 2) of a column-major 4x4 matrix's 3x3 part at unit length. */
export function unitColumn(m: Matrix4Elements, column: number): [number, number, number] {
    const length = columnLength(m, column) || 1;
    return [m[4 * column] / length, m[4 * column + 1] / length, m[4 * column + 2] / length];
}

/** Positions or normals, 3 per vertex: X changes sign. Writes into `out`. */
export function mirrorVectors(source: ArrayLike<number>, out: Float32Array): Float32Array {
    for (let i = 0; i < out.length; i += 3) {
        out[i] = -source[i];
        out[i + 1] = source[i + 1];
        out[i + 2] = source[i + 2];
    }
    return out;
}

/** Tangents, 4 per vertex: X and the handedness change sign. Writes into `out`. */
export function mirrorTangents(source: ArrayLike<number>, out: Float32Array): Float32Array {
    for (let i = 0; i < out.length; i += 4) {
        out[i] = -source[i];
        out[i + 1] = source[i + 1];
        out[i + 2] = source[i + 2];
        out[i + 3] = -source[i + 3];
    }
    return out;
}

/**
 * Triangle corners in the engine's winding: each triangle (a, b, c) becomes (a, c, b). `source`
 * lists `count` corners from `start`; with no source the corners are the vertices in order.
 */
export function mirrorTriangles(source: ArrayLike<number> | null, start: number, count: number): Uint32Array {
    const out = new Uint32Array(count - (count % 3));
    for (let i = 0; i < out.length; i += 3) {
        const a = start + i;
        out[i] = source ? source[a] : a;
        out[i + 1] = source ? source[a + 2] : a + 2;
        out[i + 2] = source ? source[a + 1] : a + 1;
    }
    return out;
}

/** One three.js radiance unit in nits: the engine's reference white (kReferenceWhiteNits, LightPhotometry.h). */
export const kReferenceWhiteNits = 203;

/** three.js Phong `shininess` to a roughness with a similar highlight (Blinn-Phong to GGX). */
export function roughnessFromShininess(shininess: number): number {
    return Math.min(1, Math.max(0.03, Math.sqrt(2 / (Math.max(0, shininess) + 2))));
}

/**
 * The column-major engine basis whose +Z is `direction` (engine space, nonzero) and whose +Y is
 * as close to up as the direction allows.
 */
export function engineBasisLookingAlong(direction: [number, number, number]): number[] {
    const [dx, dy, dz] = direction;
    const length = Math.hypot(dx, dy, dz);
    const z: [number, number, number] = [dx / length, dy / length, dz / length];
    // Left-handed: X = Y x Z. Pick the up that is farthest from parallel.
    const up: [number, number, number] = Math.abs(z[1]) > 0.999 ? [0, 0, 1] : [0, 1, 0];
    let x: [number, number, number] = [up[1] * z[2] - up[2] * z[1], up[2] * z[0] - up[0] * z[2], up[0] * z[1] - up[1] * z[0]];
    const xl = Math.hypot(...x);
    x = [x[0] / xl, x[1] / xl, x[2] / xl];
    const y = [z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0]];
    return [x[0], x[1], x[2], y[0], y[1], y[2], z[0], z[1], z[2]];
}
