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
    camera: [
        'enabled', 'perspective', 'fovy', 'orthographicsize', 'nearz', 'farz', 'exposure',
        'pixelperfect', 'pixelperfectpixelsperunit', 'pixelperfectreferencewidth',
        'pixelperfectreferenceheight', 'pixelperfectpixelsnap', 'pixelperfectexpand',
    ],
    sprite2d: ['texture', 'pixelsperunit', 'visible', 'lit', 'linearfiltering', 'color', 'tint', 'flipx', 'flipy', 'pivot', 'uvrect', 'size'],
    rendersorting: ['orderinlayer', 'sortinglayer', 'sortbyy', 'sortaxisoffset'],
    tilemaplayerref: ['tilemap', 'layerid', 'visible', 'opacity'],
    gamelogicgraph: ['graph', 'runonstart', 'runonupdate', 'entryfunction'],
    uidocument: ['layout', 'style', 'sortorder', 'rendermode', 'renderspace', 'enabled'],
    netidentity: ['netid', 'authority', 'alwaysrelevant', 'relevanceradius', 'ownerpeerid'],
    replicatedtransform: ['interpolationspeed', 'positionthreshold', 'rotationthreshold', 'syncscale', 'syncposition', 'syncrotation'],
    threejsscene: [
        'entryscript', 'autostart', 'pathtracingenabled', 'usenativepathtracer',
        'pathtracingmaxbounces', 'pathtracingsamplesperpixel', 'pathtracingaccumulate', 'pathtracingexposure',
        'pathtracingskyintensity', 'pathtracingdenoise', 'pathtracingdenoisestrength', 'pathtracingdenoiseiterations',
    ],
    postprocessvolume: [
        'weight', 'priority', 'volumelayers', 'look', 'isglobal', 'shape', 'blenddistance',
        'extents', 'radius', 'halfheight', 'enabled',
    ],
    pathtracingeffect: [
        'enabled', 'maxbounces', 'samplesperpixel', 'accumulate', 'denoise', 'denoisestrength',
        'denoiseiterations', 'skyintensity', 'radianceclamp', 'adaptiveresolution',
        'interactiveresolutionscale', 'internalresolutionscale', 'temporalupscale', 'radiancecache',
        'restirgi', 'checkerboardtracing', 'hybridgbufferprimary', 'wavefrontsorting', 'rasteralbedoreuse',
    ],
    shallowwater: [
        'shape', 'halfextents', 'gridresolution', 'edgefeather',
        'wavespeed', 'swellamplitude', 'foamdecay',
        'transparency', 'absorption', 'reflections', 'fresnel', 'waves', 'refraction',
        'caustics', 'fineripples', 'sunlight', 'foam', 'spray',
        'absorptioncoefficients', 'hazedark', 'hazelight', 'openingblue',
        'planarreflections', 'planarreflectionscale',
        'autosplashphysicsbodies', 'interactionheightband', 'bodyradius', 'ambientsplashinterval',
    ],
};
// These serialized options are inert in the portable rendering subset. Active
// Lucia-specific options deliberately fail validation instead of disappearing.
const inactiveFields = {
    camera: new Set([
        'customaspectwidth', 'customaspectheight', 'manualexposureev',
        'aperture', 'focusdistance', 'focusdebugalpha', 'aperturebladecount', 'apertureroundness',
        'aperturerotation', 'sensorpreset', 'sensorheightmm', 'shuttertime', 'iso', 'autoexposureminev',
        'autoexposuremaxev', 'autoexposurespeedup', 'autoexposurespeeddown', 'autoexposuremeter',
        'autoexposurecompensationcurve', 'includeuiinpostprocessing', 'volumelayers',
    ]),
    light: new Set([
        'fogcontribution', 'fogdensityboost', 'foganisotropy', 'fogoriginfade', 'colortemperature',
    ]),
};
const defaultOnly = {
    ...simulationDefaults,
    camera: {
        visiblelayers: 'all', postprocessprofileid: 0, msaasamples: 0, antialiasing: 0, renderscale: 0,
        aspectpreset: 0, worlddrawingpaused: false, exposurecontrol: 0,
        exposurecompensation: 0, focusdebugmode: 0, anamorphicsqueeze: 1,
    },
    light: { falloff: 0, decay: 2, cascadecount: 4, shadowresolutiontier: 0, shadowangulardiameter: 0.53, usecolortemperature: false },
    meshrenderer: { meshnamehash: 0, renderlayers: [0], motionvectors: true },
    threejsscene: {
        usesharedscene: true, resolutionscale: 1, threeroot: '', weblibraryroot: '',
    },
};

