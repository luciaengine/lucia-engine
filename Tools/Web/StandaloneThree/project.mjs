import { readFile, readdir, realpath } from 'node:fs/promises';
import { extname, isAbsolute, relative, resolve, sep } from 'node:path';
import { simulationFields, simulationDefaults, projectSimulation } from './simulation-project.mjs';
import { flag, number, tuple } from './scene-values.mjs';

const fields = {
    ...simulationFields,
    name: ['value'],
    transform: ['position', 'rotation', 'scale'],
    hierarchyorder: ['order'],
    meshrenderer: ['meshprimitive', 'material', 'shadowcasting', 'receiveshadows'],
    light: ['enabled', 'type', 'color', 'intensity', 'intensityunit', 'castsshadows', 'range', 'castslight'],
    camera: ['enabled', 'perspective', 'fovy', 'nearz', 'farz', 'exposure'],
    threejsscene: ['entryscript', 'autostart'],
};
// These serialized options are inert in the portable rendering subset. Active
// Lucia-specific options deliberately fail validation instead of disappearing.
const inactiveFields = {
    camera: new Set([
        'orthographicsize', 'customaspectwidth', 'customaspectheight',
        'pixelperfectpixelsperunit', 'pixelperfectautopixelsperunit', 'pixelperfectreferencewidth',
        'pixelperfectreferenceheight', 'pixelperfectpixelsnap', 'pixelperfectexpand', 'manualexposureev',
        'aperture', 'focusdistance', 'focusdebugalpha', 'aperturebladecount', 'apertureroundness',
        'aperturerotation', 'sensorpreset', 'sensorheightmm', 'shuttertime', 'iso', 'autoexposureminev',
        'autoexposuremaxev', 'autoexposurespeedup', 'autoexposurespeeddown', 'autoexposuremeter',
        'autoexposurecompensationcurve', 'includeuiinpostprocessing', 'volumelayers',
    ]),
    light: new Set([
        'innerangle', 'outerangle', 'areashape', 'areawidth', 'areaheight', 'arearadius',
        'fogcontribution', 'fogdensityboost', 'foganisotropy', 'fogoriginfade', 'colortemperature',
    ]),
    threejsscene: new Set([
        'pathtracingmaxbounces', 'pathtracingsamplesperpixel', 'pathtracingaccumulate', 'pathtracingexposure',
        'pathtracingskyintensity', 'pathtracingdenoise', 'pathtracingdenoisestrength', 'pathtracingdenoiseiterations',
    ]),
};
const defaultOnly = {
    ...simulationDefaults,
    camera: {
        visiblelayers: 'all', postprocessprofileid: 0, msaasamples: 0, antialiasing: 0, renderscale: 0,
        aspectpreset: 0, pixelperfect: false, worlddrawingpaused: false, exposurecontrol: 0,
        exposurecompensation: 0, focusdebugmode: 0, anamorphicsqueeze: 1,
    },
    light: { falloff: 0, decay: 2, cascadecount: 4, shadowresolutiontier: 0, shadowangulardiameter: 0.53, usecolortemperature: false },
    meshrenderer: { meshnamehash: 0, renderlayers: [0], motionvectors: true },
    threejsscene: {
        usesharedscene: true, pathtracingenabled: false, usenativepathtracer: false, resolutionscale: 1, threeroot: '', weblibraryroot: '',
    },
};

function supportedField(component, key, value) {
    if (fields[component].includes(key) || inactiveFields[component]?.has(key)) return true;
    const defaults = defaultOnly[component];
    if (!defaults || !Object.hasOwn(defaults, key)) return false;
    const expected = defaults[key];
    if (typeof expected === 'number') return typeof value === 'number' && Math.abs(value - expected) < 0.00001;
    if (Array.isArray(expected)) return JSON.stringify(value) === JSON.stringify(expected);
    return value === expected;
}

const primitives = new Set(['Cube', 'Sphere']);
const lightTypes = new Map([[0, 'Directional'], [1, 'Point'], [3, 'Ambient']]);

export async function projectFile(root, path) {
    if (typeof path !== 'string' || !path || isAbsolute(path)) {
        throw new Error('Expected a project-relative file path');
    }
    const source = await realpath(resolve(root, path));
    const localPath = relative(root, source);
    if (!localPath || localPath === '..' || localPath.startsWith('..' + sep) || isAbsolute(localPath)) {
        throw new Error('File is outside the project: ' + path);
    }
    return source;
}

