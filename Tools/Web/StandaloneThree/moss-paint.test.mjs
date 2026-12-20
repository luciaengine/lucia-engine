import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { cp, mkdtemp, readFile, rm, symlink, writeFile } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { test } from 'node:test';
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
