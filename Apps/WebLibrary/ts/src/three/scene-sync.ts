// One three.js scene and camera written to the engine's world: an engine entity per drawn part of
// each visible mesh and per light, the camera, the ambient light and the background. Each sync
// writes only what changed since the last one, and destroys the entities of objects that left
// the scene or were hidden.

import type { Light as LightValues } from '../../components.js';
import type { ComponentType } from '../../opengine.js';
import { Camera, Light, MeshRenderer, SkyEnvironment, Transform } from '../components.js';
import type { EntityImpl } from '../entity.js';
import type { FieldInfo } from '../reflection.js';
import type { SceneImpl } from '../scene.js';
import { engineBasisLookingAlong, engineCameraTransformOf, engineTransformOf, kReferenceWhiteNits } from './convert.js';
import { GeometryCache, GeometryFaces, GeometryLayout } from './geometry-cache.js';
import { MaterialCache } from './material-cache.js';
import { kThreeBackSide, type ThreeBufferGeometry, type ThreeCamera, type ThreeColor, type ThreeLight, type ThreeMaterial,
    type ThreeObject3D, type ThreeScene } from './three-types.js';

/** The engine's ambient floor (Components/Rendering/AmbientLight.h); not one of the package's typed components. */
const AmbientLight = { name: 'AmbientLight' } as ComponentType<Record<string, unknown>>;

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
}

interface PartBinding {
    entity: EntityImpl;
    mesh: number;
    material: number;
}

interface ObjectEntry {
    stamp: number;
    /** The world matrix last written, to skip unchanged objects. */
    matrix: Float64Array;
    parts: PartBinding[];
    castShadow: boolean | null;
    receiveShadow: boolean | null;
    /** A light's last written values, as a key. */
    lightKey: string;
}

function sameMatrix(a: Float64Array, b: ArrayLike<number>): boolean {
    for (let i = 0; i < 16; ++i) if (a[i] !== b[i]) return false;
    return true;
}

function colorOf(color: ThreeColor, scale = 1): [number, number, number] {
    return [color.r * scale, color.g * scale, color.b * scale];
}

