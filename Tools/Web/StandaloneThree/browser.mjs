import * as THREE from 'three';
import { startGame } from 'lucia:game';
import data from 'lucia:scene';
import createPhysics from 'lucia:local-physics';
import createNavigation from 'lucia:local-navigation';
import { createLuciaShallowWater } from 'lucia:local-shallow-water';
import { createLuciaPathTracedRenderer } from 'lucia:local-path-tracer';
import { setAuthoredTransform } from './scene-values.mjs';

const images = [];
const albedoMaps = new Map();

function albedoMap(slot) {
    if (!slot) return null;
    const key = [slot.image, ...slot.uvMatrix].join(',');
    if (!albedoMaps.has(key)) {
        const texture = new THREE.Texture(images[slot.image]);
        texture.colorSpace = THREE.SRGBColorSpace;
        texture.wrapS = texture.wrapT = THREE.RepeatWrapping;
        texture.matrixAutoUpdate = false;
        texture.matrix.set(...slot.uvMatrix, 0, 0, 1);
        texture.needsUpdate = true;
        albedoMaps.set(key, texture);
    }
    return albedoMaps.get(key);
}

function createMesh(spec) {
    const { primitive, material, castsShadows, receivesShadows } = spec;
    let geometry;
    switch (primitive) {
    case 'Cube': geometry = new THREE.BoxGeometry(); break;
    case 'Sphere': geometry = new THREE.SphereGeometry(0.5, 32, 24); break;
    default: throw new Error('Unsupported primitive: ' + primitive);
    }
    const matOpts = {
        color: new THREE.Color(...material.color),
        map: albedoMap(material.albedo),
        alphaTest: material.alphaTest ?? 0,
        opacity: material.opacity ?? 1,
        roughness: material.roughness,
        metalness: material.metalness,
        side: material.doubleSided ? THREE.DoubleSide : THREE.FrontSide,
    };
    if (material.emissive) matOpts.emissive = new THREE.Color(...material.emissive);
    if (material.emissiveIntensity !== undefined) matOpts.emissiveIntensity = material.emissiveIntensity;
    let threeMat;
    if ((material.transmission ?? 0) > 0) {
        threeMat = new THREE.MeshPhysicalMaterial({
            ...matOpts,
            transmission: material.transmission,
            ior: material.ior ?? 1.5,
        });
    } else {
        threeMat = new THREE.MeshStandardMaterial(matOpts);
    }
    const mesh = new THREE.Mesh(geometry, threeMat);
    mesh.castShadow = castsShadows;
    mesh.receiveShadow = receivesShadows;
    return mesh;
}

function createLight(spec) {
    const color = new THREE.Color(...spec.color);
    switch (spec.type) {
    case 'Ambient': return new THREE.AmbientLight(color, spec.intensity);
    case 'Point': return new THREE.PointLight(color, spec.intensity, spec.range);
    case 'Spot': {
        const angle = spec.outerAngle ?? 0.65;
        const inner = Math.min(angle, spec.innerAngle ?? angle * 0.6);
        const penumbra = angle > 0.001 ? Math.max(0, Math.min(1, 1 - inner / angle)) : 0;
        const light = new THREE.SpotLight(color, spec.intensity, spec.range, angle, penumbra);
        light.target.position.set(0, 0, -1);
        light.add(light.target);
        return light;
    }
    case 'Directional': {
        const light = new THREE.DirectionalLight(color, spec.intensity);
        light.target.position.set(0, 0, -1);
        light.add(light.target);
        Object.assign(light.shadow.camera, { left: -12, right: 12, top: 12, bottom: -12, near: 0.1, far: 60 });
        light.shadow.camera.updateProjectionMatrix();
        light.shadow.mapSize.set(1024, 1024);
        return light;
    }
    default: throw new Error('Unsupported light: ' + spec.type);
    }
}

