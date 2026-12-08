// Sized three.js Points as quads that face the camera, one per point, in world space. The engine
// draws a point list one pixel wide, so a point larger than one pixel needs a quad of its size.
// three.js sizes a point in pixels: `size` for an orthographic camera or with sizeAttenuation off,
// and `size * (canvas height / 2) / depth` with sizeAttenuation on a perspective camera, which is
// `size * tan(fovY / 2) / zoom` world units at every depth. The quads are built again when the
// camera turns, the object or geometry changes, or the size changes; with sizeAttenuation off on a
// perspective camera, also when the camera moves.

import type { Bridge } from '../bridge.js';
import { mirrorTriangles, unitColumn } from './convert.js';
import { drawWindow, floatsOf, signatureOf, type GeometryLayout, type GeometryPart } from './geometry-cache.js';
import { createEngineMesh, MeshTopology, type MeshArrays } from './mesh-upload.js';
import type { ThreeMaterial, ThreeObject3D } from './three-types.js';

/** What sizes a point on the canvas. */
export interface PointView {
    /** The camera's three.js world matrix. */
    camera: ArrayLike<number>;
    /** tan(fovY / 2) / zoom of a perspective camera; 0 for an orthographic camera. */
    tanHalfFov: number;
    /** An orthographic camera's view height in world units, (top - bottom) / zoom; 0 for a perspective camera. */
    orthographicHeight: number;
    /** The canvas height in CSS pixels. */
    height: number;
    /** Drawing-buffer pixels per CSS pixel. */
    pixelRatio: number;
}

/** The corners of a quad as unit offsets along the camera's right and up axes, counterclockwise from the camera. */
const kQuadOffsets = [[-1, -1], [1, -1], [1, 1], [-1, 1]];
/** The two triangles of a quad, counterclockwise from the camera. */
const kQuadTriangles = [0, 1, 2, 0, 2, 3];

function sizeAttenuates(material: ThreeMaterial, view: PointView): boolean {
    return material.sizeAttenuation !== false && view.tanHalfFov > 0;
}

/** True when the material's points are one drawing-buffer pixel or smaller: the engine's point list draws them. */
export function drawsOnePixelPoints(material: ThreeMaterial, view: PointView): boolean {
    return !sizeAttenuates(material, view) && (material.size ?? 1) * view.pixelRatio <= 1;
}

export class PointQuads {
    private readonly m_Bridge: Bridge;
    private m_Key = '';
    private m_Parts: GeometryPart[] = [];

    constructor(bridge: Bridge) {
        this.m_Bridge = bridge;
    }

    /** The quads of `object` in `layout`, one part per span; built again when what sizes them changed. */
    parts(object: ThreeObject3D, layout: GeometryLayout, materials: ThreeMaterial[], view: PointView): GeometryPart[] {
        const geometry = object.geometry!;
        const followsDepth = materials.some((material) => material.sizeAttenuation === false && view.tanHalfFov > 0);
        const camera = Array.from(view.camera).slice(0, followsDepth ? 16 : 11);
        const key = [geometry.id, signatureOf(geometry), layout, Array.from(object.matrixWorld.elements), camera,
            view.tanHalfFov, view.orthographicHeight, view.height,
            materials.map((material) => `${material.size ?? 1}:${material.sizeAttenuation !== false}`)].join('|');
        if (key === this.m_Key) return this.m_Parts;
        this.release();
        this.m_Key = key;
        this.m_Parts = this.build(object, layout, materials, view);
        return this.m_Parts;
    }

    /** Releases the quads' meshes. */
    release(): void {
        for (const part of this.m_Parts) this.m_Bridge.check(this.m_Bridge.abi.ge_mesh_destroy(part.mesh), 'LuciaRenderer.render');
        this.m_Parts = [];
        this.m_Key = '';
    }