function supportedField(component, key, value) {
    if (fields[component].includes(key) || inactiveFields[component]?.has(key)) return true;
    const defaults = defaultOnly[component];
    if (!defaults || !Object.hasOwn(defaults, key)) return false;
    const expected = defaults[key];
    if (expected instanceof Set) return expected.has(value);
    if (typeof expected === 'number') return typeof value === 'number' && Math.abs(value - expected) < 0.00001;
    if (Array.isArray(expected)) return JSON.stringify(value) === JSON.stringify(expected);
    return value === expected;
}

const primitives = new Set(['Cube', 'Sphere']);
const lightTypes = new Map([[0, 'Directional'], [1, 'Point'], [2, 'Spot'], [3, 'Ambient']]);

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
const imageFormats = new Map([['.png', 'png'], ['.jpg', 'jpeg'], ['.jpeg', 'jpeg'], ['.webp', 'webp']]);
const audioFormats = new Map([['.wav', 'audio/wav'], ['.mp3', 'audio/mpeg'], ['.ogg', 'audio/ogg']]);

function extractAssetPath(ref, label) {
    if (typeof ref === 'string' && ref.length > 0) return ref;
    if (ref && typeof ref === 'object' && typeof ref.path === 'string' && ref.path.length > 0 && !ref.guid) {
        return ref.path;
    }
    throw new Error(label + ' needs a path-only asset reference');
}

async function inlineImage(assetRoot, assetPath, images) {
    const source = await projectFile(assetRoot, assetPath);
    const type = imageFormats.get(extname(source).toLowerCase());
    if (!type) throw new Error('Expected PNG, JPEG, or WebP image: ' + assetPath);
    if (!images.has(source)) {
        const bytes = await readFile(source);
        images.set(source, { index: images.size, url: 'data:image/' + type + ';base64,' + bytes.toString('base64') });
    }
    return images.get(source).index;
}

async function inlineAudio(assetRoot, assetPath, audio) {
    const normalized = assetPath.replace(/\\/g, '/').replace(/^\.\//, '');
    if (audio.has(normalized)) return normalized;
    const source = await projectFile(assetRoot, normalized);
    const mime = audioFormats.get(extname(source).toLowerCase());
    if (!mime) throw new Error('Expected WAV, MP3, or OGG audio: ' + assetPath);
    const bytes = await readFile(source);
    audio.set(normalized, 'data:' + mime + ';base64,' + bytes.toString('base64'));
    return normalized;
}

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
        Object.keys(mat.properties ?? {}).some(key => ![
            'baseColor', 'roughness', 'metallic', 'alphaCutoff', 'opacity',
            'emissiveColor', 'emissiveIntensity', 'transmission', 'ior',
        ].includes(key))) {
        throw new Error('Expected opaque or masked Standard PBR with at most an albedo map: ' + relative(project, materialFile));
    }
    const result = {
        color: tuple(mat.properties?.baseColor ?? [0.8, 0.8, 0.8, 1], 4, 0, 1).slice(0, 3),
        roughness: number(mat.properties?.roughness ?? 0.5, 0, 1),
        metalness: number(mat.properties?.metallic ?? 0, 0, 1),
        doubleSided: flag(mat.doubleSided ?? false),
        albedo: await projectAlbedo(assetRoot, mat.textures?.albedoMap, images),
        alphaTest: mat.alphaMode === 'Mask' ? number(mat.properties?.alphaCutoff ?? 0.5, 0, 1) : 0,
        opacity: mat.alphaMode === 'Mask' ? (mat.properties?.baseColor?.[3] ?? 1) : 1,
    };
    if (mat.properties?.emissiveColor !== undefined) {
        result.emissive = tuple(mat.properties.emissiveColor, 4, 0).slice(0, 3);
    }
    if (mat.properties?.emissiveIntensity !== undefined) {
        result.emissiveIntensity = number(mat.properties.emissiveIntensity, 0);
    }
    if (mat.properties?.transmission !== undefined) {
        result.transmission = number(mat.properties.transmission, 0, 1);
    }
    if (mat.properties?.ior !== undefined) {
        result.ior = number(mat.properties.ior, 1.01, 4);
    }
    return result;
}

