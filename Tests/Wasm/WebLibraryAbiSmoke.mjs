// The WebLibrary module's ABI under node: the exports Apps/WebLibrary/ts/src/abi.ts specifies,
// called on the real module (WebLibraryAbiSmoke, the page module's own objects with a headless
// boot in place of ge_create's window and device), and the call contract's cases from the
// design (workbench designs/web/web-api.md 3.1).
//
//   node --test-reporter=spec --test-reporter-destination=stdout \
//        --test-reporter=junit --test-reporter-destination=C:/path/results.xml \
//        Tests/Wasm/WebLibraryAbiSmoke.mjs --module <build>/bin/WebLibraryAbiSmoke.mjs \
//        --scanner-json <build>/generated/components.json --model <file.glb> [--report <file.json>]
//
// The facade case needs Apps/WebLibrary/ts/dist (node Apps/WebLibrary/ts/test/run-tests.mjs
// builds it).

import assert from 'node:assert/strict';
import fs from 'node:fs';
import http from 'node:http';
import path from 'node:path';
import { after, before, test } from 'node:test';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { adaptModule } from '../../Apps/WebLibrary/opengine-core-binding.js';

const kOk = 0;
const kFailed = -1;
// An entity id is the handle's 64-bit value (index low, version high), a bigint here.
const kInvalidEntity = 0n;

// The text the engine names an entity by, "index:version" (EntityHandle::ToString).
function entityText(id) {
    return `${id & 0xffffffffn}:${id >> 32n}`;
}
const AssetStatus = { Loading: 0, Ready: 1, Failed: 2 };
// One triangle whose buffer names a file the server does not have beside it.
const kGltfWithoutItsBuffer = JSON.stringify({
    asset: { version: '2.0' },
    scenes: [{ nodes: [0] }],
    nodes: [{ mesh: 0 }],
    meshes: [{ primitives: [{ attributes: { POSITION: 0 } }] }],
    buffers: [{ byteLength: 36, uri: 'triangle.bin' }],
    bufferViews: [{ buffer: 0, byteLength: 36 }],
    accessors: [{ bufferView: 0, componentType: 5126, count: 3, type: 'VEC3', min: [0, 0, 0], max: [1, 1, 0] }],
});

const repoRoot = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..');

function argument(name, fallback) {
    const index = process.argv.indexOf(`--${name}`);
    if (index >= 0 && index + 1 < process.argv.length) return process.argv[index + 1];
    if (fallback !== undefined) return fallback;
    throw new Error(`WebLibraryAbiSmoke: pass --${name} <path>.`);
}

const modulePath = path.resolve(argument('module'));
const scannerJsonPath = path.resolve(argument('scanner-json'));
const modelPath = path.resolve(argument('model'));
const reportPath = argument('report', '');
const report = {};

let core = null;
let abi = null;
let server = null;
let serverUrl = '';
// Requests the server answered, by path.
const served = new Map();
let booted = false;

// ---- the module ------------------------------------------------------------------------

function text(ptr) {
    const heap = core.HEAPU8;
    let end = ptr;
    while (heap[end] !== 0) ++end;
    return new TextDecoder().decode(heap.slice(ptr, end));
}

function lastError() {
    return text(abi.ge_last_error());
}

// `value` as NUL-terminated UTF-8 in module memory; the caller frees it.
function cString(value) {
    const bytes = new TextEncoder().encode(value);
    const ptr = abi._malloc(bytes.length + 1);
    core.HEAPU8.set(bytes, ptr);
    core.HEAPU8[ptr + bytes.length] = 0;
    return ptr;
}

function withString(value, call) {
    const bytes = new TextEncoder().encode(value);
    const ptr = core._malloc(bytes.length + 1);
    core.HEAPU8.set(bytes, ptr);
    core.HEAPU8[ptr + bytes.length] = 0;
    try {
        return call(ptr);
    } finally {
        core._free(ptr);
    }
}

function withBytes(bytes, call) {
    const ptr = core._malloc(Math.max(bytes.length, 1));
    core.HEAPU8.set(bytes, ptr);
    try {
        return call(ptr);
    } finally {
        core._free(ptr);
    }
}

function readField(entity, typeId, fieldId, size) {
    const ptr = core._malloc(size);
    try {
        const code = abi.ge_field_get(entity, typeId, fieldId, ptr);
        return { code, bytes: core.HEAPU8.slice(ptr, ptr + size) };
    } finally {
        core._free(ptr);
    }
}

function boot() {
    if (booted) return;
    assert.equal(core._smoke_boot(), 0, 'the headless boot failed');
    booted = true;
}

function reflection() {
    const ptr = abi.ge_reflection_json();
    assert.notEqual(ptr, 0, `ge_reflection_json failed: ${lastError()}`);
    return JSON.parse(text(ptr));
}

function componentNamed(document, name) {
    const component = document.components.find((c) => c.name === name);
    assert.ok(component, `the registry reflects no ${name}`);
    return { ...component, typeId: BigInt(component.typeId) };
}

const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

// ---- the browser stand-ins for the suspended-create case --------------------------------

function deferred() {
    let resolve;
    const promise = new Promise((r) => { resolve = r; });
    return { promise, resolve };
}

before(async () => {
    const { default: createLuciaEngine } = await import(pathToFileURL(modulePath).href);
    core = await createLuciaEngine();
    abi = adaptModule(core);
    const model = fs.readFileSync(modelPath);
    server = http.createServer((request, response) => {
        served.set(request.url, (served.get(request.url) ?? 0) + 1);
        if (request.url === '/model.glb' || request.url === '/repeat/model.glb' || request.url === '/after-gltf/model.glb' ||
            request.url === '/after-wav/model.glb') {
            response.writeHead(200, { 'Content-Type': 'model/gltf-binary' });
            response.end(model);
            return;
        }
        if (request.url === '/corrupt.wav') {
            // A RIFF/WAVE header with no fmt chunk.
            response.writeHead(200, { 'Content-Type': 'audio/wav' });
            response.end(Buffer.concat([Buffer.from('RIFF'), Buffer.from([0xff, 0xff, 0xff, 0xff]), Buffer.from('WAVE')]));
            return;
        }
        if (request.url === '/triangle.gltf') {
            response.writeHead(200, { 'Content-Type': 'model/gltf+json' });
            response.end(kGltfWithoutItsBuffer);
            return;
        }
        response.writeHead(404);
        response.end();
    });
    await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve));
    serverUrl = `http://127.0.0.1:${server.address().port}`;
});

after(() => {
    server?.close();
    if (reportPath) fs.writeFileSync(reportPath, `${JSON.stringify(report, null, 2)}\n`);
});

// ---- ge_create --------------------------------------------------------------------------

test('ge_create without a document is refused with the message, and the module stays usable', async () => {
    const selector = cString('#canvas');
    const code = await abi.ge_create(selector, 0);
    core._free(selector);
    assert.equal(code, kFailed);
    assert.match(lastError(), /ge_create needs a browser page: this environment has no document/);
});

test('a call during a suspended ge_create is refused with the message, and ge_create then finishes', async () => {
    const pack = deferred();
    const saved = { document: globalThis.document, navigator: Object.getOwnPropertyDescriptor(globalThis, 'navigator'), fetch: globalThis.fetch };
    globalThis.document = { querySelector: () => ({ getContext() { return null; } }) };
    Object.defineProperty(globalThis, 'navigator', { value: { gpu: {} }, configurable: true });
    globalThis.fetch = () => pack.promise;
    const selector = cString('#canvas');
    const creating = abi.ge_create(selector, 0);
    try {
        await sleep(10);
        const value = core._malloc(4);
        assert.equal(abi.ge_field_set(1n, 1n, 0, value), kFailed);
        assert.match(lastError(), /^ge_field_set was called while ge_create is suspended: no engine call may run until ge_create returns/);
        assert.equal(abi.ge_entity_create(), kInvalidEntity);
        assert.match(lastError(), /^ge_entity_create was called while ge_create is suspended/);
        core._free(value);
    } finally {
        // ge_create finishes whatever the assertions found, so the cases after this one run on
        // a module with no suspended call.
        pack.resolve({ ok: false, status: 404 });
        assert.equal(await creating, kFailed);
        core._free(selector);
        globalThis.document = saved.document;
        if (saved.navigator) Object.defineProperty(globalThis, 'navigator', saved.navigator);
        globalThis.fetch = saved.fetch;
    }
    assert.match(lastError(), /ge_create could not fetch opengine-core\.gepak from beside the engine module: HTTP 404/);
});

test('any suspended export refuses every other call until it returns (ge_shutdown waits on the GPU this way)', async () => {
    boot();
    const gate = deferred();
    core.smokeGate = gate.promise;
    const suspended = core.ccall('smoke_suspend', 'number', [], [], { async: true });
    try {
        await sleep(10);
        assert.equal(abi.ge_entity_create(), kInvalidEntity);
        assert.match(lastError(), /^ge_entity_create was called while smoke_suspend is suspended: no engine call may run until smoke_suspend returns/);
        assert.equal(abi.ge_update_assets(), kFailed);
        assert.match(lastError(), /^ge_update_assets was called while smoke_suspend is suspended/);
    } finally {
        gate.resolve();
        assert.equal(await suspended, 0);
    }
    const entity = abi.ge_entity_create();
    assert.notEqual(entity, kInvalidEntity, lastError());
    assert.equal(abi.ge_entity_destroy(entity), kOk);
});