export async function validateProjectContents(path, serverSimulation) {
    for (const child of await readdir(path, { withFileTypes: true })) {
        if (child.name === '.git' || child.name === 'node_modules') continue;
        const entry = resolve(path, child.name);
        if (child.isDirectory()) await validateProjectContents(entry, serverSimulation);
        if (child.isSymbolicLink() ||
            (!serverSimulation && /\.(cs|csproj|cpp|cc|cxx|c|h|hh|hpp|hxx|dll|so|dylib)$/i.test(child.name))) {
            throw new Error('Cannot export native or linked project content: ' + entry);
        }
    }
}

const albedoFormats = new Map([['.png', 'png'], ['.jpg', 'jpeg'], ['.jpeg', 'jpeg']]);

async function projectAlbedo(assetRoot, slot, images) {
    if (slot == null || slot.guid === '') return undefined;
    if (typeof slot.path !== 'string' || slot.guid !== undefined || (slot.texCoord ?? 0) !== 0 ||
        Object.keys(slot).some(key => !['path', 'uvMatrix', 'tiling', 'offset', 'texCoord'].includes(key))) {
        throw new Error('Albedo needs a path-only image reference and UV channel 0');
    }
    const source = await projectFile(assetRoot, slot.path);
    const type = albedoFormats.get(extname(source).toLowerCase());
    if (!type) throw new Error('Expected PNG or JPEG albedo: ' + slot.path);
    if (!images.has(source)) {
        const bytes = await readFile(source);
        images.set(source, { index: images.size, url: 'data:image/' + type + ';base64,' + bytes.toString('base64') });
    }

    // MaterialAsset applies tiling and offset after the two affine rows.
    const uvMatrix = tuple(slot.uvMatrix ?? [1, 0, 0, 0, 1, 0], 6);
    if (slot.tiling !== undefined) [uvMatrix[0], uvMatrix[4]] = tuple(slot.tiling, 2);
    if (slot.offset !== undefined) [uvMatrix[2], uvMatrix[5]] = tuple(slot.offset, 2);
    return { image: images.get(source).index, uvMatrix };
}

async function projectMaterial(project, assetRoot, reference, images) {
    if (reference === undefined) return { color: [0.8, 0.8, 0.8], roughness: 0.5, metalness: 0 };
    if (!reference?.path || reference.guid || extname(reference.path) !== '.material') {
        throw new Error('Material needs a path-only .material reference');
    }
    const materialFile = await projectFile(assetRoot, reference.path);
    const mat = JSON.parse(await readFile(materialFile, 'utf8'));
    const supportedMaterialKeys = new Set([
        'schemaVersion', 'materialName', 'lightingModel', 'alphaMode', 'doubleSided', 'surfaceShader', 'properties', 'textures',
    ]);
    if (Object.keys(mat).some(key => !supportedMaterialKeys.has(key)) ||
        mat.lightingModel !== 'StandardPBR' || !['Opaque', 'Mask'].includes(mat.alphaMode) ||
        mat.surfaceShader !== 'Surfaces/standard_pbr.glsl' ||
        Object.keys(mat.textures ?? {}).some(key => key !== 'albedoMap' && mat.textures[key] != null) ||
        (mat.properties?.opacity !== undefined && mat.properties.opacity !== 1) ||
        Object.keys(mat.properties ?? {}).some(key => !['baseColor', 'roughness', 'metallic', 'alphaCutoff', 'opacity'].includes(key))) {
        throw new Error('Expected opaque or masked Standard PBR with at most an albedo map: ' + relative(project, materialFile));
    }
    return {
        color: tuple(mat.properties?.baseColor ?? [0.8, 0.8, 0.8, 1], 4, 0, 1).slice(0, 3),
        roughness: number(mat.properties?.roughness ?? 0.5, 0, 1),
        metalness: number(mat.properties?.metallic ?? 0, 0, 1),
        doubleSided: flag(mat.doubleSided ?? false),
        albedo: await projectAlbedo(assetRoot, mat.textures?.albedoMap, images),
        alphaTest: mat.alphaMode === 'Mask' ? number(mat.properties?.alphaCutoff ?? 0.5, 0, 1) : 0,
        opacity: mat.alphaMode === 'Mask' ? (mat.properties?.baseColor?.[3] ?? 1) : 1,
    };
}

