// An in-memory stand-in for the engine module: a world of entities whose components are
// byte arrays laid out from a small reflected registry, a heap the facade reads and writes,
// and a log of every call. It enforces nothing about the call contract, so a facade that
// broke the contract would go unnoticed here; the tests assert the facade's own refusals.

import type { Abi, EntityId, FieldKind, Ptr, ReflectionJson, TypeId } from '../src/abi.js';
import { entityText, kInvalidEntity } from '../src/abi.js';
import { basisOf, matrixFromPositionBasis, type Vec3 } from '../src/math.js';

interface StubField { name: string; tsName: string; kind: FieldKind; size: number; count: number; enum?: Array<{ name: string; value: number }> }
interface StubComponent { name: string; typeId: bigint; fields: StubField[]; offsets: number[]; size: number }

const kLightTypes = ['Directional', 'Point', 'Spot', 'Ambient', 'Area', 'Volume'].map((name, value) => ({ name, value }));
const kLightUnits = ['Unitless', 'Lux', 'Lumen', 'Candela'].map((name, value) => ({ name, value }));
const kLightFalloffs = ['PhysicalInverseSquare', 'Linear', 'SmoothRange', 'Custom'].map((name, value) => ({ name, value }));
const kExposureModes = ['Fixed', 'Manual', 'Physical', 'Auto'].map((name, value) => ({ name, value }));
const kSkyModes = ['Physical', 'Gradient'].map((name, value) => ({ name, value }));
const kSkyboxBackdrops = ['Hdri', 'Image', 'Color'].map((name, value) => ({ name, value }));
const kAmbientModes = ['Flat', 'Gradient'].map((name, value) => ({ name, value }));
const kShadowCasting = ['Off', 'On', 'ShadowsOnly'].map((name, value) => ({ name, value }));
const kFogPresets = ['Custom'].map((name, value) => ({ name, value }));
const kFogFalloffs = ['Physical', 'Linear', 'ExponentialSquared'].map((name, value) => ({ name, value }));
const kFogColorModes = ['FixedColor', 'SkyHorizon'].map((name, value) => ({ name, value }));
const kFogGradientModes = ['None'].map((name, value) => ({ name, value }));

/** The page's name for a field: the leading capitals lowered, but not the last of a run that a lower-case letter follows. */
function tsName(name: string): string {
    const run = /^[A-Z]*/.exec(name)![0].length;
    const lower = run === name.length || run <= 1 ? run : run - 1;
    return name.slice(0, lower).toLowerCase() + name.slice(lower);
}

function field(name: string, kind: FieldKind, size: number, count = 1, enumTable?: StubField['enum']): StubField {
    return { name, tsName: tsName(name), kind, size, count, enum: enumTable };
}

const kSchema: Array<[string, StubField[]]> = [
    ['Name', [field('value', 'String', 64)]],
    ['Parent', [field('Entity', 'EntityHandle', 8)]],
    ['Transform', [field('Position', 'WorldPosition', 24), field('Basis', 'Float', 36, 9)]],
    ['Light', [field('Type', 'UInt32', 4, 1, kLightTypes), field('Color', 'Float', 12, 3), field('Intensity', 'Float', 4),
        field('CastsShadows', 'Bool', 1), field('IntensityUnit', 'UInt32', 4, 1, kLightUnits), field('Range', 'Float', 4),
        field('InnerAngle', 'Float', 4), field('OuterAngle', 'Float', 4), field('Falloff', 'UInt32', 4, 1, kLightFalloffs)]],
    ['Camera', [field('Perspective', 'Bool', 1), field('FovY', 'Float', 4), field('OrthographicSize', 'Float', 4),
        field('NearZ', 'Float', 4), field('FarZ', 'Float', 4),
        field('ExposureControl', 'UInt32', 4, 1, kExposureModes), field('Exposure', 'Float', 4)]],
    ['SkyEnvironment', [field('TimeOfDayHours', 'Float', 4), field('Latitude', 'Float', 4), field('DayOfYear', 'Int32', 4),
        field('NorthHeading', 'Float', 4), field('SunLight', 'EntityHandle', 8), field('Mode', 'UInt32', 4, 1, kSkyModes),
        field('GradientSkyTopColor', 'Color', 16), field('GradientSkyHorizonColor', 'Color', 16),
        field('GradientSkyBottomColor', 'Color', 16), field('GradientSkyIntensity', 'Float', 4), field('IblIntensity', 'Float', 4)]],
    ['Skybox', [field('HDRIIntensity', 'Float', 4), field('RotationDegrees', 'Float', 4), field('IblIntensity', 'Float', 4),
        field('IblLowerHemisphereDarkness', 'Float', 4), field('HDRIAssetGuid', 'String', 37, 37),
        field('Backdrop', 'UInt8', 1, 1, kSkyboxBackdrops), field('BackdropRotationDegrees', 'Float', 4),
        field('BackdropIntensity', 'Float', 4), field('BackdropBlur', 'Float', 4), field('BackdropColor', 'Color', 16), field('BackdropAssetGuid', 'String', 37, 37)]],
    ['AmbientLight', [field('Mode', 'UInt8', 1, 1, kAmbientModes), field('SkyColor', 'Float', 12, 3),
        field('EquatorColor', 'Float', 12, 3), field('GroundColor', 'Float', 12, 3), field('Intensity', 'Float', 4)]],
    ['LocalBounds', [field('DynamicObject', 'Bool', 1), field('CastShadows', 'Bool', 1)]],
    ['MeshRenderer', [field('meshId', 'UInt32', 4), field('modelAssetGuid', 'AssetGuid', 16), field('RenderLayers', 'Unknown', 4),
        field('shadowCasting', 'UInt8', 1, 1, kShadowCasting), field('receiveShadows', 'Bool', 1)]],
    ['InstanceColor', [field('Color', 'Color', 16)]],
    ['PostProcessVolume', [field('Weight', 'Float', 4), field('IsGlobal', 'Bool', 1)]],
    ['HeightFogEffect', [field('Enabled', 'Bool', 1), field('Preset', 'Int32', 4, 1, kFogPresets), field('Intensity', 'Float', 4),
        field('Density', 'Float', 4), field('MaxOpacity', 'Float', 4), field('DistanceFogEnabled', 'Bool', 1),
        field('MinDistance', 'Float', 4), field('MaxDistance', 'Float', 4), field('DistanceFalloff', 'Int32', 4, 1, kFogFalloffs),
        field('HeightFogEnabled', 'Bool', 1), field('ColorMode', 'Int32', 4, 1, kFogColorModes), field('Emissive', 'Float', 12, 3),
        field('GradientMode', 'Int32', 4, 1, kFogGradientModes), field('TrackDirectionalLight', 'Bool', 1),
        field('SunIntensity', 'Float', 4), field('NoiseEnabled', 'Bool', 1), field('UseTimeOfDay', 'Bool', 1),
        field('SkyEnabled', 'Bool', 1), field('FogGlowEnabled', 'Bool', 1)]],
    ['DDGIVolume', [field('Fit', 'Int32', 4, 1, ['Manual', 'FollowCamera'].map((name, value) => ({ name, value }))),
        field('Intensity', 'Float', 4)]],
];