// ---- reflection -------------------------------------------------------------------------

test('ge_reflection_json lists what the scanner emits for the same build', () => {
    boot();
    const live = reflection();
    const scanned = JSON.parse(fs.readFileSync(scannerJsonPath, 'utf8'));
    const enums = new Map(scanned.enums.map((e) => [e.name, e.values]));
    const liveByName = new Map(live.components.map((c) => [c.name, c]));
    const scannedByName = new Map(scanned.components.map((c) => [c.name, c]));

    assert.match(live.engineVersion, /^\d+\.\d+\.\d+$/);
    const onlyLive = [...liveByName.keys()].filter((n) => !scannedByName.has(n)).sort();
    const onlyScanned = [...scannedByName.keys()].filter((n) => !liveByName.has(n)).sort();
    report.reflection = { liveComponents: live.components.length, scannedComponents: scanned.components.length, onlyLive, onlyScanned };
    assert.deepEqual(onlyScanned, [], 'components the scanner emits but the module does not reflect');
    assert.deepEqual(onlyLive, [], 'hand-registered components outside the scanner');

    // The scanner writes an extent it cannot evaluate (`kMaxWeights`) as its text; the module
    // reports the number. Those fields compare on everything else.
    const symbolicCounts = [];
    const projectScanned = (field, liveField) => ({
        name: field.name,
        tsName: field.tsName,
        kind: field.kind,
        count: typeof field.count === 'string' ? (symbolicCounts.push(`${field.name}[${field.count}]`), liveField?.count) : field.count ?? 1,
        readOnly: field.readonly === true,
        // The document gives each enumerator its name and value; a label is the editor's words.
        enum: field.enum ? enums.get(field.enum).map(({ name, value }) => ({ name, value })) : undefined,
    });
    const projectLive = (field) => ({
        name: field.name,
        tsName: field.tsName,
        kind: field.kind,
        count: field.count,
        readOnly: field.readOnly === true,
        enum: field.enum,
    });
    // A field the scanner cannot type (its `omitted` list) is left out of the web types; the
    // registry still knows its kind, so the module lists it.
    const omitted = new Set(scanned.omitted.map((o) => `${o.component}.${o.field}`));
    const typedOnlyLive = [];
    for (const [name, scannedComponent] of scannedByName) {
        const liveComponent = liveByName.get(name);
        const liveFields = liveComponent.fields.filter((field) => {
            if (!omitted.has(`${name}.${field.name}`)) return true;
            typedOnlyLive.push(`${name}.${field.name}: ${field.kind}`);
            return false;
        });
        assert.deepEqual(liveFields.map(projectLive),
            scannedComponent.fields.map((field, i) => projectScanned(field, liveFields[i])), `${name}'s fields`);
        assert.match(liveComponent.typeId, /^\d+$/);
        for (const field of liveComponent.fields) assert.equal(field.size % field.count, 0, `${name}.${field.name} size`);
    }
    report.reflection.symbolicCounts = symbolicCounts;
    report.reflection.typedOnlyLive = typedOnlyLive;
});

// ---- entities ---------------------------------------------------------------------------

test('entities: create, parent, refuse a cycle, destroy with descendants, and the errors', () => {
    boot();
    const document = reflection();
    const parentComponent = componentNamed(document, 'Parent');
    const transform = componentNamed(document, 'Transform');

    const root = abi.ge_entity_create();
    const child = abi.ge_entity_create();
    const grandchild = abi.ge_entity_create();
    for (const e of [root, child, grandchild]) assert.notEqual(e, kInvalidEntity);
    assert.equal(abi.ge_component_has(root, transform.typeId), 1);

    assert.equal(abi.ge_entity_parent(child, root), kOk);
    assert.equal(abi.ge_entity_parent(grandchild, child), kOk);
    assert.equal(abi.ge_component_has(child, parentComponent.typeId), 1);

    assert.equal(abi.ge_entity_parent(root, grandchild), kFailed);
    assert.match(lastError(), /is a descendant of entity .*would make a cycle/);
    assert.equal(abi.ge_entity_parent(root, root), kFailed);
    assert.match(lastError(), /cannot be its own parent/);

    assert.equal(abi.ge_entity_parent(grandchild, kInvalidEntity), kOk);
    assert.equal(abi.ge_component_has(grandchild, parentComponent.typeId), 0);
    assert.equal(abi.ge_entity_parent(grandchild, child), kOk);

    const bounds = core._malloc(24);
    assert.equal(abi.ge_entity_bounds(root, bounds), 0);
    core._free(bounds);

    // Direct children only; a buffer too small still gets the count.
    const ids = core._malloc(16);
    assert.equal(abi.ge_entity_children(root, ids, 2), 1);
    assert.equal(new DataView(core.HEAPU8.buffer, ids, 8).getBigUint64(0, true), child);
    assert.equal(abi.ge_entity_children(child, ids, 0), 1);
    assert.equal(abi.ge_entity_children(grandchild, ids, 2), 0);
    core._free(ids);

    // A built-in mesh: the name is checked first, then the renderer, which the headless boot has none of.
    withString('teapot', (name) => assert.equal(abi.ge_entity_set_mesh(child, name), kFailed));
    assert.match(lastError(), /^ge_entity_set_mesh: 'teapot' is not a built-in mesh; use 'plane', 'cube', 'sphere' or 'capsule'\./);
    withString('plane', (name) => assert.equal(abi.ge_entity_set_mesh(child, name), kFailed));
    assert.match(lastError(), /^ge_entity_set_mesh needs the renderer that ge_create brings up/);

    assert.equal(abi.ge_entity_destroy(root), kOk);
    withString('plane', (name) => assert.equal(abi.ge_entity_set_mesh(root, name), kFailed));
    assert.match(lastError(), /^ge_entity_set_mesh: entity \d+:\d+ does not exist/);
    for (const e of [root, child, grandchild]) {
        assert.equal(abi.ge_component_has(e, transform.typeId), kFailed, `entity ${entityText(e)} outlived its root`);
        assert.match(lastError(), new RegExp(`entity ${entityText(e)} does not exist`));
    }
    assert.equal(abi.ge_entity_destroy(root), kFailed);
    assert.match(lastError(), /^ge_entity_destroy: entity \d+:\d+ does not exist/);
    assert.equal(abi.ge_entity_children(root, 0, 0), kFailed);
    assert.match(lastError(), /^ge_entity_children: entity \d+:\d+ does not exist/);
});

test('entities: an id that is not a bigint from 0 to 2^64 - 1 throws a TypeError that names the export, and reaches no entity', () => {
    boot();
    const transform = componentNamed(reflection(), 'Transform');
    const e = abi.ge_entity_create();
    assert.notEqual(e, kInvalidEntity, lastError());
    // A number is refused by the wasm boundary too, but with a text that names no export; the
    // other two are reduced modulo 2^64 there, and the last one to the live id.
    for (const [value, shown] of [[Number(e), `${Number(e)} (number)`], [-1n, '-1n (bigint)'], [(1n << 64n) + e, `${(1n << 64n) + e}n (bigint)`]]) {
        assert.throws(() => abi.ge_entity_destroy(value), {
            name: 'TypeError',
            message: `ge_entity_destroy: an entity id is a bigint from 0n to 2n ** 64n - 1n, as ge_entity_create returns it; got ${shown}.`,
        });
    }
    assert.equal(abi.ge_component_has(e, transform.typeId), 1, `entity ${entityText(e)} did not survive the refused calls`);
    assert.equal(abi.ge_entity_destroy(e), kOk);
});

// The first EntityHandle field that a fresh entity can take, other than Parent's, written with
// `entity` and read back; returns the field's name and the 8 bytes read.
function roundTripEntityField(document, entity) {
    for (const component of document.components) {
        const field = component.fields.find((f) => f.kind === 'EntityHandle' && !f.readOnly);
        if (!field || component.name === 'Parent') continue;
        const typeId = BigInt(component.typeId);
        const e = abi.ge_entity_create();
        if (abi.ge_component_add(e, typeId) !== kOk) {
            abi.ge_entity_destroy(e);
            continue;
        }
        const fieldId = component.fields.indexOf(field);
        const written = new Uint8Array(field.size);
        new DataView(written.buffer).setBigUint64(0, entity, true);
        assert.equal(withBytes(written, (ptr) => abi.ge_field_set(e, typeId, fieldId, ptr)), kOk, lastError());
        const { code, bytes } = readField(e, typeId, fieldId, field.size);
        assert.equal(code, kOk, lastError());
        abi.ge_entity_destroy(e);
        return { name: `${component.name}.${field.name}`, value: new DataView(bytes.buffer).getBigUint64(0, true) };
    }
    assert.fail('no component with a writable EntityHandle field could be added to an entity');
}

