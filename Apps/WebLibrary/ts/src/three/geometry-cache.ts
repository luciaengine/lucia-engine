// BufferGeometry to engine meshes, shared by every object that draws the geometry. As in three.js,
// an object with one material draws the geometry's draw range as one mesh, and an object with a
// material array draws one mesh per group, clipped to the draw range. A BackSide material draws
// the back faces: a copy with the other winding and the normal, tangent and bitangent turned over,
// as three.js turns them for a back face. A BatchedMesh draws each of its geometries as a mesh of
// that geometry's vertex and index range. Skin indices and weights upload as the mesh's joints and
// weights, and morph targets as position and normal offsets (an absolute target minus the base).
// A geometry uploads again when an attribute's or the index's version changes, and its meshes go
// when three.js disposes it. Lines and points upload as engine line and point lists: a line strip
// becomes its segments, and a line loop adds the segment that closes it.

import type { Bridge } from '../bridge.js';
import { mirrorTangents, mirrorTriangles, mirrorVectors } from './convert.js';
import { createEngineMesh, MeshTopology, type MeshArrays } from './mesh-upload.js';
import type { ThreeBufferAttribute, ThreeBufferGeometry, ThreeGeometryRange, ThreeGroup } from './three-types.js';

/** One drawable part of a geometry: an engine mesh and the material slot it draws with. */
export interface GeometryPart {
    mesh: number;
    /** The index into an object's material array; 0 for a single material. */
    materialIndex: number;
}

/** How an object draws a geometry: `Whole` for one material, `Groups` for a material array. */
export enum GeometryLayout {
    Whole = 0,
    Groups = 1,
}

/** The faces a material draws: its front faces, or its back faces (a BackSide material). */
export enum GeometryFaces {
    Front = 0,
    Back = 1,
}

/** How the object joins the geometry's corners: a Mesh, LineSegments, Line, LineLoop or Points. */
export enum GeometryPrimitive {
    Triangles = 0,
    LineSegments = 1,
    LineStrip = 2,
    LineLoop = 3,
    Points = 4,
}

interface Entry {
    signature: string;
    attributes: Array<ThreeBufferAttribute | null | undefined>;
    /** The parts drawn so far, by a key of the layout or geometry range and the faces. */
    layouts: Map<string, GeometryPart[]>;
    onDispose: () => void;
    stamp: number;
}

/** The vertices an upload takes, and its corner spans: index positions, or vertex positions without an index. */
export interface UploadWindow {
    vertexStart: number;
    vertexCount: number;
    spans: ThreeGroup[];
}

/** Turns the faces of a mesh over: the normals and tangents negate, and the bitangent sign with them. */
function turnOver(normals: Float32Array, tangents: Float32Array | null): void {
    for (let i = 0; i < normals.length; ++i) normals[i] = -normals[i];
    if (tangents) for (let i = 0; i < tangents.length; ++i) tangents[i] = -tangents[i];
}

/** Normals for lines and points without them: all +Y, which unlit materials do not read. */
function upNormals(vertexCount: number): Float32Array {
    const normals = new Float32Array(vertexCount * 3);
    for (let i = 1; i < normals.length; i += 3) normals[i] = 1;
    return normals;
}

/** Corners in the other winding: each engine triangle (a, c, b) becomes (a, b, c). */
function reverseWinding(corners: Uint32Array): Uint32Array {
    for (let i = 0; i < corners.length; i += 3) [corners[i + 1], corners[i + 2]] = [corners[i + 2], corners[i + 1]];
    return corners;
}

/** The morph targets a mesh can have (MorphTargetWeights::kMaxWeights). */
export const kMaxMorphTargets = 64;

