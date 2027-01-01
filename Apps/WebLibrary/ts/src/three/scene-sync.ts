// One three.js scene written to the engine's world: an engine entity per draw of each visible
// mesh, line, points object and sprite (draw-lists.ts) and per light, the ambient light and the
// fog; cameras go to their own entities (camera-cache.ts); the environment and the background go to the sky (environment-sync.ts). A skinned or morphed mesh's draws follow its pose and weights
// (deformation.ts). Points larger than one pixel draw as quads that face the camera (point-quads.ts).
// Each sync writes only what changed since the last one, and destroys the entities of objects
// that left the scene or were hidden. Mesh transforms go to the engine in one call per sync.

import type { Light as LightValues } from '../../components.js';
import type { ComponentType } from '../../lucia.js';
import { Light, MeshRenderer, Transform } from '../components.js';
import type { EntityImpl } from '../entity.js';
import type { SceneImpl } from '../scene.js';
import { engineBasisLookingAlong, engineTransformOf, kReferenceWhiteNits } from './convert.js';
import type { CompatAuditor, CompatDrawPath } from './compat-auditor.js';
import { Deformation } from './deformation.js';
import { BatchedDraws, InstancedDraws, MeshDraws, SpriteDraws, WorldSpaceDraws, type DrawBinding,
    type DrawList } from './draw-lists.js';
import { EnvironmentSync } from './environment-sync.js';
import { GeometryCache, GeometryFaces, GeometryLayout, GeometryPrimitive, type GeometryPart } from './geometry-cache.js';
import { MaterialCache } from './material-cache.js';
import type { PmremSources } from './pmrem-sources.js';
import type { RenderTargets } from './render-targets.js';
import { drawsOnePixelPoints, PointQuads, type PointView } from './point-quads.js';
import { kThreeBackSide, type ThreeBatchedMesh, type ThreeCamera, type ThreeColor, type ThreeInstancedMesh,
    type ThreeFog, type ThreeLight, type ThreeMaterial, type ThreeObject3D, type ThreeScene, type ThreeSkeleton,
    type ThreeSprite } from './three-types.js';
import { TransformBatch } from './transform-batch.js';

/** How a Line, LineSegments or LineLoop joins its vertices. */
function linePrimitiveOf(object: ThreeObject3D): GeometryPrimitive {
    if (object.isLineSegments) return GeometryPrimitive.LineSegments;
    return object.isLineLoop ? GeometryPrimitive.LineLoop : GeometryPrimitive.LineStrip;
}

/** The engine's ambient floor (Components/Rendering/AmbientLight.h); not one of the package's typed components. */
const AmbientLight = { name: 'AmbientLight' } as ComponentType<Record<string, unknown>>;
/** A mesh entity's color, which multiplies its material's base color (Components/Rendering/InstanceColor.h). */
const InstanceColor = { name: 'InstanceColor' } as ComponentType<{ color: { r: number; g: number; b: number; a: number } }>;
/** A global volume that carries the scene's fog (Components/Rendering/PostProcessVolume.h). */
const PostProcessVolume = { name: 'PostProcessVolume' } as ComponentType<Record<string, unknown>>;
/** The engine's distance fog (Components/Rendering/PostProcessEffects/HeightFogEffect.h). */
const HeightFogEffect = { name: 'HeightFogEffect' } as ComponentType<Record<string, unknown>>;

/** The illuminance below which a light with no `distance` stops, in three.js units (a 1/200 of reference white). */
const kLightCutoff = 0.005;

/** The renderer settings a sync applies. */
export interface ViewSettings {
    /** three.js `shadowMap.enabled`: false turns every light's shadows off. */
    shadows: boolean;
    /** three.js `setClearColor`: the background when the scene has none. */
    clearColor: ThreeColor;
    /** The canvas height in CSS pixels, which sizes points. */
    height: number;
    /** Drawing-buffer pixels per CSS pixel. */
    pixelRatio: number;
}

/** What a walk of the scene gathers for the scene-wide writes. */
interface Gathered {
    /** The sum of the ambient and hemisphere lights' sky and ground colors. */
    sky: number[];
    ground: number[];
    /** The visible standard materials that have an envMap. */
    envMapped: ThreeMaterial[];
}

interface PartBinding {
    entity: EntityImpl;
    mesh: number;
    material: number;
    /** The three.js world matrix last written; NaN until the first write. */
    matrix: Float64Array;
    /** The InstanceColor last written; null until the first write. */
    color: number[] | null;
}

interface InstanceBatchBinding {
    handle: number;
    mesh: number;
    material: number;
    count: number;
}

interface LightCache {
    valid: boolean;
    px: number;
    py: number;
    pz: number;
    basis: Float32Array;
    type: string;
    r: number;
    g: number;
    b: number;
    intensity: number;
    range: number;
    innerAngle: number;
    outerAngle: number;
    castsShadows: boolean;
}