test('entities: an id whose version is past 53 bits crosses create, parent, children, queries and a handle field whole', () => {
    boot();
    const document = reflection();
    const parentComponent = componentNamed(document, 'Parent');
    const transform = componentNamed(document, 'Transform');
    const parentField = parentComponent.fields.findIndex((f) => f.kind === 'EntityHandle');
    assert.notEqual(parentField, -1, 'Parent reflects no EntityHandle field');

    // The next create in a freed slot issues version kVersion + 1, so the id is past 2^62. A double
    // keeps 53 bits, so it loses the index of such an id unless the index is a multiple of 1024.
    const kVersion = 0x40000000;
    const held = [];
    let freed = abi.ge_entity_create();
    while ((freed & 0x3ffn) === 0n) {
        held.push(freed);
        freed = abi.ge_entity_create();
    }
    for (const e of held) assert.equal(abi.ge_entity_destroy(e), kOk);
    assert.equal(abi.ge_entity_destroy(freed), kOk);
    assert.equal(core._smoke_set_dead_slot_version(freed, kVersion), 0, lastError());
    const high = abi.ge_entity_create();
    assert.equal(typeof high, 'bigint');
    assert.equal(high & 0xffffffffn, freed & 0xffffffffn, 'the create did not reuse the freed slot');
    assert.equal(high >> 32n, BigInt(kVersion + 1));
    assert.notEqual(BigInt(Number(high)), high, 'a double holds this id, so a cut to 53 bits would not show');

    const parent = abi.ge_entity_create();
    const child = abi.ge_entity_create();
    const ids = core._malloc(8);
    try {
        // As a parent: the child's Parent field and the children list hold the whole id.
        assert.equal(abi.ge_entity_parent(child, high), kOk, lastError());
        const { code, bytes } = readField(child, parentComponent.typeId, parentField, 8);
        assert.equal(code, kOk, lastError());
        assert.equal(new DataView(bytes.buffer).getBigUint64(0, true), high);
        assert.equal(abi.ge_entity_children(high, ids, 1), 1, lastError());
        assert.equal(new DataView(core.HEAPU8.buffer, ids, 8).getBigUint64(0, true), child);
        // As a child.
        assert.equal(abi.ge_entity_parent(high, parent), kOk, lastError());
        assert.equal(abi.ge_entity_children(parent, ids, 1), 1, lastError());
        assert.equal(new DataView(core.HEAPU8.buffer, ids, 8).getBigUint64(0, true), high);
    } finally {
        core._free(ids);
    }

    let visits = 0;
    runQuery([transform.typeId], [], (chunkIds) => { visits += chunkIds.filter((id) => id === high).length; });
    assert.equal(visits, 1, 'the query\'s id column did not carry the id whole');

    const field = roundTripEntityField(document, high);
    report.entityFieldRoundTrip = field.name;
    assert.equal(field.value, high, `${field.name} did not keep the id whole`);

    // Destroying the parent destroys its descendants; the error names the whole id.
    assert.equal(abi.ge_entity_destroy(parent), kOk);
    assert.equal(abi.ge_component_has(high, transform.typeId), kFailed);
    assert.match(lastError(), new RegExp(`entity ${entityText(high)} does not exist`));
    assert.equal(abi.ge_component_has(child, transform.typeId), kFailed);
});

test('ge_transforms_set: every id and value is checked before any write, then each Transform takes its values', () => {
    boot();
    const transform = componentNamed(reflection(), 'Transform');
    const positionField = transform.fields.findIndex((field) => field.tsName === 'position');
    const basisField = transform.fields.findIndex((field) => field.tsName === 'basis');
    const [first, second] = [abi.ge_entity_create(), abi.ge_entity_create()];
    const ids = core._malloc(16);
    const positions = core._malloc(48);
    const bases = core._malloc(72);
    new BigUint64Array(core.HEAPU8.buffer, ids, 2).set([first, second]);
    new Float64Array(core.HEAPU8.buffer, positions, 6).set([1, 2, 3, -4, 5.5, 1e9]);
    new Float32Array(core.HEAPU8.buffer, bases, 18).set([2, 0, 0, 0, 2, 0, 0, 0, 2, 0, 1, 0, -1, 0, 0, 0, 0, 1]);

    assert.equal(abi.ge_transforms_set(0, 2, positions, bases), kFailed);
    assert.match(lastError(), /^ge_transforms_set needs the entity ids, the positions and the bases of 2 entities\./);
    new Float64Array(core.HEAPU8.buffer, positions, 6)[4] = Number.NaN;
    assert.equal(abi.ge_transforms_set(ids, 2, positions, bases), kFailed);
    assert.match(lastError(), /^ge_transforms_set: a position or basis value is not finite\./);
    new Float64Array(core.HEAPU8.buffer, positions, 6)[4] = 5.5;
    new BigUint64Array(core.HEAPU8.buffer, ids, 2)[1] = kInvalidEntity - 1n;
    assert.equal(abi.ge_transforms_set(ids, 2, positions, bases), kFailed);
    const firstPosition = () => Array.from(new Float64Array(readField(first, transform.typeId, positionField, 24).bytes.buffer));
    assert.deepEqual(firstPosition(), [0, 0, 0], 'a refused call writes nothing');

    new BigUint64Array(core.HEAPU8.buffer, ids, 2)[1] = second;
    assert.equal(abi.ge_transforms_set(ids, 2, positions, bases), kOk, lastError());
    assert.deepEqual(firstPosition(), [1, 2, 3]);
    const secondPosition = Array.from(new Float64Array(readField(second, transform.typeId, positionField, 24).bytes.buffer));
    assert.deepEqual(secondPosition, [-4, 5.5, 1e9], 'positions keep their doubles');
    const secondBasis = Array.from(new Float32Array(readField(second, transform.typeId, basisField, 36).bytes.buffer));
    assert.deepEqual(secondBasis, [0, 1, 0, -1, 0, 0, 0, 0, 1]);

    for (const pointer of [ids, positions, bases]) core._free(pointer);
    for (const entity of [first, second]) assert.equal(abi.ge_entity_destroy(entity), kOk);
});

// ---- page meshes and materials ----------------------------------------------------------

test('page meshes and materials: the data and handles are checked first, then the renderer, which the headless boot has none of', () => {
    boot();
    const entity = abi.ge_entity_create();
    const floats = core._malloc(4 * 9);
    new Float32Array(core.HEAPU8.buffer, floats, 9).set([0, 0, 0, 1, 0, 0, 0, 1, 0]);

    const kMeshBlockBytes = 56;
    const mesh = core._malloc(kMeshBlockBytes);
    const meshBlock = (fields) => {
        const view = new DataView(core.HEAPU8.buffer, mesh, kMeshBlockBytes);
        const order = ['positions', 'normals', 'texCoords', 'tangents', 'colors', 'joints', 'weights', 'morphPositions',
            'morphNormals', 'indices', 'vertexCount', 'indexCount', 'morphCount', 'topology'];
        order.forEach((name, i) => view.setUint32(i * 4, fields[name] ?? 0, true));
        return mesh;
    };
    const triangle = { positions: floats, normals: floats, vertexCount: 3 };

    assert.equal(abi.ge_mesh_create(0), 0);
    assert.match(lastError(), /^ge_mesh_create needs the mesh block\./);
    assert.equal(abi.ge_mesh_create(meshBlock({ vertexCount: 3 })), 0);
    assert.match(lastError(), /^ge_mesh_create: positions and normals are required\./);
    assert.equal(abi.ge_mesh_create(meshBlock({ ...triangle, vertexCount: 2 })), 0);
    assert.match(lastError(), /^ge_mesh_create: a triangle list needs a multiple of 3 corners \(got 2\)\./);
    assert.equal(abi.ge_mesh_create(meshBlock({ ...triangle, topology: 1 })), 0);
    assert.match(lastError(), /^ge_mesh_create: a line list needs a multiple of 2 corners \(got 3\)\./);
    assert.equal(abi.ge_mesh_create(meshBlock({ ...triangle, topology: 3 })), 0);
    assert.match(lastError(), /^ge_mesh_create: topology 3 is not 0 \(triangles\), 1 \(lines\) or 2 \(points\)\./);
    const indices = core._malloc(4 * 3);
    new Uint32Array(core.HEAPU8.buffer, indices, 3).set([0, 1, 7]);
    assert.equal(abi.ge_mesh_create(meshBlock({ ...triangle, indices, indexCount: 3 })), 0);
    assert.match(lastError(), /^ge_mesh_create: index 2 names vertex 7 of 3\./);
    const joints = core._malloc(2 * 4 * 3);
    new Uint16Array(core.HEAPU8.buffer, joints, 12).fill(0);
    assert.equal(abi.ge_mesh_create(meshBlock({ ...triangle, joints })), 0);
    assert.match(lastError(), /^ge_mesh_create: joints and weights come together: pass both or neither\./);
    const weights = core._malloc(4 * 4 * 3);
    new Float32Array(core.HEAPU8.buffer, weights, 12).fill(NaN);
    assert.equal(abi.ge_mesh_create(meshBlock({ ...triangle, joints, weights })), 0);
    assert.match(lastError(), /^ge_mesh_create: a skin weight is not finite\./);
    assert.equal(abi.ge_mesh_create(meshBlock({ ...triangle, morphPositions: floats, morphCount: 65 })), 0);
    assert.match(lastError(), /^ge_mesh_create: 65 morph targets is more than the 64 a mesh can have\./);
    assert.equal(abi.ge_mesh_create(meshBlock({ ...triangle, morphCount: 1 })), 0);
    assert.match(lastError(), /^ge_mesh_create: morph targets need their position deltas\./);
    assert.equal(abi.ge_mesh_create(meshBlock({ ...triangle, morphPositions: floats })), 0);
    assert.match(lastError(), /^ge_mesh_create: morph deltas need a morph target count\./);
    assert.equal(abi.ge_mesh_create(meshBlock({ ...triangle, morphPositions: weights, morphCount: 1 })), 0);
    assert.match(lastError(), /^ge_mesh_create: a morph delta is not finite\./);
    assert.equal(abi.ge_mesh_create(meshBlock(triangle)), 0);
    assert.match(lastError(), /^ge_mesh_create needs the renderer that ge_create brings up/);

    const kMaterialParamsBytes = 160;
    const params = core._malloc(kMaterialParamsBytes);
    const block = new DataView(core.HEAPU8.buffer, params, kMaterialParamsBytes);
    for (let i = 0; i < kMaterialParamsBytes; i += 4) block.setUint32(i, 0, true);
    block.setUint32(40, 4, true);
    assert.equal(abi.ge_material_create(params), 0);
    assert.match(lastError(), /^ge_material_create: shading 4 is not 0 \(standard\), 1 \(unlit\), 2 \(layered\) or 3 \(transmissive\)\./);
    block.setUint32(40, 0, true);
    block.setUint32(44, 5, true);
    assert.equal(abi.ge_material_create(params), 0);
    assert.match(lastError(), /^ge_material_create: alpha mode 5 is not 0 \(opaque\), 1 \(mask\) or 2 \(blend\)\./);
    block.setUint32(44, 2, true);
    block.setUint8(65, 15);
    assert.equal(abi.ge_material_create(params), 0);
    assert.match(lastError(), /^ge_material_create: blend factor 15 is not a MaterialBlendFactor \(0 to 14\)\./);
    block.setUint8(65, 0);
    block.setUint8(69, 5);
    assert.equal(abi.ge_material_create(params), 0);
    assert.match(lastError(), /^ge_material_create: blend operation 5 is not a MaterialBlendOp \(0 to 4\)\./);
    block.setUint8(69, 0);
    block.setFloat32(156, NaN, true);
    assert.equal(abi.ge_material_create(params), 0);
    assert.match(lastError(), /^ge_material_create: a value is not finite\./);
    block.setFloat32(156, 0, true);
    assert.equal(abi.ge_material_create(params), 0);
    assert.match(lastError(), /^ge_material_create needs the renderer that ge_create brings up/);

    assert.equal(abi.ge_material_update(42, params), kFailed);
    assert.match(lastError(), /^ge_material_update: 42 is not a live material handle\./);
    assert.equal(abi.ge_material_destroy(42), kFailed);
    assert.match(lastError(), /^ge_material_destroy: 42 is not a live material handle\./);
    assert.equal(abi.ge_mesh_destroy(42), kFailed);
    assert.match(lastError(), /^ge_mesh_destroy: 42 is not a live mesh handle\./);
    assert.equal(abi.ge_entity_set_renderer(entity, 42, 43), kFailed);
    assert.match(lastError(), /^ge_entity_set_renderer: 42 is not a live mesh handle\./);
    assert.equal(abi.ge_entity_set_renderer(kInvalidEntity - 1n, 42, 43), kFailed);
    assert.match(lastError(), /^ge_entity_set_renderer: entity \d+:\d+ does not exist/);

    for (const pointer of [floats, indices, joints, weights, mesh, params]) core._free(pointer);
    assert.equal(abi.ge_entity_destroy(entity), kOk);
});

