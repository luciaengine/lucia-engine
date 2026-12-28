// ClusterLodStream unit tests: progressive fetch, concurrency cap, LRU eviction under byte budget,
// abort/dispose cleanup, hash verification, and residency stat reporting.

import assert from 'node:assert/strict';
import test from 'node:test';
import { ClusterLodStream } from '../dist/src/three/cluster-stream.js';
import { StubAbi } from '../dist/test/stub-abi.js';

function fnv1a64Hex(bytes) {
    let hash = 0xcbf29ce484222325n;
    for (const byte of bytes) hash = ((hash ^ BigInt(byte)) * 0x100000001b3n) & 0xffffffffffffffffn;
    return `0x${hash.toString(16).padStart(16, '0')}`;
}

function makePayload(seed, byteLength) {
    const out = new Uint8Array(byteLength);
    for (let i = 0; i < byteLength; ++i) out[i] = (seed * 31 + i) & 0xff;
    return out;
}

function makeManifest(pageCount, byteLength = 64) {
    const payloads = [];
    const pages = [];
    let offset = 0;
    for (let i = 0; i < pageCount; ++i) {
        const bytes = makePayload(i + 1, byteLength);
        payloads.push(bytes);
        pages.push({
            pageIndex: i,
            lodLevel: i % 3,
            offset,
            byteLength,
            vertexBytes: Math.floor(byteLength / 2),
            indexBytes: byteLength - Math.floor(byteLength / 2),
            fnv1a64: fnv1a64Hex(bytes),
        });
        offset += byteLength;
    }
    return {
        manifest: {
            format: 'geclod',
            version: 1,
            containerUrl: 'https://assets.example/model.gclod',
            pageCount,
            pages,
        },
        payloads,
    };
}

function createRangeFetch(payloads, pages, hooks = {}) {
    return async (url, init = {}) => {
        const range = init.headers?.Range ?? init.headers?.range;
        assert.ok(range, `expected Range header for ${url}`);
        const match = /^bytes=(\d+)-(\d+)$/.exec(range);
        assert.ok(match, `malformed Range header: ${range}`);
        const start = Number(match[1]);
        const end = Number(match[2]);
        const index = pages.findIndex((p) => p.offset === start && p.offset + p.byteLength - 1 === end);
        assert.ok(index >= 0, `no page matches range ${range}`);
        if (hooks.onStart) await hooks.onStart(index, init.signal);
        return new Response(payloads[index], { status: 206 });
    };
}

test('progressive fetch enforces concurrency cap and reports residency stats', async () => {
    const abi = new StubAbi();
    const { manifest, payloads } = makeManifest(6, 64);
    let inFlight = 0;
    let peakInFlight = 0;
    const loaded = [];
    const target = { name: 'mesh', userData: {} };

    const stream = new ClusterLodStream({
        abi,
        manifest,
        byteBudget: 6 * 64,
        maxConcurrency: 2,
        target,
        onPageLoaded: (page, bytes) => {
            loaded.push(page.pageIndex);
            assert.deepEqual(bytes, payloads[page.pageIndex]);
        },
        fetch: createRangeFetch(payloads, manifest.pages, {
            onStart: async () => {
                ++inFlight;
                peakInFlight = Math.max(peakInFlight, inFlight);
                await new Promise((r) => setTimeout(r, 15));
                --inFlight;
            },
        }),
    });

    const stats = await stream.requestPages([0, 1, 2, 3, 4, 5]);
    assert.equal(peakInFlight, 2);
    assert.equal(loaded.length, 6);
    assert.equal(stats.residentPages, 6);
    assert.equal(stats.residentBytes, 6 * 64);
    assert.equal(stats.queuedBytes, 0);
    assert.equal(stats.evictedPages, 0);
    assert.equal(stats.droppedPages, 0);
    assert.equal(stats.budgetBytes, 6 * 64);
    assert.equal(stats.pageCount, 6);
    assert.equal(stats.assetCount, 1);
    assert.deepEqual(target.userData.luciaClusterLod.residentPages, 6);

    // Coarser lodLevel (0) loads before finer levels (2).
    assert.equal(manifest.pages[loaded[0]].lodLevel, 0);
    assert.equal(manifest.pages[loaded[loaded.length - 1]].lodLevel, 2);

    stream.dispose();
    assert.equal(stream.disposed, true);
    assert.equal(target.userData.luciaClusterLod, undefined);
});