interface ObjectEntry {
    stamp: number;
    /** The object's world matrix at the last write, to skip unchanged objects. */
    matrix: Float64Array;
    /** The draw list's key at the last write (DrawList.key). */
    drawKey: string | null;
    /** Cached geometry/material references for plain single-material Mesh fast path. */
    cachedGeometry: ThreeObject3D['geometry'] | null;
    cachedMaterial: ThreeMaterial | null;
    cachedMatVisible: boolean;
    cachedMatSide: number;
    cachedMatVersion: number;
    parts: PartBinding[];
    /** Bulk GPUScene instance batches for ThreeInstancedMesh (zero ECS entities). */
    instanceBatches: InstanceBatchBinding[];
    instanceMatrixVersion: number;
    instanceColorVersion: number;
    castShadow: boolean | null;
    receiveShadow: boolean | null;
    /** A light's last written values (flat comparison, zero allocations). */
    lightCache: LightCache | null;
    /** The pose and morph weights of a skinned or morphed mesh; null for any other object. */
    deformation: Deformation | null;
    /** The quads of Points larger than one pixel; null for any other object. */
    points: PointQuads | null;
}

/** Adds the visible standard materials of a mesh that have an envMap to `envMapped`. */
function addEnvMapped(object: ThreeObject3D, envMapped: ThreeMaterial[]): void {
    const materials = Array.isArray(object.material) ? object.material : object.material ? [object.material] : [];
    for (const material of materials) if (material.visible && material.isMeshStandardMaterial && material.envMap) envMapped.push(material);
}

function copyMatrix(dst: Float64Array, src: ArrayLike<number>): void {
    for (let i = 0; i < 16; ++i) dst[i] = src[i];
}

function drawPathOf(object: ThreeObject3D): CompatDrawPath {
    if (object.isBatchedMesh) return 'batched';
    if (object.isInstancedMesh) return 'instanced';
    if (object.isSkinnedMesh) return 'skinned';
    if (object.isPoints) return 'points';
    if (object.isLine) return 'line';
    if (object.isSprite) return 'sprite';
    return 'mesh';
}

function materialTypesOf(object: ThreeObject3D): string[] {
    if (!object.material) return [];
    const list = Array.isArray(object.material) ? object.material : [object.material];
    return list.filter((material) => Boolean(material)).map((material) => material.type);
}

function sameMatrix(a: Float64Array, b: ArrayLike<number>): boolean {
    for (let i = 0; i < 16; ++i) if (a[i] !== b[i]) return false;
    return true;
}

function isIdentityMatrix(m: ArrayLike<number>): boolean {
    return m[0] === 1 && m[1] === 0 && m[2] === 0 && m[3] === 0 &&
           m[4] === 0 && m[5] === 1 && m[6] === 0 && m[7] === 0 &&
           m[8] === 0 && m[9] === 0 && m[10] === 1 && m[11] === 0 &&
           m[12] === 0 && m[13] === 0 && m[14] === 0 && m[15] === 1;
}

function colorOf(color: ThreeColor, scale = 1): [number, number, number] {
    return [color.r * scale, color.g * scale, color.b * scale];
}

/**
 * The HeightFogEffect distances that match a three.js fog. `Fog` is a smoothstep from `near` to
 * `far`. `FogExp2` is 1 - exp(-(density d)^2); the engine's exponential squared fog at full
 * density has the optical depth 4 (d / maxDistance)^2, so maxDistance is 2 / density.
 * Null when the fog cannot show.
 */
function fogFalloffOf(fog: ThreeFog): Record<string, unknown> | null {
    if (fog.isFogExp2) {
        const density = fog.density ?? 0;
        if (!(density > 0)) return null;
        return { distanceFalloff: 'ExponentialSquared', minDistance: 0, maxDistance: 2 / density };
    }
    const near = Math.max(fog.near ?? 1, 0);
    const far = fog.far ?? 1000;
    if (!(far > near)) return null;
    return { distanceFalloff: 'Linear', minDistance: near, maxDistance: far };
}

export class SceneSync {
    private readonly m_Scene: SceneImpl;
    private readonly m_Geometries: GeometryCache;
    private readonly m_Materials: MaterialCache;
    private readonly m_Objects = new Map<ThreeObject3D, ObjectEntry>();
    private m_Stamp = 0;
    private m_Ambient: EntityImpl | null = null;
    private m_AmbientKey = '';
    private readonly m_Environment: EnvironmentSync;
    private m_Fog: EntityImpl | null = null;
    private m_FogKey = '';
    private m_View: ViewSettings | null = null;
    private m_Camera: ThreeCamera | null = null;
    private readonly m_Transforms = new TransformBatch();
    private readonly m_DrawMatrix = new Float64Array(16);
    private readonly m_DrawColor = [1, 1, 1];
    /** The render at which each skeleton last computed its bone matrices (Deformation). */
    private readonly m_SkeletonStamps = new WeakMap<ThreeSkeleton, number>();
    private m_Auditor: CompatAuditor | null = null;
    private m_CurrentObjectName = '';