/** The `count` corners from `start` of `source` (the vertices in order without one) joined as `primitive`, in engine order. */
function cornersOf(primitive: GeometryPrimitive, source: ArrayLike<number> | null, start: number, count: number): Uint32Array {
    const corner = (i: number) => (source ? source[start + i] : start + i);
    switch (primitive) {
    case GeometryPrimitive.Triangles:
        return mirrorTriangles(source, start, count);
    case GeometryPrimitive.LineStrip:
    case GeometryPrimitive.LineLoop: {
        if (count < 2) return new Uint32Array(0);
        const segments = primitive === GeometryPrimitive.LineLoop ? count : count - 1;
        const out = new Uint32Array(segments * 2);
        for (let i = 0; i < segments; ++i) {
            out[2 * i] = corner(i);
            out[2 * i + 1] = corner((i + 1) % count);
        }
        return out;
    }
    default: {
        const width = primitive === GeometryPrimitive.LineSegments ? 2 : 1;
        const out = new Uint32Array(count - (count % width));
        for (let i = 0; i < out.length; ++i) out[i] = corner(i);
        return out;
    }
    }
}

function topologyOf(primitive: GeometryPrimitive): MeshTopology {
    if (primitive === GeometryPrimitive.Triangles) return MeshTopology.Triangles;
    return primitive === GeometryPrimitive.Points ? MeshTopology.Points : MeshTopology.Lines;
}

/** The attributes an upload reads, in a fixed order, to tell a replaced attribute apart. */
function uploadAttributes(geometry: ThreeBufferGeometry): Array<ThreeBufferAttribute | null | undefined> {
    const a = geometry.attributes;
    const morph = geometry.morphAttributes;
    return [a.position, a.normal, a.uv, a.tangent, a.color, a.skinIndex, a.skinWeight, geometry.index,
        ...(morph.position ?? []), ...(morph.normal ?? [])];
}

/** A morph target's engine-space offsets into `out`: mirrored, less the mirrored `base` for an absolute target. */
function writeMorphOffsets(out: Float32Array, values: ArrayLike<number>, base: Float32Array, relative: boolean): void {
    mirrorVectors(values, out);
    if (!relative) for (let i = 0; i < out.length; ++i) out[i] -= base[i];
}

function attributeVersion(attribute: ThreeBufferAttribute | null | undefined): number {
    if (!attribute) return -1;
    return attribute.isInterleavedBufferAttribute ? attribute.data!.version : attribute.version ?? 0;
}

/** What a geometry's upload depends on: it changes with the geometry's data, groups and draw range. */
export function signatureOf(geometry: ThreeBufferGeometry): string {
    const groups = geometry.groups.map((g) => `${g.start}:${g.count}:${g.materialIndex ?? 0}`).join(',');
    return uploadAttributes(geometry).map(attributeVersion).join('/') +
        `|${geometry.morphTargetsRelative}|${groups}|${geometry.drawRange.start}:${geometry.drawRange.count}`;
}

/** The `count` vertices from `start` of `width` floats each. */
function windowOf(values: ArrayLike<number>, width: number, start: number, count: number): ArrayLike<number> {
    if (values instanceof Float32Array) return values.subarray(start * width, (start + count) * width);
    return Array.prototype.slice.call(values, start * width, (start + count) * width) as number[];
}