/** An RGB color as `field` takes it: a ColorLinear field takes { r, g, b, a }, a float array its components. */
function colorValue(field: FieldInfo, rgb: [number, number, number]): unknown {
    if (field.kind === 'Color') return { r: rgb[0], g: rgb[1], b: rgb[2], a: 1 };
    return field.count === 4 ? [...rgb, 1] : rgb;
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
    private m_CameraMatrix = new Float64Array(16).fill(Number.NaN);
    private m_CameraKey = '';
    private m_View: ViewSettings | null = null;

    constructor(scene: SceneImpl) {
        this.m_Scene = scene;
        this.m_Geometries = new GeometryCache(scene.bridge);
        this.m_Materials = new MaterialCache(scene.bridge);
    }

    /** Writes `scene` as seen through `camera`. */
    sync(scene: ThreeScene, camera: ThreeCamera, view: ViewSettings): void {
        this.m_View = view;
        scene.updateMatrixWorld();
        if (camera.parent === null) camera.updateMatrixWorld();
        const stamp = ++this.m_Stamp;
        const ambient = { sky: [0, 0, 0], ground: [0, 0, 0] };
        this.visit(scene, stamp, ambient);
        for (const [object, entry] of this.m_Objects) {
            if (entry.stamp === stamp) continue;
            for (const part of entry.parts) part.entity.destroy();
            this.m_Objects.delete(object);
        }
        this.m_Materials.releaseRetired();
        this.writeAmbient(ambient.sky, ambient.ground);
        this.writeBackground(scene.background, view.clearColor);
        this.writeCamera(camera, view.exposure);
    }

    /** Destroys every entity the bridge made. The engine stays. */
    clear(): void {
        for (const entry of this.m_Objects.values()) for (const part of entry.parts) part.entity.destroy();
        this.m_Objects.clear();
        this.m_Ambient?.destroy();
        this.m_Ambient = null;
    }

    /** Forgets every engine resource without releasing it: the engine is gone. */
    abandon(): void {
        this.m_Objects.clear();
        this.m_Geometries.clear();
        this.m_Materials.clear();
        this.m_Ambient = null;
    }

    private visit(object: ThreeObject3D, stamp: number, ambient: { sky: number[]; ground: number[] }): void {
        if (!object.visible) return;
        if (object.isMesh) this.syncMesh(object, stamp);
        else if (object.isAmbientLight || object.isHemisphereLight) this.addAmbient(object as ThreeLight, ambient);
        else if (object.isDirectionalLight || object.isPointLight || object.isSpotLight) this.syncLight(object as ThreeLight, stamp);
        for (const child of object.children) this.visit(child, stamp, ambient);
    }

    private entry(object: ThreeObject3D, stamp: number): ObjectEntry {
        let entry = this.m_Objects.get(object);
        if (!entry) {
            entry = { stamp, matrix: new Float64Array(16).fill(Number.NaN), parts: [], castShadow: null, receiveShadow: null, lightKey: '' };
            this.m_Objects.set(object, entry);
        }
        entry.stamp = stamp;
        return entry;
    }

    /** The engine mesh and material of each visible part, the back faces' mesh for a BackSide material. */
    private bindingsOf(geometry: ThreeBufferGeometry, layout: GeometryLayout,
        materials: ThreeMaterial[]): Array<{ mesh: number; material: number }> {
        const front = this.m_Geometries.parts(geometry, layout, GeometryFaces.Front);
        const bindings: Array<{ mesh: number; material: number }> = [];
        front.forEach((part, index) => {
            const material: ThreeMaterial | undefined = materials[part.materialIndex];
            if (!material || !material.visible) return;
            const mesh = material.side === kThreeBackSide
                ? this.m_Geometries.parts(geometry, layout, GeometryFaces.Back)[index].mesh : part.mesh;
            bindings.push({ mesh, material: this.m_Materials.handle(material) });
        });
        return bindings;
    }

    private syncMesh(object: ThreeObject3D, stamp: number): void {
        const entry = this.entry(object, stamp);
        const layout = Array.isArray(object.material) ? GeometryLayout.Groups : GeometryLayout.Whole;
        const materials = Array.isArray(object.material) ? object.material : object.material ? [object.material] : [];
        const bindings = object.geometry ? this.bindingsOf(object.geometry, layout, materials) : [];
        while (entry.parts.length > bindings.length) entry.parts.pop()!.entity.destroy();
        let created = false;
        bindings.forEach((binding, i) => {
            let part = entry.parts[i];
            if (!part) {
                part = { entity: this.m_Scene.create(), mesh: 0, material: 0 };
                entry.parts.push(part);
                created = true;
            }
            if (part.mesh !== binding.mesh || part.material !== binding.material) {
                const bridge = this.m_Scene.bridge;
                bridge.check(bridge.abi.ge_entity_set_renderer(part.entity.id, binding.mesh, binding.material), 'LuciaRenderer.render');
                part.mesh = binding.mesh;
                part.material = binding.material;
                created = true;
            }
        });
        if (created) {
            entry.matrix.fill(Number.NaN);
            entry.castShadow = null;
            entry.receiveShadow = null;
        }
        this.writeTransform(entry, object.matrixWorld.elements);
        if (entry.castShadow !== object.castShadow || entry.receiveShadow !== object.receiveShadow) {
            for (const part of entry.parts) {
                part.entity.set(MeshRenderer, {
                    shadowCasting: object.castShadow ? 'On' : 'Off', receiveShadows: object.receiveShadow,
                });
            }
            entry.castShadow = object.castShadow;
            entry.receiveShadow = object.receiveShadow;
        }
    }

    private writeTransform(entry: ObjectEntry, matrix: ArrayLike<number>): void {
        if (sameMatrix(entry.matrix, matrix)) return;
        entry.matrix.set(Array.from(matrix));
        const { position, basis } = engineTransformOf(matrix);
        for (const part of entry.parts) part.entity.set(Transform, { position, basis: basis as never });
    }

    private syncLight(light: ThreeLight, stamp: number): void {
        const entry = this.entry(light, stamp);
        if (entry.parts.length === 0) entry.parts.push({ entity: this.m_Scene.create(), mesh: 0, material: 0 });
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

    private writeCamera(camera: ThreeCamera, exposure: number): void {
        const entity = this.m_Scene.camera;
        const cameraMatrix = camera.matrixWorld.elements;
        if (!sameMatrix(this.m_CameraMatrix, cameraMatrix)) {
            this.m_CameraMatrix.set(Array.from(cameraMatrix));
            const { position, basis } = engineCameraTransformOf(cameraMatrix);
            entity.set(Transform, { position, basis: basis as never });
        }
        const key = `${camera.fov}|${camera.near}|${camera.far}|${exposure}`;
        if (key === this.m_CameraKey) return;
        this.m_CameraKey = key;
        entity.set(Camera, {
            ...(camera.isPerspectiveCamera ? { perspective: true, fovY: camera.fov } : {}),
            nearZ: camera.near, farZ: camera.far, exposureControl: 'Fixed', exposure,
        });
    }
}