    constructor(scene: SceneImpl, pmrem: PmremSources, renderTargets: RenderTargets) {
        this.m_Scene = scene;
        this.m_Geometries = new GeometryCache(scene.bridge);
        this.m_Materials = new MaterialCache(scene.bridge, renderTargets);
        this.m_Environment = new EnvironmentSync(scene, pmrem, renderTargets);
    }

    setAuditor(auditor: CompatAuditor | null): void {
        this.m_Auditor = auditor;
        this.m_Materials.setAuditor(auditor);
    }

    /** Writes `scene`; sprites and points larger than one pixel face `camera`. */
    sync(scene: ThreeScene, camera: ThreeCamera, view: ViewSettings): void {
        this.m_View = view;
        this.m_Camera = camera;
        scene.updateMatrixWorld();
        if (camera.parent === null) camera.updateMatrixWorld();
        const stamp = ++this.m_Stamp;
        const gathered: Gathered = { sky: [0, 0, 0], ground: [0, 0, 0], envMapped: [] };
        this.visit(scene, stamp, gathered);
        this.m_Transforms.flush(this.m_Scene.bridge);
        for (const [object, entry] of this.m_Objects) {
            if (entry.stamp === stamp) continue;
            this.destroyEntryResources(entry);
            this.m_Objects.delete(object);
        }
        this.m_Materials.releaseRetired();
        this.writeAmbient(gathered.sky, gathered.ground);
        this.m_Environment.write(scene, view.clearColor, gathered.envMapped);
        this.writeFog(scene.fog ?? null);
    }

    /** Destroys every entity the bridge made. The engine stays. */
    clear(): void {
        for (const entry of this.m_Objects.values()) this.destroyEntryResources(entry);
        this.m_Objects.clear();
        this.m_Ambient?.destroy();
        this.m_Ambient = null;
        this.m_Fog?.destroy();
        this.m_Fog = null;
        this.m_FogKey = '';
    }

    private destroyInstanceBatches(entry: ObjectEntry): void {
        if (entry.instanceBatches.length === 0) return;
        const bridge = this.m_Scene.bridge;
        for (const batch of entry.instanceBatches) {
            bridge.check(bridge.abi.ge_instance_batch_destroy(batch.handle), 'LuciaRenderer.render');
        }
        entry.instanceBatches.length = 0;
        entry.instanceMatrixVersion = -1;
        entry.instanceColorVersion = -1;
    }

    private destroyEntryResources(entry: ObjectEntry): void {
        for (const part of entry.parts) part.entity.destroy();
        this.destroyInstanceBatches(entry);
        entry.deformation?.release();
        entry.points?.release();
    }

    /** Forgets every engine resource without releasing it: the engine is gone. */
    abandon(): void {
        this.m_Objects.clear();
        this.m_Geometries.clear();
        this.m_Materials.clear();
        this.m_Environment.abandon();
        this.m_Ambient = null;
        this.m_Fog = null;
        this.m_FogKey = '';
    }

    private visit(object: ThreeObject3D, stamp: number, gathered: Gathered): void {
        if (!object.visible) return;
        if (object.isMesh || object.isLine || object.isPoints || object.isSprite) {
            if (this.m_Auditor) this.auditDrawable(object);
            this.m_CurrentObjectName = object.name || object.type;
            this.syncMesh(object, stamp);
            this.m_CurrentObjectName = '';
            if (object.isMesh) addEnvMapped(object, gathered.envMapped);
        } else if (object.isAmbientLight || object.isHemisphereLight) this.addAmbient(object as ThreeLight, gathered);
        else if (object.isDirectionalLight || object.isPointLight || object.isSpotLight) this.syncLight(object as ThreeLight, stamp);
        for (const child of object.children) this.visit(child, stamp, gathered);
    }

