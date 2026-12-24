import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { cp, mkdir, mkdtemp, readFile, rm, symlink, writeFile } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { pathToFileURL, fileURLToPath } from 'node:url';
import { test } from 'node:test';

test('a painted boulder can switch detail, regenerate after reopen, and restore its original assets', async () => {
    const dir = await mkdtemp(join(tmpdir(), 'lucia-rock-resolution-'));
    try {
        await cp(new URL('./moss/', import.meta.url), join(dir, 'moss'), { recursive: true });
        await cp(new URL('./geolo/', import.meta.url), join(dir, 'geolo'), { recursive: true });
        await symlink(
            new URL('../../../Apps/WebLibrary/ts/node_modules/', import.meta.url),
            join(dir, 'node_modules'),
            'junction',
        );
        const { packModel, readModel } = await import(pathToFileURL(join(dir, 'geolo/model.mjs')));
        const assets = join(dir, 'Assets'),
            moss = join(assets, 'Models/Moss/Surfaces');
        await mkdir(moss, { recursive: true });
        const materials = fileURLToPath(
            new URL('../../../Apps/Editor/Assets/Tools/ThreeJs/GeoloJS/', import.meta.url),
        );
        const original = join(materials, 'Boulder.glb');
        const source = join(moss, 'source.glb');
        const f32 = new Float32Array([0, 0, 0, 0.01, 0, 0, 0, 0, 0.01, 0, 1, 0, 0, 1, 0, 0, 1, 0]);
        const document = {
            asset: { version: '2.0' },
            meshes: [{ primitives: [{ attributes: { POSITION: 0, NORMAL: 1 } }] }],
            buffers: [{ byteLength: f32.byteLength }],
            bufferViews: [
                { buffer: 0, byteOffset: 0, byteLength: 36 },
                { buffer: 0, byteOffset: 36, byteLength: 36 },
            ],
            accessors: [0, 1].map((bufferView) => ({
                bufferView,
                type: 'VEC3',
                componentType: 5126,
                count: 3,
            })),
        };
        const bytes = packModel(document, Buffer.from(f32.buffer));
        await writeFile(source, bytes);
        const stamp = {
            model: source,
            position: [0, 0.48, -0.25],
            basis: [0.5, 0, 0, 0, 0.0875, 0, 0, 0, 0.5],
        };
        async function generate(from, to, patch) {
            const request = join(dir, 'request.json');
            await writeFile(
                request,
                JSON.stringify({ assets, original, materials, from, to, patches: [patch] }),
            );
            execFileSync(process.execPath, [join(dir, 'geolo/generate.mjs'), request]);
            return JSON.parse(await readFile(request));
        }
        const high = await generate(0, 128, stamp),
            model = readModel(high.model);
        assert.equal(model.indices.length, 12 * 128 * 128 * 3);
        assert.ok(
            model.indices.some((v) => v > 65535),
            'high-resolution indices must not wrap at 16 bits',
        );
        assert.equal(model.doc.images.length, 3);
        const atHigh = { ...stamp, ...high.patches[0] };
        assert.notDeepEqual(atHigh.position, stamp.position);
        const paintRequest = join(dir, 'paint.json');
        await writeFile(
            paintRequest,
            JSON.stringify({
                assets,
                current: high.model,
                original,
                hostBasis: [1, 0, 0, 0, 1, 0, 0, 0, 1],
                stamps: [{ position: atHigh.position, basis: stamp.basis, preset: 3, opacity: 0.95 }],
            }),
        );
        execFileSync(process.execPath, [join(dir, 'geolo/paint.mjs'), paintRequest, moss], {
            timeout: 15000,
        });
        const [paintFile] = JSON.parse(await readFile(paintRequest));
        assert.ok(paintFile, 'painting the dense rock produced no surface mesh');
        assert.equal(readModel(join(moss, paintFile)).doc.asset.extras.geoloBind.level, 0);
        assert.equal(
            readModel(join(moss, paintFile)).doc.materials[0].alphaMode,
            'BLEND',
            'generated rock moss coat must preserve smooth BLEND alphaMode',
        );

        // Verify instanceData path (used by Editor) supports BLEND coat, mossOnly, and density on generated rocks.
        async function paintInstance(stamps) {
            const instancePaint = join(dir, 'paint-inst.json');
            await writeFile(
                instancePaint,
                JSON.stringify({
                    assets,
                    current: high.model,
                    original,
                    hostBasis: [1, 0, 0, 0, 1, 0, 0, 0, 1],
                    instanceData: true,
                    stamps,
                }),
            );
            execFileSync(process.execPath, [join(dir, 'geolo/paint.mjs'), instancePaint, moss], {
                timeout: 15000,
            });
            return JSON.parse(await readFile(instancePaint));
        }
        const [instCoat] = await paintInstance([
            { position: atHigh.position, basis: stamp.basis, preset: 0, opacity: 0.95, density: 0.4 },
        ]);
        const [instMossOnly] = await paintInstance([
            { position: atHigh.position, basis: stamp.basis, preset: 0, opacity: 0.95, mossOnly: true, density: 2.0 },
        ]);
        assert.ok(instCoat.model, 'coat stamp on generated rock must return a coat model');
        assert.equal(readModel(join(moss, instCoat.model)).doc.materials[0].alphaMode, 'BLEND');
        assert.equal(instMossOnly.model, null, 'mossOnly stamp on generated rock must omit coat model');
        assert.ok(
            instMossOnly.tufts.length > instCoat.tufts.length,
            `expected density 2.0 mossOnly (${instMossOnly.tufts.length}) > density 0.4 coat (${instCoat.tufts.length})`,
        );
        const regenMossOnly = await generate(128, 32, {
            model: null,
            position: atHigh.position,
            basis: stamp.basis,
            tufts: instMossOnly.tufts,
        });
        assert.equal(regenMossOnly.patches[0].model, null);
        assert.equal(regenMossOnly.patches[0].tufts.length, instMossOnly.tufts.length);

        const medium = await generate(128, 32, atHigh);
        const highAgain = await generate(32, 128, { ...stamp, ...medium.patches[0] });
        assert.deepEqual(
            highAgain,
            high,
            'regenerating from a saved variant must not compound paint distortion',
        );
        const restored = await generate(128, 0, atHigh);
        assert.equal(restored.model, original);
        assert.deepEqual(restored.patches, [{ model: source, position: stamp.position }]);
        assert.deepEqual(await readFile(source), bytes);
    } finally {
        await rm(dir, { recursive: true, force: true });
    }
});