/** The engine's archetype chunk starts every column on this boundary. */
const kColumnAlignment = 16;

/** Bytes of one texel of a page texture format: 4 for RGBA8, 8 for RGBA16 float. */
function texelBytes(format: number): number {
    return format === 1 ? 8 : 4;
}

/** The built-in meshes ge_entity_set_mesh knows and their LocalBounds boxes (center, half extents). */
const kBuiltInMeshes = new Map<string, number[]>([
    ['plane', [0, 0, 0, 0.5, 0, 0.5]], ['cube', [0, 0, 0, 0.5, 0.5, 0.5]],
    ['sphere', [0, 0, 0, 0.5, 0.5, 0.5]], ['capsule', [0, 0, 0, 0.5, 1, 0.5]],
]);

export interface Deferred<T> { promise: Promise<T>; resolve(value: T): void }

export function deferred<T>(): Deferred<T> {
    let resolve!: (value: T) => void;
    const promise = new Promise<T>((r) => { resolve = r; });
    return { promise, resolve };
}

export interface StubMesh {
    positions: number[]; normals: number[]; uvs: number[] | null; tangents: number[] | null; colors: number[] | null;
    joints: number[] | null; weights: number[] | null;
    /** Per morph target, its position offsets and normal offsets (null without them). */
    morphs: Array<{ positions: number[]; normals: number[] | null }>;
    indices: number[] | null;
    /** 0 triangles, 1 lines, 2 points. */
    topology: number;
}

export interface StubSkin { jointCount: number; pose: number[] | null; poses: number }

export interface StubMaterial {
    baseColor: number[]; emissive: number[]; metallic: number; roughness: number; alphaCutoff: number;
    shading: number; alphaMode: number; doubleSided: number; vertexColors: number; depthWrite: number; depthTest: number;
    blend: number[];
    /** The 22 floats after the blend block: ior, specular, coat, sheen, iridescence, anisotropy, transmission. */
    physical: number[];
}

export interface StubTexture {
    width: number; height: number; srgb: number; usage: number; mips: number; format: number; rgba: number[]; uploads: number;
    /** A render target (ge_render_target_create): views write it, and ge_texture_update refuses it. */
    renderTarget: boolean;
}

/** One view ge_frame_view recorded, as its 72-byte block holds it. */
export interface StubFrameView {
    camera: EntityId; target: number; clears: boolean; viewport: number[]; scissor: number[]; clear: number[]; samples: number;
}

export interface StubSlot { texture: number; transform: number[]; wrap: number; filter: number }

export class StubAbi implements Abi {
    readonly calls: string[] = [];
    engineVersion = '0.1.0';
    /** When set, ge_create waits for it. */
    createGate: Deferred<number> | null = null;
    shutdownGate: Deferred<number> | null = null;
    /** When true, a new load stays Loading until finishLoad; otherwise it finishes on the next update. */
    holdLoads = false;
    /** When true, ge_load_asset refuses the URL (returns kInvalidAsset), as the module does a URL it cannot name. */
    refuseLoads = false;
    /** When true, ge_model_emissive_strength fails, as the module does without a renderer. */
    refuseEmissiveStrength = false;
    /** When true, ge_resize fails, as the module does for a size or ratio it cannot take. */
    refuseResize = false;
    /** When true, ge_shutdown fails, as the module does when ge_create did not succeed. */
    refuseShutdown = false;
    /** Called inside ge_tick: the engine's own writes. */
    onTick: (() => void) | null = null;
    lastResize: [number, number, number] | null = null;
    /** The meshes ge_mesh_create registered, by handle, as copied arrays. */
    readonly meshes = new Map<number, StubMesh>();
    /** The materials ge_material_create registered, by handle, as their last parameter block. */
    readonly materials = new Map<number, StubMaterial>();
    /** The textures ge_texture_create made, by handle. */
    readonly textures = new Map<number, StubTexture>();
    /** The views ge_frame_view recorded since the last ge_tick. */
    frameViews: StubFrameView[] = [];
    /** The views each ge_tick drew, one list per tick. */
    readonly frames: StubFrameView[][] = [];
    /** The slots ge_material_set_texture bound, by material handle, by slot. */
    readonly slots = new Map<number, Array<StubSlot | undefined>>();
    /** The mesh and material ge_entity_set_renderer bound, by entity. */
    readonly renderers = new Map<EntityId, { mesh: number; material: number }>();
    /** The bulk instance batches ge_instance_batch_create made, by handle. */
    readonly instanceBatches = new Map<number, { mesh: number; material: number; count: number; castShadow: number; receiveShadow: number }>();
    /** The skins ge_skin_create made, by handle. */
    readonly skins = new Map<number, StubSkin>();
    /** The ClusterLOD streaming assets ge_cluster_lod_register made, by handle. */
    readonly clusterLodAssets = new Map<number, {
        pageCount: number;
        budgetBytes: number;
        residentBytes: number;
        queuedBytes: number;
        evictedPages: number;
        droppedPages: number;
        accessCounter: number;
        pages: Map<number, { byteSize: number; lastAccess: number; payload: Uint8Array }>;
    }>();
    /** The skin ge_entity_set_skin bound, by entity. */
    readonly skinBindings = new Map<EntityId, number>();
    /** The morph weights ge_entity_set_morph_weights wrote last, by entity. */
    readonly morphWeights = new Map<EntityId, number[]>();
    /** The version of the entities ge_entity_create issues next: a slot that was reused this often. */
    nextEntityVersion = 1n;

    private m_Buffer = new ArrayBuffer(1 << 20);
    private m_Next = 16;
    private m_LastError = '';
    private m_NextIndex = 1n;
    private m_NextAsset = 1;
    private m_NextResource = 1;
    private readonly m_AssetStatus = new Map<number, number>();
    /** Statuses the next asset update applies: loads finish only inside ge_tick or ge_update_assets. */
    private readonly m_Completions = new Map<number, number>();
    private readonly m_Components = new Map<string, StubComponent>();
    private readonly m_World = new Map<EntityId, Map<bigint, Uint8Array>>();
    /** LocalBounds boxes: center then half extents, local space. */
    private readonly m_Bounds = new Map<EntityId, number[]>();
    private readonly m_Animations = new Map<EntityId, { clips: string[]; clip: string | null; speed: number; paused: boolean }>();

