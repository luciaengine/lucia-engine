import * as THREE from 'three';
import { startGame } from 'lucia:game';
import data from 'lucia:scene';
import createPhysics from 'lucia:local-physics';
import createNavigation from 'lucia:local-navigation';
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
    const mesh = new THREE.Mesh(geometry, new THREE.MeshStandardMaterial({
        color: new THREE.Color(...material.color),
        map: albedoMap(material.albedo),
        alphaTest: material.alphaTest ?? 0,
        opacity: material.opacity ?? 1,
        roughness: material.roughness,
        metalness: material.metalness,
        side: material.doubleSided ? THREE.DoubleSide : THREE.FrontSide,
    }));
    mesh.castShadow = castsShadows;
    mesh.receiveShadow = receivesShadows;
    return mesh;
}

function createLight(spec) {
    const color = new THREE.Color(...spec.color);
    switch (spec.type) {
    case 'Ambient': return new THREE.AmbientLight(color, spec.intensity);
    case 'Point': return new THREE.PointLight(color, spec.intensity, spec.range);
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

function createEntity(row) {
    let object;
    if (row.mesh) object = createMesh(row.mesh);
    else if (row.camera) object = new THREE.PerspectiveCamera(row.camera.fov, 1, row.camera.near, row.camera.far);
    else if (row.light) {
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
    const renderer = new THREE.WebGLRenderer({ canvas, antialias: true });
    renderer.toneMapping = THREE.ACESFilmicToneMapping;
    renderer.toneMappingExposure = data.exposure;
    renderer.shadowMap.enabled = true;
    renderer.shadowMap.type = THREE.PCFShadowMap;
    const resize = () => {
        if (!canvas.clientWidth || !canvas.clientHeight) return;
        renderer.setPixelRatio(Math.min(window.devicePixelRatio || 1, 2));
        renderer.setSize(canvas.clientWidth, canvas.clientHeight, false);
        camera.aspect = canvas.clientWidth / canvas.clientHeight;
        camera.updateProjectionMatrix();
        renderer.render(scene, camera);
    };
    resize();
    const simulation = await startSimulation(entities);
    const startDefaultLoop = simulation && useSimulationLoop(renderer, simulation, () => renderer.render(scene, camera));
    try {
        await startGame({ scene, renderer, camera, entities, host,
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
