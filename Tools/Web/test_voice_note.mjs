import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';
import { test } from 'node:test';

const input = new URL('../../Engine/Modules/Audio/Source/VoiceNote_Web.h', import.meta.url);

async function fixture({ deny = false, delayed = false, playbackFails = false } = {}) {
    const source = await readFile(input, 'utf8');
    const functions = {};
    let grant;
    let stops = 0;
    let paused = 0;
    const urls = new Set();
    const events = new Map();
    const stream = { getTracks: () => [{ stop: () => ++stops }] };
    const scope = {
        Module: {},
        navigator: { mediaDevices: { getUserMedia: async request => {
            assert.deepEqual(request, { audio: true });
            if (deny) throw new Error('declined');
            return delayed ? new Promise(resolve => { grant = () => resolve(stream); }) : stream;
        } } },
        MediaRecorder: class {
            state = 'inactive';
            start() { this.state = 'recording'; }
            stop() {
                this.state = 'inactive';
                this.ondataavailable?.({ data: new Blob(['recording']) });
                this.onstop?.();
            }
        },
        OfflineAudioContext: class {
            async decodeAudioData(bytes) {
                assert.ok(bytes.byteLength);
                return { numberOfChannels: 2, length: 5, getChannelData: ch =>
                    new Float32Array([0.25, ch ? -1 : 1, 0.5, 0, 0.9]) };
            }
        },
        Audio: class {
            play() { return playbackFails ? Promise.reject(new Error('unsupported')) : Promise.resolve(); }
            pause() { ++paused; }
        },
        URL: {
            createObjectURL(blob) { assert.ok(blob.size); urls.add('sample'); return 'sample'; },
            revokeObjectURL(url) { urls.delete(url); },
        },
        HEAPF32: new Float32Array(20),
        HEAPU8: new Uint8Array(20),
        document: { hidden: false },
        addEventListener: (key, fn) => events.set(key, fn),
        removeEventListener: (key, fn) => { if (fn === events.get(key)) events.delete(key); },
    };
    scope.document.addEventListener = scope.addEventListener;
    scope.document.removeEventListener = scope.removeEventListener;
    for (const [, name, args, body] of source.matchAll(/EM_JS\(\w+, (GeVoiceNote\w+), \(([^)]*)\), \{([\s\S]*?)\n\}\);/g)) {
        const params = args.split(',').map(arg => arg.trim().split(' ').at(-1));
        functions[name.slice('GeVoiceNote'.length)] =
            new Function(...Object.keys(scope), ...params, body).bind(null, ...Object.values(scope));
    }
    return { ...functions, scope, events, urls, grant: () => grant(), stops: () => stops, paused: () => paused };
}

const settle = () => new Promise(resolve => setImmediate(resolve));

test('permission denial and late approval after cancel never leave a live track', async () => {
    const no = await fixture({ deny: true });
    const first = no.Start(0, 0, 24000, 1440000);
    await settle();
    assert.equal(no.Phase(first), 6);
    assert.equal(no.Error(first), 1);
    no.Cancel(first);
    const late = await fixture({ delayed: true });
    const id = late.Start(0, 0, 24000, 1440000);
    assert.equal(late.Phase(id), 1);
    late.Cancel(id);
    late.grant();
    await settle();
    assert.equal(late.stops(), 1);
    assert.equal(late.Phase(id), 0);
    assert.equal(late.events.size, 0);
});

test('recording stops capture before decoding, averages channels and bounds every copy', async () => {
    const note = await fixture();
    const id = note.Start(0, 0, 24000, 1440000);
    await settle();
    assert.equal(note.Phase(id), 2);
    note.Finish(id);
    assert.equal(note.stops(), 1);
    await settle();
    assert.equal(note.Phase(id), 5);
    assert.equal(note.Copy(id, 4, 3), 3);
    assert.deepEqual([...note.scope.HEAPF32.slice(0, 5)], [0, 0.25, 0, 0.5, 0]);
    note.Cancel(id);
    assert.equal(note.Phase(id), 0);
    assert.equal(note.stops(), 1);
    assert.equal(note.events.size, 0);
});

test('hiding the tab releases capture even if the editor frame loop is paused', async () => {
    const note = await fixture();
    const id = note.Start(0, 0, 24000, 1440000);
    await settle();
    note.scope.document.hidden = true;
    note.events.get('visibilitychange')();
    await settle();
    assert.equal(note.stops(), 1);
    assert.ok([0, 5].includes(note.Phase(id)));
    note.Cancel(id);
    assert.equal(note.events.size, 0);
});

test('playback releases the blob on stop or decoding failure', async () => {
    for (const playbackFails of [false, true]) {
        const note = await fixture({ playbackFails });
        const id = note.Start(1, 12, 24000, 1440000);
        await settle();
        assert.equal(note.Phase(id), playbackFails ? 6 : 4);
        note.Cancel(id);
        assert.equal(note.urls.size, 0);
        assert.equal(note.events.size, 0);
        assert.equal(note.paused(), 1);
    }
});
