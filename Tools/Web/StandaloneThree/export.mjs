import { execFile } from 'node:child_process';
import { existsSync } from 'node:fs';
import { mkdtemp, mkdir, readFile, realpath, rename, rm, stat, writeFile } from 'node:fs/promises';
import { createRequire } from 'node:module';
import { tmpdir } from 'node:os';
import { basename, dirname, isAbsolute, join, relative, resolve, sep } from 'node:path';
import { parseArgs, promisify } from 'node:util';
import { fileURLToPath } from 'node:url';
import { projectFile, projectScene, validateProjectContents } from './project.mjs';

const run = promisify(execFile);
const localPackage = new URL('./node_modules/three/package.json', import.meta.url);
const packagesRoot = new URL(existsSync(localPackage)
    ? (process.platform === 'darwin' ? '../../../MacOS/Packages/' : '../../Packages/')
    : '../../../Packages/', import.meta.url);
const packageDir = fileURLToPath(existsSync(localPackage)
    ? new URL('./', import.meta.url)
    : new URL('../../../Apps/WebLibrary/ts/', import.meta.url));
const require = createRequire(join(packageDir, 'package.json'));
const renderTemplate = title => `<!doctype html>
<html lang="en">
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>${title.replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;')}</title>
<link rel="icon" href="data:,">
<style>
  body { margin: 0; background: #171c24; }
  canvas { display: block; width: 100vw; height: 100vh; }
  output { position: absolute; inset: 1rem auto auto 1rem; color: white; font: 1rem sans-serif; }
</style>
<body data-game-state="loading">
<canvas aria-label="Game"></canvas>
<output hidden></output>
<script type="module" src="./game.js"></script>
</body>
</html>
`;

async function resolveProjectTitle(project, sceneFile) {
    try {
        const cfg = JSON.parse(await readFile(join(project, 'game.config'), 'utf8'));
        const name = typeof cfg?.name === 'string' ? cfg.name.trim()
            : (typeof cfg?.projectName === 'string' ? cfg.projectName.trim() : '');
        if (name) return name;
    } catch {}
    const folder = basename(project).trim();
    if (folder && folder.toLowerCase() !== 'project') return folder;
    const stem = basename(sceneFile, '.scene').trim();
    return stem || 'Lucia Game';
}

async function projectCatalog(tool, scene) {
    const scratch = await mkdtemp(join(await realpath(tmpdir()), 'lucia-three-catalog-'));
    try {
        const catalog = join(scratch, 'catalog');
        await run(tool, ['--scene', scene, '--output', catalog, '--properties']);
        return JSON.parse(await readFile(join(catalog, 'catalog.json'), 'utf8'));
    } finally {
        await rm(scratch, { recursive: true, force: true });
    }
}

