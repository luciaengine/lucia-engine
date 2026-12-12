// One three.js scene and camera written to the engine's world: an engine entity per draw of each
// visible mesh, line, points object and sprite (draw-lists.ts) and per light, the camera, the
// ambient light, the background and the fog. A skinned or morphed mesh's draws follow its pose and weights
// (deformation.ts). Points larger than one pixel draw as quads that face the camera (point-quads.ts).
// Each sync writes only what changed since the last one, and destroys the entities of objects
// that left the scene or were hidden. Mesh transforms go to the engine in one call per sync.

import type { Light as LightValues } from '../../components.js';
import type { ComponentType } from '../../opengine.js';
import { Camera, Light, MeshRenderer, SkyEnvironment, Transform } from '../components.js';
import type { EntityImpl } from '../entity.js';
import type { FieldInfo } from '../reflection.js';
import type { SceneImpl } from '../scene.js';
import { engineBasisLookingAlong, engineCameraTransformOf, engineTransformOf, kReferenceWhiteNits } from './convert.js';
import { Deformation } from './deformation.js';
import { BatchedDraws, InstancedDraws, MeshDraws, SpriteDraws, WorldSpaceDraws, type DrawBinding,
    type DrawList } from './draw-lists.js';
import { GeometryCache, GeometryFaces, GeometryLayout, GeometryPrimitive, type GeometryPart } from './geometry-cache.js';
import { MaterialCache } from './material-cache.js';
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
    /** three.js `toneMappingExposure`: the engine camera's linear exposure. */
    exposure: number;
    /** three.js `shadowMap.enabled`: false turns every light's shadows off. */
    shadows: boolean;
    /** three.js `setClearColor`: the background when the scene has none. */
    clearColor: ThreeColor;
    /** The canvas height in CSS pixels, which sizes points. */
    height: number;
    /** Drawing-buffer pixels per CSS pixel. */
    pixelRatio: number;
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

interface ObjectEntry {
    stamp: number;
    /** The object's world matrix at the last write, to skip unchanged objects. */
    matrix: Float64Array;
    /** The draw list's key at the last write (DrawList.key). */
    drawKey: string | null;
    parts: PartBinding[];
    castShadow: boolean | null;
    receiveShadow: boolean | null;
    /** A light's last written values, as a key. */
    lightKey: string;
    /** The pose and morph weights of a skinned or morphed mesh; null for any other object. */
    deformation: Deformation | null;
    /** The quads of Points larger than one pixel; null for any other object. */
    points: PointQuads | null;
}

