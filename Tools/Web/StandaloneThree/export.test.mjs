import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { access, cp, mkdtemp, mkdir, readFile, readdir, realpath, rm, writeFile } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import test from 'node:test';
import { fileURLToPath } from 'node:url';
import { projectScene } from './project.mjs';

const cli = fileURLToPath(new URL('./export.mjs', import.meta.url));
const fixtures = fileURLToPath(new URL('../../../Tests/Assets/StandaloneThreeProject', import.meta.url));
const scene = 'Assets/Scenes/Mixed.scene';
const simulationFixtures = fileURLToPath(new URL('../../../Tests/Assets/StandaloneThreeSimulationProject', import.meta.url));
const simulationScene = 'Assets/Scenes/LocalSimulation.scene';
const networkFixtures = fileURLToPath(new URL('../../../Tests/Assets/ThreeJsNetworkProject', import.meta.url));
const networkScene = 'Assets/Scenes/SharedSession.scene';
const rtsTemplateFixtures = fileURLToPath(new URL('../../../Apps/Editor/ProjectTemplates/TopDownRTS2D', import.meta.url));
const rtsTemplateScene = 'Assets/Scenes/Main.scene';
const tool = process.env.LUCIA_SCENE_SUBSET_COOK;

async function withProject(testBody, { fixture = fixtures, sceneFile = scene } = {}) {
    const scratch = await mkdtemp(join(tmpdir(), 'lucia-standalone-test-'));
    const project = join(scratch, 'project');
    const output = join(scratch, 'export');
    try {
        await cp(fixture, project, { recursive: true });
        const runExport = (...options) => execFileSync(process.execPath, [
            cli, '--project', project, '--scene', sceneFile, '--output', output, '--scene-tool', tool, ...options,
        ], { stdio: 'pipe', encoding: 'utf8' });
        await testBody({ project, output, runExport, scenePath: join(project, sceneFile) });
    } finally {
        await rm(scratch, { recursive: true, force: true });
    }
}

async function appendScene(project, line) {
    const path = join(project, scene);
    await writeFile(path, await readFile(path, 'utf8') + line);
}