function createSprite2D(spec, sorting) {
    const img = images[spec.image];
    const width = img.width / spec.pixelsPerUnit;
    const height = img.height / spec.pixelsPerUnit;
    const texture = new THREE.Texture(img);
    texture.colorSpace = THREE.SRGBColorSpace;
    if (!spec.linearFiltering) {
        texture.magFilter = THREE.NearestFilter;
        texture.minFilter = THREE.NearestFilter;
        texture.generateMipmaps = false;
    }
    texture.needsUpdate = true;
    const mesh = new THREE.Mesh(
        new THREE.PlaneGeometry(width, height),
        new THREE.MeshBasicMaterial({
            map: texture,
            transparent: true,
            alphaTest: 0.01,
            side: THREE.DoubleSide,
            toneMapped: false,
            depthWrite: false,
        }),
    );
    if (spec.flipX) mesh.scale.x = -1;
    if (spec.flipY) mesh.scale.y = -1;
    mesh.visible = spec.visible;
    mesh.renderOrder = (sorting?.orderInLayer ?? 0) * 100;
    return mesh;
}

function createTileMap(spec, sorting) {
    const atlas = images[spec.atlasImage];
    const { tileWidthPx, tileHeightPx, columns, cellWidth, cellHeight, chunks } = spec;
    let minX = Infinity, minY = Infinity, maxX = -Infinity, maxY = -Infinity;
    const cells = [];
    for (const chunk of chunks) {
        const cx = chunk.x ?? 0;
        const cy = chunk.y ?? 0;
        const rows = chunk.rows ?? [];
        for (let localY = 0; localY < rows.length; ++localY) {
            const parts = String(rows[localY]).split(',');
            for (let localX = 0; localX < parts.length; ++localX) {
                const tileId = Number.parseInt(parts[localX], 10);
                if (!tileId || tileId <= 0) continue;
                const wx = cx * 32 + localX;
                const wy = cy * 32 + localY;
                if (wx < minX) minX = wx;
                if (wy < minY) minY = wy;
                if (wx > maxX) maxX = wx;
                if (wy > maxY) maxY = wy;
                cells.push({ wx, wy, tileId });
            }
        }
    }
    if (cells.length === 0) return new THREE.Group();
    const widthCells = maxX - minX + 1;
    const heightCells = maxY - minY + 1;
    const canvas = document.createElement('canvas');
    canvas.width = widthCells * tileWidthPx;
    canvas.height = heightCells * tileHeightPx;
    const ctx = canvas.getContext('2d');
    ctx.imageSmoothingEnabled = false;
    for (const cell of cells) {
        const index = cell.tileId - 1;
        const col = index % columns;
        const row = Math.floor(index / columns);
        const dstX = (cell.wx - minX) * tileWidthPx;
        const dstY = (maxY - cell.wy) * tileHeightPx;
        ctx.drawImage(atlas, col * tileWidthPx, row * tileHeightPx, tileWidthPx, tileHeightPx, dstX, dstY, tileWidthPx, tileHeightPx);
    }
    const texture = new THREE.CanvasTexture(canvas);
    texture.colorSpace = THREE.SRGBColorSpace;
    texture.magFilter = THREE.NearestFilter;
    texture.minFilter = THREE.NearestFilter;
    texture.generateMipmaps = false;
    texture.needsUpdate = true;
    const geometry = new THREE.PlaneGeometry(widthCells * cellWidth, heightCells * cellHeight);
    geometry.translate((minX + widthCells * 0.5) * cellWidth, (minY + heightCells * 0.5) * cellHeight, 0);
    const mesh = new THREE.Mesh(geometry, new THREE.MeshBasicMaterial({
        map: texture,
        transparent: true,
        opacity: spec.opacity ?? 1,
        side: THREE.DoubleSide,
        toneMapped: false,
        depthWrite: false,
    }));
    mesh.visible = spec.visible;
    mesh.renderOrder = (sorting?.orderInLayer ?? 0) * 100;
    return mesh;
}

