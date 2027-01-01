import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';
import { test } from 'node:test';

const host = new URL('../../Managed/Scripting.Web/EditorHost/main.mjs', import.meta.url);
const source = await readFile(host, 'utf8');
const begin = source.indexOf('function createScriptSession(');
const end = source.indexOf('async function prepareStorage(', begin);
assert.ok(begin >= 0 && end > begin);
const createScriptSession = new Function(source.slice(begin, end) + ';return createScriptSession;')();

async function open({ compileError, current = true } = {}) {
    const calls = [];
    const engine = {
        ccall(name, type, signature, values) {
            if (name === 'GeBeginBrowserScriptDispatch') return 42;
            if (name === 'GeEndBrowserScriptDispatch') return;
            calls.push([name, ...values]);
            return current;
        },
    };
    const game = {
        Compile(sources) { calls.push(['compile', sources]); return compileError; },
        Start(world) { calls.push(['start', world]); },
        Tick(seconds) { calls.push(['tick', seconds]); },
        Stop() { calls.push(['stop']); },
    };
    const session = createScriptSession(engine, async () => () => game);
    session.start(41, 'project');
    await Promise.resolve();
    await session.runPending();
    session.tick(0.125);
    await session.runPending();
    return { calls, session };
}

test('scene values bind on the native thread after module registration and before OnCreate', async () => {
    const { calls, session } = await open();
    assert.deepEqual(calls, [
        ['compile', 'project'], ['GeBindBrowserScriptComponents', 41], ['start', 41], ['tick', 0.125],
    ]);
    assert.equal(session.requestStop(), false);
    await session.runPending();
    assert.equal(session.requestStop(), true);
    session.start(42, 'again');
    await session.runPending();
    assert.deepEqual(calls.slice(4), [
        ['stop'], ['compile', 'again'], ['GeBindBrowserScriptComponents', 42], ['start', 42],
    ]);
});

test('compile errors do not bind stale components or start the game', async () => {
    const { calls } = await open({ compileError: 'bad script' });
    assert.deepEqual(calls, [['compile', 'project'], ['GeReportBrowserScriptError', 'bad script']]);
});

test('a replaced world cancels the prepared assembly before any gameplay code runs', async () => {
    const { calls, session } = await open({ current: false });
    assert.deepEqual(calls.map(call => call[0]), [
        'compile', 'GeBindBrowserScriptComponents', 'GeReportBrowserScriptError', 'stop',
    ]);
    assert.equal(session.requestStop(), true);
});

test('each script entry owns a separate dispatch until the managed worker returns, even on failure', async () => {
    const order = [];
    let ticket = 0;
    const engine = {
        ccall(name, type, signature, args) {
            if (name === 'GeBeginBrowserScriptDispatch') return ++ticket;
            if (name === 'GeEndBrowserScriptDispatch') order.push('end ' + args[0]);
            return true;
        },
    };
    const game = {
        Compile(_, id) { order.push('compile ' + id); },
        Start(_, id) { order.push('start ' + id); },
        async Tick(_, id) {
            await Promise.resolve();
            order.push('tick ' + id);
            throw new Error('test tick');
        },
        Stop(id) { order.push('stop ' + id); },
    };
    const session = createScriptSession(engine, async () => () => game);
    session.start(41, 'project');
    await Promise.resolve();
    await session.runPending();
    session.tick(0.125);
    await session.runPending();
    assert.deepEqual(order, ['compile 1', 'end 1', 'start 2', 'end 2', 'tick 3', 'end 3', 'stop 4', 'end 4']);
    assert.equal(session.requestStop(), true);
});

test('preview prefetch shares the download and defers installation to the Play boundary', async () => {
    const calls = [];
    const engine = { ccall: () => 1 };
    const session = createScriptSession(engine, async () => {
        calls.push('fetch');
        return () => {
            calls.push('install');
            return { Compile() {}, Start() { calls.push('start'); } };
        };
    });
    session.prefetch();
    session.prefetch();
    await session.runPending();
    assert.deepEqual(calls, ['fetch']);
    session.start(1, 'source');
    await Promise.resolve();
    assert.deepEqual(calls, ['fetch']);
    await session.runPending();
    session.prefetch();
    assert.deepEqual(calls, ['fetch', 'install', 'start']);
});

test('failed speculative download can retry on Play', async () => {
    let attempts = 0;
    const session = createScriptSession({ ccall: () => 1 }, async () => {
        if (++attempts === 1) throw new Error('offline');
        return () => ({ Compile() {}, Start() {} });
    });
    session.prefetch();
    await Promise.resolve();
    session.start(1, 'source');
    await Promise.resolve();
    await session.runPending();
    assert.equal(attempts, 2);
    assert.equal(session.running, true);
});