    constructor() {
        kSchema.forEach(([name, fields], index) => {
            const offsets: number[] = [];
            let size = 0;
            let largest = 4;
            // C++ layout: a field starts on its element's boundary (8 for a double, 4 for other
            // elements of four bytes or more), and the component's size is padded to the largest.
            const align = (at: number, to: number) => Math.ceil(at / to) * to;
            for (const f of fields) {
                const element = f.size / f.count;
                const boundary = element >= 8 && (f.kind === 'Double' || f.kind === 'WorldPosition') ? 8 : element >= 4 ? 4 : 1;
                largest = Math.max(largest, boundary);
                size = align(size, boundary);
                offsets.push(size);
                size += f.size;
            }
            size = align(size, largest);
            this.m_Components.set(name, { name, typeId: 0x1000n + BigInt(index) * 0x10001n, fields, offsets, size });
        });
    }

    get HEAPU8(): Uint8Array { return new Uint8Array(this.m_Buffer); }

    /** Blocks the facade has allocated in module memory. */
    mallocs = 0;

    _malloc(size: number): Ptr {
        ++this.mallocs;
        return this.allocate(size);
    }

    /** The stub's own module memory (its query chunks), apart from the facade's count. */
    private allocate(size: number): Ptr {
        const ptr = this.m_Next;
        this.m_Next += (size + 15) & ~15;
        return ptr;
    }

    _free(): void {}

    ge_create(selector: Ptr, flags: number): Promise<number> {
        this.calls.push(`ge_create(${this.string(selector)}, ${flags})`);
        return this.createGate ? this.createGate.promise : Promise.resolve(0);
    }

    ge_tick(): number {
        this.calls.push('ge_tick');
        this.frames.push(this.frameViews);
        this.frameViews = [];
        this.onTick?.();
        this.updateAssets();
        return 0;
    }

    ge_resize(width: number, height: number, dpr: number): number {
        this.calls.push('ge_resize');
        this.lastResize = [width, height, dpr];
        return this.refuseResize ? this.fail('ge_resize needs a positive size and pixel ratio') : 0;
    }

    ge_shutdown(): Promise<number> {
        this.calls.push('ge_shutdown');
        // The module ends a running query with the engine.
        this.m_Query = null;
        if (this.refuseShutdown) return Promise.resolve(this.fail('ge_shutdown was called before ge_create succeeded.'));
        return this.shutdownGate ? this.shutdownGate.promise : Promise.resolve(0);
    }

    ge_load_asset(url: Ptr): number {
        this.calls.push(`ge_load_asset(${this.string(url)})`);
        if (this.refuseLoads) {
            this.fail('the URL was refused');
            return 0;
        }
        const handle = this.m_NextAsset++;
        this.m_AssetStatus.set(handle, 0);
        if (!this.holdLoads) this.m_Completions.set(handle, 1);
        return handle;
    }

    ge_asset_status(handle: number): number {
        this.calls.push(`ge_asset_status(${handle})`);
        const status = this.m_AssetStatus.get(handle) ?? 2;
        if (status === 2) this.fail(`asset ${handle} failed to load`);
        return status;
    }

    /** Lets a held load end, Ready or Failed, at the next asset update. */
    finishLoad(handle: number, ok: boolean): void {
        this.m_Completions.set(handle, ok ? 1 : 2);
    }

    ge_update_assets(): number {
        this.calls.push('ge_update_assets');
        this.updateAssets();
        return 0;
    }

    private updateAssets(): void {
        for (const [handle, status] of this.m_Completions) this.m_AssetStatus.set(handle, status);
        this.m_Completions.clear();
    }

    ge_instantiate_model(_handle: number, parent: EntityId): EntityId {
        this.calls.push('ge_instantiate_model');
        const id = this.ge_entity_create();
        if (parent !== kInvalidEntity) this.ge_entity_parent(id, parent);
        this.ge_component_add(id, this.component('LocalBounds').typeId);
        this.m_Bounds.set(id, [0, 0.5, 0, 0.5, 0.5, 0.5]);
        return id;
    }

    ge_model_emissive_strength(handle: number, strength: number): number {
        this.calls.push(`ge_model_emissive_strength(${handle}, ${strength})`);
        return this.refuseEmissiveStrength ? this.fail('ge_model_emissive_strength needs the renderer') : 0;
    }

    ge_entity_create(): EntityId {
        const id = (this.nextEntityVersion << 32n) | this.m_NextIndex++;
        this.m_World.set(id, new Map());
        this.ge_component_add(id, this.component('Transform').typeId);
        return id;
    }

    ge_entity_bounds(entity: EntityId, out: Ptr): number {
        if (!this.m_World.has(entity)) { this.fail(`no entity ${entityText(entity)}`); return -1; }
        const box = this.m_Bounds.get(entity);
        if (!box || !this.hasComponent(entity, 'LocalBounds')) return 0;
        const view = new DataView(this.m_Buffer, out, 24);
        box.forEach((v, i) => view.setFloat32(4 * i, v, true));
        return 1;
    }

    ge_entity_destroy(entity: EntityId): number {
        this.calls.push('ge_entity_destroy');
        this.renderers.delete(entity);
        this.skinBindings.delete(entity);
        this.morphWeights.delete(entity);
        return this.m_World.delete(entity) ? 0 : this.fail(`no entity ${entityText(entity)}`);
    }

    ge_entity_children(entity: EntityId, out: Ptr, capacity: number): number {
        if (!this.m_World.has(entity)) { this.fail(`no entity ${entityText(entity)}`); return -1; }
        const parentType = this.component('Parent').typeId;
        const children = [...this.m_World].filter(([, components]) => {
            const bytes = components.get(parentType);
            return bytes !== undefined && new DataView(bytes.buffer).getBigUint64(0, true) === entity;
        }).map(([id]) => id);
        new BigUint64Array(this.m_Buffer, out, Math.min(children.length, capacity)).set(children.slice(0, capacity));
        return children.length;
    }

    ge_entity_set_mesh(entity: EntityId, meshName: Ptr): number {
        const name = this.string(meshName);
        this.calls.push(`ge_entity_set_mesh(${entityText(entity)}, ${name})`);
        if (!this.m_World.has(entity)) return this.fail(`ge_entity_set_mesh: entity ${entityText(entity)} does not exist`);
        const box = kBuiltInMeshes.get(name);
        if (!box) return this.fail(`ge_entity_set_mesh: '${name}' is not a built-in mesh; use 'plane', 'cube', 'sphere' or 'capsule'.`);
        for (const component of ['MeshRenderer', 'LocalBounds']) {
            if (!this.hasComponent(entity, component)) this.ge_component_add(entity, this.component(component).typeId);
        }
        this.m_Bounds.set(entity, box);
        return 0;
    }

