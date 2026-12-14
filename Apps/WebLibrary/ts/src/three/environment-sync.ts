// scene.environment and scene.background as the engine's sky. An environment or background
// texture uploads as an equirectangular page texture (TextureCache.environmentHandle), and the
// sky entity's Skybox names it by its GUID: the environment is the Skybox's HDRI, which lights the
// scene, and the background is its backdrop. Without either texture, the background color (or the
// clear color) is an even gradient sky that lights nothing.
//
// Directions: the bridge maps a three.js direction t to the engine direction (-t.x, t.y, t.z), and
// the engine's equirectangular u and v at that direction equal three.js's at t. A three.js turn
// of r about Y is then an engine turn of -r. three.js applies these rules in the same way to an
// equirectangular image and to a CubeTexture, and the bridge uploads a CubeTexture as an
// equirectangular image (cube-equirect.ts).

import type { ComponentType } from '../../opengine.js';
import { SkyEnvironment } from '../components.js';
import type { FieldInfo } from '../reflection.js';
import type { SceneImpl } from '../scene.js';
import { kReferenceWhiteNits } from './convert.js';
import type { PmremSources } from './pmrem-sources.js';
import type { RenderTargets } from './render-targets.js';
import { pageTextureGuid, TextureCache } from './texture-cache.js';
import { kThreeCubeUVMapping, kThreeEquirectangularMappings, type ThreeColor, type ThreeEuler, type ThreeMaterial,
    type ThreeScene, type ThreeTexture } from './three-types.js';

/** The engine's image sky (Components/Rendering/Skybox.h); not one of the package's typed components. */
const Skybox = { name: 'Skybox' } as ComponentType<Record<string, unknown>>;

/** An image the sky draws or lights with, and how. */
interface SkyImage {
    texture: ThreeTexture;
    intensity: number;
    rotation: ThreeEuler;
}

/** An RGB color as `field` takes it: a ColorLinear field takes { r, g, b, a }, a float array its components. */
function colorValue(field: FieldInfo, color: ThreeColor): unknown {
    if (field.kind === 'Color') return { r: color.r, g: color.g, b: color.b, a: 1 };
    const rgb = [color.r, color.g, color.b];
    return field.count === 4 ? [...rgb, 1] : rgb;
}

/** The engine's turn about +Y, in degrees, for a three.js rotation; X and Z do not apply. */
function engineDegreesOf(rotation: ThreeEuler): number {
    return (-rotation.y * 180) / Math.PI;
}

export class EnvironmentSync {
    private readonly m_Scene: SceneImpl;
    private readonly m_Pmrem: PmremSources;
    private readonly m_Textures: TextureCache;
    private readonly m_Warned = new Set<string>();
    private m_Key = '';

    constructor(scene: SceneImpl, pmrem: PmremSources, renderTargets: RenderTargets) {
        this.m_Scene = scene;
        this.m_Pmrem = pmrem;
        this.m_Textures = new TextureCache(scene.bridge, renderTargets);
    }

    /**
     * Writes the sky of `scene`. `envMapped` lists the visible standard materials that have an
     * envMap: without scene.environment, one envMap that they all share lights the scene.
     */
    write(scene: ThreeScene, clearColor: ThreeColor, envMapped: ThreeMaterial[]): void {
        const lighting = this.lightingOf(scene, envMapped);
        const background = scene.background as (ThreeColor & { isColor?: boolean }) | ThreeTexture | null;
        const backdrop = background && (background as ThreeTexture).isTexture
            ? this.imageOf(background as ThreeTexture, scene.backgroundIntensity, scene.backgroundRotation, 'scene.background')
            : null;
        const color = background && (background as { isColor?: boolean }).isColor ? background as ThreeColor : clearColor;
        const hdri = lighting ? this.guidOf(lighting.texture) : null;
        const image = backdrop ? this.guidOf(backdrop.texture) : null;
        if (hdri === null && image === null) {
            this.writeGradient(color);
            return;
        }
        this.writeSkybox(lighting && hdri !== null ? { ...lighting, guid: hdri } : null,
            backdrop && image !== null ? { ...backdrop, guid: image } : null, color, scene.backgroundBlurriness);
    }

    /** Forgets every texture without releasing it: the engine is gone. */
    abandon(): void {
        this.m_Textures.clear();
        this.m_Key = '';
    }

    /** The image that lights the scene: scene.environment, or the one envMap of every standard material. */
    private lightingOf(scene: ThreeScene, envMapped: ThreeMaterial[]): SkyImage | null {
        if (scene.environment) {
            if (envMapped.some((material) => material.envMap !== scene.environment)) {
                this.warnOnce('a material whose envMap is not scene.environment draws with scene.environment; ' +
                    'the engine has one environment per scene');
            }
            return this.imageOf(scene.environment, scene.environmentIntensity, scene.environmentRotation, 'scene.environment');
        }
        if (envMapped.length === 0) return null;
        const [first] = envMapped;
        if (envMapped.some((material) => material.envMap !== first.envMap)) {
            this.warnOnce('materials have different envMaps and the scene has no environment, so no envMap is drawn; ' +
                'set scene.environment');
            return null;
        }
        this.warnOnce('material.envMap lights the whole scene as its environment, with the first material\'s ' +
            'envMapIntensity and envMapRotation; the engine has one environment per scene');
        return this.imageOf(first.envMap!, first.envMapIntensity ?? 1, first.envMapRotation ?? { x: 0, y: 0, z: 0 }, 'material.envMap');
    }