export async function projectScene(catalog, project, assetRoot, sceneFile, serverSimulation) {
    const entities = [];
    const images = new Map();
    const audio = new Map();
    const fonts = new Map();
    let entry;
    let hostId;
    let cameraId;
    let exposure = 1;
    let hasGameLogic = false;
    let bestPt = null;
    let bestPtPriority = -Infinity;
    let threeJsPt = null;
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
                        ...(type === 'Spot' ? {
                            innerAngle: number(light.innerangle ?? 0.35, 0, 1.56),
                            outerAngle: number(light.outerangle ?? 0.65, 0.01, 1.57),
                        } : {}),
                    };
                }
            }

            if (props.sprite2d) {
                const s = props.sprite2d;
                const texPath = extractAssetPath(s.texture, 'Sprite2D.Texture');
                object.sprite = {
                    image: await inlineImage(assetRoot, texPath, images),
                    pixelsPerUnit: number(s.pixelsperunit ?? 32, 0.001),
                    visible: flag(s.visible ?? true),
                    lit: flag(s.lit ?? false),
                    linearFiltering: flag(s.linearfiltering ?? false),
                    flipX: flag(s.flipx ?? false),
                    flipY: flag(s.flipy ?? false),
                };
            }

            if (props.rendersorting) {
                const rs = props.rendersorting;
                object.sorting = {
                    orderInLayer: number(rs.orderinlayer ?? 0),
                    sortByY: flag(rs.sortbyy ?? false),
                };
            }

            if (props.tilemaplayerref) {
                const ref = props.tilemaplayerref;
                const mapPath = extractAssetPath(ref.tilemap, 'TileMapLayerRef.TileMap');
                const mapFile = await projectFile(assetRoot, mapPath);
                const tm = JSON.parse(await readFile(mapFile, 'utf8'));
                const layerId = number(ref.layerid ?? 1);
                const layer = (tm.layers ?? []).find(candidate => candidate.id === layerId);
                if (!layer) throw new Error('TileMap layer ' + layerId + ' not found in ' + mapPath);
                const tilesetPath = extractAssetPath(layer.tileset ?? layer.tilesetPath, 'TileMap layer tileset');
                const tilesetFile = await projectFile(assetRoot, tilesetPath);
                const ts = JSON.parse(await readFile(tilesetFile, 'utf8'));
                const atlasPath = extractAssetPath(ts.atlasTexture ?? ts.atlasTexturePath, 'TileSet atlasTexture');
                object.tileMap = {
                    cellWidth: number(tm.cellWidth ?? 1, 0.001),
                    cellHeight: number(tm.cellHeight ?? 1, 0.001),
                    visible: flag(ref.visible ?? true),
                    opacity: number(ref.opacity ?? 1, 0, 1),
                    layerId,
                    tileWidthPx: number(ts.tileWidthPx ?? 32, 1),
                    tileHeightPx: number(ts.tileHeightPx ?? 32, 1),
                    columns: number(ts.columns ?? 1, 1),
                    rows: number(ts.rows ?? 1, 1),
                    atlasImage: await inlineImage(assetRoot, atlasPath, images),
                    chunks: layer.chunks ?? [],
                };
            }

            if (props.gamelogicgraph) {
                const g = props.gamelogicgraph;
                const graphPath = extractAssetPath(g.graph, 'GameLogicGraph.graph');
                const graphFile = await projectFile(assetRoot, graphPath);
                const model = JSON.parse(await readFile(graphFile, 'utf8'));
                const scanAudio = async (graphModel, depth = 0) => {
                    if (!graphModel || depth > 8) return;
                    for (const node of graphModel.nodes ?? []) {
                        if (node.typeId === 'PlaySound') {
                            const clip = node.parameters?.clipGuid;
                            if (typeof clip === 'string' && clip.length > 0) {
                                const ext = extname(clip).toLowerCase();
                                if (audioFormats.has(ext)) {
                                    await inlineAudio(assetRoot, clip, audio);
                                }
                            }
                        } else if (node.typeId === 'Group' && typeof node.extensions?.subgraph === 'string') {
                            try {
                                await scanAudio(JSON.parse(node.extensions.subgraph), depth + 1);
                            } catch {}
                        }
                    }
                };
                await scanAudio(model, 0);
                object.gameLogic = {
                    path: graphPath,
                    runOnStart: flag(g.runonstart ?? true),
                    runOnUpdate: flag(g.runonupdate ?? true),
                    model,
                };
                hasGameLogic = true;
            }

            if (props.uidocument && flag(props.uidocument.enabled ?? true)) {
                const u = props.uidocument;
                const layoutPath = extractAssetPath(u.layout, 'UIDocument.Layout');
                const layoutFile = await projectFile(assetRoot, layoutPath);
                const layout = await readFile(layoutFile, 'utf8');
                let style = '';
                if (u.style != null && u.style !== '') {
                    const stylePath = extractAssetPath(u.style, 'UIDocument.Style');
                    const styleFile = await projectFile(assetRoot, stylePath);
                    style = await readFile(styleFile, 'utf8');
                    // Inline relative url(...) images referenced in UI stylesheets.
                    const urlMatches = [...style.matchAll(/url\(\s*(['"]?)([^'")]+)\1\s*\)/g)];
                    for (const m of urlMatches) {
                        const rawRef = m[2].trim();
                        if (!rawRef || /^data:|^https?:|^editor:/i.test(rawRef)) continue;
                        const ext = extname(rawRef).toLowerCase();
                        if (!imageFormats.has(ext)) continue;
                        try {
                            const idx = await inlineImage(assetRoot, rawRef, images);
                            const imgEntry = [...images.values()][idx];
                            if (imgEntry) style = style.replaceAll(m[0], `url("${imgEntry.url}")`);
                        } catch {}
                    }
                    // Inline project TrueType fonts so custom pixel fonts load offline.
                    const fontDir = resolve(assetRoot, 'Fonts');
                    try {
                        for (const entryName of await readdir(fontDir)) {
                            if (extname(entryName).toLowerCase() !== '.ttf') continue;
                            const family = entryName.replace(/\.ttf$/i, '').split(/[-_]/)[0];
                            if (!family || fonts.has(family)) continue;
                            const fontBytes = await readFile(resolve(fontDir, entryName));
                            fonts.set(family, {
                                family,
                                url: 'data:font/ttf;base64,' + fontBytes.toString('base64'),
                            });
                        }
                    } catch {}
                }
                object.uiDocument = {
                    layout,
                    style,
                    sortOrder: number(u.sortorder ?? 0),
                };
            }

            if (props.netidentity) {
                const n = props.netidentity;
                object.netIdentity = {
                    netId: number(n.netid ?? 0),
                    authority: n.authority ?? 0,
                    alwaysRelevant: flag(n.alwaysrelevant ?? false),
                };
            }

            if (props.camera && flag(props.camera.enabled ?? true)) {
                if (cameraId !== undefined) {
                    throw new Error('Expected exactly one enabled camera');
                }
                const c = props.camera;
                const perspective = flag(c.perspective ?? true);
                const refW = number(c.pixelperfectreferencewidth ?? 0, 0);
                const refH = number(c.pixelperfectreferenceheight ?? 0, 0);
                const ppu = number(c.pixelperfectpixelsperunit ?? 32, 1);
                const isPixelPerfect = flag(c.pixelperfect ?? false);
                object.camera = perspective
                    ? {
                        perspective: true,
                        fov: number(c.fovy ?? 60, 1, 179),
                        near: number(c.nearz ?? 0.01, 0.0001),
                        far: number(c.farz ?? 1000, 0.0001),
                    }
                    : {
                        perspective: false,
                        orthographicSize: number(c.orthographicsize ?? 5, 0.001),
                        near: number(c.nearz ?? 0.1, 0.0001),
                        far: number(c.farz ?? 1000, 0.0001),
                        ...(refW > 0 && refH > 0 ? { referenceWidth: refW, referenceHeight: refH } : {}),
                        ...(isPixelPerfect ? { pixelPerfect: true, pixelsPerUnit: ppu } : {}),
                    };
                if (object.camera.far <= object.camera.near) throw new Error('Camera far plane must exceed near plane');
                cameraId = row.id;
                // Translate Lucia's fixed exposure into a multiplier relative to its default daylight exposure.
                if (c.exposure !== undefined) exposure = number(c.exposure, 0) * 2 ** 15.4 / 203;
            }

            if (props.shallowwater) {
                const s = props.shallowwater;
                const readRgb = (val, fallback) => (val === undefined ? fallback : tuple(val, 4).slice(0, 3));
                object.shallowWater = {
                    shape: number(s.shape ?? 0),
                    halfExtents: s.halfextents === undefined ? [4.5, 4.5] : tuple(s.halfextents, 2),
                    gridResolution: number(s.gridresolution ?? 257, 65, 481),
                    edgeFeather: number(s.edgefeather ?? 0.04, 0, 0.5),
                    layers: {
                        transparency: number(s.transparency ?? 1, 0, 1),
                        absorption: number(s.absorption ?? 1, 0, 1),
                        reflections: number(s.reflections ?? 1, 0, 1),
                        fresnel: number(s.fresnel ?? 1, 0, 1),
                        waves: number(s.waves ?? 1, 0, 1),
                        refraction: number(s.refraction ?? 1, 0, 1),
                        caustics: number(s.caustics ?? 1, 0, 1),
                        fineRipples: number(s.fineripples ?? 1, 0, 1),
                        sunlight: number(s.sunlight ?? 1, 0, 1),
                        foam: number(s.foam ?? 1, 0, 1),
                        spray: number(s.spray ?? 1, 0, 1),
                    },
                    absorptionCoefficients: readRgb(s.absorptioncoefficients, [2.96, 1.1, 0.84]),
                    hazeDark: readRgb(s.hazedark, [0.002, 0.048, 0.056]),
                    hazeLight: readRgb(s.hazelight, [0.006, 0.137, 0.146]),
                    openingBlue: readRgb(s.openingblue, [0.00273, 0.21223, 0.42327]),
                    autoSplashPhysicsBodies: flag(s.autosplashphysicsbodies ?? true),
                    interactionHeightBand: number(s.interactionheightband ?? 1.25, 0.1, 5),
                    bodyRadius: number(s.bodyradius ?? 0.245, 0.05, 2),
                    ambientSplashInterval: number(s.ambientsplashinterval ?? 0, 0, 10),
                };
            }

            if (props.pathtracingeffect && flag(props.pathtracingeffect.enabled ?? false)) {
                const pt = props.pathtracingeffect;
                const vol = props.postprocessvolume;
                const volEnabled = vol ? flag(vol.enabled ?? true) : true;
                const volGlobal = vol ? flag(vol.isglobal ?? true) : true;
                const volPriority = vol ? number(vol.priority ?? 0) : 0;
                if (volEnabled && volGlobal && volPriority >= bestPtPriority) {
                    bestPtPriority = volPriority;
                    bestPt = {
                        enabled: true,
                        maxBounces: Math.round(number(pt.maxbounces ?? 4, 1, 12)),
                        samplesPerPixel: Math.round(number(pt.samplesperpixel ?? 1, 1, 16)),
                        accumulate: flag(pt.accumulate ?? true),
                        denoise: flag(pt.denoise ?? true),
                        denoiseStrength: number(pt.denoisestrength ?? 1.0, 0, 2),
                        denoiseIterations: Math.round(number(pt.denoiseiterations ?? 3, 1, 5)),
                        skyIntensity: number(pt.skyintensity ?? 1.0, 0.05, 16),
                        radianceClamp: number(pt.radianceclamp ?? 32.0, 1, 256),
                        hybridGBufferPrimary: flag(pt.hybridgbufferprimary ?? true),
                    };
                }
            }

            if (props.threejsscene) {
                if (entry !== undefined || !flag(props.threejsscene.autostart ?? true)) {
                    throw new Error('Expected one auto-start Three.js scene');
                }
                entry = await projectFile(project, props.threejsscene.entryscript);
                if (!['.js', '.mjs'].includes(extname(entry))) throw new Error('Entry script must be an ES module');
                hostId = row.id;
                if (flag(props.threejsscene.pathtracingenabled ?? false)) {
                    const tjs = props.threejsscene;
                    threeJsPt = {
                        enabled: true,
                        maxBounces: Math.round(number(tjs.pathtracingmaxbounces ?? 4, 1, 12)),
                        samplesPerPixel: Math.round(number(tjs.pathtracingsamplesperpixel ?? 1, 1, 16)),
                        accumulate: flag(tjs.pathtracingaccumulate ?? true),
                        denoise: flag(tjs.pathtracingdenoise ?? true),
                        denoiseStrength: number(tjs.pathtracingdenoisestrength ?? 1.0, 0, 2),
                        denoiseIterations: Math.round(number(tjs.pathtracingdenoiseiterations ?? 3, 1, 5)),
                        skyIntensity: number(tjs.pathtracingskyintensity ?? 1.0, 0.05, 16),
                        radianceClamp: 32,
                        exposure: number(tjs.pathtracingexposure ?? exposure, 0.05, 32),
                    };
                }
            }
            const renderableCount = Number(!!object.mesh) + Number(!!object.light) + Number(!!object.camera) +
                Number(!!object.sprite) + Number(!!object.tileMap) + Number(!!object.shallowWater);
            if (renderableCount > 1) throw new Error('More than one render component on an entity is unsupported');
            entities.push(object);
        } catch (error) {
            throw new Error(sceneFile + ' [' + row.id + '] ' + error.message, { cause: error });
        }
    }
    if (!cameraId) throw new Error(sceneFile + ' needs one enabled camera');
    if (!entry && !hasGameLogic && !entities.some(e => e.shallowWater)) throw new Error(sceneFile + ' needs one Three.js entry or GameLogicGraph');
    const simulation = serverSimulation ? undefined : projectSimulation(catalog, entities, sceneFile);
    const pathTracing = bestPt ?? threeJsPt;
    return {
        entry,
        scene: {
            entities,
            images: Array.from(images.values(), image => image.url),
            audio: Object.fromEntries(audio),
            fonts: Array.from(fonts.values()),
            cameraId,
            hostId,
            exposure,
            simulation,
            ...(pathTracing ? { pathTracing } : {}),
        },
    };
}