function sameMatrix(a: Float64Array, b: ArrayLike<number>): boolean {
    for (let i = 0; i < 16; ++i) if (a[i] !== b[i]) return false;
    return true;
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

/** An RGB color as `field` takes it: a ColorLinear field takes { r, g, b, a }, a float array its components. */
function colorValue(field: FieldInfo, rgb: [number, number, number]): unknown {
    if (field.kind === 'Color') return { r: rgb[0], g: rgb[1], b: rgb[2], a: 1 };
    return field.count === 4 ? [...rgb, 1] : rgb;
}

/**
 * The world matrix of an orthographic camera moved to the center of its frustum. An engine
 * orthographic view is centered on its camera, and moving an orthographic camera in its view
 * plane moves its frustum the same distance, so the view is the same.
 */
function centeredFrustumMatrix(camera: ThreeCamera): Float64Array {
    const world = camera.matrixWorld.elements;
    const x = (camera.left! + camera.right!) / (2 * camera.zoom);
    const y = (camera.top! + camera.bottom!) / (2 * camera.zoom);
    const out = Float64Array.from(Array.from(world));
    for (let row = 0; row < 3; ++row) out[12 + row] = world[12 + row] + world[row] * x + world[4 + row] * y;
    return out;
}

export class SceneSync {
    private readonly m_Scene: SceneImpl;
    private readonly m_Geometries: GeometryCache;
    private readonly m_Materials: MaterialCache;
    private readonly m_Objects = new Map<ThreeObject3D, ObjectEntry>();
    private m_Stamp = 0;
    private m_Ambient: EntityImpl | null = null;
    private m_AmbientKey = '';
    private m_BackgroundKey = '';
    private m_Fog: EntityImpl | null = null;
    private m_FogKey = '';
    private m_CameraMatrix = new Float64Array(16).fill(Number.NaN);
    private m_CameraKey = '';
    private m_View: ViewSettings | null = null;
    private m_Camera: ThreeCamera | null = null;
    private readonly m_Transforms = new TransformBatch();
    private readonly m_DrawMatrix = new Float64Array(16);
    private readonly m_DrawColor = [1, 1, 1];
    /** The render at which each skeleton last computed its bone matrices (Deformation). */
    private readonly m_SkeletonStamps = new WeakMap<ThreeSkeleton, number>();

    constructor(scene: SceneImpl) {
        this.m_Scene = scene;
        this.m_Geometries = new GeometryCache(scene.bridge);
        this.m_Materials = new MaterialCache(scene.bridge);
    }

    /** Writes `scene` as seen through `camera`. */
    sync(scene: ThreeScene, camera: ThreeCamera, view: ViewSettings): void {
        this.m_View = view;
        this.m_Camera = camera;
        scene.updateMatrixWorld();
        if (camera.parent === null) camera.updateMatrixWorld();
        const stamp = ++this.m_Stamp;
        const ambient = { sky: [0, 0, 0], ground: [0, 0, 0] };
        this.visit(scene, stamp, ambient);
        this.m_Transforms.flush(this.m_Scene.bridge);
        for (const [object, entry] of this.m_Objects) {
            if (entry.stamp === stamp) continue;
            for (const part of entry.parts) part.entity.destroy();
            entry.deformation?.release();
            entry.points?.release();
            this.m_Objects.delete(object);
        }
        this.m_Materials.releaseRetired();
        this.writeAmbient(ambient.sky, ambient.ground);
        this.writeBackground(scene.background, view.clearColor);
        this.writeFog(scene.fog ?? null);
        this.writeCamera(camera, view.exposure);
    }

    /** Destroys every entity the bridge made. The engine stays. */
    clear(): void {
        for (const entry of this.m_Objects.values()) {
            for (const part of entry.parts) part.entity.destroy();
            entry.deformation?.release();
            entry.points?.release();
        }
        this.m_Objects.clear();
        this.m_Ambient?.destroy();
        this.m_Ambient = null;
        this.m_Fog?.destroy();
        this.m_Fog = null;
        this.m_FogKey = '';
    }

    /** Forgets every engine resource without releasing it: the engine is gone. */
    abandon(): void {
        this.m_Objects.clear();
        this.m_Geometries.clear();
        this.m_Materials.clear();
        this.m_Ambient = null;
        this.m_Fog = null;
        this.m_FogKey = '';
    }

    private visit(object: ThreeObject3D, stamp: number, ambient: { sky: number[]; ground: number[] }): void {
        if (!object.visible) return;
        if (object.isMesh || object.isLine || object.isPoints || object.isSprite) this.syncMesh(object, stamp);
        else if (object.isAmbientLight || object.isHemisphereLight) this.addAmbient(object as ThreeLight, ambient);
        else if (object.isDirectionalLight || object.isPointLight || object.isSpotLight) this.syncLight(object as ThreeLight, stamp);
        for (const child of object.children) this.visit(child, stamp, ambient);
    }

    private entry(object: ThreeObject3D, stamp: number): ObjectEntry {
        let entry = this.m_Objects.get(object);
        if (!entry) {
            entry = {
                stamp, matrix: new Float64Array(16).fill(Number.NaN), drawKey: null, parts: [], castShadow: null,
                receiveShadow: null, lightKey: '', deformation: null, points: null,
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
            bindings.push({ mesh, material: this.m_Materials.handle(material) });
        });
        return bindings;
    }

    /** The draws of a Mesh, an InstancedMesh, a BatchedMesh, a Line, Points or a Sprite. */
    private drawsOf(object: ThreeObject3D, entry: ObjectEntry): DrawList {
        const materials = Array.isArray(object.material) ? object.material : object.material ? [object.material] : [];
        if (object.isBatchedMesh) {
            const material = materials[0];
            if (!material || !material.visible) return new MeshDraws([]);
            return new BatchedDraws(object as ThreeBatchedMesh, material, this.m_Materials.handle(material), this.m_Geometries);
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
        const draws = this.drawsOf(object, entry);
        const created = this.bindDraws(entry, draws);
        if ((object.isSkinnedMesh || object.morphTargetInfluences) && !entry.points) {
            entry.deformation ??= new Deformation(this.m_Scene.bridge, this.m_SkeletonStamps);
            entry.deformation.sync(object, entry.parts.map((part) => part.entity.engineId), created, stamp);
        }
        const world = object.matrixWorld.elements;
        const moved = !sameMatrix(entry.matrix, world);
        if (created || moved || draws.key === null || draws.key !== entry.drawKey) {
            entry.matrix.set(Array.from(world));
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
            this.m_Transforms.add(part.entity.engineId, engineTransformOf(matrix));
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
            const direction: [number, number, number] = [-(targetMatrix[12] - lightMatrix[12]), targetMatrix[13] - lightMatrix[13],
                targetMatrix[14] - lightMatrix[14]];
            if (direction.some((v) => v !== 0)) basis = engineBasisLookingAlong(direction);
        }
        const position: [number, number, number] = [-lightMatrix[12], lightMatrix[13], lightMatrix[14]];
        const values = this.lightValues(light);
        const key = JSON.stringify([position, basis, values]);
        if (key === entry.lightKey) return;
        entry.lightKey = key;
        entity.set(Transform, { position, basis: basis as never });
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

    private addAmbient(light: ThreeLight, ambient: { sky: number[]; ground: number[] }): void {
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
     * A color background, or the clear color without one, as an even gradient sky of that color
     * that lights nothing. Other backgrounds (textures, cube maps) are not supported yet and show
     * the clear color.
     */
    private writeBackground(background: ThreeScene['background'], clearColor: ThreeColor): void {
        const color = colorOf(background && (background as { isColor?: boolean }).isColor ? background as ThreeColor : clearColor);
        const key = color.join(',');
        if (key === this.m_BackgroundKey) return;
        this.m_BackgroundKey = key;
        const sky = this.m_Scene.bridge.reflection.component('SkyEnvironment');
        const colorField = (name: string) => colorValue(this.m_Scene.bridge.reflection.field(sky, name), color);
        this.m_Scene.sky.entity.set(SkyEnvironment, {
            mode: 'Gradient', gradientSkyTopColor: colorField('gradientSkyTopColor'),
            gradientSkyHorizonColor: colorField('gradientSkyHorizonColor'), gradientSkyBottomColor: colorField('gradientSkyBottomColor'),
            gradientSkyIntensity: kReferenceWhiteNits, iblIntensity: 0, sunLight: null,
        } as never);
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

    private writeCamera(camera: ThreeCamera, exposure: number): void {
        const entity = this.m_Scene.camera;
        const cameraMatrix = camera.isOrthographicCamera ? centeredFrustumMatrix(camera) : camera.matrixWorld.elements;
        if (!sameMatrix(this.m_CameraMatrix, cameraMatrix)) {
            this.m_CameraMatrix.set(Array.from(cameraMatrix));
            const { position, basis } = engineCameraTransformOf(cameraMatrix);
            entity.set(Transform, { position, basis: basis as never });
        }
        const projection = camera.isOrthographicCamera
            ? { perspective: false, orthographicSize: (camera.top! - camera.bottom!) / camera.zoom }
            : { perspective: true, fovY: camera.fov };
        const key = JSON.stringify([projection, camera.near, camera.far, exposure]);
        if (key === this.m_CameraKey) return;
        this.m_CameraKey = key;
        entity.set(Camera, { ...projection, nearZ: camera.near, farZ: camera.far, exposureControl: 'Fixed', exposure });
    }
}