test('LRU eviction stays within byte budget and tracks evicted pages', async () => {
    const abi = new StubAbi();
    const { manifest, payloads } = makeManifest(4, 100);
    // All same lodLevel so caller order is preserved deterministically.
    for (const p of manifest.pages) p.lodLevel = 0;
    const evicted = [];

    const stream = new ClusterLodStream({
        abi,
        manifest,
        byteBudget: 200,
        maxConcurrency: 1,
        onPageEvicted: (pageIndex) => evicted.push(pageIndex),
        fetch: createRangeFetch(payloads, manifest.pages),
    });

    // Load 0 and 1 -> resident [0, 1]
    await stream.requestPages([0, 1]);
    assert.equal(stream.isPageResident(0), true);
    assert.equal(stream.isPageResident(1), true);

    // Touch 0 so 1 becomes the LRU victim.
    await stream.requestPages([0]);

    // Load 2 -> evicts 1, resident [0, 2]
    const stats = await stream.requestPages([2]);
    assert.equal(stats.residentPages, 2);
    assert.equal(stats.residentBytes, 200);
    assert.equal(stats.evictedPages, 1);
    assert.equal(stream.isPageResident(0), true);
    assert.equal(stream.isPageResident(1), false);
    assert.equal(stream.isPageResident(2), true);
    assert.deepEqual(evicted, [1]);

    // Manual eviction reduces residency and increments evicted count.
    stream.evictPage(0);
    const afterManual = stream.getStats();
    assert.equal(afterManual.residentPages, 1);
    assert.equal(afterManual.residentBytes, 100);
    assert.equal(afterManual.evictedPages, 2);
    stream.dispose();
});

test('corrupted payload hash and oversized pages are dropped safely', async () => {
    const abi = new StubAbi();
    const { manifest, payloads } = makeManifest(2, 64);
    const badPayloads = [payloads[0].slice(), payloads[1].slice()];
    badPayloads[0][0] ^= 0xff; // FNV-1a mismatch

    const stream = new ClusterLodStream({
        abi,
        manifest,
        byteBudget: 64,
        maxConcurrency: 1,
        fetch: createRangeFetch(badPayloads, manifest.pages),
    });

    const afterBad = await stream.requestPages([0]);
    assert.equal(afterBad.residentPages, 0);
    assert.equal(afterBad.droppedPages, 1);

    const afterGood = await stream.requestPages([1]);
    assert.equal(afterGood.residentPages, 1);
    assert.equal(afterGood.residentBytes, 64);
    stream.dispose();

    // Oversized page is dropped before upload without throwing.
    const small = new ClusterLodStream({
        abi,
        manifest,
        byteBudget: 32,
        fetch: createRangeFetch(payloads, manifest.pages),
    });
    const oversizedStats = await small.requestPages([0]);
    assert.equal(oversizedStats.residentPages, 0);
    assert.equal(oversizedStats.droppedPages, 1);
    small.dispose();
});

test('abort and dispose cancel in-flight fetches and release the native handle', async () => {
    const abi = new StubAbi();
    const { manifest, payloads } = makeManifest(3, 64);
    let abortedCount = 0;

    const stream = new ClusterLodStream({
        abi,
        manifest,
        byteBudget: 256,
        maxConcurrency: 2,
        fetch: createRangeFetch(payloads, manifest.pages, {
            onStart: async (_idx, signal) => {
                await new Promise((resolve, reject) => {
                    const timer = setTimeout(resolve, 5000);
                    signal.addEventListener('abort', () => {
                        clearTimeout(timer);
                        ++abortedCount;
                        reject(new DOMException('Aborted', 'AbortError'));
                    });
                });
            },
        }),
    });

    const pending = stream.requestPages([0, 1, 2]);
    // Give fetch loop a microtask to start active requests.
    await new Promise((r) => setTimeout(r, 10));
    assert.ok(stream.getStats().queuedBytes > 0);

    stream.abort();
    const afterAbort = await pending;
    assert.ok(abortedCount >= 1);
    assert.equal(afterAbort.queuedBytes, 0);
    assert.equal(afterAbort.residentPages, 0);

    const handle = stream.handle;
    stream.dispose();
    // Second dispose is a safe no-op.
    stream.dispose();
    assert.equal(abi.calls.filter((c) => c === `ge_cluster_lod_release(${handle})`).length, 1);
});