test('exports all authored objects and bundles transitive game modules', async () => {
    await withProject(async ({ output, runExport }) => {
        runExport();
        assert.deepEqual((await readdir(output)).sort(), ['THREE-LICENSE.txt', 'game.js', 'index.html']);
        const module = await readFile(join(output, 'game.js'), 'utf8');
        assert.match(module, /Lucia Cube/);
        assert.match(module, /Three\.js Coral Sphere/);
        assert.doesNotMatch(module, /JoltInterface|dtCrowd/);
        assert.doesNotMatch(module, /from ["']\.\/palette\.mjs["']/);
    });
});

test('refuses an incomplete PhysicsBody without publishing an output', async () => {
    await withProject(async ({ project, output, runExport }) => {
        await appendScene(project, 'PhysicsBody.motionType = 2\n');
        assert.throws(runExport, /\[game\] PhysicsBody requires PhysicsCollider and exactly one box or sphere shape/);
        await assert.rejects(access(output), { code: 'ENOENT' });
    });
});

test('refuses native script files and headers even without a script component', async () => {
    for (const filename of ['Tick.cs', 'Tick.h']) {
        await withProject(async ({ project, output, runExport }) => {
            await writeFile(join(project, 'Assets', filename), 'class Tick {}');
            assert.throws(runExport, /Cannot export native or linked project content/);
            await assert.rejects(access(output), { code: 'ENOENT' });
        });
    }
});

test('refuses a module without the portable game entry point', async () => {
    await withProject(async ({ project, output, runExport }) => {
        await writeFile(join(project, 'Assets', 'Scripts', 'game.mjs'), 'export const start = () => {};');
        assert.throws(runExport, /No matching export.*startGame/);
        await assert.rejects(access(output), { code: 'ENOENT' });
    });
});

test('does not replace an existing build', async () => {
    await withProject(async ({ output, runExport }) => {
        await mkdir(output);
        await writeFile(join(output, 'keep.txt'), 'existing');
        assert.throws(runExport, /EEXIST/);
        assert.deepEqual(await readdir(output), ['keep.txt']);
    });
});

test('exports editor camera fields and bare component defaults', async () => {
    await withProject(async ({ project, output, runExport }) => {
        const path = join(project, scene);
        const source = (await readFile(path, 'utf8')).replace('Camera.fovY = 44',
            'Camera.fovY = 44\nCamera.exposure = 0.0046949857\n' +
            'Camera.autoExposureCompensationCurve = -4.25,-2.5,0,0,1,1;0.5,0,0,0,1,1');
        await writeFile(path, source + '\n[entity id="default_light"]\nLight\n');
        runExport();
        const module = await readFile(join(output, 'game.js'), 'utf8');
        assert.match(module, /default_light/);
        assert.match(module, /exposure:1(?:[.,}])/);
    });
});

test('refuses a side-effect-only module rather than generating a broken page', async () => {
    await withProject(async ({ project, output, runExport }) => {
        await writeFile(join(project, 'Assets', 'Scripts', 'game.mjs'), 'console.log("not a portable entry");');
        assert.throws(runExport, /startGame/);
        await assert.rejects(access(output), { code: 'ENOENT' });
    });
});

test('refuses an unread entity line and a nonfinite property', async () => {
    for (const [line, reason] of [['no valid property syntax', /unread property/], ['Transform.scale = (NaN, 1, 1)', /nonfinite|Invalid numeric property/]]) {
        await withProject(async ({ project, output, runExport }) => {
            await appendScene(project, line + '\n');
            assert.throws(runExport, reason);
            await assert.rejects(access(output), { code: 'ENOENT' });
        });
    }
});

test('bundles local simulation and preserves independent navigation sources', async () => {
    await withProject(async ({ scenePath, output, runExport }) => {
        const original = await readFile(scenePath, 'utf8');
        // Keep the walkable mesh wider than its static collider. The agent starts outside the collider.
        const sceneWithSources = original.replace('BoxColliderShape.halfExtents = (0.5, 0.5, 0.5)',
            'BoxColliderShape.halfExtents = (0.25, 0.5, 0.25)\nNavigationSource.policy = 1')
            .replace('Transform.position = (-4, 0, 1.5)', 'Transform.position = (-6, 0, 1.5)')
            .replace('NavigationAgent.speed = 2.5', 'NavigationAgent.speed = 2.5\nNavigationAgent.surface = $surface');
        await writeFile(scenePath, sceneWithSources.replace('NavigationSource.policy = 1', 'NavigationSource.policy = 2'));
        assert.throws(runExport, /NavigationAgent walker starts outside the baked surface/);
        await assert.rejects(access(output), { code: 'ENOENT' });

        await writeFile(scenePath, sceneWithSources);
        runExport();
        assert.deepEqual((await readdir(output)).sort(), [
            'JOLT-LICENSE.txt', 'RECAST-LICENSE.txt', 'THREE-LICENSE.txt', 'game.js', 'index.html',
        ]);
        const bundle = await readFile(join(output, 'game.js'), 'utf8');
        assert.match(bundle, /Sphere Agent/);
        assert.doesNotMatch(bundle, /(?:import\s*\(\s*|from\s*)["']node:module/);
    }, { fixture: simulationFixtures, sceneFile: simulationScene });
});

test('exports editor-serialized NavigationSurface and NavigationSource enum strings', async () => {
    await withProject(async ({ scenePath, output, runExport }) => {
        const original = await readFile(scenePath, 'utf8');
        const base = original
            .replace('NavigationSurface.fitBounds = true',
                'NavigationSurface.Mode = Mesh\nNavigationSurface.GridType = Square\nNavigationSurface.fitBounds = true')
            .replace('BoxColliderShape.halfExtents = (0.5, 0.5, 0.5)',
                'BoxColliderShape.halfExtents = (0.25, 0.5, 0.25)\nNavigationSource.Policy = Include')
            .replace('Transform.position = (-4, 0, 1.5)', 'Transform.position = (-6, 0, 1.5)')
            .replace('NavigationAgent.speed = 2.5', 'NavigationAgent.speed = 2.5\nNavigationAgent.surface = $surface');

        await writeFile(scenePath, base.replace('NavigationSource.Policy = Include', 'NavigationSource.Policy = Exclude'));
        assert.throws(runExport, /NavigationAgent walker starts outside the baked surface/);
        await assert.rejects(access(output), { code: 'ENOENT' });

        await writeFile(scenePath, base.replace('NavigationSurface.Mode = Mesh', 'NavigationSurface.Mode = Grid'));
        assert.throws(runExport, /Unsupported property NavigationSurface\.mode/);
        await assert.rejects(access(output), { code: 'ENOENT' });

        await writeFile(scenePath, base.replace('NavigationSurface.GridType = Square', 'NavigationSurface.GridType = Hex'));
        assert.throws(runExport, /Unsupported property NavigationSurface\.gridtype/);
        await assert.rejects(access(output), { code: 'ENOENT' });

        await writeFile(scenePath, base.replace('NavigationSource.Policy = Include', 'NavigationSource.Policy = Unknown'));
        assert.throws(runExport, /Unsupported NavigationSource\.policy/);
        await assert.rejects(access(output), { code: 'ENOENT' });

        await writeFile(scenePath, base + '\n[entity id="auto_source"]\nName.value = "Auto Source"\nTransform.position = (0, 0, 0)\nNavigationSource.Policy = Auto\n');
        runExport();
        const bundle = await readFile(join(output, 'game.js'), 'utf8');
        assert.match(bundle, /Sphere Agent/);
    }, { fixture: simulationFixtures, sceneFile: simulationScene });
});

test('refuses an agent that references an entity without a NavigationSurface', async () => {
    await withProject(async ({ scenePath, output, runExport }) => {
        const source = await readFile(scenePath, 'utf8');
        await writeFile(scenePath, source.replace('NavigationAgent.speed = 2.5',
            'NavigationAgent.speed = 2.5\nNavigationAgent.surface = "wall"'));
        assert.throws(runExport, /\[walker\] needs the exported NavigationSurface/);
        await assert.rejects(access(output), { code: 'ENOENT' });
    }, { fixture: simulationFixtures, sceneFile: simulationScene });
});

test('exports server-simulated actors without a browser physics or navigation runtime', async () => {
    await withProject(async ({ project, output, runExport }) => {
        await writeFile(join(project, 'Assets', 'Host.cs'), 'class HostOnlyScript {}');
        runExport('--server-simulation');
        assert.deepEqual((await readdir(output)).sort(), ['THREE-LICENSE.txt', 'game.js', 'index.html']);
        const module = await readFile(join(output, 'game.js'), 'utf8');
        assert.match(module, /Lucia Cube/);
        assert.match(module, /Sphere Agent/);
        assert.match(module, /lucia-session/);
        assert.doesNotMatch(module, /JoltInterface|dtCrowd|HostOnlyScript/);
    }, { fixture: networkFixtures, sceneFile: networkScene });
});

test('server simulation still rejects an unsupported rendering component', async () => {
    await withProject(async ({ scenePath, runExport, output }) => {
        await writeFile(scenePath, await readFile(scenePath, 'utf8') + 'TextRenderer.text = "Unsupported"\n');
        assert.throws(() => runExport('--server-simulation'), /Unsupported component TextRenderer/);
        await assert.rejects(access(output), { code: 'ENOENT' });
    }, { fixture: networkFixtures, sceneFile: networkScene });
});

test('bundles a source-relative albedo map with its UV transform and mask', async () => {
    await withProject(async ({ project, output, runExport }) => {
        const file = join(project, 'Assets', 'Materials', 'Floor.material');
        const material = JSON.parse(await readFile(file, 'utf8'));
        const pixel = 'iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mNk+A8AAQUBAScY42YAAAAASUVORK5CYII=';
        await writeFile(join(project, 'Assets', 'leaf.png'), Buffer.from(pixel, 'base64'));
        material.textures.albedoMap = { path: 'leaf.png', tiling: [2, 3], offset: [0.2, 0.1] };
        material.alphaMode = 'Mask';
        material.properties.alphaCutoff = 0.43;
        material.properties.opacity = 1;
        await writeFile(file, JSON.stringify(material));
        runExport();
        const script = await readFile(join(output, 'game.js'), 'utf8');
        assert.ok(script.includes('data:image/png;base64,' + pixel));

        const root = await realpath(project);
        const catalog = join(root, 'catalog');
        execFileSync(tool, ['--scene', join(project, scene), '--output', catalog, '--properties']);
        const rows = JSON.parse(await readFile(join(catalog, 'catalog.json'), 'utf8'));
        const result = await projectScene(rows, root, join(root, 'Assets'), scene, false);
        const floor = result.scene.entities.find(row => row.id === 'floor').mesh.material;
        assert.equal(floor.alphaTest, 0.43);
        assert.deepEqual(floor.albedo.uvMatrix, [2, 0, 0.2, 0, 3, 0.1]);
    });
});

test('refuses albedo outside Assets before publishing', async () => {
    await withProject(async ({ project, output, runExport }) => {
        const file = join(project, 'Assets', 'Materials', 'Floor.material');
        const material = JSON.parse(await readFile(file, 'utf8'));
        material.textures.albedoMap = { path: '../outside.png' };
        await writeFile(join(project, 'outside.png'), 'outside');
        await writeFile(file, JSON.stringify(material));
        assert.throws(runExport, /outside the project|project-relative file path/);
        await assert.rejects(access(output), { code: 'ENOENT' });
    });
});

test('bundles lucia:allweather and ships ALLWEATHERJS-LICENSE.txt', async () => {
    await withProject(async ({ project, output, runExport }) => {
        const gamePath = join(project, 'Assets', 'Scripts', 'game.mjs');
        const original = await readFile(gamePath, 'utf8');
        await writeFile(
            gamePath,
            `import { createLuciaAllWeather } from 'lucia:allweather';\n` +
            `export function startGame(context) {\n` +
            `  globalThis.__aw = createLuciaAllWeather;\n` +
            `  return (${original.match(/export\s+function\s+startGame\s*\([^)]*\)\s*\{[\s\S]*\}/)?.[0] ? 'origStart' : '() => {}'})(context);\n` +
            `}\n` +
            original.replace(/export\s+function\s+startGame/, 'function origStart'),
        );
        runExport();
        assert.deepEqual((await readdir(output)).sort(), ['ALLWEATHERJS-LICENSE.txt', 'THREE-LICENSE.txt', 'game.js', 'index.html']);
        const script = await readFile(join(output, 'game.js'), 'utf8');
        assert.match(script, /awRainSkin/);
    });
});

test('bundles lucia:shallow-water and ships WATER-SHADER-LAB-LICENSE.txt', async () => {
    await withProject(async ({ project, output, runExport }) => {
        const gamePath = join(project, 'Assets', 'Scripts', 'game.mjs');
        const original = await readFile(gamePath, 'utf8');
        await writeFile(
            gamePath,
            `import { createLuciaShallowWater } from 'lucia:shallow-water';\n` +
            `export function startGame(context) {\n` +
            `  globalThis.__sw = createLuciaShallowWater;\n` +
            `  return (${original.match(/export\s+function\s+startGame\s*\([^)]*\)\s*\{[\s\S]*\}/)?.[0] ? 'origStart' : '() => {}'})(context);\n` +
            `}\n` +
            original.replace(/export\s+function\s+startGame/, 'function origStart'),
        );
        runExport();
        assert.deepEqual((await readdir(output)).sort(), ['THREE-LICENSE.txt', 'WATER-SHADER-LAB-LICENSE.txt', 'game.js', 'index.html']);
        const script = await readFile(join(output, 'game.js'), 'utf8');
        assert.match(script, /SWCaustic|caustic/);
    });
});

test('exports ShallowWater scene entity and ships WATER-SHADER-LAB-LICENSE.txt', async () => {
    await withProject(async ({ scenePath, output, runExport }) => {
        const original = await readFile(scenePath, 'utf8');
        await writeFile(
            scenePath,
            original +
            '\n[entity id="pond"]\n' +
            'Name.value = "Pond"\n' +
            'Transform.position = (0, 0, 0)\n' +
            'ShallowWater.Shape = 0\n' +
            'ShallowWater.HalfExtents = (4.5, 4.5)\n' +
            'ShallowWater.AutoSplashPhysicsBodies = true\n',
        );
        runExport();
        assert.deepEqual((await readdir(output)).sort(), ['THREE-LICENSE.txt', 'WATER-SHADER-LAB-LICENSE.txt', 'game.js', 'index.html']);
        const script = await readFile(join(output, 'game.js'), 'utf8');
        assert.match(script, /shallowWater:/);
        assert.match(script, /createLuciaShallowWater|caustic/);
    });
});

test('bundles lucia:optimize-three and ships OPTIMIZE-THREE-LICENSE.txt', async () => {
    await withProject(async ({ project, output, runExport }) => {
        const gamePath = join(project, 'Assets', 'Scripts', 'game.mjs');
        const original = await readFile(gamePath, 'utf8');
        await writeFile(
            gamePath,
            `import { attachLuciaOptimizeThree } from 'lucia:optimize-three';\n` +
            `export function startGame(context) {\n` +
            `  globalThis.__opt = attachLuciaOptimizeThree;\n` +
            `  return origStart(context);\n` +
            `}\n` +
            original.replace(/export\s+function\s+startGame/, 'function origStart'),
        );
        runExport();
        assert.deepEqual((await readdir(output)).sort(), ['OPTIMIZE-THREE-LICENSE.txt', 'THREE-LICENSE.txt', 'game.js', 'index.html']);
    });
});

test('exports TopDownRTS2D tilemap, sprites, game logic graphs, audio, and multiplayer', async () => {
    await withProject(async ({ output, runExport }) => {
        runExport();
        assert.deepEqual((await readdir(output)).sort(), ['THREE-LICENSE.txt', 'game.js', 'index.html']);
        const script = await readFile(join(output, 'game.js'), 'utf8');
        for (const expected of [
            'Battlefield',
            'Blue Knight',
            'Red Raider',
            'Gold Mine',
            'MoveToward',
            'GetGamepadAxis',
            'data:audio/wav;base64,',
            'OrthographicCamera',
            'lucia-session',
            'BroadcastChannel',
            'lucia-standalone-sync',
            'red_cmd',
            'RTSRedCommander.graph',
            'mp-panel',
            'btn-mp-host',
            'btn-mp-join',
            'btn-select-knight',
            'outcome-panel',
            'gold-label',
            'WasUIButtonClicked',
            'SetProgress',
        ]) {
            assert.ok(script.includes(expected), `Expected bundle to include ${expected}`);
        }
    }, { fixture: rtsTemplateFixtures, sceneFile: rtsTemplateScene });
});

test('exports ray tracing metadata and bundled path tracer when PostProcessVolume enables PathTracingEffect', async () => {
    await withProject(async ({ project, output, runExport, scenePath }) => {
        const sceneText = await readFile(scenePath, 'utf8');
        const rtEntities = `
[entity id="rt_volume"]
Name.value = "Global RT Volume"
PostProcessVolume.isGlobal = true
PostProcessVolume.priority = 10
PostProcessVolume.weight = 1.0
PathTracingEffect.enabled = true
PathTracingEffect.maxBounces = 5
PathTracingEffect.samplesPerPixel = 2
PathTracingEffect.accumulate = true
PathTracingEffect.denoise = true
PathTracingEffect.denoiseStrength = 0.75
PathTracingEffect.denoiseIterations = 3
PathTracingEffect.skyIntensity = 1.25
PathTracingEffect.radianceClamp = 40.0
`;
        await writeFile(scenePath, `${sceneText}\n${rtEntities}`);
        const hostMetaPath = join(project, 'host-meta.json');
        runExport('--host-meta', hostMetaPath);
        assert.deepEqual((await readdir(output)).sort(), ['THREE-LICENSE.txt', 'game.js', 'index.html']);

        const script = await readFile(join(output, 'game.js'), 'utf8');
        assert.match(script, /uBvh/);
        assert.match(script, /uMaxBounces/);
        assert.match(script, /__luciaGlSetPathTracing/);
        assert.match(script, /pathTracing:/);
        assert.match(script, /RT On/);
        assert.match(script, /RT Off/);

        const hostMeta = JSON.parse(await readFile(hostMetaPath, 'utf8'));
        assert.equal(hostMeta.pathTracing?.enabled, true);
        assert.equal(hostMeta.pathTracing?.maxBounces, 5);
        assert.equal(hostMeta.pathTracing?.samplesPerPixel, 2);
    });
});

test('bundles Shadeland from the package and ships its license', async () => {
    await withProject(async ({ project, output, runExport }) => {
        await writeFile(join(project, 'Assets', 'Scripts', 'game.mjs'), `
            import { createShadeland } from 'lucia:shadeland';
            export function startGame({ renderer }) {
                const island = createShadeland(renderer);
                renderer.setAnimationLoop(() => island.render(1 / 60));
            }`);
        runExport();
        assert.match(await readFile(join(output, 'game.js'), 'utf8'), /Shadeland needs WebGL/);
        const license = new URL('../../../Packages/shadeland/Licenses/LICENSE.txt', import.meta.url);
        assert.equal(await readFile(join(output, 'SHADELAND-LICENSE.txt'), 'utf8'), await readFile(license, 'utf8'));
    });
});
