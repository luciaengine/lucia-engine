import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { cp, mkdtemp, readFile, rm, symlink, writeFile } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { test } from 'node:test';
import { pathToFileURL } from 'node:url';
import { inflateSync } from 'node:zlib';

test('Gold joins paint across a duplicated edge, feathers to bare rock and stays on the hit sheet', async () => {
    const dir = await mkdtemp(join(tmpdir(), 'lucia-upstream-brush-'));
    try {
        await cp(new URL('./moss/', import.meta.url), join(dir, 'moss'), { recursive: true });
        await symlink(
            new URL('../../../Apps/WebLibrary/ts/node_modules/', import.meta.url),
            join(dir, 'node_modules'),
            'junction'
        );
        const position = [];
        for (const y of [0, 0.08]) {
            for (const [x, z] of [
                [-1, -1],
                [-1, 1],
                [1, 1],
                [-1, -1],
                [1, 1],
                [1, -1]
            ])
                position.push(x, y, z);
        }
        const stamp = {
            position: [0, 0, 0],
            basis: [0.5, 0, 0, 0, 0.0875, 0, 0, 0, 0.5],
            face: 0,
            opacity: 0.95,
            preset: 3
        };
        const request = join(dir, 'stroke.json');
        async function paint(stamps) {
            await writeFile(
                request,
                JSON.stringify({ position, indices: Array.from({ length: 12 }, (_, i) => i), stamps })
            );
            execFileSync(process.execPath, [join(dir, 'moss/paint.mjs'), request, dir]);
            return JSON.parse(await readFile(request));
        }
        const [file] = await paint([stamp]);
        assert.deepEqual(
            await paint([stamp, stamp]),
            [file, null],
            'repeated strokes do not stack the relief'
        );
        assert.deepEqual(await paint([{ ...stamp, previous: file }]), [file], 'cached charts must reproduce the same published model');
        const [original, distant] = await paint([stamp, { ...stamp, position: [0.65, 0, 0.65] }]);
        assert.equal(original, file, 'painting a distant spot must preserve existing detail positions');
        assert.ok(distant);
        const [unchanged, regional] = await paint([
            { ...stamp, bake: false }, { ...stamp, position: [0.65, 0, 0.65] }
        ]);
        assert.equal(unchanged, null, 'the distant coat was rebaked');
        assert.equal(regional, distant, 'a regional coat differs from the complete surface bake');
        const glb = await readFile(join(dir, file));
        const jsonLength = glb.readUInt32LE(12);
        const doc = JSON.parse(glb.subarray(20, 20 + jsonLength));
        const bin = glb.subarray(28 + jsonLength);
        const tufts = doc.asset.extras.mossTufts;
        assert.ok(tufts.length > 1, 'the Gold coat must carry upstream tuft instances');
        assert.equal(new Set(tufts.map(t => t.model)).size, 1, 'Gold must share a single tuft template');
        assert.ok(tufts.every(t => t.basis.length === 9 && t.position.length === 3 && t.color.length === 3));
        assert.ok((await readFile(join(dir, tufts[0].model))).length > 0);

        // A patch entity's depth scale only changes its local mesh coordinates.
        // Its world-space surface and tangent-space grain stay the same.
        const deeper = { ...stamp, basis: [...stamp.basis] };
        deeper.basis[4] *= 3;
        const [deeperFile] = await paint([deeper]);
        const deeperGlb = await readFile(join(dir, deeperFile));
        function normalMap(bytes) {
            const jsonLength = bytes.readUInt32LE(12);
            const model = JSON.parse(bytes.subarray(20, 20 + jsonLength));
            const texture = model.materials[0].normalTexture.index;
            const image = model.images[model.textures[texture].source];
            const view = model.bufferViews[image.bufferView];
            const start = 28 + jsonLength + view.byteOffset;
            return bytes.subarray(start, start + view.byteLength);
        }
        assert.ok(normalMap(glb).equals(normalMap(deeperGlb)), 'brush depth changed the grain normal map');
        const positionAccessor = doc.accessors[doc.meshes[0].primitives[0].attributes.POSITION];
        const positions = doc.bufferViews[positionAccessor.bufferView];
        let left = false,
            right = false;
        for (let i = 0; i < positionAccessor.count; ++i) {
            const offset = positions.byteOffset + 12 * i;
            const x = bin.readFloatLE(offset) * 0.5,
                y = bin.readFloatLE(offset + 4) * 0.0875,
                z = bin.readFloatLE(offset + 8) * 0.5;
            assert.ok(y < 0.075, 'the brush leaked onto the disconnected sheet');
            left ||= x - z > 0.06;
            right ||= z - x > 0.06;
        }
        assert.ok(left && right, 'coverage crosses the welded diagonal');
        const atlas = doc.bufferViews[doc.images[0].bufferView];
        const png = bin.subarray(atlas.byteOffset, atlas.byteOffset + atlas.byteLength);
        const width = png.readUInt32BE(16);
        const idat = png.indexOf('IDAT');
        const pixels = inflateSync(png.subarray(idat + 4, idat + 4 + png.readUInt32BE(idat - 4)));
        const alpha = new Set();
        for (let row = 0; row < pixels.length; row += width * 4 + 1)
            for (let x = 0; x < width; ++x) alpha.add(pixels[row + 4 + 4 * x]);
        assert.ok(alpha.has(0) && alpha.has(255) && alpha.size > 32, 'coat has a gradual pigment boundary');
    } finally {
        await rm(dir, { recursive: true, force: true });
    }
});