export async function projectScene(catalog, project, assetRoot, sceneFile, serverSimulation) {
    const entities = [];
    const images = new Map();
    let entry;
    let hostId;
    let cameraId;
    let exposure = 1;
    for (const row of catalog.entities) {
        try {
            const props = row.properties;
            if (!props) throw new Error('Scene catalog is missing structured property data');
            for (const original of row.components) {
                const component = original.toLowerCase();
                if (serverSimulation && Object.hasOwn(simulationFields, component)) continue;
                if (!Object.hasOwn(fields, component)) throw new Error('Unsupported component ' + original);
                for (const key of Object.keys(props[component] ?? {})) {
                    if (!supportedField(component, key, props[component][key])) throw new Error('Unsupported property ' + original + '.' + key);
                }
            }

            const t = props.transform ?? {};
            const object = {
                id: row.id, name: row.name || row.id, parent: row.parent,
                position: tuple(t.position ?? [0, 0, 0], 3),
                rotation: tuple(t.rotation ?? [0, 0, 0, 1], 4),
                scale: tuple(t.scale ?? [1, 1, 1], 3),
                order: number(props.hierarchyorder?.order ?? 0),
            };
            if (Math.abs(Math.hypot(...object.rotation) - 1) > 0.001) throw new Error('Quaternion must be normalized');

            if (props.meshrenderer) {
                const m = props.meshrenderer;
                if (!primitives.has(m.meshprimitive)) throw new Error('Unsupported mesh primitive or asset');
                const shadows = m.shadowcasting ?? 'On';
                if (!['On', 'Off'].includes(shadows)) throw new Error('Unsupported shadow casting mode');
                object.mesh = {
                    primitive: m.meshprimitive, castsShadows: shadows === 'On', receivesShadows: flag(m.receiveshadows ?? true),
                    material: await projectMaterial(project, assetRoot, m.material, images),
                };
            }

            if (props.light) {
                const light = props.light;
                const type = lightTypes.get(light.type ?? 0);
                if (!type) {
                    throw new Error('Unsupported light type');
                }
                if ((light.intensityunit ?? 'Unitless') !== 'Unitless') throw new Error('Unsupported photometric light unit');
                if (flag(light.enabled ?? true) && flag(light.castslight ?? true)) {
                    object.light = {
                        type, color: tuple(light.color ?? [1, 1, 1], 3, 0, 1), intensity: number(light.intensity ?? 1, 0),
                        range: number(light.range ?? 10, 0), castsShadows: flag(light.castsshadows ?? false),
                    };
                }
            }

            if (props.camera && flag(props.camera.enabled ?? true)) {
                if (cameraId !== undefined || !flag(props.camera.perspective ?? true)) {
                    throw new Error('Expected exactly one enabled perspective camera');
                }
                const c = props.camera;
                object.camera = {
                    fov: number(c.fovy ?? 60, 1, 179), near: number(c.nearz ?? 0.01, 0.0001),
                    far: number(c.farz ?? 1000, 0.0001),
                };
                if (object.camera.far <= object.camera.near) throw new Error('Camera far plane must exceed near plane');
                cameraId = row.id;
                // Translate Lucia's fixed exposure into a multiplier relative to its default daylight exposure.
                if (c.exposure !== undefined) exposure = number(c.exposure, 0) * 2 ** 15.4 / 203;
            }

            if (props.threejsscene) {
                if (entry !== undefined || !flag(props.threejsscene.autostart ?? true)) {
                    throw new Error('Expected one auto-start Three.js scene');
                }
                entry = await projectFile(project, props.threejsscene.entryscript);
                if (!['.js', '.mjs'].includes(extname(entry))) throw new Error('Entry script must be an ES module');
                hostId = row.id;
            }
            const renderableCount = Number(!!object.mesh) + Number(!!object.light) + Number(!!object.camera);
            if (renderableCount > 1) throw new Error('More than one render component on an entity is unsupported');
            entities.push(object);
        } catch (error) {
            throw new Error(sceneFile + ' [' + row.id + '] ' + error.message, { cause: error });
        }
    }
    if (!entry || !cameraId) throw new Error(sceneFile + ' needs one Three.js entry and one enabled perspective camera');
    const simulation = serverSimulation ? undefined : projectSimulation(catalog, entities, sceneFile);
    return { entry, scene: { entities, images: Array.from(images.values(), image => image.url), cameraId, hostId, exposure, simulation } };
}