function createEntity(row) {
    let object;
    if (row.mesh) object = createMesh(row.mesh);
    else if (row.sprite) object = createSprite2D(row.sprite, row.sorting);
    else if (row.tileMap) object = createTileMap(row.tileMap, row.sorting);
    else if (row.camera) {
        if (row.camera.perspective === false) {
            const halfH = row.camera.orthographicSize;
            object = new THREE.OrthographicCamera(-halfH, halfH, halfH, -halfH, row.camera.near, row.camera.far);
            object.userData.orthographicSize = halfH;
            if (row.camera.referenceWidth > 0 && row.camera.referenceHeight > 0) {
                object.userData.referenceAspect = row.camera.referenceWidth / row.camera.referenceHeight;
            }
        } else {
            object = new THREE.PerspectiveCamera(row.camera.fov, 1, row.camera.near, row.camera.far);
        }
    } else if (row.light) {
        object = createLight(row.light);
        object.castShadow = row.light.castsShadows;
    } else object = new THREE.Group();
    object.name = row.name;
    object.userData.luciaId = row.id;
    setAuthoredTransform(object, row);
    return object;
}

async function startSimulation(entities) {
    const physics = await createPhysics?.(data.simulation.physics, data.entities, entities);
    try {
        const navigation = await createNavigation?.(data.simulation.navigation, data.entities, entities);
        if (!physics && !navigation) return null;
        const { step = 1 / 60, maxSteps = 4 } = data.simulation.physics ?? {};
        let remainder = 0;
        return {
            setDestination: (id, point) => navigation?.setDestination(id, point) ?? false,
            advance(seconds) {
                remainder = Math.min(remainder + Math.max(0, seconds), step * maxSteps);
                for (let count = 0; count < maxSteps && remainder + 1e-10 >= step; ++count) {
                    physics?.step(step);
                    navigation?.step(step);
                    remainder = Math.max(0, remainder - step);
                }
            },
            dispose() {
                navigation?.dispose();
                physics?.dispose();
            },
        };
    } catch (error) {
        physics?.dispose();
        throw error;
    }
}

function useSimulationLoop(renderer, simulation, drawDefault) {
    const setAnimationLoop = renderer.setAnimationLoop.bind(renderer);
    let configured = false;
    renderer.setAnimationLoop = draw => {
        configured = true;
        let previous;
        return setAnimationLoop(draw ? (time, frame) => {
            if (previous !== undefined) simulation.advance((time - previous) / 1000);
            previous = time;
            draw(time, frame);
        } : null);
    };
    return () => {
        if (!configured) renderer.setAnimationLoop(drawDefault);
    };
}