async function exportGame(args) {
    const { values } = parseArgs({
        args, options: {
            project: { type: 'string' }, scene: { type: 'string' }, output: { type: 'string' },
            'scene-tool': { type: 'string' }, 'server-simulation': { type: 'boolean' },
            'host-meta': { type: 'string' },
        },
    });
    const usage = 'Usage: node Tools/Web/StandaloneThree/export.mjs --project DIR --scene Assets/Scene.scene --scene-tool BIN --output NEW_DIR [--server-simulation] [--host-meta FILE]';
    if (!values.project || !values.scene || !values.output || !values['scene-tool']) throw new Error(usage);
    const project = await realpath(values.project);
    const assetRoot = await realpath(join(project, 'Assets'));
    if (assetRoot !== join(project, 'Assets')) throw new Error('The Assets directory must be inside the project');
    const requestedOutput = resolve(values.output);
    const output = join(await realpath(dirname(requestedOutput)), basename(requestedOutput));
    if (!(await stat(dirname(output))).isDirectory()) throw new Error('Output parent is missing');
    const outputRelative = relative(assetRoot, output);
    if (!outputRelative || (outputRelative !== '..' && !outputRelative.startsWith('..' + sep) &&
                            !isAbsolute(outputRelative))) throw new Error('Output must be outside Assets');

    const serverSimulation = values['server-simulation'] ?? false;
    await validateProjectContents(assetRoot, serverSimulation);
    // Standalone games must carry their gameplay in JavaScript.
    try {
        await validateProjectContents(join(project, 'Packages'), serverSimulation);
    } catch (error) {
        if (error.code !== 'ENOENT') throw error;
    }
    const scenePath = await projectFile(project, values.scene);
    const catalog = await projectCatalog(resolve(values['scene-tool']), scenePath);
    const { entry, scene } = await projectScene(catalog, project, assetRoot, values.scene, serverSimulation);
    if (scene.simulation?.navigation) {
        const { bakeNavigation } = await import('./bake-navigation.mjs');
        await bakeNavigation(scene, require);
    }
    const { build } = require('esbuild');
    const joltModule = scene.simulation?.physics && require.resolve('jolt-physics/wasm-compat');
    const threeLicense = await readFile(join(packageDir, 'node_modules/three/LICENSE'), 'utf8');
    let usesAllWeather = false;
    let usesShallowWater = scene.entities.some(entity => entity.shallowWater);
    const usedPackages = new Set();
    const extraPackages = [
        ['weeds-js', 'WEEDSJS-LICENSE.txt'],
        ['geolo-js', 'GEOLOJS-LICENSE.txt'],
        ['watery-js', 'WATERYJS-LICENSE.txt'],
        ['shadeland', 'SHADELAND-LICENSE.txt'],
        ['grounds-js', 'GROUNDSJS-LICENSE.txt'],
        ['konstrukt-js', 'KONSTRUKTJS-LICENSE.txt'],
        ['firey-js', 'FIREYJS-LICENSE.txt'],
        ['alltag-js', 'ALLTAGJS-LICENSE.txt'],
        ['anima-js', 'ANIMAJS-LICENSE.txt'],
        ['optimize-three', 'OPTIMIZE-THREE-LICENSE.txt'],
        ['afntc', 'AFNTC-LICENSE.txt'],
    ];
    const bundled = await build({
        entryPoints: [fileURLToPath(new URL('./browser.mjs', import.meta.url))],
        nodePaths: [join(packageDir, 'node_modules')],
        platform: 'browser', format: 'esm', bundle: true, write: false, metafile: true, sourcemap: false,
        minify: true, logOverride: { 'import-is-undefined': 'error' },
        loader: { '.png': 'dataurl', '.jpg': 'dataurl', '.jpeg': 'dataurl', '.webp': 'dataurl', '.glb': 'dataurl' },
        plugins: [{
            name: 'lucia-standalone-inputs',
            setup(context) {
                context.onResolve({ filter: /^three(?:\/.*)?$/ }, ({ path }) => ({
                    path: path === 'three' ? join(packageDir, 'node_modules/three/build/three.module.js') : require.resolve(path),
                }));
                context.onResolve({ filter: /^lucia:game$/ }, () => ({
                    path: entry ?? fileURLToPath(new URL('./game-logic-runtime.mjs', import.meta.url)),
                }));
                context.onResolve({ filter: /^lucia:allweather$/ }, () => {
                    usesAllWeather = true;
                    return { path: fileURLToPath(new URL('allweather/web/index.mjs', packagesRoot)) };
                });
                context.onResolve({ filter: /^lucia:(weeds-js|geolo-js|watery-js|shadeland|grounds-js|konstrukt-js|firey-js|alltag-js|anima-js|optimize-three|afntc)(?:\/(core))?$/ }, ({ path }) => {
                    const match = path.match(/^lucia:([^/]+)(?:\/(core))?$/);
                    const pkg = match[1];
                    const sub = match[2] === 'core' ? 'core.mjs' : 'index.mjs';
                    usedPackages.add(pkg);
                    return { path: fileURLToPath(new URL(`${pkg}/web/${sub}`, packagesRoot)) };
                });
                context.onResolve({ filter: /^optimize-three\/(frame-loop|gpu-hint|gpu-profile|gpu-timer|index|lifecycle|perf-hud|quality|renderer|shadow-cache|warmup)$/ }, ({ path }) => {
                    usedPackages.add('optimize-three');
                    const mod = path.slice('optimize-three/'.length);
                    return { path: fileURLToPath(new URL(`optimize-three/upstream/${mod}.js`, packagesRoot)) };
                });
                context.onResolve({ filter: /^fireyjs\/(.+)$/ }, ({ path }) => {
                    usedPackages.add('firey-js');
                    const mod = path.slice('fireyjs/'.length).replace(/\.js$/, '');
                    return { path: fileURLToPath(new URL(`firey-js/upstream/${mod}.js`, packagesRoot)) };
                });
                context.onResolve({ filter: /^allweatherjs\/(precipitation|precipitation-core|runoff|rain-skin)$/ }, ({ path }) => {
                    usesAllWeather = true;
                    const mod = path.slice('allweatherjs/'.length);
                    return { path: fileURLToPath(new URL('allweather/upstream/' + mod + '.js', packagesRoot)) };
                });
                context.onResolve({ filter: /^lucia:shallow-water$/ }, () => {
                    usesShallowWater = true;
                    return { path: fileURLToPath(new URL('shallow-water/web/index.mjs', packagesRoot)) };
                });
                context.onResolve({ filter: /^water-shader-lab\/(waves|wave-grid|sheets|spray|pond|sun|breakdown)$/ }, ({ path }) => {
                    usesShallowWater = true;
                    const mod = path.slice('water-shader-lab/'.length);
                    const ext = mod === 'waves' ? '.js' : '.mjs';
                    return { path: fileURLToPath(new URL('shallow-water/upstream/' + mod + ext, packagesRoot)) };
                });
                context.onResolve({ filter: /^lucia:local-shallow-water$/ }, () => {
                    return usesShallowWater
                        ? { path: fileURLToPath(new URL('shallow-water/web/index.mjs', packagesRoot)) }
                        : { path: 'shallow-water', namespace: 'lucia-no-shallow-water' };
                });
                context.onLoad({ filter: /.*/, namespace: 'lucia-no-shallow-water' }, () => ({
                    contents: 'export const createLuciaShallowWater = null;',
                }));
                context.onResolve({ filter: /^lucia:local-path-tracer$/ }, () => {
                    return scene.pathTracing?.enabled
                        ? { path: fileURLToPath(new URL('./path-tracer.mjs', import.meta.url)) }
                        : { path: 'path-tracer', namespace: 'lucia-no-path-tracer' };
                });
                context.onLoad({ filter: /.*/, namespace: 'lucia-no-path-tracer' }, () => ({
                    contents: 'export const createLuciaPathTracedRenderer = null;',
                }));
                context.onResolve({ filter: /^lucia:session$/ }, () => ({
                    path: fileURLToPath(new URL('./session.mjs', import.meta.url)),
                }));
                // Jolt's embedded WASM build probes for Node as well as a browser.
                context.onResolve({ filter: /^node:module$/ }, ({ importer }) => importer === joltModule
                    ? { path: 'jolt-node-loader', namespace: 'lucia-browser-only' }
                    : undefined);
                context.onLoad({ filter: /.*/, namespace: 'lucia-browser-only' }, () => ({
                    contents: 'export function createRequire() { throw new Error("This Jolt bundle requires a browser"); }',
                }));
                context.onResolve({ filter: /^lucia:local-(physics|navigation)$/ }, ({ path }) => {
                    const kind = path.slice('lucia:local-'.length);
                    return scene.simulation?.[kind]
                        ? { path: fileURLToPath(new URL('./local-' + kind + '.mjs', import.meta.url)) }
                        : { path: kind, namespace: 'lucia-no-simulation' };
                });
                context.onLoad({ filter: /.*/, namespace: 'lucia-no-simulation' }, () => ({
                    contents: 'export default null',
                }));
                context.onResolve({ filter: /^lucia:scene$/ }, () => ({ path: 'scene', namespace: 'lucia' }));
                context.onLoad({ filter: /^scene$/, namespace: 'lucia' }, () => ({
                    contents: JSON.stringify(scene), loader: 'json',
                }));
                context.onResolve({ filter: /^@(?:lucia|openengine)\/web(?:\/|$)|^https?:/ },
                                  ({ path }) => ({ errors: [{ text: 'Not a standalone browser dependency: ' + path }] }));
            },
        }],
    });
    if (Object.values(bundled.metafile.outputs).some(file => file.imports.some(dependency => dependency.external))) {
        throw new Error('The browser bundle contains external imports');
    }

    // Write everything in a private sibling directory first. Claiming the destination with mkdir
    // provides exclusive ownership and prevents overwriting an existing export.
    const stage = await mkdtemp(join(dirname(output), '.' + basename(output) + '-'));
    let claimed = false;
    try {
        const pageTitle = await resolveProjectTitle(project, values.scene);
        await writeFile(join(stage, 'index.html'), renderTemplate(pageTitle));
        await writeFile(join(stage, 'game.js'), bundled.outputFiles[0].contents);
        await writeFile(join(stage, 'THREE-LICENSE.txt'), threeLicense);
        const files = ['game.js', 'THREE-LICENSE.txt', 'index.html'];
        if (usesAllWeather) {
            const awLicense = await readFile(new URL('allweather/Licenses/LICENSE.txt', packagesRoot), 'utf8');
            await writeFile(join(stage, 'ALLWEATHERJS-LICENSE.txt'), awLicense);
            files.push('ALLWEATHERJS-LICENSE.txt');
        }
        if (usesShallowWater) {
            const swLicense = await readFile(new URL('shallow-water/Licenses/LICENSE.txt', packagesRoot), 'utf8');
            await writeFile(join(stage, 'WATER-SHADER-LAB-LICENSE.txt'), swLicense);
            files.push('WATER-SHADER-LAB-LICENSE.txt');
        }
        for (const [pkg, licenseName] of extraPackages) {
            if (!usedPackages.has(pkg)) continue;
            const pkgLicense = await readFile(new URL(`${pkg}/Licenses/LICENSE.txt`, packagesRoot), 'utf8');
            await writeFile(join(stage, licenseName), pkgLicense);
            files.push(licenseName);
        }
        for (const [kind, name] of [['physics', 'JOLT-LICENSE.txt'], ['navigation', 'RECAST-LICENSE.txt']]) {
            if (!scene.simulation?.[kind]) continue;
            const license = await readFile(new URL('./' + name, import.meta.url), 'utf8');
            await writeFile(join(stage, name), license);
            files.push(name);
        }
        await mkdir(output);
        claimed = true;
        for (const name of files) {
            await rename(join(stage, name), join(output, name));
        }
    } catch (error) {
        if (claimed) await rm(output, { recursive: true, force: true });
        throw error;
    } finally {
        await rm(stage, { recursive: true, force: true });
    }
    if (values['host-meta']) {
        await writeFile(resolve(values['host-meta']), JSON.stringify({
            pathTracing: scene.pathTracing ?? null,
            exposure: scene.exposure,
        }, null, 2) + '\n');
    }
    console.log('Standalone Three.js export written to ' + output);
}

try {
    await exportGame(process.argv.slice(2));
} catch (error) {
    console.error(error.stderr?.trim() || error.message);
    process.exitCode = 1;
}