    ge_mesh_create(block: Ptr): number {
        const [positions, normals, uvs, tangents, colors, joints, weights, morphPositions, morphNormals, indices,
            vertexCount, indexCount, morphCount, topology] = Array.from(new Uint32Array(this.m_Buffer, block, 14));
        this.calls.push(`ge_mesh_create(${vertexCount}, ${indexCount})`);
        if (positions === 0 || normals === 0) return this.fail('ge_mesh_create: positions and normals are required');
        const floats = (pointer: Ptr, width: number, at = 0) =>
            pointer === 0 ? null : Array.from(new Float32Array(this.m_Buffer, pointer + at * 4, vertexCount * width));
        const morphs = [];
        for (let target = 0; target < morphCount; ++target) {
            const at = target * vertexCount * 3;
            morphs.push({ positions: floats(morphPositions, 3, at)!, normals: floats(morphNormals, 3, at) });
        }
        const handle = this.m_NextResource++;
        this.meshes.set(handle, {
            positions: floats(positions, 3)!, normals: floats(normals, 3)!, uvs: floats(uvs, 2), tangents: floats(tangents, 4),
            colors: floats(colors, 4), joints: joints === 0 ? null : Array.from(new Uint16Array(this.m_Buffer, joints, vertexCount * 4)),
            weights: floats(weights, 4), morphs,
            indices: indices === 0 ? null : Array.from(new Uint32Array(this.m_Buffer, indices, indexCount)), topology,
        });
        return handle;
    }

    ge_skin_create(jointCount: number): number {
        this.calls.push(`ge_skin_create(${jointCount})`);
        const handle = this.m_NextResource++;
        this.skins.set(handle, { jointCount, pose: null, poses: 0 });
        return handle;
    }

    ge_skin_destroy(skin: number): number {
        this.calls.push(`ge_skin_destroy(${skin})`);
        return this.skins.delete(skin) ? 0 : this.fail(`ge_skin_destroy: ${skin} is not a live skin handle.`);
    }

    ge_skin_set_pose(skin: number, matrices: Ptr, jointCount: number): number {
        const entry = this.skins.get(skin);
        if (!entry || entry.jointCount !== jointCount) return this.fail(`ge_skin_set_pose: skin ${skin} needs ${entry?.jointCount} joints`);
        entry.pose = Array.from(new Float32Array(this.m_Buffer, matrices, jointCount * 16));
        ++entry.poses;
        return 0;
    }

    ge_entity_set_skin(entity: EntityId, skin: number): number {
        this.calls.push(`ge_entity_set_skin(${entity}, ${skin})`);
        if (!this.renderers.has(entity)) return this.fail(`ge_entity_set_skin: entity ${entity} draws no mesh`);
        if (skin !== 0 && !this.skins.has(skin)) return this.fail(`ge_entity_set_skin: ${skin} is not a live skin handle.`);
        if (skin === 0) this.skinBindings.delete(entity);
        else this.skinBindings.set(entity, skin);
        return 0;
    }

    ge_entity_set_morph_weights(entity: EntityId, weights: Ptr, count: number): number {
        this.calls.push(`ge_entity_set_morph_weights(${entity}, ${count})`);
        if (!this.m_World.has(entity)) return this.fail(`ge_entity_set_morph_weights: entity ${entity} does not exist`);
        this.morphWeights.set(entity, Array.from(new Float32Array(this.m_Buffer, weights, count)));
        return 0;
    }

    ge_cluster_lod_register(pageCount: number, byteBudget: number): number {
        this.calls.push(`ge_cluster_lod_register(${pageCount}, ${byteBudget})`);
        if (pageCount <= 0 || pageCount > 65536) {
            this.fail(`ge_cluster_lod_register: invalid pageCount ${pageCount}`);
            return 0;
        }
        if (byteBudget <= 0 || byteBudget > 1024 * 1024 * 1024) {
            this.fail(`ge_cluster_lod_register: invalid byteBudget ${byteBudget}`);
            return 0;
        }
        const handle = this.m_NextResource++;
        this.clusterLodAssets.set(handle, {
            pageCount,
            budgetBytes: byteBudget,
            residentBytes: 0,
            queuedBytes: 0,
            evictedPages: 0,
            droppedPages: 0,
            accessCounter: 0,
            pages: new Map(),
        });
        return handle;
    }

    ge_cluster_lod_push_page(handle: number, pageIndex: number, bytes: Ptr, byteCount: number,
        expectedHashLo: number, expectedHashHi: number): number {
        this.calls.push(`ge_cluster_lod_push_page(${handle}, ${pageIndex}, ${byteCount})`);
        const asset = this.clusterLodAssets.get(handle);
        if (!asset) return this.fail(`ge_cluster_lod_push_page: ${handle} is not a live ClusterLOD asset handle.`);
        if (pageIndex < 0 || pageIndex >= asset.pageCount) {
            ++asset.droppedPages;
            return this.fail(`ge_cluster_lod_push_page: pageIndex ${pageIndex} out of range.`);
        }
        if (bytes === 0 || byteCount <= 0) {
            ++asset.droppedPages;
            return this.fail('ge_cluster_lod_push_page: page payload must be non-empty.');
        }
        if (byteCount > asset.budgetBytes) {
            ++asset.droppedPages;
            return this.fail(`ge_cluster_lod_push_page: page ${pageIndex} exceeds budget.`);
        }
        const payload = new Uint8Array(this.m_Buffer, bytes, byteCount).slice();
        let hash = 0xcbf29ce484222325n;
        for (const byte of payload) hash = ((hash ^ BigInt(byte)) * 0x100000001b3n) & 0xffffffffffffffffn;
        const expected = BigInt(expectedHashLo >>> 0) | (BigInt(expectedHashHi >>> 0) << 32n);
        if (expected !== 0n && hash !== expected) {
            ++asset.droppedPages;
            return this.fail(`ge_cluster_lod_push_page: page ${pageIndex} hash mismatch.`);
        }
        const existing = asset.pages.get(pageIndex);
        const existingBytes = existing?.byteSize ?? 0;
        while ((asset.residentBytes - existingBytes) + byteCount > asset.budgetBytes) {
            let victimKey: number | null = null;
            let oldest = Number.POSITIVE_INFINITY;
            for (const [key, entry] of asset.pages) {
                if (key === pageIndex) continue;
                if (entry.lastAccess < oldest) {
                    oldest = entry.lastAccess;
                    victimKey = key;
                }
            }
            if (victimKey === null) {
                ++asset.droppedPages;
                return this.fail('ge_cluster_lod_push_page: could not free enough bytes.');
            }
            const victim = asset.pages.get(victimKey)!;
            asset.residentBytes -= victim.byteSize;
            asset.pages.delete(victimKey);
            ++asset.evictedPages;
        }
        if (existing) asset.residentBytes -= existing.byteSize;
        asset.pages.set(pageIndex, { byteSize: byteCount, lastAccess: ++asset.accessCounter, payload });
        asset.residentBytes += byteCount;
        return 0;
    }