test('coat uses smooth BLEND alpha with wide feathered rim while 3D tufts stay OPAQUE', async () => {
    const dir = await mkdtemp(join(tmpdir(), 'lucia-moss-blend-'));
    try {
        await cp(new URL('./moss/', import.meta.url), join(dir, 'moss'), { recursive: true });
        await symlink(
            new URL('../../../Apps/WebLibrary/ts/node_modules/', import.meta.url),
            join(dir, 'node_modules'),
            'junction'
        );
        const position = [-1, 0, -1, -1, 0, 1, 1, 0, 1, -1, 0, -1, 1, 0, 1, 1, 0, -1];
        const stamp = {
            position: [0, 0, 0],
            basis: [0.5, 0, 0, 0, 0.0875, 0, 0, 0, 0.5],
            face: 0,
            opacity: 0.95,
            preset: 0
        };
        const request = join(dir, 'stroke.json');
        await writeFile(
            request,
            JSON.stringify({ position, indices: [0, 1, 2, 3, 4, 5], stamps: [stamp], instanceData: true })
        );
        execFileSync(process.execPath, [join(dir, 'moss/paint.mjs'), request, dir]);
        const [result] = JSON.parse(await readFile(request));
        assert.ok(result.model, 'coat stamp must publish a coat GLB');
        assert.ok(result.tufts.length > 1, 'coat stamp must emit 3D tufts');

        const coatGlb = await readFile(join(dir, result.model));
        const coatJsonLen = coatGlb.readUInt32LE(12);
        const coatDoc = JSON.parse(coatGlb.subarray(20, 20 + coatJsonLen));
        const coatBin = coatGlb.subarray(28 + coatJsonLen);
        assert.equal(coatDoc.materials[0].alphaMode, 'BLEND', 'coat material must use BLEND for feathered edges');
        assert.equal(coatDoc.materials[0].alphaCutoff, undefined, 'BLEND coat material must not emit alphaCutoff');

        const tuftGlb = await readFile(join(dir, result.tufts[0].model));
        const tuftJsonLen = tuftGlb.readUInt32LE(12);
        const tuftDoc = JSON.parse(tuftGlb.subarray(20, 20 + tuftJsonLen));
        assert.equal(tuftDoc.materials[0].alphaMode, 'OPAQUE', '3D tuft template must stay OPAQUE');
        assert.equal(tuftDoc.materials[0].alphaCutoff, undefined, 'OPAQUE tuft template must not emit alphaCutoff');

        const atlas = coatDoc.bufferViews[coatDoc.images[0].bufferView];
        const png = coatBin.subarray(atlas.byteOffset, atlas.byteOffset + atlas.byteLength);
        const width = png.readUInt32BE(16);
        const idat = png.indexOf('IDAT');
        const pixels = inflateSync(png.subarray(idat + 4, idat + 4 + png.readUInt32BE(idat - 4)));
        const distinctAlpha = new Set();
        let transparent = 0,
            feathered = 0,
            opaque = 0;
        for (let row = 0; row < pixels.length; row += width * 4 + 1) {
            for (let x = 0; x < width; ++x) {
                const a = pixels[row + 4 + 4 * x];
                distinctAlpha.add(a);
                if (a === 0) ++transparent;
                else if (a === 255) ++opaque;
                else ++feathered;
            }
        }
        assert.ok(transparent > 0 && opaque > 0, 'coat must have both transparent rim and opaque core');
        assert.ok(distinctAlpha.size > 64, `expected > 64 smooth alpha levels, got ${distinctAlpha.size}`);
        assert.ok(
            feathered / (feathered + opaque) > 0.2,
            `expected wide feathered transition band (> 20% of nonzero texels), got ${(feathered / (feathered + opaque)).toFixed(3)}`
        );
    } finally {
        await rm(dir, { recursive: true, force: true });
    }
});