    private auditDrawable(object: ThreeObject3D): void {
        const auditor = this.m_Auditor!;
        const objectName = object.name || object.type;
        const materials = materialTypesOf(object);
        const primaryMaterial = materials[0] ?? '';
        auditor.recordObject(objectName, drawPathOf(object), materials);

        const elems = object.matrixWorld.elements;
        let hasNonFinite = false;
        for (let i = 0; i < 16; ++i) {
            if (!Number.isFinite(elems[i])) {
                hasNonFinite = true;
                break;
            }
        }
        if (hasNonFinite) {
            auditor.recordFinding({
                code: 'LUCIA-THREE-OBJECT-NAN-TRANSFORM',
                stage: 'scene-sync',
                severity: 'error',
                objectName,
                materialType: primaryMaterial,
                message: `Object "${objectName}" has a non-finite value (NaN or Infinity) in matrixWorld.`,
                fix: 'Clamp or guard position, rotation, and scale calculations before calling render().',
            });
        } else {
            const sx = Math.hypot(elems[0], elems[1], elems[2]);
            const sy = Math.hypot(elems[4], elems[5], elems[6]);
            const sz = Math.hypot(elems[8], elems[9], elems[10]);
            if (sx < 1e-6 || sy < 1e-6 || sz < 1e-6) {
                auditor.recordFinding({
                    code: 'LUCIA-THREE-OBJECT-ZERO-SCALE',
                    stage: 'scene-sync',
                    severity: 'warning',
                    objectName,
                    materialType: primaryMaterial,
                    message: `Object "${objectName}" has a degenerate near-zero scale axis (${sx.toExponential(2)}, ${sy.toExponential(2)}, ${sz.toExponential(2)}).`,
                    fix: 'Hide unused objects with visible = false instead of scaling an axis to zero.',
                });
            }
        }

        if (!object.isBatchedMesh) {
            const position = object.geometry?.attributes?.position;
            if (!object.geometry || !position || position.count === 0) {
                auditor.recordFinding({
                    code: 'LUCIA-THREE-GEOM-EMPTY',
                    stage: 'scene-sync',
                    severity: 'warning',
                    objectName,
                    materialType: primaryMaterial,
                    message: `Object "${objectName}" has missing geometry or zero position vertices.`,
                    fix: 'Populate the geometry position attribute or remove the empty drawable from the scene.',
                });
            }
        }
    }

    private entry(object: ThreeObject3D, stamp: number): ObjectEntry {
        let entry = this.m_Objects.get(object);
        if (!entry) {
            entry = {
                stamp, matrix: new Float64Array(16).fill(Number.NaN), drawKey: null,
                cachedGeometry: null, cachedMaterial: null, cachedMatVisible: false, cachedMatSide: -1, cachedMatVersion: -1,
                parts: [], instanceBatches: [], instanceMatrixVersion: -1, instanceColorVersion: -1,
                castShadow: null, receiveShadow: null, lightCache: null, deformation: null, points: null,
            };
            this.m_Objects.set(object, entry);
        }
        entry.stamp = stamp;
        return entry;
    }

    /**
     * The engine mesh and material of each visible part. A BackSide material draws the mesh from
     * `back`, the parts' back faces in the same order; null when the parts have no back faces.
     */
    private bindingsOf(parts: GeometryPart[], materials: ThreeMaterial[], back: (() => GeometryPart[]) | null): DrawBinding[] {
        const bindings: DrawBinding[] = [];
        parts.forEach((part, index) => {
            const material: ThreeMaterial | undefined = materials[part.materialIndex];
            if (!material || !material.visible) return;
            const mesh = back && material.side === kThreeBackSide ? back()[index].mesh : part.mesh;
            bindings.push({ mesh, material: this.m_Materials.handle(material, this.m_CurrentObjectName) });
        });
        return bindings;
    }

    /** The draws of a Mesh, an InstancedMesh, a BatchedMesh, a Line, Points or a Sprite. */
    private drawsOf(object: ThreeObject3D, entry: ObjectEntry): DrawList {
        const materials = Array.isArray(object.material) ? object.material : object.material ? [object.material] : [];
        if (object.isBatchedMesh) {
            const material = materials[0];
            if (!material || !material.visible) return new MeshDraws([]);
            return new BatchedDraws(object as ThreeBatchedMesh, material, this.m_Materials.handle(material, this.m_CurrentObjectName), this.m_Geometries);
        }
        const geometry = object.geometry;
        if (!geometry) return new MeshDraws([]);
        const layout = Array.isArray(object.material) ? GeometryLayout.Groups : GeometryLayout.Whole;
        if (object.isPoints) return this.pointDrawsOf(object, entry, layout, materials);
        const primitive = object.isLine ? linePrimitiveOf(object) : GeometryPrimitive.Triangles;
        const parts = this.m_Geometries.parts(geometry, layout, primitive, GeometryFaces.Front);
        const back = primitive === GeometryPrimitive.Triangles
            ? () => this.m_Geometries.parts(geometry, layout, primitive, GeometryFaces.Back) : null;
        const bindings = this.bindingsOf(parts, materials, back);
        if (object.isSprite) return new SpriteDraws(object as ThreeSprite, bindings, this.m_Camera!);
        return object.isInstancedMesh ? new InstancedDraws(object as ThreeInstancedMesh, bindings) : new MeshDraws(bindings);
    }