    ge_cluster_lod_touch_page(handle: number, pageIndex: number): number {
        this.calls.push(`ge_cluster_lod_touch_page(${handle}, ${pageIndex})`);
        const asset = this.clusterLodAssets.get(handle);
        if (!asset) return this.fail(`ge_cluster_lod_touch_page: ${handle} is not a live ClusterLOD asset handle.`);
        if (pageIndex < 0 || pageIndex >= asset.pageCount) {
            return this.fail(`ge_cluster_lod_touch_page: pageIndex ${pageIndex} out of range.`);
        }
        const existing = asset.pages.get(pageIndex);
        if (existing) existing.lastAccess = ++asset.accessCounter;
        return 0;
    }

    ge_cluster_lod_evict_page(handle: number, pageIndex: number): number {
        this.calls.push(`ge_cluster_lod_evict_page(${handle}, ${pageIndex})`);
        const asset = this.clusterLodAssets.get(handle);
        if (!asset) return this.fail(`ge_cluster_lod_evict_page: ${handle} is not a live ClusterLOD asset handle.`);
        if (pageIndex < 0 || pageIndex >= asset.pageCount) {
            return this.fail(`ge_cluster_lod_evict_page: pageIndex ${pageIndex} out of range.`);
        }
        const existing = asset.pages.get(pageIndex);
        if (existing) {
            asset.residentBytes -= existing.byteSize;
            asset.pages.delete(pageIndex);
            ++asset.evictedPages;
        }
        return 0;
    }

    ge_cluster_lod_set_queued(handle: number, queuedBytes: number): number {
        const asset = this.clusterLodAssets.get(handle);
        if (!asset) return this.fail(`ge_cluster_lod_set_queued: ${handle} is not a live ClusterLOD asset handle.`);
        asset.queuedBytes = queuedBytes >>> 0;
        return 0;
    }

    ge_cluster_lod_release(handle: number): number {
        this.calls.push(`ge_cluster_lod_release(${handle})`);
        return this.clusterLodAssets.delete(handle) ? 0 : this.fail(`ge_cluster_lod_release: ${handle} is not a live ClusterLOD asset handle.`);
    }

    ge_cluster_lod_get_stats(handle: number, outStats: Ptr): number {
        if (outStats === 0) return this.fail('ge_cluster_lod_get_stats needs an output stats block.');
        const out = new Uint32Array(this.m_Buffer, outStats, 8);
        if (handle !== 0) {
            const asset = this.clusterLodAssets.get(handle);
            if (!asset) return this.fail(`ge_cluster_lod_get_stats: ${handle} is not a live ClusterLOD asset handle.`);
            out.set([
                asset.pages.size,
                asset.residentBytes,
                asset.queuedBytes,
                asset.evictedPages,
                asset.droppedPages,
                asset.budgetBytes,
                asset.pageCount,
                1,
            ]);
            return 0;
        }
        let residentPages = 0;
        let residentBytes = 0;
        let queuedBytes = 0;
        let evictedPages = 0;
        let droppedPages = 0;
        let budgetBytes = 0;
        let pageCount = 0;
        for (const asset of this.clusterLodAssets.values()) {
            residentPages += asset.pages.size;
            residentBytes += asset.residentBytes;
            queuedBytes += asset.queuedBytes;
            evictedPages += asset.evictedPages;
            droppedPages += asset.droppedPages;
            budgetBytes += asset.budgetBytes;
            pageCount += asset.pageCount;
        }
        out.set([residentPages, residentBytes, queuedBytes, evictedPages, droppedPages, budgetBytes, pageCount, this.clusterLodAssets.size]);
        return 0;
    }

    ge_mesh_destroy(mesh: number): number {
        this.calls.push(`ge_mesh_destroy(${mesh})`);
        return this.meshes.delete(mesh) ? 0 : this.fail(`ge_mesh_destroy: ${mesh} is not a live mesh handle.`);
    }

    ge_material_create(params: Ptr): number {
        this.calls.push('ge_material_create');
        const handle = this.m_NextResource++;
        this.materials.set(handle, this.materialParams(params));
        return handle;
    }

    ge_material_update(material: number, params: Ptr): number {
        this.calls.push(`ge_material_update(${material})`);
        if (!this.materials.has(material)) return this.fail(`ge_material_update: ${material} is not a live material handle.`);
        this.materials.set(material, this.materialParams(params));
        return 0;
    }

    ge_material_destroy(material: number): number {
        this.calls.push(`ge_material_destroy(${material})`);
        this.slots.delete(material);
        return this.materials.delete(material) ? 0 : this.fail(`ge_material_destroy: ${material} is not a live material handle.`);
    }

    ge_texture_create(desc: Ptr, pixels: Ptr, byteCount: number): number {
        const [width, height, srgb, usage, mips, format] = new Uint32Array(this.m_Buffer, desc, 6);
        this.calls.push(`ge_texture_create(${width}x${height})`);
        if (format > 1) return this.fail(`ge_texture_create: format ${format} is not 0 (RGBA8) or 1 (RGBA16 float)`);
        if (format === 1 && srgb !== 0) return this.fail('ge_texture_create: an RGBA16 float texture is not sRGB');
        if (byteCount !== width * height * texelBytes(format)) return this.fail(`ge_texture_create: ${byteCount} bytes is not a ${width}x${height} image of format ${format}`);
        const handle = this.m_NextResource++;
        this.textures.set(handle, {
            width, height, srgb, usage, mips, format, rgba: Array.from(new Uint8Array(this.m_Buffer, pixels, byteCount)), uploads: 1,
            renderTarget: false,
        });
        return handle;
    }

    ge_render_target_create(desc: Ptr): number {
        const [width, height, srgb, usage, mips, format] = new Uint32Array(this.m_Buffer, desc, 6);
        this.calls.push(`ge_render_target_create(${width}x${height})`);
        if (format > 1 || usage !== 0) return this.fail(`ge_render_target_create: format ${format} and usage ${usage} make no render target`);
        const handle = this.m_NextResource++;
        this.textures.set(handle, { width, height, srgb, usage, mips, format, rgba: [], uploads: 0, renderTarget: true });
        return handle;
    }