test('mossOnly emits 3D tufts seated on bare surface with null coat model and isolates neighboring coats', async () => {
    const dir = await mkdtemp(join(tmpdir(), 'lucia-moss-only-'));
    try {
        await cp(new URL('./moss/', import.meta.url), join(dir, 'moss'), { recursive: true });
        await symlink(
            new URL('../../../Apps/WebLibrary/ts/node_modules/', import.meta.url),
            join(dir, 'node_modules'),
            'junction'
        );
        const position = [-1, 0, -1, -1, 0, 1, 1, 0, 1, -1, 0, -1, 1, 0, 1, 1, 0, -1];
        const baseStamp = {
            position: [0, 0, 0],
            basis: [0.5, 0, 0, 0, 0.0875, 0, 0, 0, 0.5],
            face: 0,
            opacity: 0.95,
            preset: 0
        };
        const request = join(dir, 'stroke.json');
        async function paint(stamps) {
            await writeFile(
                request,
                JSON.stringify({ position, indices: [0, 1, 2, 3, 4, 5], stamps, instanceData: true })
            );
            execFileSync(process.execPath, [join(dir, 'moss/paint.mjs'), request, dir]);
            return JSON.parse(await readFile(request));
        }
        const [solo] = await paint([{ ...baseStamp, mossOnly: true }]);
        assert.equal(solo.model, null, 'mossOnly stamp must not emit a surface coat mesh');
        assert.ok(solo.tufts.length > 1, 'mossOnly stamp must still emit 3D moss tufts');
        // Cushion moss normally lifts its coat 2-4 cm; mossOnly tufts must sit on the bare host plane (y ≈ 0).
        const maxTuftWorldY = Math.max(...solo.tufts.map((t) => t.position[1] * baseStamp.basis[4]));
        assert.ok(
            maxTuftWorldY < 0.005,
            `expected mossOnly tufts seated on bare surface (y < 0.005m), got ${maxTuftWorldY.toFixed(4)}m`
        );

        const [aloneCoat] = await paint([{ ...baseStamp, position: [-0.35, 0, 0], mossOnly: false }]);
        const [mixedCoat, mixedMossOnly] = await paint([
            { ...baseStamp, position: [-0.35, 0, 0], mossOnly: false },
            { ...baseStamp, position: [-0.15, 0, 0], mossOnly: true }
        ]);
        assert.equal(mixedMossOnly.model, null, 'mixed mossOnly stamp must keep model null');
        assert.ok(mixedMossOnly.tufts.length > 0, 'mixed mossOnly stamp must emit tufts');
        // Compare coat geometry & atlas (ignoring extras.mossTufts which reflects tuft ownership in the overlap).
        function coatMeshSignature(bytes) {
            const len = bytes.readUInt32LE(12);
            const doc = JSON.parse(bytes.subarray(20, 20 + len));
            const bin = bytes.subarray(28 + len);
            const posView = doc.bufferViews[doc.accessors[doc.meshes[0].primitives[0].attributes.POSITION].bufferView];
            const atlasView = doc.bufferViews[doc.images[0].bufferView];
            return {
                charts: doc.asset.extras.mossCharts,
                positions: bin.subarray(posView.byteOffset, posView.byteOffset + posView.byteLength),
                atlas: bin.subarray(atlasView.byteOffset, atlasView.byteOffset + atlasView.byteLength)
            };
        }
        const aloneSig = coatMeshSignature(await readFile(join(dir, aloneCoat.model)));
        const mixedSig = coatMeshSignature(await readFile(join(dir, mixedCoat.model)));
        assert.deepEqual(
            mixedSig.charts,
            aloneSig.charts,
            'an overlapping mossOnly stamp must not alter or carve holes in a neighboring coat'
        );
        assert.ok(mixedSig.positions.equals(aloneSig.positions), 'neighboring coat mesh positions must stay identical');
        assert.ok(mixedSig.atlas.equals(aloneSig.atlas), 'neighboring coat atlas must stay identical');
    } finally {
        await rm(dir, { recursive: true, force: true });
    }
});