    /** Points of one pixel draw as the engine's point list; larger points as quads in world space. */
    private pointDrawsOf(object: ThreeObject3D, entry: ObjectEntry, layout: GeometryLayout, materials: ThreeMaterial[]): DrawList {
        const view = this.pointView();
        if (materials.every((material) => drawsOnePixelPoints(material, view))) {
            entry.points?.release();
            entry.points = null;
            const parts = this.m_Geometries.parts(object.geometry!, layout, GeometryPrimitive.Points, GeometryFaces.Front);
            return new MeshDraws(this.bindingsOf(parts, materials, null));
        }
        entry.points ??= new PointQuads(this.m_Scene.bridge);
        return new WorldSpaceDraws(this.bindingsOf(entry.points.parts(object, layout, materials, view), materials, null));
    }

    private pointView(): PointView {
        const camera = this.m_Camera!;
        const view = this.m_View!;
        const perspective = !camera.isOrthographicCamera;
        return {
            camera: camera.matrixWorld.elements,
            tanHalfFov: perspective ? Math.tan((camera.fov! * Math.PI) / 360) / camera.zoom : 0,
            orthographicHeight: perspective ? 0 : (camera.top! - camera.bottom!) / camera.zoom,
            height: Math.max(1, view.height),
            pixelRatio: view.pixelRatio,
        };
    }

    private syncMesh(object: ThreeObject3D, stamp: number): void {
        const entry = this.entry(object, stamp);
        // Native hosts without the bulk ABI use InstancedDraws, even at count one.
        if (object.isInstancedMesh && !object.isSkinnedMesh && !object.morphTargetInfluences &&
            typeof this.m_Scene.bridge.abi.ge_instance_batch_create === 'function') {
            this.syncInstancedMesh(object as ThreeInstancedMesh, entry);
            return;
        }
        this.destroyInstanceBatches(entry);
        // Fast path for plain single-material Mesh with unchanged geometry/side/visibility.
        // Validates GeometryCache and MaterialCache once per unique geometry/material per frame
        // (via `stamp`) so attribute, drawRange, and non-versioned material edits still apply
        // while avoiding DrawList / part-array allocations.
        if (object.isMesh && !object.isInstancedMesh && !object.isBatchedMesh && !object.isSkinnedMesh && !object.isLine &&
            !object.isPoints && !object.isSprite && !object.morphTargetInfluences &&
            !Array.isArray(object.material) && entry.parts.length === 1 &&
            object.geometry && object.geometry === entry.cachedGeometry && object.material === entry.cachedMaterial &&
            object.material && object.material.visible === entry.cachedMatVisible &&
            object.material.side === entry.cachedMatSide &&
            object.material.visible) {
            const faces = object.material.side === kThreeBackSide ? GeometryFaces.Back : GeometryFaces.Front;
            const geomParts = this.m_Geometries.parts(object.geometry, GeometryLayout.Whole, GeometryPrimitive.Triangles, faces, stamp);
            if (geomParts.length === 1) {
                const part = entry.parts[0];
                const meshHandle = geomParts[0].mesh;
                const materialHandle = this.m_Materials.handle(object.material, this.m_CurrentObjectName, stamp);
                if (part.mesh !== meshHandle || part.material !== materialHandle) {
                    const bridge = this.m_Scene.bridge;
                    bridge.check(bridge.abi.ge_entity_set_renderer(part.entity.engineId, meshHandle, materialHandle), 'LuciaRenderer.render');
                    part.mesh = meshHandle;
                    part.material = materialHandle;
                }
                const world = object.matrixWorld.elements;
                if (!sameMatrix(entry.matrix, world)) {
                    copyMatrix(entry.matrix, world);
                    copyMatrix(part.matrix, world);
                    this.m_Transforms.addMatrix(part.entity.engineId, world);
                }
                if (entry.castShadow !== object.castShadow || entry.receiveShadow !== object.receiveShadow) {
                    part.entity.set(MeshRenderer, {
                        shadowCasting: object.castShadow ? 'On' : 'Off', receiveShadows: object.receiveShadow,
                    });
                    entry.castShadow = object.castShadow;
                    entry.receiveShadow = object.receiveShadow;
                }
                return;
            }
        }
        const draws = this.drawsOf(object, entry);
        const created = this.bindDraws(entry, draws);
        if (object.isMesh && !object.isInstancedMesh && !object.isBatchedMesh && !object.isSkinnedMesh && !object.isLine &&
            !object.isPoints && !object.isSprite && !object.morphTargetInfluences &&
            !Array.isArray(object.material) && entry.parts.length === 1 && object.material &&
            object.material.visible) {
            entry.cachedGeometry = object.geometry ?? null;
            entry.cachedMaterial = object.material;
            entry.cachedMatVisible = object.material.visible;
            entry.cachedMatSide = object.material.side;
            entry.cachedMatVersion = object.material.version ?? 0;
        } else {
            entry.cachedGeometry = null;
            entry.cachedMaterial = null;
        }
        if ((object.isSkinnedMesh || object.morphTargetInfluences) && !entry.points) {
            entry.deformation ??= new Deformation(this.m_Scene.bridge, this.m_SkeletonStamps);
            entry.deformation.sync(object, entry.parts.map((part) => part.entity.engineId), created, stamp);
        }
        const world = object.matrixWorld.elements;
        const moved = !sameMatrix(entry.matrix, world);
        if (created || moved || draws.key === null || draws.key !== entry.drawKey) {
            copyMatrix(entry.matrix, world);
            this.writeDrawTransforms(entry, draws, world);
            if (draws.colored) this.writeDrawColors(entry, draws);
            entry.drawKey = draws.key;
        }
        if (created || entry.castShadow !== object.castShadow || entry.receiveShadow !== object.receiveShadow) {
            for (const part of entry.parts) {
                part.entity.set(MeshRenderer, {
                    shadowCasting: object.castShadow ? 'On' : 'Off', receiveShadows: object.receiveShadow,
                });
            }
            entry.castShadow = object.castShadow;
            entry.receiveShadow = object.receiveShadow;
        }
    }