    ge_render_target_resize(texture: number, width: number, height: number): number {
        this.calls.push(`ge_render_target_resize(${texture}, ${width}x${height})`);
        const stub = this.textures.get(texture);
        if (!stub?.renderTarget) return this.fail(`ge_render_target_resize: ${texture} is not a live render target handle.`);
        stub.width = width;
        stub.height = height;
        return 0;
    }

    ge_frame_view(view: Ptr): number {
        const data = new DataView(this.m_Buffer, view, 72);
        const ints = (at: number) => [0, 1, 2, 3].map((i) => data.getInt32(at + 4 * i, true));
        const record: StubFrameView = {
            camera: data.getBigUint64(0, true), target: data.getUint32(8, true), clears: (data.getUint32(12, true) & 1) !== 0,
            viewport: ints(16), scissor: ints(32), clear: [0, 1, 2, 3].map((i) => data.getFloat32(48 + 4 * i, true)),
            samples: data.getUint32(64, true),
        };
        this.calls.push(`ge_frame_view(${record.target})`);
        if (record.target !== 0 && !this.textures.get(record.target)?.renderTarget) {
            return this.fail(`ge_frame_view: ${record.target} is not a live render target handle.`);
        }
        if (!this.m_World.has(record.camera)) return this.fail(`ge_frame_view: entity ${entityText(record.camera)} does not exist`);
        this.frameViews.push(record);
        return 0;
    }

    ge_texture_update(texture: number, pixels: Ptr, byteCount: number): number {
        this.calls.push(`ge_texture_update(${texture})`);
        const stub = this.textures.get(texture);
        if (!stub) return this.fail(`ge_texture_update: ${texture} is not a live texture handle.`);
        if (stub.renderTarget) return this.fail(`ge_texture_update: ${texture} is a render target, which its views write; it takes no pixels.`);
        if (byteCount !== stub.width * stub.height * texelBytes(stub.format)) return this.fail('ge_texture_update: a texture keeps its size');
        stub.rgba = Array.from(new Uint8Array(this.m_Buffer, pixels, byteCount));
        ++stub.uploads;
        return 0;
    }

    ge_texture_destroy(texture: number): number {
        this.calls.push(`ge_texture_destroy(${texture})`);
        if (!this.textures.delete(texture)) return this.fail(`ge_texture_destroy: ${texture} is not a live texture handle.`);
        for (const slots of this.slots.values()) slots.forEach((slot, i) => { if (slot?.texture === texture) slots[i] = undefined; });
        return 0;
    }

    ge_material_set_texture(material: number, slot: number, texture: number, sampling: Ptr): number {
        this.calls.push(`ge_material_set_texture(${material}, ${slot}, ${texture})`);
        const params = this.materials.get(material);
        if (!params) return this.fail(`ge_material_set_texture: ${material} is not a live material handle.`);
        if (slot > 4 || (params.shading === 1 && slot !== 0)) return this.fail(`ge_material_set_texture: slot ${slot} is not a slot of material ${material}`);
        if (texture !== 0 && !this.textures.has(texture)) return this.fail(`ge_material_set_texture: ${texture} is not a live texture handle.`);
        const slots = this.slots.get(material) ?? [];
        const [wrap, filter] = new Uint32Array(this.m_Buffer, sampling + 32, 2);
        slots[slot] = texture === 0 ? undefined : { texture, transform: Array.from(new Float32Array(this.m_Buffer, sampling, 8)), wrap, filter };
        this.slots.set(material, slots);
        return 0;
    }

    ge_entity_set_renderer(entity: EntityId, mesh: number, material: number): number {
        this.calls.push(`ge_entity_set_renderer(${entity}, ${mesh}, ${material})`);
        if (!this.m_World.has(entity)) return this.fail(`ge_entity_set_renderer: entity ${entity} does not exist`);
        if (!this.meshes.has(mesh) || !this.materials.has(material)) return this.fail('ge_entity_set_renderer: dead handle');
        for (const component of ['MeshRenderer', 'LocalBounds']) {
            if (!this.hasComponent(entity, component)) this.ge_component_add(entity, this.component(component).typeId);
        }
        this.renderers.set(entity, { mesh, material });
        return 0;
    }

    ge_instance_batch_create(mesh: number, material: number, count: number, castShadow: number, receiveShadow: number): number {
        this.calls.push(`ge_instance_batch_create(${mesh}, ${material}, ${count}, ${castShadow}, ${receiveShadow})`);
        if (count <= 0 || !this.meshes.has(mesh) || !this.materials.has(material)) return 0;
        const id = this.m_NextResource++;
        this.instanceBatches.set(id, { mesh, material, count, castShadow, receiveShadow });
        return id;
    }

    ge_instance_batch_set_transforms(batch: number, _matrices: Ptr, count: number, _parentMatrix: Ptr): number {
        this.calls.push(`ge_instance_batch_set_transforms(${batch}, ${count})`);
        return this.instanceBatches.has(batch) ? 0 : this.fail(`ge_instance_batch_set_transforms: dead batch ${batch}`);
    }

    ge_instance_batch_set_colors(batch: number, _colors: Ptr, count: number): number {
        this.calls.push(`ge_instance_batch_set_colors(${batch}, ${count})`);
        return this.instanceBatches.has(batch) ? 0 : this.fail(`ge_instance_batch_set_colors: dead batch ${batch}`);
    }

    ge_instance_batch_set_shadows(batch: number, castShadow: number, receiveShadow: number): number {
        this.calls.push(`ge_instance_batch_set_shadows(${batch}, ${castShadow}, ${receiveShadow})`);
        return this.instanceBatches.has(batch) ? 0 : this.fail(`ge_instance_batch_set_shadows: dead batch ${batch}`);
    }

    ge_instance_batch_destroy(batch: number): number {
        this.calls.push(`ge_instance_batch_destroy(${batch})`);
        return this.instanceBatches.delete(batch) ? 0 : this.fail(`ge_instance_batch_destroy: dead batch ${batch}`);
    }

    private materialParams(params: Ptr): StubMaterial {
        const f = new Float32Array(this.m_Buffer, params, 10);
        const u = new Uint32Array(this.m_Buffer, params + 40, 6);
        return {
            baseColor: Array.from(f.subarray(0, 4)), emissive: Array.from(f.subarray(4, 7)), metallic: f[7], roughness: f[8],
            alphaCutoff: f[9], shading: u[0], alphaMode: u[1], doubleSided: u[2], vertexColors: u[3], depthWrite: u[4],
            depthTest: u[5], blend: Array.from(new Uint8Array(this.m_Buffer, params + 64, 6)),
            physical: Array.from(new Float32Array(this.m_Buffer, params + 72, 22)),
        };
    }

