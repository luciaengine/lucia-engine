// Tests for WebGPU pre-download capability probing, adaptive quality tiers, and HDR status reporting.

import assert from 'node:assert/strict';
import test from 'node:test';
import { createEngine } from '../dist/src/engine.js';
import { StubAbi } from '../dist/test/stub-abi.js';
import { FakeHost, fakeCanvas } from '../dist/test/harness.js';

const kStamp = { version: '0.1.0', fingerprint: null };

test('pre-download probe rejects before calling loadCore when API, adapter, or device is unavailable', async () => {
    for (const [stage, reason, fix] of [
        ['api', 'This browser has no WebGPU.', 'Use a current Chrome or Edge.'],
        ['adapter', 'No WebGPU graphics adapter is available.', 'Enable hardware acceleration.'],
        ['device', 'WebGPU device creation failed.', 'Reload the page.'],
    ]) {
        const host = new FakeHost();
        host.probeWebGPU = async () => ({ supported: false, stage, reason, fix });
        let loaded = false;
        await assert.rejects(
            createEngine({ canvas: fakeCanvas() }, host, async () => { loaded = true; return new StubAbi(); }, kStamp),
            (err) => err.code === 'NoWebGPU' && err.message.includes(reason) && err.message.includes(fix),
        );
        assert.equal(loaded, false, `loadCore must not run when WebGPU fails at stage '${stage}'`);
    }
});

test('explicit quality tiers cap DPR and drawing buffer budget', async () => {
    const host = new FakeHost();
    host.dpr = 3;
    const canvas = Object.assign(fakeCanvas(), { clientWidth: 2000, clientHeight: 1500 });
    const abi = new StubAbi();
    const engine = await createEngine({ canvas, quality: 'low' }, host, async () => abi, kStamp);

    assert.equal(engine.quality.mode, 'low');
    assert.equal(engine.quality.active, 'low');
    const [w, h, ratio] = abi.lastResize;
    assert.equal(w, 2000);
    assert.equal(h, 1500);
    assert.ok(w * h * ratio * ratio <= 1280 * 720 + 1, `low tier exceeded budget: ${w * h * ratio * ratio}`);

    const next = engine.quality.setTier('high');
    assert.equal(next, 'high');
    assert.equal(engine.quality.active, 'high');
});

test('auto quality tier holds steady at 16 ms frames, ignores spikes, and steps down on sustained slow frames', async () => {
    const host = new FakeHost();
    host.probeWebGPU = async () => ({ supported: true, hdrDisplay: true, softwareAdapter: false });
    const engine = await createEngine({ canvas: fakeCanvas(), quality: 'auto', hdr: 'available' }, host, async () => new StubAbi(), kStamp);

    assert.equal(engine.quality.active, 'high');
    assert.equal(engine.hdr.available, true);
    assert.equal(engine.hdr.active, true);

    engine.run();
    let t = 0;
    host.fireFrames(t);
    for (let i = 0; i < 40; ++i) {
        t += 16;
        host.fireFrames(t);
    }
    assert.equal(engine.quality.active, 'high');

    // Tab-switch spike > 250 ms must be ignored.
    t += 500;
    host.fireFrames(t);
    assert.equal(engine.quality.active, 'high');

    // Sustained 30 ms frames step high -> medium.
    for (let i = 0; i < 35; ++i) {
        t += 30;
        host.fireFrames(t);
    }
    assert.equal(engine.quality.active, 'medium');

    // After cooldown + 30 more slow frames, step medium -> low.
    for (let i = 0; i < 95; ++i) {
        t += 30;
        host.fireFrames(t);
    }
    assert.equal(engine.quality.active, 'low');
    engine.pause();
});

test('hdr option reports SDR fallback reason when display is SDR', async () => {
    const host = new FakeHost();
    host.probeWebGPU = async () => ({ supported: true, hdrDisplay: false });
    const engine = await createEngine({ canvas: fakeCanvas(), hdr: 'available' }, host, async () => new StubAbi(), kStamp);
    assert.equal(engine.hdr.requested, 'available');
    assert.equal(engine.hdr.available, false);
    assert.equal(engine.hdr.active, false);
    assert.match(engine.hdr.reason, /standard dynamic range/);
});