async function start() {
    const loader = new THREE.ImageLoader();
    await Promise.all(data.images.map(async (url, index) => {
        images[index] = await loader.loadAsync(url);
    }));
    const scene = new THREE.Scene();
    const entities = new Map(data.entities.map(row => [row.id, createEntity(row)]));
    for (const row of [...data.entities].sort((a, b) => a.order - b.order)) {
        const parent = row.parent === null ? scene : entities.get(row.parent);
        if (!parent) throw new Error('Missing parent for ' + row.id);
        parent.add(entities.get(row.id));
    }
    const camera = entities.get(data.cameraId);
    const host = entities.get(data.hostId);
    const canvas = document.querySelector('canvas');
    const usePathTracer = Boolean(data.pathTracing?.enabled && typeof createLuciaPathTracedRenderer === 'function');
    const renderer = usePathTracer
        ? createLuciaPathTracedRenderer({ canvas, pathTracing: data.pathTracing, exposure: data.exposure })
        : new THREE.WebGLRenderer({ canvas, antialias: true });
    renderer.toneMapping = THREE.ACESFilmicToneMapping;
    renderer.toneMappingExposure = data.exposure;
    renderer.shadowMap.enabled = true;
    renderer.shadowMap.type = THREE.PCFShadowMap;
    const shallowWaters = [];
    if (typeof createLuciaShallowWater === 'function') {
        for (const row of data.entities) {
            if (!row.shallowWater) continue;
            const sw = row.shallowWater;
            const pos = row.position ?? [0, 0, 0];
            const scale = row.scale ?? [1, 1, 1];
            const water = createLuciaShallowWater({
                scene,
                renderer,
                position: pos,
                halfExtents: [Math.abs(sw.halfExtents[0] * scale[0]), Math.abs(sw.halfExtents[1] * scale[2])],
                shape: sw.shape === 1 ? 'rectangle' : 'ellipse',
                edgeFeather: sw.edgeFeather,
                layers: sw.layers,
                absorptionCoefficients: sw.absorptionCoefficients,
                hazeDark: sw.hazeDark,
                hazeLight: sw.hazeLight,
                openingBlue: sw.openingBlue,
                autoInteractBodies: sw.autoSplashPhysicsBodies,
                interactionHeightBand: sw.interactionHeightBand,
                bodyRadius: sw.bodyRadius,
                ambientSplashInterval: sw.ambientSplashInterval,
            });
            shallowWaters.push(water);
        }
    }
    const rawRender = renderer.render.bind(renderer);
    let swClock = 0;
    let swLastMs;
    const renderWithShallowWater = (targetScene, targetCamera) => {
        if (shallowWaters.length > 0 && targetScene === scene && renderer.getRenderTarget() === null) {
            const nowMs = performance.now();
            const dt = swLastMs === undefined ? 1 / 60 : Math.min(0.05, Math.max(0, (nowMs - swLastMs) / 1000));
            swLastMs = nowMs;
            swClock += dt;
            for (const water of shallowWaters) {
                water.step(dt);
                water.preRender(targetCamera, swClock);
            }
        }
        return rawRender(targetScene, targetCamera);
    };
    if (shallowWaters.length > 0) {
        renderer.render = renderWithShallowWater;
    }
    const resize = () => {
        if (!canvas.clientWidth || !canvas.clientHeight) return;
        renderer.setPixelRatio(Math.min(window.devicePixelRatio || 1, 2));
        renderer.setSize(canvas.clientWidth, canvas.clientHeight, false);
        for (const water of shallowWaters) {
            water.resize(canvas.clientWidth, canvas.clientHeight);
        }
        const aspect = canvas.clientWidth / canvas.clientHeight;
        if (camera.isOrthographicCamera) {
            const authoredHalfH = camera.userData.orthographicSize ?? 5;
            const refAspect = camera.userData.referenceAspect ?? 0;
            let halfH = authoredHalfH;
            let halfW = authoredHalfH * aspect;
            if (refAspect > 0) {
                const authoredHalfW = authoredHalfH * refAspect;
                if (aspect > refAspect) {
                    // Fill ultrawide/widescreen viewports edge-to-edge without black pillarboxes.
                    halfW = authoredHalfW;
                    halfH = Math.max(authoredHalfH * 0.72, halfW / aspect);
                } else if (aspect < refAspect * 0.82) {
                    // Keep the full horizontal battlefield visible on narrow portrait viewports.
                    halfW = authoredHalfW;
                    halfH = halfW / aspect;
                }
            }
            camera.left = -halfW;
            camera.right = halfW;
            camera.top = halfH;
            camera.bottom = -halfH;
        } else {
            camera.aspect = aspect;
        }
        camera.updateProjectionMatrix();
        renderer.render(scene, camera);
    };
    resize();
    const simulation = await startSimulation(entities);
    const startDefaultLoop = (simulation || shallowWaters.length > 0 || (usePathTracer && data.pathTracing.accumulate !== false))
        && useSimulationLoop(renderer, simulation ?? { advance() {}, dispose() {} }, () => renderer.render(scene, camera));
    try {
        await startGame({ scene, renderer, camera, entities, host, data,
            simulation: simulation && { setDestination: simulation.setDestination } });
        startDefaultLoop?.();
        if (simulation) window.addEventListener('pagehide', event => {
            if (event.persisted) return;
            renderer.setAnimationLoop(null);
            simulation.dispose();
        });
    } catch (error) {
        renderer.setAnimationLoop(null);
        simulation?.dispose();
        throw error;
    }
    window.addEventListener('resize', resize);
    renderer.render(scene, camera);
    document.body.dataset.gameState = 'ready';
}

start().catch(error => {
    document.body.dataset.gameState = 'error';
    const message = document.querySelector('output');
    message.textContent = error.message;
    message.hidden = false;
    console.error(error);
});