    ge_entity_parent(entity: EntityId, parent: EntityId): number {
        const parentType = this.component('Parent').typeId;
        if (!this.m_World.get(entity)?.has(parentType)) this.ge_component_add(entity, parentType);
        new DataView(this.bytes(entity, parentType)!.buffer).setBigUint64(0, parent, true);
        return 0;
    }

    ge_component_add(entity: EntityId, typeId: TypeId): number {
        const components = this.m_World.get(entity);
        const component = this.byType(typeId);
        if (!components || !component) return this.fail(`cannot add ${typeId} to ${entityText(entity)}`);
        const bytes = new Uint8Array(component.size);
        if (component.name === 'Transform') new Float32Array(bytes.buffer, component.offsets[1], 9).set([1, 0, 0, 0, 1, 0, 0, 0, 1]);
        if (component.name === 'Parent') new DataView(bytes.buffer).setBigUint64(0, kInvalidEntity, true);
        if (component.name === 'Camera') new DataView(bytes.buffer).setFloat32(component.offsets[1], 60, true);
        if (component.name === 'Light') new DataView(bytes.buffer).setFloat32(16, 1, true);
        components.set(typeId, bytes);
        return 0;
    }

    ge_component_remove(entity: EntityId, typeId: TypeId): number {
        return this.m_World.get(entity)?.delete(typeId) ? 0 : this.fail('no such component');
    }

    ge_component_has(entity: EntityId, typeId: TypeId): number {
        const components = this.m_World.get(entity);
        if (!components) { this.fail(`no entity ${entityText(entity)}`); return -1; }
        return components.has(typeId) ? 1 : 0;
    }

    ge_field_get(entity: EntityId, typeId: TypeId, fieldId: number, out: Ptr): number {
        const located = this.locate(entity, typeId, fieldId);
        if (!located) return this.fail('no such field');
        this.HEAPU8.set(located.bytes.subarray(located.offset, located.offset + located.size), out);
        return 0;
    }

    ge_transforms_set(entities: Ptr, count: number, positions: Ptr, bases: Ptr): number {
        this.calls.push(`ge_transforms_set(${count})`);
        const ids = Array.from(new BigUint64Array(this.m_Buffer, entities, count));
        const missing = ids.find((id) => !this.m_World.has(id));
        if (missing !== undefined) return this.fail(`ge_transforms_set: entity ${missing} does not exist.`);
        const position = new Float64Array(this.m_Buffer, positions, count * 3);
        const basis = new Float32Array(this.m_Buffer, bases, count * 9);
        ids.forEach((id, i) => {
            this.setTransformPosition(id, [position[3 * i], position[3 * i + 1], position[3 * i + 2]]);
            this.setFloats(id, 'Transform', 'Basis', Array.from(basis.subarray(9 * i, 9 * i + 9)));
        });
        return 0;
    }

    ge_field_set(entity: EntityId, typeId: TypeId, fieldId: number, value: Ptr): number {
        this.calls.push(`ge_field_set(${this.byType(typeId)?.fields[fieldId]?.name})`);
        const located = this.locate(entity, typeId, fieldId);
        if (!located) return this.fail('no such field');
        located.bytes.set(this.HEAPU8.subarray(value, value + located.size), located.offset);
        return 0;
    }

    /** Entities per chunk in the stub's queries: small, so a query spans chunks. */
    readonly queryChunkSize = 3;
    private m_Query: { read: StubComponent[]; write: StubComponent[]; entities: EntityId[]; next: number; chunk: { columns: Ptr[]; entities: EntityId[] } | null } | null = null;

    ge_query_begin(readTypeIds: Ptr, readCount: number, writeTypeIds: Ptr, writeCount: number, outStrides: Ptr): number {
        this.calls.push('ge_query_begin');
        if (this.m_Query) return this.fail('ge_query_begin: another query is still running');
        const typeIds = (at: Ptr, count: number) => Array.from(new BigUint64Array(this.m_Buffer, at, count));
        const read = typeIds(readTypeIds, readCount).map((id) => this.byType(id));
        const write = typeIds(writeTypeIds, writeCount).map((id) => this.byType(id));
        if ([...read, ...write].some((c) => !c)) return this.fail('ge_query_begin: not a component');
        const columns = [...read, ...write] as StubComponent[];
        new Uint32Array(this.m_Buffer, outStrides, columns.length).set(columns.map((c) => c.size));
        const entities = [...this.m_World].filter(([, components]) => columns.every((c) => components.has(c.typeId))).map(([id]) => id);
        this.m_Query = { read: read as StubComponent[], write: write as StubComponent[], entities, next: 0, chunk: null };
        return 0;
    }

    ge_query_next_chunk(outColumns: Ptr, outCount: Ptr): number {
        this.calls.push('ge_query_next_chunk');
        const query = this.m_Query;
        if (!query) return this.fail('ge_query_next_chunk: no query running');
        this.closeChunk();
        if (query.next >= query.entities.length) {
            this.m_Query = null;
            return 0;
        }
        const entities = query.entities.slice(query.next, query.next + this.queryChunkSize);
        query.next += entities.length;
        // The chunk's memory: the entity ids, then each column's components back to back, every
        // column on a 16-byte boundary as the engine's archetype chunk lays them out.
        const columns = [...query.read, ...query.write];
        const at = this.allocate(8 * entities.length + columns.reduce((sum, c) => sum + kColumnAlignment + c.size * entities.length, 0));
        new BigUint64Array(this.m_Buffer, at, entities.length).set(entities);
        const addresses = [at];
        let next = at + 8 * entities.length;
        for (const column of columns) {
            next = Math.ceil(next / kColumnAlignment) * kColumnAlignment;
            addresses.push(next);
            entities.forEach((e, i) => this.HEAPU8.set(this.bytes(e, column.typeId)!, next + i * column.size));
            next += column.size * entities.length;
        }
        new Uint32Array(this.m_Buffer, outColumns, addresses.length).set(addresses);
        new Uint32Array(this.m_Buffer, outCount, 1)[0] = entities.length;
        query.chunk = { columns: addresses.slice(1), entities };
        return 1;
    }

    ge_query_end(): number {
        this.calls.push('ge_query_end');
        this.closeChunk();
        this.m_Query = null;
        return 0;
    }

    /** True while a query is walking. */
    get queryRunning(): boolean {
        return this.m_Query !== null;
    }

    /**
     * Copies the visited chunk's columns back into the world, read and write alike: the engine
     * hands out its own memory, so a page's write through any address it got lands there.
     */
    private closeChunk(): void {
        const query = this.m_Query, chunk = query?.chunk;
        if (!query || !chunk) return;
        [...query.read, ...query.write].forEach((column, c) => {
            const next = chunk.columns[c];
            chunk.entities.forEach((e, i) => this.bytes(e, column.typeId)!.set(this.HEAPU8.subarray(next + i * column.size, next + (i + 1) * column.size)));
        });
        query.chunk = null;
    }