/** The attribute as `width` floats per vertex, read through three.js accessors when it is not a plain float array. */
export function floatsOf(attribute: ThreeBufferAttribute, width: number): ArrayLike<number> {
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

/** The whole geometry's vertices, and its draw range as one span or one span per group, clipped to the draw range. */
export function drawWindow(geometry: ThreeBufferGeometry, layout: GeometryLayout): UploadWindow {
    const vertexCount = geometry.attributes.position?.count ?? 0;
    const cornerCount = geometry.index ? geometry.index.count : vertexCount;
    const rangeStart = Math.max(0, geometry.drawRange.start);
    const rangeEnd = Math.min(cornerCount, rangeStart + geometry.drawRange.count);
    const groups = layout === GeometryLayout.Groups ? geometry.groups : [{ start: 0, count: cornerCount, materialIndex: 0 }];
    const spans = groups.map((group) => {
        const start = Math.max(rangeStart, group.start);
        return { start, count: Math.max(0, Math.min(rangeEnd, group.start + group.count) - start), materialIndex: group.materialIndex };
    });
    return { vertexStart: 0, vertexCount, spans };
}

export class GeometryCache {
    private readonly m_Bridge: Bridge;
    private readonly m_Entries = new Map<ThreeBufferGeometry, Entry>();
    private readonly m_ReportedNoPosition = new WeakSet<ThreeBufferGeometry>();
    private readonly m_ReportedMorphCount = new WeakSet<ThreeBufferGeometry>();

    constructor(bridge: Bridge) {
        this.m_Bridge = bridge;
    }

    /**
     * The geometry's engine meshes in `layout` joined as `primitive`, showing `faces` (triangles only),
     * uploaded or uploaded again as needed; empty when it has nothing to draw. Both faces list the
     * same parts in the same order.
     */
    parts(geometry: ThreeBufferGeometry, layout: GeometryLayout, primitive: GeometryPrimitive, faces: GeometryFaces, stamp?: number): GeometryPart[] {
        return this.cached(geometry, `${layout}/${primitive}/${faces}`,
            () => this.upload(geometry, primitive, faces, drawWindow(geometry, layout)), stamp);
    }

    /** The engine mesh of BatchedMesh geometry `geometryId` showing `faces`; null when it has no triangles. */
    rangePart(geometry: ThreeBufferGeometry, geometryId: number, range: ThreeGeometryRange, faces: GeometryFaces): GeometryPart | null {
        const indexed = range.indexStart >= 0;
        const window: UploadWindow = {
            vertexStart: range.vertexStart,
            vertexCount: range.vertexCount,
            spans: [{ start: indexed ? range.indexStart : range.vertexStart, count: indexed ? range.indexCount : range.vertexCount }],
        };
        const key = `${range.vertexStart}:${range.vertexCount}:${range.indexStart}:${range.indexCount}`;
        return this.cached(geometry, `range ${geometryId} ${key}/${faces}`,
            () => this.upload(geometry, GeometryPrimitive.Triangles, faces, window))[0] ?? null;
    }

    private cached(geometry: ThreeBufferGeometry, slot: string, upload: () => GeometryPart[], stamp?: number): GeometryPart[] {
        const existing = this.m_Entries.get(geometry);
        if (stamp !== undefined && existing && existing.stamp === stamp) {
            const memoized = existing.layouts.get(slot);
            if (memoized) return memoized;
        }
        const signature = signatureOf(geometry);
        const attributes = uploadAttributes(geometry);
        const unchanged = existing && existing.signature === signature &&
            attributes.every((attribute, index) => attribute === existing.attributes[index]);
        const known = unchanged ? existing.layouts.get(slot) : undefined;
        if (known) {
            if (stamp !== undefined) existing!.stamp = stamp;
            return known;
        }
        if (existing && !unchanged) {
            existing.attributes = attributes;
            this.releaseMeshes(existing);
            existing.signature = signature;
        }
        const parts = upload();
        if (existing) {
            existing.layouts.set(slot, parts);
            existing.stamp = stamp ?? -1;
        } else {
            const onDispose = () => this.release(geometry);
            geometry.addEventListener('dispose', onDispose);
            this.m_Entries.set(geometry, { signature, attributes, layouts: new Map([[slot, parts]]), onDispose, stamp: stamp ?? -1 });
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
        for (const parts of entry.layouts.values()) {
            for (const part of parts) this.m_Bridge.check(this.m_Bridge.abi.ge_mesh_destroy(part.mesh), 'geometry.dispose');
        }
        entry.layouts.clear();
    }

    private upload(geometry: ThreeBufferGeometry, primitive: GeometryPrimitive, faces: GeometryFaces, window: UploadWindow): GeometryPart[] {
        const position = geometry.attributes.position;
        if (!position) {
            if (!this.m_ReportedNoPosition.has(geometry)) {
                this.m_ReportedNoPosition.add(geometry);
                console.warn(`LuciaRenderer: geometry ${geometry.id} has no position attribute and draws nothing.`);
            }
            return [];
        }
        const triangles = primitive === GeometryPrimitive.Triangles;
        let source = geometry;
        if (!source.attributes.normal && triangles) {
            source = geometry.clone();
            source.computeVertexNormals();
        }
        const a = source.attributes;
        const { vertexStart, vertexCount } = window;
        const read = (attribute: ThreeBufferAttribute, width: number) => windowOf(floatsOf(attribute, width), width, vertexStart, vertexCount);
        const skinned = a.skinIndex && a.skinWeight;
        const arrays: MeshArrays = {
            positions: mirrorVectors(read(a.position!, 3), new Float32Array(vertexCount * 3)),
            normals: a.normal ? mirrorVectors(read(a.normal, 3), new Float32Array(vertexCount * 3)) : upNormals(vertexCount),
            uvs: a.uv ? Float32Array.from(read(a.uv, 2)) : null,
            tangents: a.tangent ? mirrorTangents(read(a.tangent, 4), new Float32Array(vertexCount * 4)) : null,
            colors: a.color ? Float32Array.from(read(a.color, 4)) : null,
            joints: skinned ? Uint16Array.from(read(a.skinIndex!, 4)) : null,
            weights: skinned ? Float32Array.from(read(a.skinWeight!, 4)) : null,
            morphPositions: null,
            morphNormals: null,
            vertexCount,
            morphCount: 0,
        };
        this.readMorphTargets(source, arrays, read);
        if (faces === GeometryFaces.Back) {
            turnOver(arrays.normals, arrays.tangents);
            if (arrays.morphNormals) turnOver(arrays.morphNormals, null);
        }

        const index = geometry.index ? geometry.index.array : null;
        const parts: GeometryPart[] = [];
        for (const span of window.spans) {
            const ordered = cornersOf(primitive, index, span.start, span.count);
            for (let i = 0; i < ordered.length; ++i) ordered[i] -= vertexStart;
            const corners = triangles && faces === GeometryFaces.Back ? reverseWinding(ordered) : ordered;
            if (corners.length === 0) continue;
            const mesh = createEngineMesh(this.m_Bridge, arrays, corners, topologyOf(primitive));
            parts.push({ mesh, materialIndex: span.materialIndex ?? 0 });
        }
        return parts;
    }

    /**
     * The geometry's morph targets as engine-space offsets in `arrays`, target by target. An
     * absolute target becomes its offset from the base. Only the first kMaxMorphTargets upload.
     */
    private readMorphTargets(geometry: ThreeBufferGeometry, arrays: MeshArrays,
        read: (attribute: ThreeBufferAttribute, width: number) => ArrayLike<number>): void {
        const targets = geometry.morphAttributes.position ?? [];
        if (targets.length === 0) return;
        if (targets.length > kMaxMorphTargets && !this.m_ReportedMorphCount.has(geometry)) {
            this.m_ReportedMorphCount.add(geometry);
            console.warn(`LuciaRenderer: geometry ${geometry.id} has ${targets.length} morph targets; ` +
                `the first ${kMaxMorphTargets} draw.`);
        }
        const count = Math.min(targets.length, kMaxMorphTargets);
        const normalTargets = geometry.morphAttributes.normal ?? [];
        const withNormals = normalTargets.length >= count;
        const stride = arrays.vertexCount * 3;
        arrays.morphCount = count;
        arrays.morphPositions = new Float32Array(count * stride);
        arrays.morphNormals = withNormals ? new Float32Array(count * stride) : null;
        const relative = geometry.morphTargetsRelative;
        for (let target = 0; target < count; ++target) {
            const at = target * stride;
            writeMorphOffsets(arrays.morphPositions.subarray(at, at + stride), read(targets[target], 3), arrays.positions, relative);
            if (arrays.morphNormals) {
                writeMorphOffsets(arrays.morphNormals.subarray(at, at + stride), read(normalTargets[target], 3), arrays.normals, relative);
            }
        }
    }
}