    private syncInstancedMesh(object: ThreeInstancedMesh, entry: ObjectEntry): void {
        while (entry.parts.length > 0) entry.parts.pop()!.entity.destroy();
        const geometry = object.geometry;
        const count = object.count;
        if (!geometry || count <= 0) {
            this.destroyInstanceBatches(entry);
            return;
        }
        const materials = Array.isArray(object.material) ? object.material : object.material ? [object.material] : [];
        const layout = Array.isArray(object.material) ? GeometryLayout.Groups : GeometryLayout.Whole;
        const parts = this.m_Geometries.parts(geometry, layout, GeometryPrimitive.Triangles, GeometryFaces.Front);
        const back = () => this.m_Geometries.parts(geometry, layout, GeometryPrimitive.Triangles, GeometryFaces.Back);
        const bindings = this.bindingsOf(parts, materials, back);
        if (bindings.length === 0) {
            this.destroyInstanceBatches(entry);
            return;
        }

        const bridge = this.m_Scene.bridge;
        const castShadow = object.castShadow ? 1 : 0;
        const receiveShadow = object.receiveShadow ? 1 : 0;
        let recreated = entry.instanceBatches.length !== bindings.length;
        if (!recreated) {
            for (let i = 0; i < bindings.length; ++i) {
                const prev = entry.instanceBatches[i];
                const next = bindings[i];
                if (prev.mesh !== next.mesh || prev.material !== next.material || prev.count !== count) {
                    recreated = true;
                    break;
                }
            }
        }
        if (recreated) {
            this.destroyInstanceBatches(entry);
            for (const binding of bindings) {
                const handle = bridge.abi.ge_instance_batch_create(binding.mesh, binding.material, count, castShadow, receiveShadow);
                if (handle === 0) throw bridge.failure('LuciaRenderer.render');
                entry.instanceBatches.push({ handle, mesh: binding.mesh, material: binding.material, count });
            }
            entry.castShadow = object.castShadow;
            entry.receiveShadow = object.receiveShadow;
        } else if (entry.castShadow !== object.castShadow || entry.receiveShadow !== object.receiveShadow) {
            for (const batch of entry.instanceBatches) {
                bridge.check(bridge.abi.ge_instance_batch_set_shadows(batch.handle, castShadow, receiveShadow), 'LuciaRenderer.render');
            }
            entry.castShadow = object.castShadow;
            entry.receiveShadow = object.receiveShadow;
        }

        const world = object.matrixWorld.elements;
        const parentMoved = !sameMatrix(entry.matrix, world);
        const matrixVersion = object.instanceMatrix.version ?? -1;
        if (recreated || parentMoved || entry.instanceMatrixVersion !== matrixVersion) {
            copyMatrix(entry.matrix, world);
            const matrixFloats = 16 * count;
            const useParent = !isIdentityMatrix(world);
            const totalBytes = (matrixFloats + (useParent ? 16 : 0)) * 4;
            const ptr = bridge.scratch(totalBytes);
            const src = object.instanceMatrix.array;
            const heap = new Float32Array(bridge.abi.HEAPU8.buffer, ptr, matrixFloats + (useParent ? 16 : 0));
            if (src.length === matrixFloats) {
                heap.set(src, 0);
            } else {
                for (let i = 0; i < matrixFloats; ++i) heap[i] = src[i];
            }
            const parentPtr = useParent ? ptr + matrixFloats * 4 : 0;
            if (useParent) {
                for (let i = 0; i < 16; ++i) heap[matrixFloats + i] = world[i];
            }
            for (const batch of entry.instanceBatches) {
                bridge.check(bridge.abi.ge_instance_batch_set_transforms(batch.handle, ptr, count, parentPtr), 'LuciaRenderer.render');
            }
            entry.instanceMatrixVersion = matrixVersion;
        }

        const colorVersion = object.instanceColor ? (object.instanceColor.version ?? -1) : -1;
        if (object.instanceColor && (recreated || entry.instanceColorVersion !== colorVersion)) {
            const colorFloats = 3 * count;
            const ptr = bridge.scratch(colorFloats * 4);
            const src = object.instanceColor.array;
            const heap = new Float32Array(bridge.abi.HEAPU8.buffer, ptr, colorFloats);
            if (src.length === colorFloats) {
                heap.set(src, 0);
            } else {
                for (let i = 0; i < colorFloats; ++i) heap[i] = src[i];
            }
            for (const batch of entry.instanceBatches) {
                bridge.check(bridge.abi.ge_instance_batch_set_colors(batch.handle, ptr, count), 'LuciaRenderer.render');
            }
            entry.instanceColorVersion = colorVersion;
        }
    }

