import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';
import { test } from 'node:test';

const host = new URL('../../Managed/Scripting.Web/EditorHost/main.mjs', import.meta.url);
const source = await readFile(host, 'utf8');
const AsyncFunction = (async () => {}).constructor;
const start = new AsyncFunction('navigator', 'globalThis', 'document', 'console', 'loadRuntime',
    source.replace("import { localRecovery } from './recovery.mjs';", '').replace("import('./_framework/dotnet.js')", 'loadRuntime()').replaceAll('import.meta.url', '""'));

async function boot(storage) {
    const events = [];
    const elements = {
        msg: {style: {}, set textContent(text) { events.push(text); }},
        bar: {remove() { events.push('stopped'); }},
    };
    const document = { getElementById: id => elements[id] };
    const console = {error() {}};
    const page = {Module: {}, crossOriginIsolated: true, SharedArrayBuffer};
    const dotnet = { withConfig() { events.push('runtime'); throw new Error('test runtime'); } };
    await start({storage, gpu: {}}, page, document, console, async () => ({dotnet}));
    return events;
}

test('storage denial stops before starting workers and tells the user how to recover', async () => {
    for (const storage of [undefined, {getDirectory: async () => { throw new Error('blocked'); }}]) {
        const events = await boot(storage);
        assert.ok(!events.includes('runtime'));
        assert.ok(events.some(text => text.includes('regular browser window')));
        assert.ok(events.includes('stopped'));
    }
});

test('accessible storage advances to the runtime and a startup error stops the progress bar', async () => {
    const events = await boot({getDirectory: async () => ({})});
    assert.equal(events[0], 'Checking project storage…');
    assert.ok(events.indexOf('Starting runtime…') < events.indexOf('runtime'));
    assert.ok(events.some(text => text.includes('test runtime')));
    assert.ok(events.includes('stopped'));
});