    private build(object: ThreeObject3D, layout: GeometryLayout, materials: ThreeMaterial[], view: PointView): GeometryPart[] {
        const geometry = object.geometry!;
        const position = geometry.attributes.position;
        if (!position) return [];
        const positions = floatsOf(position, 3);
        const colors = geometry.attributes.color ? floatsOf(geometry.attributes.color, 4) : null;
        const index = geometry.index ? geometry.index.array : null;
        const parts: GeometryPart[] = [];
        for (const span of drawWindow(geometry, layout).spans) {
            const material: ThreeMaterial | undefined = materials[span.materialIndex ?? 0];
            if (span.count === 0 || !material) continue;
            const points = Array.from({ length: span.count }, (_, i) => (index ? index[span.start + i] : span.start + i));
            const arrays = this.quadArrays(object.matrixWorld.elements, positions, colors, points, material, view);
            const corners = mirrorTriangles(quadCorners(points.length), 0, points.length * 6);
            parts.push({ mesh: createEngineMesh(this.m_Bridge, arrays, corners, MeshTopology.Triangles), materialIndex: span.materialIndex ?? 0 });
        }
        return parts;
    }

    /** Four engine-space vertices per point: the quad's corners, uvs 0 to 1 with v up, and the point's color. */
    private quadArrays(world: ArrayLike<number>, positions: ArrayLike<number>, colors: ArrayLike<number> | null,
        points: number[], material: ThreeMaterial, view: PointView): MeshArrays {
        const vertexCount = points.length * 4;
        const arrays: MeshArrays = {
            positions: new Float32Array(vertexCount * 3), normals: new Float32Array(vertexCount * 3),
            uvs: new Float32Array(vertexCount * 2), tangents: null, colors: colors ? new Float32Array(vertexCount * 4) : null,
            joints: null, weights: null, morphPositions: null, morphNormals: null, vertexCount, morphCount: 0,
        };
        const camera = view.camera;
        const right = unitColumn(camera, 0), up = unitColumn(camera, 1), back = unitColumn(camera, 2);
        const size = material.size ?? 1;
        const attenuates = sizeAttenuates(material, view);
        const fixedHalf = attenuates ? 0.5 * size * view.tanHalfFov : 0.5 * size * view.orthographicHeight / view.height;
        const p = [0, 0, 0];
        for (let i = 0; i < points.length; ++i) {
            const point = points[i];
            for (let axis = 0; axis < 3; ++axis) {
                p[axis] = world[axis] * positions[3 * point] + world[4 + axis] * positions[3 * point + 1] +
                    world[8 + axis] * positions[3 * point + 2] + world[12 + axis];
            }
            let half = fixedHalf;
            if (!attenuates && view.tanHalfFov > 0) {
                const depth = -((p[0] - camera[12]) * back[0] + (p[1] - camera[13]) * back[1] + (p[2] - camera[14]) * back[2]);
                half = size * Math.max(0, depth) * view.tanHalfFov / view.height;
            }
            for (let corner = 0; corner < 4; ++corner) {
                const [x, y] = kQuadOffsets[corner];
                const v = 4 * i + corner;
                for (let axis = 0; axis < 3; ++axis) {
                    const value = p[axis] + (right[axis] * x + up[axis] * y) * half;
                    arrays.positions[3 * v + axis] = axis === 0 ? -value : value;
                    arrays.normals[3 * v + axis] = axis === 0 ? -back[axis] : back[axis];
                }
                arrays.uvs![2 * v] = (x + 1) / 2;
                arrays.uvs![2 * v + 1] = (y + 1) / 2;
                if (colors) for (let c = 0; c < 4; ++c) arrays.colors![4 * v + c] = colors[4 * point + c];
            }
        }
        return arrays;
    }
}

/** The three.js corners of `count` quads, counterclockwise from the camera. */
function quadCorners(count: number): Uint32Array {
    const corners = new Uint32Array(count * 6);
    for (let quad = 0; quad < count; ++quad) {
        for (let i = 0; i < 6; ++i) corners[6 * quad + i] = 4 * quad + kQuadTriangles[i];
    }
    return corners;
}