    /** Gives each draw an entity bound to its mesh and material; true when an entity was made or bound again. */
    private bindDraws(entry: ObjectEntry, draws: DrawList): boolean {
        while (entry.parts.length > draws.count) entry.parts.pop()!.entity.destroy();
        let changed = false;
        const bridge = this.m_Scene.bridge;
        for (let draw = 0; draw < draws.count; ++draw) {
            let part = entry.parts[draw];
            if (!part) {
                part = { entity: this.m_Scene.create(), mesh: 0, material: 0, matrix: new Float64Array(16).fill(Number.NaN), color: null };
                entry.parts.push(part);
            }
            const binding = draws.binding(draw);
            if (part.mesh === binding.mesh && part.material === binding.material) continue;
            bridge.check(bridge.abi.ge_entity_set_renderer(part.entity.engineId, binding.mesh, binding.material), 'LuciaRenderer.render');
            part.mesh = binding.mesh;
            part.material = binding.material;
            changed = true;
        }
        return changed;
    }

    /** Queues the transform of each draw whose world matrix changed. */
    private writeDrawTransforms(entry: ObjectEntry, draws: DrawList, world: ArrayLike<number>): void {
        const matrix = this.m_DrawMatrix;
        entry.parts.forEach((part, draw) => {
            draws.matrix(draw, world, matrix);
            if (sameMatrix(part.matrix, matrix)) return;
            part.matrix.set(matrix);
            this.m_Transforms.addMatrix(part.entity.engineId, matrix);
        });
    }

    /** Writes the InstanceColor of each draw whose color changed. */
    private writeDrawColors(entry: ObjectEntry, draws: DrawList): void {
        const color = this.m_DrawColor;
        entry.parts.forEach((part, draw) => {
            draws.color(draw, color);
            if (part.color && part.color[0] === color[0] && part.color[1] === color[1] && part.color[2] === color[2]) return;
            part.color = [...color];
            part.entity.set(InstanceColor, { color: { r: color[0], g: color[1], b: color[2], a: 1 } });
        });
    }

    private syncLight(light: ThreeLight, stamp: number): void {
        const entry = this.entry(light, stamp);
        if (entry.parts.length === 0) entry.parts.push({ entity: this.m_Scene.create(), mesh: 0, material: 0, matrix: new Float64Array(16), color: null });
        const entity = entry.parts[0].entity;
        const lightMatrix = light.matrixWorld.elements;
        let basis: number[] = [1, 0, 0, 0, 1, 0, 0, 0, 1];
        if (light.target) {
            if (light.target.parent === null) light.target.updateMatrixWorld();
            const targetMatrix = light.target.matrixWorld.elements;
            const dx = -(targetMatrix[12] - lightMatrix[12]);
            const dy = targetMatrix[13] - lightMatrix[13];
            const dz = targetMatrix[14] - lightMatrix[14];
            if (dx !== 0 || dy !== 0 || dz !== 0) basis = engineBasisLookingAlong([dx, dy, dz]);
        }
        const px = -lightMatrix[12];
        const py = lightMatrix[13];
        const pz = lightMatrix[14];
        const values = this.lightValues(light);
        const type = values.type ?? 'Point';
        const r = values.color?.[0] ?? 1;
        const g = values.color?.[1] ?? 1;
        const b = values.color?.[2] ?? 1;
        const intensity = values.intensity ?? 0;
        const range = values.range ?? 0;
        const innerAngle = values.innerAngle ?? 0;
        const outerAngle = values.outerAngle ?? 0;
        const castsShadows = values.castsShadows ?? false;
        let cache = entry.lightCache;
        if (!cache) {
            cache = {
                valid: false, px: 0, py: 0, pz: 0, basis: new Float32Array(9),
                type: '', r: 0, g: 0, b: 0, intensity: 0, range: 0, innerAngle: 0, outerAngle: 0, castsShadows: false,
            };
            entry.lightCache = cache;
        }
        let unchanged = cache.valid &&
            cache.px === px && cache.py === py && cache.pz === pz &&
            cache.type === type && cache.r === r && cache.g === g && cache.b === b &&
            cache.intensity === intensity && cache.range === range &&
            cache.innerAngle === innerAngle && cache.outerAngle === outerAngle &&
            cache.castsShadows === castsShadows;
        if (unchanged) {
            for (let i = 0; i < 9; ++i) {
                if (cache.basis[i] !== basis[i]) {
                    unchanged = false;
                    break;
                }
            }
        }
        if (unchanged) return;
        cache.valid = true;
        cache.px = px; cache.py = py; cache.pz = pz;
        for (let i = 0; i < 9; ++i) cache.basis[i] = basis[i];
        cache.type = type; cache.r = r; cache.g = g; cache.b = b;
        cache.intensity = intensity; cache.range = range;
        cache.innerAngle = innerAngle; cache.outerAngle = outerAngle;
        cache.castsShadows = castsShadows;
        entity.set(Transform, { position: [px, py, pz], basis: basis as never });
        entity.set(Light, values);
    }

