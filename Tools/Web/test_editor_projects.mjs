import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';
import { test } from 'node:test';

const host = new URL('../../Managed/Scripting.Web/EditorHost/main.mjs', import.meta.url);
const source = await readFile(host, 'utf8');
const begin = source.indexOf('function createProjectAccess(');
const end = source.indexOf('function showProjectNotice(', begin);
assert.ok(begin >= 0 && end > begin, 'The browser host must coordinate project access across tabs');
const createProjectAccess = new Function(source.slice(begin, end) + ';return createProjectAccess;')();

// A separate lock manager for hosts that run the tests without the Web Locks API.
function lockManager() {
    const held = new Set();
    let startup = Promise.resolve();
    return {
        async request(name, options, callback) {
            if (typeof options === 'function') {
                assert.equal(name, 'lucia:editor:startup');
                const next = startup.then(options);
                startup = next.catch(() => {});
                return next;
            }
            assert.equal(options.ifAvailable, true);
            if (held.has(name))
                return callback(null);
            held.add(name);
            try {
                return await callback({name});
            } finally {
                held.delete(name);
            }
        },
    };
}

function tabs() {
    const locks = globalThis.navigator?.locks ?? lockManager();
    const notices = [];
    const tab = () => createProjectAccess(locks, message => notices.push(message));
    return { a: tab(), b: tab(), notices };
}

test('two tabs can edit separate projects while a second writer is refused', async () => {
    const {a, b, notices} = tabs();
    assert.equal(await a.reserve('/project/Harbor'), true);
    await a.finish(true);
    assert.equal(await b.reserve('/project/Harbor/'), false);
    assert.match(notices[0], /another tab/);
    assert.equal(await b.reserve('/project/Beach'), true);
    await b.finish(true);
    assert.equal(await a.reserve('/project/Beach'), false);
    await a.close();
    assert.equal(await b.reserve('/project/Harbor'), true);
    await b.finish(true);
    await b.close();
});

test('simultaneous initial startups copy the starter project one at a time', async () => {
    const {a, b} = tabs();
    const events = [];
    const start = tab => tab.start([], async () => {
        events.push('begin');
        await new Promise(resolve => setImmediate(resolve));
        events.push('end');
    });
    await Promise.all([start(a), start(b)]);
    assert.deepEqual(events, ['begin', 'end', 'begin', 'end']);
});

test('an explicit reset protects the starter project and hands it to the opening tab', async () => {
    const {a, b} = tabs();
    const path = '/project/WebSmoke';
    await a.start([path], async () => {
        assert.equal(await b.reserve(path), false);
        assert.equal(await a.reserve(path), true);
    });
    await assert.rejects(b.start(['/project/Other', path], () => assert.fail('reset')), /other tab/);
    assert.equal(await a.reserve('/project/Other'), true);
    await a.close();
    await assert.rejects(b.start([path], () => { throw new Error('test failure'); }), /test failure/);
    assert.equal(await a.reserve(path), true);
    await a.close();
});

test('a project stays reserved through creation, a canceled switch and rollback', async () => {
    const {a, b} = tabs();
    assert.equal(await a.reserve('/project/Pier', true), true);
    assert.equal(await b.reserve('/project/Pier', true), false);
    assert.equal(await a.reserve('/project/Pier'), true);
    await a.finish(true);
    assert.equal(await a.reserve('/project/Other'), true);
    assert.equal(await b.reserve('/project/Pier'), false);
    await a.finish(false);
    assert.equal(await b.reserve('/project/Other'), true);
    await b.finish(false);
    assert.equal(await b.reserve('/project/Pier'), false);
    assert.equal(await a.reserve('/project/Other'), true);
    await a.finish(true);
    assert.equal(await b.reserve('/project/Pier'), true);
    await a.close();
    await b.close();
});

test('deletion or import cannot replace the other tab’s files and holds the lock until the write finishes', async () => {
    const {a, b} = tabs();
    const folder = '/project/Island';
    assert.equal(await a.reserve(folder), true);
    await a.finish(true);
    assert.equal(await b.write(folder, () => assert.fail('overwritten')), false);
    await a.close();
    assert.equal(await b.write(folder, async () => {
        assert.equal(await a.reserve(folder), false);
    }), true);
    await assert.rejects(b.write(folder, () => { throw new Error('test failure'); }), /test failure/);
    assert.equal(await a.reserve(folder), true);
    await a.close();
});