test('density scales emitted tuft count monotonically for single and mixed-density stamps', async () => {
    const dir = await mkdtemp(join(tmpdir(), 'lucia-moss-density-'));
    try {
        await cp(new URL('./moss/', import.meta.url), join(dir, 'moss'), { recursive: true });
        await symlink(
            new URL('../../../Apps/WebLibrary/ts/node_modules/', import.meta.url),
            join(dir, 'node_modules'),
            'junction'
        );
        const position = [-1, 0, -1, -1, 0, 1, 1, 0, 1, -1, 0, -1, 1, 0, 1, 1, 0, -1];
        const baseStamp = {
            position: [0, 0, 0],
            basis: [0.5, 0, 0, 0, 0.0875, 0, 0, 0, 0.5],
            face: 0,
            opacity: 0.95,
            preset: 0
        };
        const request = join(dir, 'stroke.json');
        async function paint(stamps) {
            await writeFile(
                request,
                JSON.stringify({ position, indices: [0, 1, 2, 3, 4, 5], stamps, instanceData: true })
            );
            execFileSync(process.execPath, [join(dir, 'moss/paint.mjs'), request, dir]);
            return JSON.parse(await readFile(request));
        }
        const [low] = await paint([{ ...baseStamp, density: 0.4 }]);
        const [normal] = await paint([{ ...baseStamp, density: 1.0 }]);
        const [high] = await paint([{ ...baseStamp, density: 2.0 }]);
        assert.ok(low.tufts.length > 0, 'low density must still produce tufts');
        assert.ok(
            low.tufts.length < normal.tufts.length,
            `expected density 0.4 (${low.tufts.length}) < density 1.0 (${normal.tufts.length})`
        );
        assert.ok(
            normal.tufts.length < high.tufts.length,
            `expected density 1.0 (${normal.tufts.length}) < density 2.0 (${high.tufts.length})`
        );
        assert.ok(
            high.tufts.length > normal.tufts.length * 1.5,
            `expected density 2.0 (${high.tufts.length}) substantially denser than 1.0 (${normal.tufts.length})`
        );

        const [mixedLow, mixedHigh] = await paint([
            { ...baseStamp, position: [-0.45, 0, 0.35], face: 0, density: 0.4 },
            { ...baseStamp, position: [0.45, 0, -0.35], face: 1, density: 2.0 }
        ]);
        assert.ok(mixedLow.tufts.length > 0, 'mixed sparse stamp must keep some tufts');
        assert.ok(
            mixedLow.tufts.length * 2 < mixedHigh.tufts.length,
            `expected mixed sparse (${mixedLow.tufts.length}) much lower than dense (${mixedHigh.tufts.length})`
        );
        const [skipped, regionalHigh] = await paint([
            { ...baseStamp, position: [-0.45, 0, 0.35], face: 0, density: 0.4, bake: false },
            { ...baseStamp, position: [0.45, 0, -0.35], face: 1, density: 2.0 }
        ]);
        assert.equal(skipped.model, null);
        assert.equal(regionalHigh.tufts.length, mixedHigh.tufts.length, 'regional bake must match full bake tuft count');
    } finally {
        await rm(dir, { recursive: true, force: true });
    }
});