    private lightValues(light: ThreeLight): Partial<LightValues> {
        const intensity = light.intensity * kReferenceWhiteNits;
        const castsShadows = light.castShadow && (this.m_View?.shadows ?? true);
        const color = colorOf(light.color);
        if (light.isDirectionalLight) {
            return { type: 'Directional', color, intensity, intensityUnit: 'Lux', castsShadows };
        }
        const distance = light.distance ?? 0;
        const range = distance > 0 ? distance : Math.sqrt(Math.max(light.intensity, 0) / kLightCutoff);
        const common = {
            color, intensity, intensityUnit: 'Candela', range, falloff: 'PhysicalInverseSquare', castsShadows,
        } as const;
        if (light.isSpotLight) {
            const angle = light.angle ?? Math.PI / 3;
            return { ...common, type: 'Spot', outerAngle: angle, innerAngle: angle * (1 - (light.penumbra ?? 0)) };
        }
        return { ...common, type: 'Point' };
    }

    private addAmbient(light: ThreeLight, ambient: Gathered): void {
        const sky = colorOf(light.color, light.intensity);
        const ground = light.groundColor ? colorOf(light.groundColor, light.intensity) : sky;
        for (let c = 0; c < 3; ++c) {
            ambient.sky[c] += sky[c];
            ambient.ground[c] += ground[c];
        }
    }

    /** All the scene's ambient and hemisphere lights as one gradient ambient floor. */
    private writeAmbient(sky: number[], ground: number[]): void {
        const key = `${sky.join(',')}|${ground.join(',')}`;
        if (key === this.m_AmbientKey) return;
        this.m_AmbientKey = key;
        if (!this.m_Ambient) this.m_Ambient = this.m_Scene.create('three.js ambient');
        const equator = sky.map((v, c) => (v + ground[c]) / 2);
        this.m_Ambient.set(AmbientLight, {
            mode: 'Gradient', skyColor: sky, equatorColor: equator, groundColor: ground, intensity: kReferenceWhiteNits,
        });
    }

    /**
     * `Fog` and `FogExp2` as a global distance fog in the fog color, which lights nothing and leaves
     * the background clear. The emissive is scene-linear, where 1 is the reference white that the
     * background color is drawn at. The engine measures the distance along the view ray, three.js along
     * the view axis, so the fog at the edges of a wide view is slightly thicker.
     */
    private writeFog(fog: ThreeFog | null): void {
        const falloff = fog ? fogFalloffOf(fog) : null;
        const key = fog && falloff ? JSON.stringify([colorOf(fog.color), falloff]) : '';
        if (key === this.m_FogKey) return;
        this.m_FogKey = key;
        if (!fog || !falloff) {
            this.m_Fog?.destroy();
            this.m_Fog = null;
            return;
        }
        if (!this.m_Fog) {
            this.m_Fog = this.m_Scene.create('three.js fog');
            this.m_Fog.set(PostProcessVolume, { isGlobal: true, weight: 1 });
        }
        this.m_Fog.set(HeightFogEffect, {
            enabled: true, preset: 'Custom', intensity: 1, density: 1, maxOpacity: 1, distanceFogEnabled: true,
            heightFogEnabled: false, skyEnabled: false, noiseEnabled: false, fogGlowEnabled: false, useTimeOfDay: false,
            colorMode: 'FixedColor', gradientMode: 'None', emissive: colorOf(fog.color),
            trackDirectionalLight: false, sunIntensity: 0, ...falloff,
        });
    }
}