test('page skins and morph weights: handles, counts and values are checked, and a skin binds only to a skinned mesh', () => {
    boot();
    const entity = abi.ge_entity_create();
    assert.equal(abi.ge_skin_create(0), 0);
    assert.match(lastError(), /^ge_skin_create: a skin has 1 to 65536 joints \(got 0\)\./);
    const skin = abi.ge_skin_create(2);
    assert.notEqual(skin, 0);

    const kFloatsPerMatrix = 16;
    const matrices = core._malloc(4 * kFloatsPerMatrix * 2);
    const values = new Float32Array(core.HEAPU8.buffer, matrices, kFloatsPerMatrix * 2);
    values.fill(0);
    for (let i = 0; i < 2 * kFloatsPerMatrix; i += 5) values[i] = 1;
    assert.equal(abi.ge_skin_set_pose(skin, matrices, 1), kFailed);
    assert.match(lastError(), new RegExp(`^ge_skin_set_pose: skin ${skin} needs the matrices of its 2 joints \\(got 1\\)\\.`));
    values[3] = Infinity;
    assert.equal(abi.ge_skin_set_pose(skin, matrices, 2), kFailed);
    assert.match(lastError(), /^ge_skin_set_pose: a skin matrix value is not finite\./);
    values[3] = 0;
    assert.equal(abi.ge_skin_set_pose(skin, matrices, 2), kOk);
    assert.equal(abi.ge_skin_set_pose(42, matrices, 2), kFailed);
    assert.match(lastError(), /^ge_skin_set_pose: 42 is not a live skin handle\./);

    assert.equal(abi.ge_entity_set_skin(entity, 42), kFailed);
    assert.match(lastError(), /^ge_entity_set_skin: 42 is not a live skin handle\./);
    assert.equal(abi.ge_entity_set_skin(entity, skin), kFailed);
    assert.match(lastError(), new RegExp(`^ge_entity_set_skin: entity ${entity} draws no mesh; bind one with ge_entity_set_renderer first\\.`));
    assert.equal(abi.ge_entity_set_skin(entity, 0), kOk);
    assert.equal(abi.ge_entity_set_skin(kInvalidEntity - 1n, skin), kFailed);
    assert.match(lastError(), /^ge_entity_set_skin: entity \d+:\d+ does not exist/);

    const weights = core._malloc(4 * 65);
    new Float32Array(core.HEAPU8.buffer, weights, 65).fill(0.5);
    assert.equal(abi.ge_entity_set_morph_weights(entity, weights, 65), kFailed);
    assert.match(lastError(), /^ge_entity_set_morph_weights takes 0 to 64 weights \(got 65\)\./);
    new Float32Array(core.HEAPU8.buffer, weights, 1)[0] = NaN;
    assert.equal(abi.ge_entity_set_morph_weights(entity, weights, 2), kFailed);
    assert.match(lastError(), /^ge_entity_set_morph_weights: a weight is not finite\./);
    new Float32Array(core.HEAPU8.buffer, weights, 1)[0] = 0.25;
    assert.equal(abi.ge_entity_set_morph_weights(entity, weights, 2), kOk);
    assert.equal(abi.ge_entity_set_morph_weights(entity, 0, 0), kOk);

    assert.equal(abi.ge_skin_destroy(skin), kOk);
    assert.equal(abi.ge_skin_destroy(skin), kFailed);
    assert.match(lastError(), new RegExp(`^ge_skin_destroy: ${skin} is not a live skin handle\\.`));
    for (const pointer of [matrices, weights]) core._free(pointer);
    assert.equal(abi.ge_entity_destroy(entity), kOk);
});

test('page textures: the description, pixels and handles are checked first, then the renderer', () => {
    boot();
    const desc = core._malloc(32);
    const words = new Uint32Array(core.HEAPU8.buffer, desc, 8);
    const pixels = core._malloc(32);

    assert.equal(abi.ge_texture_create(0, pixels, 16), 0);
    assert.match(lastError(), /^ge_texture_create needs a texture description\./);
    words.set([0, 2, 0, 0, 0, 0, 0, 0]);
    assert.equal(abi.ge_texture_create(desc, pixels, 16), 0);
    assert.match(lastError(), /^ge_texture_create: the size 0x2 is empty\./);
    words.set([2, 2, 1, 1, 0, 0, 0, 0]);
    assert.equal(abi.ge_texture_create(desc, pixels, 16), 0);
    assert.match(lastError(), /^ge_texture_create: a normal map is not sRGB\./);
    words.set([2, 2, 0, 0, 0, 0, 0, 0]);
    assert.equal(abi.ge_texture_create(desc, pixels, 12), 0);
    assert.match(lastError(), /^ge_texture_create: a 2x2 RGBA8 image is 16 bytes \(got 12\)\./);
    assert.equal(abi.ge_texture_create(desc, pixels, 16), 0);
    assert.match(lastError(), /^ge_texture_create needs the renderer that ge_create brings up/);
    words.set([2, 2, 0, 0, 0, 2, 0, 0]);
    assert.equal(abi.ge_texture_create(desc, pixels, 16), 0);
    assert.match(lastError(), /^ge_texture_create: format 2 is not 0 \(RGBA8\) or 1 \(RGBA16 float\)\./);
    words.set([2, 2, 1, 0, 0, 1, 0, 0]);
    assert.equal(abi.ge_texture_create(desc, pixels, 32), 0);
    assert.match(lastError(), /^ge_texture_create: an RGBA16 float texture holds linear values, so set Srgb to 0 and pass linear pixels\./);
    words.set([2, 2, 0, 0, 0, 1, 0, 0]);
    assert.equal(abi.ge_texture_create(desc, pixels, 16), 0);
    assert.match(lastError(), /^ge_texture_create: a 2x2 RGBA16 float image is 32 bytes \(got 16\)\./);
    assert.equal(abi.ge_texture_create(desc, pixels, 32), 0);
    assert.match(lastError(), /^ge_texture_create needs the renderer that ge_create brings up/);

    assert.equal(abi.ge_texture_update(42, pixels, 16), kFailed);
    assert.match(lastError(), /^ge_texture_update: 42 is not a live texture handle\./);
    assert.equal(abi.ge_texture_destroy(42), kFailed);
    assert.match(lastError(), /^ge_texture_destroy: 42 is not a live texture handle\./);

    const sampling = core._malloc(48);
    assert.equal(abi.ge_material_set_texture(42, 0, 0, 0), kFailed);
    assert.match(lastError(), /^ge_material_set_texture needs a sampling block\./);
    assert.equal(abi.ge_material_set_texture(42, 0, 43, sampling), kFailed);
    assert.match(lastError(), /^ge_material_set_texture: 43 is not a live texture handle\./);
    assert.equal(abi.ge_material_set_texture(42, 0, 0, sampling), kFailed);
    assert.match(lastError(), /^ge_material_set_texture: 42 is not a live material handle\./);

    for (const pointer of [desc, pixels, sampling]) core._free(pointer);
});