test('encodePatch encodes tangent-space normal green channel along -dP/dV per glTF 2.0 convention', async () => {
    const dir = await mkdtemp(join(tmpdir(), 'lucia-moss-normal-'));
    try {
        await cp(new URL('./moss/', import.meta.url), join(dir, 'moss'), { recursive: true });
        await symlink(
            new URL('../../../Apps/WebLibrary/ts/node_modules/', import.meta.url),
            join(dir, 'node_modules'),
            'junction'
        );
        const { encodePatch } = await import(pathToFileURL(join(dir, 'moss/surface-glb.mjs')).href);
        const { Matrix3, Vector3 } = await import(
            pathToFileURL(join(dir, 'node_modules/three/build/three.module.js')).href
        );
        const makeVertex = (x, y, z) => ({
            p: new Vector3(x, y, z),
            n: new Vector3(0, 1, 0),
            print: new Vector3(),
            axis: new Vector3(0, 1, 0),
            rgba: [0.2, 0.5, 0.1, 1],
            moisture: 1,
            mass: 1,
            crust: 0
        });
        // v0 -> v1 is +U (+X), v0 -> v2 is +V (+Z), geometric normal is +Y.
        const triangle = [makeVertex(0, 0, 0), makeVertex(1, 0, 0), makeVertex(0, 0, 1)];
        const stamp = { center: new Vector3(), inverse: new Matrix3(), toLocalNormal: new Matrix3() };
        const tilted = new Vector3(0.4, 0.8, 0.4).normalize();
        const glb = encodePatch([triangle], stamp, () => ({
            rgba: [0.2, 0.5, 0.1, 1],
            normal: tilted,
            roughness: 0.8
        }));
        const jsonLength = glb.readUInt32LE(12);
        const doc = JSON.parse(glb.subarray(20, 20 + jsonLength));
        const bin = glb.subarray(28 + jsonLength);
        const normalTexture = doc.materials[0].normalTexture.index;
        const normalImage = doc.images[doc.textures[normalTexture].source];
        const view = doc.bufferViews[normalImage.bufferView];
        const png = bin.subarray(view.byteOffset, view.byteOffset + view.byteLength);
        const width = png.readUInt32BE(16);
        const idat = png.indexOf('IDAT');
        const rows = inflateSync(png.subarray(idat + 4, idat + 4 + png.readUInt32BE(idat - 4)));
        const sampleOffset = 8 * (width * 4 + 1) + 1 + 8 * 4;
        const r = rows[sampleOffset];
        const g = rows[sampleOffset + 1];
        const b = rows[sampleOffset + 2];
        // Decode as ModelAssetLoadGltf + adapter_forward + GE_DecodeTangentNormal do:
        // T = +dP/dU (+X), B = -dP/dV (-Z), N = +Y.
        const nx = (r / 255) * 2 - 1;
        const ny = (g / 255) * 2 - 1;
        const nz = (b / 255) * 2 - 1;
        const reconstructed = new Vector3(nx, nz, -ny).normalize();
        assert.ok(r > 128, `expected R > 128 for +dP/dU tilt, got ${r}`);
        assert.ok(g < 128, `expected G < 128 for +dP/dV tilt (glTF -V green), got ${g}`);
        assert.ok(b > 128, `expected B > 128 for +N component, got ${b}`);
        assert.ok(
            reconstructed.distanceTo(tilted) < 0.02,
            `reconstructed normal ${reconstructed.toArray()} did not match ${tilted.toArray()}`
        );
    } finally {
        await rm(dir, { recursive: true, force: true });
    }
});