    /** Makes `entity` an animated model with these clips, at rest. */
    animate(entity: EntityId, clips: string[]): void {
        this.m_Animations.set(entity, { clips, clip: null, speed: 1, paused: false });
    }

    /** The playback an animated model's last ge_animation_play / pause stamped. */
    animation(entity: EntityId): { clips: string[]; clip: string | null; speed: number; paused: boolean } | undefined {
        return this.m_Animations.get(entity);
    }

    ge_animation_clips(entity: EntityId): Ptr {
        const animation = this.m_Animations.get(entity);
        if (!animation) { this.fail(`entity ${entityText(entity)} is not an animated model`); return 0; }
        return this.writeString(JSON.stringify(animation.clips));
    }

    ge_animation_play(entity: EntityId, clipName: Ptr, speed: number): number {
        const name = this.string(clipName);
        this.calls.push(`ge_animation_play(${name}, ${speed})`);
        const animation = this.m_Animations.get(entity);
        if (!animation) return this.fail(`entity ${entityText(entity)} is not an animated model`);
        if (!animation.clips.includes(name)) return this.fail(`the model has no clip '${name}'; its clips are ${animation.clips.join(', ')}`);
        Object.assign(animation, { clip: name, speed, paused: false });
        return 0;
    }

    ge_animation_pause(entity: EntityId): number {
        this.calls.push('ge_animation_pause');
        const animation = this.m_Animations.get(entity);
        if (!animation) return this.fail(`entity ${entityText(entity)} is not an animated model`);
        animation.paused = true;
        return 0;
    }

    ge_reflection_json(): Ptr {
        return this.writeString(this.reflectionJson());
    }

    ge_last_error(): Ptr {
        return this.writeString(this.m_LastError);
    }

    reflectionJson(): string {
        const document: ReflectionJson = {
            engineVersion: this.engineVersion,
            components: [...this.m_Components.values()].map((c) => ({
                name: c.name, typeId: c.typeId.toString(), fields: c.fields.map((f, i) => ({ ...f, offset: c.offsets[i] })),
            })),
        };
        return JSON.stringify(document);
    }

    /** The engine's translation bytes as three doubles. */
    transformPosition(entity: EntityId): Vec3 {
        const component = this.component('Transform');
        const view = new DataView(this.bytes(entity, component.typeId)!.buffer);
        const offset = component.offsets[0];
        return [view.getFloat64(offset, true), view.getFloat64(offset + 8, true), view.getFloat64(offset + 16, true)];
    }

    setTransformPosition(entity: EntityId, position: Vec3): void {
        const component = this.component('Transform');
        const view = new DataView(this.bytes(entity, component.typeId)!.buffer);
        position.forEach((value, axis) => view.setFloat64(component.offsets[0] + 8 * axis, value, true));
    }

    /** An engine-side write, as physics or the sky would make it. */
    setFloats(entity: EntityId, componentName: string, fieldName: string, values: number[], at = 0): void {
        const component = this.component(componentName);
        const index = component.fields.findIndex((f) => f.name === fieldName);
        const bytes = this.bytes(entity, component.typeId)!;
        const view = new DataView(bytes.buffer);
        values.forEach((v, i) => view.setFloat32(component.offsets[index] + 4 * (at + i), v, true));
    }

    floats(entity: EntityId, componentName: string, fieldName: string): number[] {
        const component = this.component(componentName);
        const index = component.fields.findIndex((f) => f.name === fieldName);
        const bytes = this.bytes(entity, component.typeId)!;
        const view = new DataView(bytes.buffer);
        return Array.from({ length: component.fields[index].size / 4 }, (_, i) => view.getFloat32(component.offsets[index] + 4 * i, true));
    }

    /** An engine-side write of a Double or WorldPosition field, as its doubles. */
    setDoubles(entity: EntityId, componentName: string, fieldName: string, values: number[]): void {
        const component = this.component(componentName);
        const index = component.fields.findIndex((f) => f.name === fieldName);
        const view = new DataView(this.bytes(entity, component.typeId)!.buffer);
        values.forEach((v, i) => view.setFloat64(component.offsets[index] + 8 * i, v, true));
    }

    doubles(entity: EntityId, componentName: string, fieldName: string): number[] {
        const component = this.component(componentName);
        const index = component.fields.findIndex((f) => f.name === fieldName);
        const view = new DataView(this.bytes(entity, component.typeId)!.buffer);
        return Array.from({ length: component.fields[index].size / 8 }, (_, i) => view.getFloat64(component.offsets[index] + 8 * i, true));
    }

    /** The entity's Transform as a 4x4 column-major matrix: the basis floats and the position doubles. */
    transformMatrix(entity: EntityId): number[] {
        return matrixFromPositionBasis(this.doubles(entity, 'Transform', 'Position') as Vec3, this.floats(entity, 'Transform', 'Basis'));
    }

    /** An engine-side write of a whole Transform from a 4x4 column-major matrix. */
    setTransformMatrix(entity: EntityId, matrix: number[]): void {
        this.setDoubles(entity, 'Transform', 'Position', matrix.slice(12, 15));
        this.setFloats(entity, 'Transform', 'Basis', basisOf(matrix));
    }

    hasComponent(entity: EntityId, componentName: string): boolean {
        return this.m_World.get(entity)?.has(this.component(componentName).typeId) ?? false;
    }

    private component(name: string): StubComponent {
        return this.m_Components.get(name)!;
    }

    private byType(typeId: bigint): StubComponent | undefined {
        return [...this.m_Components.values()].find((c) => c.typeId === typeId);
    }

    private bytes(entity: EntityId, typeId: bigint): Uint8Array | undefined {
        return this.m_World.get(entity)?.get(typeId);
    }

    private locate(entity: EntityId, typeId: bigint, fieldId: number) {
        const component = this.byType(typeId);
        const bytes = this.bytes(entity, typeId);
        if (!component || !bytes || fieldId >= component.fields.length) return null;
        return { bytes, offset: component.offsets[fieldId], size: component.fields[fieldId].size };
    }

    private fail(message: string): number {
        this.m_LastError = message;
        return 1;
    }

    private string(ptr: Ptr): string {
        const heap = this.HEAPU8;
        let end = ptr;
        while (heap[end] !== 0) ++end;
        return new TextDecoder().decode(heap.slice(ptr, end));
    }

    private writeString(text: string): Ptr {
        const bytes = new TextEncoder().encode(text);
        const ptr = this._malloc(bytes.length + 1);
        this.HEAPU8.set(bytes, ptr);
        this.HEAPU8[ptr + bytes.length] = 0;
        return ptr;
    }
}