test('render targets and frame views: the description, the block and the handles are checked first, then the renderer', () => {
    boot();
    const desc = core._malloc(32);
    const words = new Uint32Array(core.HEAPU8.buffer, desc, 8);
    assert.equal(abi.ge_render_target_create(0), 0);
    assert.match(lastError(), /^ge_render_target_create needs a texture description\./);
    words.set([4, 4, 0, 1, 0, 0, 0, 0]);
    assert.equal(abi.ge_render_target_create(desc), 0);
    assert.match(lastError(), /^ge_render_target_create: usage 1 is not 0 \(color\): a render target holds color\./);
    words.set([0, 4, 0, 0, 0, 0, 0, 0]);
    assert.equal(abi.ge_render_target_create(desc), 0);
    assert.match(lastError(), /^ge_render_target_create: the size 0x4 is empty\./);
    words.set([4, 4, 1, 0, 0, 1, 0, 0]);
    assert.equal(abi.ge_render_target_create(desc), 0);
    assert.match(lastError(), /^ge_render_target_create: an RGBA16 float texture holds linear values/);
    words.set([4, 4, 0, 0, 1, 1, 0, 0]);
    assert.equal(abi.ge_render_target_create(desc), 0);
    assert.match(lastError(), /^ge_render_target_create needs the renderer that ge_create brings up/);
    assert.equal(abi.ge_render_target_resize(42, 8, 8), kFailed);
    assert.match(lastError(), /^ge_render_target_resize: 42 is not a live render target handle\./);
    core._free(desc);

    const camera = componentNamed(reflection(), 'Camera');
    const viewer = abi.ge_entity_create();
    const plain = abi.ge_entity_create();
    assert.equal(abi.ge_component_add(viewer, camera.typeId), kOk);
    const block = core._malloc(72);
    const view = new DataView(core.HEAPU8.buffer, block, 72);
    // A valid canvas view of `viewer`; each case below breaks one field.
    const reset = () => {
        new Uint8Array(core.HEAPU8.buffer, block, 72).fill(0);
        view.setBigUint64(0, viewer, true);
        view.setUint32(12, 1, true);
        [0, 0, 4, 4].forEach((value, i) => view.setInt32(16 + 4 * i, value, true));
        view.setUint32(64, 1, true);
    };
    assert.equal(abi.ge_frame_view(0), kFailed);
    assert.match(lastError(), /^ge_frame_view needs a view block\./);
    reset();
    view.setUint32(12, 4, true);
    assert.equal(abi.ge_frame_view(block), kFailed);
    assert.match(lastError(), /^ge_frame_view: flags 4 name no option; 1 clears the destination, 0 composites over it\./);
    reset();
    view.setInt32(24, 0, true);
    assert.equal(abi.ge_frame_view(block), kFailed);
    assert.match(lastError(), /^ge_frame_view: the viewport 0x4 is empty; give it a width and a height\./);
    reset();
    view.setInt32(40, -1, true);
    assert.equal(abi.ge_frame_view(block), kFailed);
    assert.match(lastError(), /^ge_frame_view: the scissor -1x0 has a negative size\./);
    reset();
    view.setUint32(8, 42, true);
    view.setUint32(64, 2, true);
    assert.equal(abi.ge_frame_view(block), kFailed);
    assert.match(lastError(), /^ge_frame_view: a render target's view draws at 1 or 4 samples, not 2\./);
    reset();
    view.setBigUint64(0, plain, true);
    assert.equal(abi.ge_frame_view(block), kFailed);
    assert.match(lastError(), new RegExp(`^ge_frame_view: entity ${entityText(plain)} has no Camera\\.`));
    reset();
    view.setUint32(8, 42, true);
    assert.equal(abi.ge_frame_view(block), kFailed);
    assert.match(lastError(), /^ge_frame_view: 42 is not a live render target handle\./);
    reset();
    assert.equal(abi.ge_frame_view(block), kFailed);
    assert.match(lastError(), /^ge_frame_view needs the renderer that ge_create brings up\./);
    core._free(block);
    for (const entity of [viewer, plain]) assert.equal(abi.ge_entity_destroy(entity), kOk);
});

// ---- components -------------------------------------------------------------------------

test('components: add with defaults, has, remove, and the errors', () => {
    boot();
    const light = componentNamed(reflection(), 'Light');
    const e = abi.ge_entity_create();
    assert.equal(abi.ge_component_has(e, light.typeId), 0);
    assert.equal(abi.ge_component_add(e, light.typeId), kOk);
    assert.equal(abi.ge_component_has(e, light.typeId), 1);
    assert.equal(abi.ge_component_add(e, light.typeId), kFailed);
    assert.match(lastError(), new RegExp(`^ge_component_add: entity ${entityText(e)} already has a Light`));
    assert.equal(abi.ge_component_remove(e, light.typeId), kOk);
    assert.equal(abi.ge_component_has(e, light.typeId), 0);
    assert.equal(abi.ge_component_remove(e, light.typeId), kFailed);
    assert.match(lastError(), new RegExp(`^ge_component_remove: entity ${entityText(e)} has no Light`));
    assert.equal(abi.ge_component_add(e, 12345n), kFailed);
    assert.match(lastError(), /^ge_component_add: 12345 is not a component this engine reflects/);
    assert.equal(abi.ge_entity_destroy(e), kOk);
});

// ---- animation --------------------------------------------------------------------------

// The playing side needs a skinned model the renderer instantiated: the browser gate's
// viewer-animation-motion step (Tools/Web/web_package_gate.py) runs it on the model viewer.
test('animation: an entity that is not an animated model is refused with the message, and a suspended call refuses them', async () => {
    boot();
    const e = abi.ge_entity_create();
    assert.equal(abi.ge_animation_clips(e), 0);
    assert.match(lastError(), new RegExp(`^ge_animation_clips: entity ${entityText(e)} is not an animated model; call it on the entity scene.load returned`));
    assert.equal(withString('Run', (clip) => abi.ge_animation_play(e, clip, 1)), kFailed);
    assert.match(lastError(), new RegExp(`^ge_animation_play: entity ${entityText(e)} is not an animated model`));
    assert.equal(abi.ge_animation_pause(e), kFailed);
    assert.match(lastError(), new RegExp(`^ge_animation_pause: entity ${entityText(e)} is not an animated model`));
    assert.equal(abi.ge_entity_destroy(e), kOk);
    assert.equal(abi.ge_animation_pause(e), kFailed);
    assert.match(lastError(), new RegExp(`^ge_animation_pause: entity ${entityText(e)} does not exist`));

    const gate = deferred();
    core.smokeGate = gate.promise;
    const suspended = core.ccall('smoke_suspend', 'number', [], [], { async: true });
    try {
        await sleep(10);
        assert.equal(withString('Run', (clip) => abi.ge_animation_play(e, clip, 1)), kFailed);
        assert.match(lastError(), /^ge_animation_play was called while smoke_suspend is suspended/);
    } finally {
        gate.resolve();
        assert.equal(await suspended, 0);
    }
});

// ---- fields -----------------------------------------------------------------------------

function sampleBytes(field, otherEntity) {
    const bytes = new Uint8Array(field.size);
    const view = new DataView(bytes.buffer);
    const elementSize = field.size / field.count;
    for (let i = 0; i < field.count; ++i) {
        const at = i * elementSize;
        switch (field.kind) {
            case 'Bool': view.setUint8(at, 1); break;
            case 'Float': case 'Vec3': case 'Color':
                for (let k = 0; k < elementSize / 4; ++k) view.setFloat32(at + 4 * k, 0.25 + i + k * 1.5, true);
                break;
            case 'Double': view.setFloat64(at, 2.5 + i, true); break;
            case 'EntityHandle': view.setBigUint64(at, otherEntity, true); break;
            case 'String': break;
            default:
                for (let k = 0; k < elementSize; ++k) bytes[at + k] = (17 * (i + k) + 3) & 0x7f;
        }
    }
    if (field.kind === 'String') bytes.set(new TextEncoder().encode('smoke'));
    if (field.enum) {
        // An enum field takes one of its values.
        const value = field.enum[field.enum.length - 1].value;
        if (elementSize === 1) view.setUint8(0, value); else if (elementSize === 2) view.setUint16(0, value, true); else view.setInt32(0, value, true);
    }
    return bytes;
}

test('fields: the bytes of every field kind the registry reflects round-trip, and the errors', () => {
    boot();
    const document = reflection();
    const scanned = JSON.parse(fs.readFileSync(scannerJsonPath, 'utf8'));
    const kinds = [...new Set(scanned.components.flatMap((c) => c.fields.map((f) => f.kind)))].sort();
    const other = abi.ge_entity_create();
    const tried = {};
    const covered = {};
    for (const kind of kinds) {
        tried[kind] = [];
        for (const component of document.components) {
            const field = component.fields.find((f) => f.kind === kind && !f.readOnly);
            if (!field || covered[kind]) continue;
            const typeId = BigInt(component.typeId);
            const e = abi.ge_entity_create();
            if (abi.ge_component_has(e, typeId) !== 1 && abi.ge_component_add(e, typeId) !== kOk) {
                abi.ge_entity_destroy(e);
                continue;
            }
            const fieldId = component.fields.indexOf(field);
            const written = sampleBytes(field, other);
            assert.equal(withBytes(written, (ptr) => abi.ge_field_set(e, typeId, fieldId, ptr)), kOk, `${component.name}.${field.name}: ${lastError()}`);
            const { code, bytes } = readField(e, typeId, fieldId, field.size);
            assert.equal(code, kOk);
            tried[kind].push(`${component.name}.${field.name}`);
            if (Buffer.compare(Buffer.from(bytes), Buffer.from(written)) === 0) covered[kind] = `${component.name}.${field.name}`;
            abi.ge_entity_destroy(e);
        }
    }
    report.fieldKinds = covered;
    // Every kind the scanner emits is held by a component an entity can carry. Pinned: a kind
    // that only a struct with no entity carries turns this red.
    const noEntityComponent = kinds.filter((kind) => tried[kind].length === 0);
    report.fieldKindsOnNoEntityComponent = noEntityComponent;
    assert.deepEqual(noEntityComponent, []);
    for (const kind of kinds.filter((k) => tried[k].length > 0)) {
        assert.ok(covered[kind], `no ${kind} field round-tripped (tried ${tried[kind].join(', ')})`);
    }

    const light = componentNamed(document, 'Light');
    const e = abi.ge_entity_create();
    assert.equal(abi.ge_component_add(e, light.typeId), kOk);
    const out = core._malloc(64);
    assert.equal(abi.ge_field_get(e, light.typeId, light.fields.length, out), kFailed);
    assert.match(lastError(), new RegExp(`^ge_field_get: Light has ${light.fields.length} fields; field ${light.fields.length} does not exist`));
    const name = componentNamed(document, 'Name');
    assert.equal(abi.ge_field_get(e, name.typeId, 0, out), kFailed);
    assert.match(lastError(), new RegExp(`^ge_field_get: entity ${entityText(e)} has no Name`));
    core._free(out);
    assert.equal(abi.ge_component_add(e, name.typeId), kOk);
    const unterminated = new Uint8Array(name.fields[0].size).fill(0x41);
    assert.equal(withBytes(unterminated, (ptr) => abi.ge_field_set(e, name.typeId, 0, ptr)), kFailed);
    assert.match(lastError(), /^ge_field_set: value holds at most \d+ bytes of UTF-8 including its terminating NUL/);
    abi.ge_entity_destroy(e);
    abi.ge_entity_destroy(other);
});

test('a frame\'s field reads and writes allocate nothing once the component has been touched', () => {
    boot();
    const transform = componentNamed(reflection(), 'Transform');
    // The fields the facade reads and writes every frame (ts/src/entity.ts).
    const fields = ['position', 'basis'].map((name) => {
        const index = transform.fields.findIndex((f) => f.tsName === name);
        assert.notEqual(index, -1, `Transform reflects no ${name}`);
        return index;
    });
    const size = Math.max(...fields.map((index) => transform.fields[index].size));
    const e = abi.ge_entity_create();
    const ptr = core._malloc(size);
    try {
        for (const field of fields) {
            assert.equal(abi.ge_field_get(e, transform.typeId, field, ptr), kOk, lastError());
            assert.equal(abi.ge_field_set(e, transform.typeId, field, ptr), kOk, lastError());
        }
        const before = core._smoke_main_thread_mallocs();
        for (let frame = 0; frame < 100; ++frame) {
            for (const field of fields) {
                assert.equal(abi.ge_field_get(e, transform.typeId, field, ptr), kOk);
                assert.equal(abi.ge_field_set(e, transform.typeId, field, ptr), kOk);
            }
        }
        assert.equal(core._smoke_main_thread_mallocs() - before, 0, 'mallocs over 100 frames of get/set pairs');
    } finally {
        core._free(ptr);
        abi.ge_entity_destroy(e);
    }
});

// ---- queries ----------------------------------------------------------------------------

// The driver's buffers for one query's calls, allocated once so a query run allocates nothing here.
const g_QueryBuffers = { ids: 0, strides: 0, columns: 0, count: 0 };

function queryBuffers() {
    if (g_QueryBuffers.ids === 0) {
        g_QueryBuffers.ids = core._malloc(8 * 16);
        g_QueryBuffers.strides = core._malloc(4 * 16);
        g_QueryBuffers.columns = core._malloc(4 * 17);
        g_QueryBuffers.count = core._malloc(4);
    }
    return g_QueryBuffers;
}

// Runs one query over `read` and `write` (typeIds) to its end; calls `visit(ids, columns, count)`
// per chunk with the chunk's entity ids and column addresses. Returns the column strides.
function runQuery(read, write, visit) {
    const { ids, strides, columns, count } = queryBuffers();
    const typeIds = new BigUint64Array(core.HEAPU8.buffer, ids, read.length + write.length);
    [...read, ...write].forEach((id, i) => { typeIds[i] = id; });
    assert.equal(abi.ge_query_begin(ids, read.length, ids + 8 * read.length, write.length, strides), kOk, lastError());
    const strideValues = Array.from(new Uint32Array(core.HEAPU8.buffer, strides, read.length + write.length));
    for (;;) {
        const more = abi.ge_query_next_chunk(columns, count);
        assert.notEqual(more, kFailed, lastError());
        if (more === 0) break;
        const n = new Uint32Array(core.HEAPU8.buffer, count, 1)[0];
        const addresses = Array.from(new Uint32Array(core.HEAPU8.buffer, columns, 1 + read.length + write.length));
        visit(Array.from(new BigUint64Array(core.HEAPU8.buffer, addresses[0], n)), addresses.slice(1), n);
    }
    return strideValues;
}

test('queries: every entity once across the chunks, writes land, and only a write column is stamped', () => {
    boot();
    const document = reflection();
    const transform = componentNamed(document, 'Transform');
    const light = componentNamed(document, 'Light');
    const position = transform.fields.find((f) => f.tsName === 'position');
    assert.ok(position && position.kind === 'WorldPosition' && position.count === 1, 'Transform reflects no WorldPosition position');
    // More entities than one chunk holds, so the walk crosses chunks.
    const entities = Array.from({ length: 600 }, () => {
        const e = abi.ge_entity_create();
        assert.equal(abi.ge_component_add(e, light.typeId), kOk, lastError());
        return e;
    });
    const seen = new Map();
    let chunks = 0;
    const versionsBefore = entities.map((e) => core._smoke_column_version(e, transform.typeId));
    const [lightStride, transformStride] = runQuery([light.typeId, transform.typeId], [], (ids) => {
        ++chunks;
        for (const id of ids) seen.set(id, (seen.get(id) ?? 0) + 1);
    });
    assert.ok(chunks > 1, `600 entities fit one chunk (${chunks})`);
    for (const e of entities) assert.equal(seen.get(e), 1, `entity ${entityText(e)} visited ${seen.get(e) ?? 0} times`);
    assert.equal(seen.size, entities.length, 'the query visited entities without a Light');
    assert.ok(lightStride > 0 && transformStride >= position.offset + position.size, `strides ${lightStride}, ${transformStride}`);
    assert.deepEqual(entities.map((e) => core._smoke_column_version(e, transform.typeId)), versionsBefore,
        'a read-only query stamped Transform');

    // A write column: every entity's position x set through the chunk's memory, as doubles
    // (1e9 + 0.25 has no float32 form, so a narrowed write would not land). A 64-bit id is not
    // a number, so each entity's x is 1e9 + 0.25 plus its position in `entities`.
    const positions = new Map(entities.map((e, i) => [e, i]));
    runQuery([light.typeId], [transform.typeId], (ids, [, transformColumn]) => {
        assert.equal(transformColumn % 8, 0, `the Transform column at ${transformColumn} is not on a double boundary`);
        const doubles = new Float64Array(core.HEAPU8.buffer, transformColumn, (ids.length * transformStride) / 8);
        ids.forEach((id, i) => { doubles[(i * transformStride + position.offset) / 8] = 1e9 + 0.25 + positions.get(id); });
    });
    const out = core._malloc(position.size);
    try {
        for (const [e, index] of positions) {
            assert.equal(abi.ge_field_get(e, transform.typeId, transform.fields.indexOf(position), out), kOk, lastError());
            assert.equal(new Float64Array(core.HEAPU8.buffer, out, 3)[0], 1e9 + 0.25 + index, `entity ${entityText(e)}'s write did not land`);
        }
    } finally {
        core._free(out);
    }
    entities.forEach((e, i) => assert.ok(core._smoke_column_version(e, transform.typeId) > versionsBefore[i],
        `entity ${entityText(e)}'s Transform column was not stamped by the write query`));
    for (const e of entities) abi.ge_entity_destroy(e);
});

test('queries: structural changes and frames are refused while one runs, and the errors', () => {
    boot();
    const document = reflection();
    const transform = componentNamed(document, 'Transform');
    const light = componentNamed(document, 'Light');
    const e = abi.ge_entity_create();
    const refusals = [];
    let resizeError = '';
    runQuery([transform.typeId], [], () => {
        if (refusals.length) return;
        assert.equal(abi.ge_entity_create(), kInvalidEntity);
        refusals.push(['ge_entity_create', lastError()]);
        assert.equal(abi.ge_entity_destroy(e), kFailed);
        refusals.push(['ge_entity_destroy', lastError()]);
        assert.equal(abi.ge_component_add(e, light.typeId), kFailed);
        refusals.push(['ge_component_add', lastError()]);
        assert.equal(abi.ge_component_remove(e, transform.typeId), kFailed);
        refusals.push(['ge_component_remove', lastError()]);
        assert.equal(abi.ge_entity_parent(e, kInvalidEntity), kFailed);
        refusals.push(['ge_entity_parent', lastError()]);
        assert.equal(abi.ge_instantiate_model(1, kInvalidEntity), kInvalidEntity);
        refusals.push(['ge_instantiate_model', lastError()]);
        assert.equal(abi.ge_tick(), kFailed);
        refusals.push(['ge_tick', lastError()]);
        assert.equal(abi.ge_update_assets(), kFailed);
        refusals.push(['ge_update_assets', lastError()]);
        // A resize moves no chunk: it is not refused for the query (here it fails for want of a
        // ge_create, as it does outside a query).
        assert.equal(abi.ge_resize(640, 480, 1), kFailed);
        resizeError = lastError();
    });
    assert.equal(refusals.length, 8, 'the query visited no chunk');
    for (const [call, message] of refusals)
        assert.match(message, new RegExp(`^${call} was called while a query is walking the world's chunks`));
    assert.doesNotMatch(resizeError, /while a query is walking/);
    // The query ended with its last chunk: the world changes again.
    assert.equal(abi.ge_component_add(e, light.typeId), kOk, lastError());

    // A query ended early (a page callback that threw) frees the world as well, and no query
    // starts inside another.
    const ids = core._malloc(16);
    const columns = core._malloc(8);
    const count = core._malloc(4);
    try {
        new BigUint64Array(core.HEAPU8.buffer, ids, 1)[0] = transform.typeId;
        assert.equal(abi.ge_query_begin(ids, 1, 0, 0, columns), kOk, lastError());
        assert.equal(abi.ge_query_next_chunk(columns, count), 1, lastError());
        assert.equal(abi.ge_query_begin(ids, 1, 0, 0, columns), kFailed);
        assert.match(lastError(), /^ge_query_begin: another query is still running/);
        assert.equal(abi.ge_query_end(), kOk);
        assert.equal(abi.ge_entity_destroy(e), kOk, lastError());
        assert.equal(abi.ge_query_next_chunk(columns, count), kFailed);
        assert.match(lastError(), /^ge_query_next_chunk was called with no query running/);
        new BigUint64Array(core.HEAPU8.buffer, ids, 2).set([transform.typeId, transform.typeId]);
        assert.equal(abi.ge_query_begin(ids, 1, ids + 8, 1, columns), kFailed);
        assert.match(lastError(), /^ge_query_begin: a component is listed twice/);
        new BigUint64Array(core.HEAPU8.buffer, ids, 1)[0] = 12345n;
        assert.equal(abi.ge_query_begin(ids, 1, 0, 0, columns), kFailed);
        assert.match(lastError(), /^ge_query_begin: 12345 is not a component this engine reflects/);
        // Counts whose uint32 sum wraps to a small number are refused before any id is read.
        assert.equal(abi.ge_query_begin(ids, 0xffffffff, ids, 2, columns), kFailed);
        assert.match(lastError(), /^ge_query_begin takes 1 to 16 components in all .*\(got 4294967295 read and 2 written\)/);
    } finally {
        for (const ptr of [ids, columns, count]) core._free(ptr);
    }
});

test('a frame\'s query over the same components allocates nothing in the engine once it has run', () => {
    boot();
    const transform = componentNamed(reflection(), 'Transform');
    const entities = Array.from({ length: 300 }, () => abi.ge_entity_create());
    runQuery([], [transform.typeId], () => {});
    const before = core._smoke_main_thread_mallocs();
    for (let frame = 0; frame < 20; ++frame) runQuery([], [transform.typeId], () => {});
    assert.equal(core._smoke_main_thread_mallocs() - before, 0, 'mallocs over 20 queries');
    for (const e of entities) abi.ge_entity_destroy(e);
});

// ---- loads ------------------------------------------------------------------------------

function fetchLanded(id) {
    const entry = core.geUrlFetches?.pending[id];
    return !entry || entry.done;
}

test('a load moves only inside ge_update_assets: status reads change nothing, frames or not', async () => {
    boot();
    const handle = withString(`${serverUrl}/model.glb`, (url) => abi.ge_load_asset(url));
    assert.notEqual(handle, 0, lastError());
    const fetchId = Math.max(...Object.keys(core.geUrlFetches.pending).map(Number));
    const fetchStart = performance.now();
    while (!fetchLanded(fetchId)) {
        assert.equal(abi.ge_asset_status(handle), AssetStatus.Loading);
        await sleep(5);
    }
    const fetchMs = performance.now() - fetchStart;
    // Longer than the decode takes on either build (report.load.longestUpdateMs): a load
    // that could move on a read or between calls has moved by the end of this.
    const readUntil = performance.now() + 1000;
    while (performance.now() < readUntil) {
        assert.equal(abi.ge_asset_status(handle), AssetStatus.Loading, 'a status read or the time between calls moved the load');
        await sleep(20);
    }

    const updates = [];
    let status = AssetStatus.Loading;
    const deadline = performance.now() + 60_000;
    while (status === AssetStatus.Loading && performance.now() < deadline) {
        const start = performance.now();
        assert.equal(abi.ge_update_assets(), kOk, lastError());
        updates.push(performance.now() - start);
        status = abi.ge_asset_status(handle);
        for (let read = 0; read < 10; ++read) assert.equal(abi.ge_asset_status(handle), status, 'a status read moved the load');
        if (status === AssetStatus.Loading) await sleep(5);
    }
    assert.equal(status, AssetStatus.Ready, lastError());
    report.load = {
        modelBytes: fs.statSync(modelPath).size,
        fetchMs: Math.round(fetchMs),
        updateCalls: updates.length,
        longestUpdateMs: Math.round(Math.max(...updates)),
        firstUpdateMs: Math.round(updates[0]),
    };

    assert.equal(abi.ge_instantiate_model(handle, kInvalidEntity), kInvalidEntity);
    assert.match(lastError(), /^ge_instantiate_model needs the renderer that ge_create brings up/);
});

test('a URL loads once: loading it again returns the same load, with no fetch and no rewrite', async () => {
    boot();
    const url = `${serverUrl}/repeat/model.glb`;
    const first = withString(url, (ptr) => abi.ge_load_asset(ptr));
    assert.notEqual(first, 0, lastError());
    let status = AssetStatus.Loading;
    const deadline = performance.now() + 60_000;
    while (status === AssetStatus.Loading && performance.now() < deadline) {
        await sleep(5);
        assert.equal(abi.ge_update_assets(), kOk, lastError());
        status = abi.ge_asset_status(first);
    }
    assert.equal(status, AssetStatus.Ready, lastError());

    // Rewriting the file would let a file watcher reload the asset under the instances that
    // bind its textures; the second load is the first one.
    const again = withString(url, (ptr) => abi.ge_load_asset(ptr));
    assert.equal(again, first);
    assert.equal(abi.ge_asset_status(again), AssetStatus.Ready);
    await sleep(50);
    assert.equal(abi.ge_update_assets(), kOk, lastError());
    assert.equal(served.get('/repeat/model.glb'), 1, 'the URL was fetched again');
});

test('a file the page opened loads through its blob: URL, named by the fragment', async () => {
    boot();
    const blobUrl = URL.createObjectURL(new Blob([fs.readFileSync(modelPath)]));
    assert.equal(withString(blobUrl, (url) => abi.ge_load_asset(url)), 0, 'a blob: URL without a name is refused');
    assert.match(lastError(), /a blob: URL carries the file's name after '#'/);
    const handle = withString(`${blobUrl}#local model.glb`, (url) => abi.ge_load_asset(url));
    assert.notEqual(handle, 0, lastError());
    let status = AssetStatus.Loading;
    const deadline = performance.now() + 60_000;
    while (status === AssetStatus.Loading && performance.now() < deadline) {
        assert.equal(abi.ge_update_assets(), kOk, lastError());
        status = abi.ge_asset_status(handle);
        if (status === AssetStatus.Loading) await sleep(5);
    }
    assert.equal(status, AssetStatus.Ready, lastError());
    URL.revokeObjectURL(blobUrl);
});

test('a load that cannot start or cannot fetch reports why', async () => {
    boot();
    assert.equal(withString('models/robot.glb', (url) => abi.ge_load_asset(url)), 0);
    assert.match(lastError(), /^ge_load_asset needs an absolute URL/);
    assert.equal(withString(`${serverUrl}/model`, (url) => abi.ge_load_asset(url)), 0);
    assert.match(lastError(), /must end in a file name with its extension/);

    const handle = withString(`${serverUrl}/missing.glb`, (url) => abi.ge_load_asset(url));
    assert.notEqual(handle, 0);
    let status = AssetStatus.Loading;
    for (let attempt = 0; attempt < 200 && status === AssetStatus.Loading; ++attempt) {
        await sleep(5);
        assert.equal(abi.ge_update_assets(), kOk);
        status = abi.ge_asset_status(handle);
    }
    assert.equal(status, AssetStatus.Failed);
    assert.match(lastError(), /^ge_asset_status: could not fetch '.*missing\.glb': HTTP 404/);
    assert.equal(abi.ge_asset_status(999999), kFailed);
    assert.match(lastError(), /^ge_asset_status: no load has handle 999999/);
});

// Loads `url` to its end through ge_update_assets; its last status.
async function loadToTheEnd(url) {
    const handle = withString(url, (ptr) => abi.ge_load_asset(ptr));
    assert.notEqual(handle, 0, lastError());
    let status = AssetStatus.Loading;
    const deadline = performance.now() + 60_000;
    while (status === AssetStatus.Loading && performance.now() < deadline) {
        await sleep(5);
        assert.equal(abi.ge_update_assets(), kOk, lastError());
        status = abi.ge_asset_status(handle);
    }
    return status;
}

test('a .gltf whose buffer file is not beside it fails its load, and the next load succeeds', async () => {
    boot();
    assert.equal(await loadToTheEnd(`${serverUrl}/triangle.gltf`), AssetStatus.Failed, 'the load never failed');
    assert.match(lastError(), /^ge_asset_status: the engine could not load '.*triangle\.gltf'/);
    assert.equal(await loadToTheEnd(`${serverUrl}/after-gltf/model.glb`), AssetStatus.Ready, lastError());
});

test('an audio file that does not decode fails its load, and the next load succeeds', async () => {
    boot();
    assert.equal(await loadToTheEnd(`${serverUrl}/corrupt.wav`), AssetStatus.Failed, 'the load never failed');
    assert.match(lastError(), /^ge_asset_status: the engine could not load '.*corrupt\.wav'/);
    assert.equal(await loadToTheEnd(`${serverUrl}/after-wav/model.glb`), AssetStatus.Ready, lastError());
});

// ---- the facade over the real module ----------------------------------------------------

test('the facade over the module: a second scene.load waits for the first to settle', async () => {
    boot();
    const facade = path.join(repoRoot, 'Apps', 'WebLibrary', 'ts', 'dist');
    const { createEngine } = await import(pathToFileURL(path.join(facade, 'src', 'engine.js')).href);
    const { FakeHost, fakeCanvas, settle } = await import(pathToFileURL(path.join(facade, 'test', 'harness.js')).href);

    const calls = [];
    const facadeAbi = {
        get HEAPU8() { return core.HEAPU8; },
        _malloc: abi._malloc,
        _free: abi._free,
        // The two calls that need a page: the engine is already up from the headless boot,
        // and the canvas is a stand-in.
        ge_create: async () => kOk,
        ge_resize: () => kOk,
    };
    for (const name of ['ge_tick', 'ge_update_assets', 'ge_shutdown', 'ge_load_asset', 'ge_asset_status', 'ge_instantiate_model',
        'ge_entity_create', 'ge_entity_bounds', 'ge_entity_destroy', 'ge_entity_parent', 'ge_component_add', 'ge_component_remove',
        'ge_component_has', 'ge_field_get', 'ge_field_set', 'ge_reflection_json', 'ge_last_error']) {
        facadeAbi[name] = (...args) => {
            calls.push(name);
            return abi[name](...args);
        };
    }
    class LocalHost extends FakeHost {
        resolveUrl(url) { return new URL(url, `${serverUrl}/`).href; }
    }
    const host = new LocalHost();
    const engine = await createEngine({ canvas: fakeCanvas() }, host, async () => facadeAbi, { version: '0.0.0', fingerprint: null });

    const first = engine.scene.load('model.glb');
    const second = engine.scene.load('missing.glb');
    const outcomes = [];
    first.then(() => outcomes.push('first resolved'), (error) => outcomes.push(`first rejected: ${error.message}`));
    second.then(() => outcomes.push('second resolved'), (error) => outcomes.push(`second rejected: ${error.message}`));

    for (let step = 0; step < 4000 && outcomes.length < 2; ++step) {
        await settle();
        if (outcomes.length === 0) assert.equal(calls.filter((c) => c === 'ge_load_asset').length, 1, 'the second load started before the first settled');
        host.fireFrames(step * 16);
    }
    assert.equal(outcomes.length, 2, `the loads never settled: ${outcomes.join('; ')}`);
    assert.match(outcomes[0], /^first rejected: .*ge_instantiate_model needs the renderer/);
    assert.match(outcomes[1], /^second rejected: .*could not fetch '.*missing\.glb': HTTP 404/);
    const loads = calls.map((c, i) => [c, i]).filter(([c]) => c === 'ge_load_asset').map(([, i]) => i);
    const instantiate = calls.indexOf('ge_instantiate_model');
    assert.equal(loads.length, 2);
    assert.ok(instantiate > loads[0] && instantiate < loads[1], 'the second ge_load_asset ran before the first load settled');
});

function near3(actual, expected, tolerance, what) {
    actual.forEach((value, i) => assert.ok(Math.abs(value - expected[i]) <= tolerance, `${what}: [${actual}] is not [${expected}]`));
}

test('the facade over the module: a position keeps its doubles, the basis is in the engine\'s order, and bounds compose both', async () => {
    boot();
    const facade = path.join(repoRoot, 'Apps', 'WebLibrary', 'ts', 'dist');
    const { createEngine } = await import(pathToFileURL(path.join(facade, 'src', 'engine.js')).href);
    const { FakeHost, fakeCanvas } = await import(pathToFileURL(path.join(facade, 'test', 'harness.js')).href);
    const facadeAbi = { get HEAPU8() { return core.HEAPU8; }, _malloc: abi._malloc, _free: abi._free, ge_create: async () => kOk, ge_resize: () => kOk };
    for (const name of ['ge_tick', 'ge_update_assets', 'ge_shutdown', 'ge_entity_create', 'ge_entity_bounds', 'ge_entity_destroy',
        'ge_entity_parent', 'ge_entity_children', 'ge_component_add', 'ge_component_remove', 'ge_component_has', 'ge_field_get',
        'ge_field_set', 'ge_reflection_json', 'ge_last_error']) {
        facadeAbi[name] = abi[name];
    }
    const engine = await createEngine({ canvas: fakeCanvas() }, new FakeHost(), async () => facadeAbi, { version: '0.0.0', fingerprint: null });
    // 1e9 + 0.25 has no float32 form: a position or a bounds box narrowed anywhere loses the quarter.
    const anchor = 1e9 + 0.25;
    const out = core._malloc(24);
    // Where the engine itself puts the entity's local point (x, y, z).
    const enginePoint = (entity, x, y, z) => {
        assert.equal(core._smoke_transform_point(entity.engineId, x, y, z, out), 0);
        return [...new Float64Array(core.HEAPU8.buffer, out, 3)];
    };
    try {
        const box = engine.scene.create('box');
        box.transform.position.set(anchor, 0, 0);
        assert.equal(box.transform.position.x, anchor);
        assert.deepEqual(enginePoint(box, 0, 0, 0), [anchor, 0, 0], 'the engine reads another position');

        // The facade's turn, judged by the engine: rotateY(90) turns local +Z onto +X.
        box.transform.rotateY(90);
        near3(enginePoint(box, 0, 0, 1), [anchor + 1, 0, 0], 1e-6, 'local +Z');
        near3(enginePoint(box, 1, 0, 0), [anchor, 0, -1], 1e-6, 'local +X');

        // A turn about an oblique axis with an uneven scale, written by the engine: every element
        // of the basis differs from its transposed partner, so the facade reads the scale only in the engine's order.
        assert.equal(core._smoke_set_rotation_scale(box.engineId, 1, 2, 3, 40, 1, 2, 3), 0);
        const { scale, rotation } = box.transform;
        near3([scale.x, scale.y, scale.z], [1, 2, 3], 1e-5, 'the scale the engine wrote');
        const axes = [[1, 0, 0], [0, 1, 0], [0, 0, 1]];
        const before = axes.map((axis) => enginePoint(box, ...axis));
        rotation.set(rotation.x, rotation.y, rotation.z);
        axes.forEach((axis, i) => near3(enginePoint(box, ...axis), before[i], 1e-5, `axis ${i} after the facade wrote its own rotation back`));

        // Bounds: a box the engine holds (set here as a mesh would) at center (1, 0, 0), half (1, 2, 3).
        const lamp = engine.scene.create('lamp');
        lamp.transform.position.set(anchor, 0, 0);
        lamp.transform.rotateY(90);
        assert.equal(core._smoke_set_local_bounds(lamp.engineId, 1, 0, 0, 1, 2, 3), 0);
        const bounds = lamp.bounds;
        near3([bounds.center.x, bounds.center.y, bounds.center.z], enginePoint(lamp, 1, 0, 0), 1e-6, 'the bounds center');
        near3([bounds.center.x, bounds.center.y, bounds.center.z], [anchor, 0, -1], 1e-6, 'the bounds center');
        near3([bounds.size.x, bounds.size.y, bounds.size.z], [6, 4, 2], 1e-5, 'the bounds size');
    } finally {
        core._free(out);
    }
});