    /**
     * The equirectangular image or CubeTexture that `texture` draws, read through a PMREMGenerator
     * result to its source; null, with a warning, when the bridge cannot draw it.
     */
    private imageOf(texture: ThreeTexture, intensity: number, rotation: ThreeEuler, role: string): SkyImage | null {
        let source: ThreeTexture | null | undefined = texture;
        if (texture.mapping === kThreeCubeUVMapping) {
            source = this.m_Pmrem.sourceOf(texture);
            if (source === null) {
                this.warnOnce(`${role} comes from PMREMGenerator.fromScene, which needs render targets (slice 7); it draws nothing`);
                return null;
            }
            if (source === undefined) {
                this.warnOnce(`${role} is a PMREMGenerator result that this LuciaRenderer did not make; it draws nothing`);
                return null;
            }
        }
        if (!source.isCubeTexture && !kThreeEquirectangularMappings.has(source.mapping)) {
            this.warnOnce(`${role} draws nothing: set its mapping to EquirectangularReflectionMapping, or use a CubeTexture`);
            return null;
        }
        if (rotation.x !== 0 || rotation.z !== 0) {
            this.warnOnce(`the X and Z rotation of ${role} is ignored; the engine turns the sky only about Y`);
        }
        return { texture: source, intensity, rotation };
    }

    /** The GUID of the image's page texture; null while the image has no pixels. */
    private guidOf(texture: ThreeTexture): string | null {
        const handle = this.m_Textures.environmentHandle(texture);
        return handle === 0 ? null : pageTextureGuid(handle);
    }

    /**
     * The Skybox: the environment as its HDRI, or the background image when there is no environment,
     * then lighting nothing. The backdrop is the HDRI when the background is the environment at the
     * same turn, the background image otherwise, and the background color without one. The engine
     * blurs only the HDRI backdrop, so the blurriness of another background image is dropped.
     */
    private writeSkybox(lighting: (SkyImage & { guid: string }) | null, backdrop: (SkyImage & { guid: string }) | null,
        color: ThreeColor, blurriness: number): void {
        const hdri = (lighting ?? backdrop)!;
        const reflection = this.m_Scene.bridge.reflection;
        const sameImage = backdrop !== null && backdrop.guid === hdri.guid && backdrop.rotation.y === hdri.rotation.y;
        if (backdrop !== null && !sameImage && blurriness > 0)
            this.warnOnce('scene.backgroundBlurriness blurs only a background that is scene.environment at the same ' +
                'rotation; this background draws sharp');
        const values: Record<string, unknown> = {
            hdriAssetGuid: hdri.guid, hdriIntensity: 1, rotationDegrees: engineDegreesOf(hdri.rotation),
            iblIntensity: lighting ? lighting.intensity : 0, iblLowerHemisphereDarkness: 0,
            backdrop: backdrop ? (sameImage ? 'Hdri' : 'Image') : 'Color',
            backdropAssetGuid: backdrop && !sameImage ? backdrop.guid : '',
            backdropRotationDegrees: backdrop ? engineDegreesOf(backdrop.rotation) : 0,
            backdropIntensity: backdrop ? backdrop.intensity : 1,
            backdropBlur: sameImage ? Math.min(Math.max(blurriness, 0), 1) : 0,
            backdropColor: colorValue(reflection.field(reflection.component('Skybox'), 'backdropColor'), backdrop ? { r: 0, g: 0, b: 0 } : color),
        };
        const key = JSON.stringify(values);
        if (key === this.m_Key) return;
        this.m_Key = key;
        this.m_Scene.sky.entity.set(Skybox, values);
    }

    /** The color as an even gradient sky that lights nothing; the sky entity loses its Skybox. */
    private writeGradient(color: ThreeColor): void {
        const key = `gradient:${color.r},${color.g},${color.b}`;
        if (key === this.m_Key) return;
        this.m_Key = key;
        const entity = this.m_Scene.sky.entity;
        entity.remove(Skybox);
        const sky = this.m_Scene.bridge.reflection.component('SkyEnvironment');
        const colorField = (name: string) => colorValue(this.m_Scene.bridge.reflection.field(sky, name), color);
        entity.set(SkyEnvironment, {
            mode: 'Gradient', gradientSkyTopColor: colorField('gradientSkyTopColor'),
            gradientSkyHorizonColor: colorField('gradientSkyHorizonColor'), gradientSkyBottomColor: colorField('gradientSkyBottomColor'),
            gradientSkyIntensity: kReferenceWhiteNits, iblIntensity: 0, sunLight: null,
        } as never);
    }

    private warnOnce(message: string): void {
        if (this.m_Warned.has(message)) return;
        this.m_Warned.add(message);
        console.warn(`LuciaRenderer: ${message}.`);
    }
}
