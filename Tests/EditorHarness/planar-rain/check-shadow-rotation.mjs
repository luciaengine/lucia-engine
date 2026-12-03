import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import { ipc, PORT, sleep } from '../lib/ipc.mjs';

const pid = Number(process.argv[2]);
assert(Number.isInteger(pid) && pid > 0 && process.env.GE_EDITOR_DEBUG_PORT,
    'Set GE_EDITOR_DEBUG_PORT and pass the PID of the isolated macOS editor');
async function call(method, params = {}) {
    const owner = execFileSync('/usr/sbin/lsof', ['-nP', '-t', '-iTCP:' + PORT, '-sTCP:LISTEN'],
        { encoding: 'utf8' }).trim();
    assert.equal(owner, String(pid), 'The isolated editor no longer owns the debug port');
    const result = await ipc(method, params);
    assert(!result.error, method + ': ' + JSON.stringify(result.error));
    return result;
}

const state = await call('get_editor_state');
assert.equal(path.basename(state.scenePath), 'PlanarPuddles.scene');
assert(!state.sceneDegraded && !state.sceneLoadError);
const { entities } = await call('query_ecs', { hasComponent: 'Light' });
const sun = entities.find(entity => entity.name === 'Soft Afternoon Sun');
assert(sun, 'The courtyard sun is missing');
const { components } = await call('get_entity_components', { entityId: sun.id });
assert(components.Light.castsShadows && components.Light.enabled && components.Light.castsLight);
assert.equal(components.Light.cascadeCount, 4);

const post = (await call('query_ecs', { hasComponent: 'PostProcessVolume' })).entities.find(e => e.name === 'Post Process');
assert(post);
const original = await call('get_camera');
let recording;
// Scene View navigates with its own camera and does not inherit the authored game camera exposure.
await call('set_component', { entityId: post.id, component: 'ExposureAdjustmentEffect', values: { Compensation: -8 } });
try {
    await call('look_at', { target: [0, 1.3, 4], direction: [-0.18, -0.15, 0.97], distance: 8 });
    await sleep(1000);
    const start = await call('get_camera');
    await call('start_frame_recording', { target: 'viewport', format: 'raw', frameRate: 0, maxFrames: 2000 });
    try {
        await call('move_camera', { position: start.position, yawDeg: start.yawDeg + 19,
            pitchDeg: start.pitchDeg, distance: start.distance, durationSec: 3 });
        await sleep(3200);
    } finally {
        recording = await call('stop_frame_recording');
    }
} finally {
    await call('undo');
    await call('set_camera', { position: original.position, yawDeg: original.yawDeg,
        pitchDeg: original.pitchDeg, distance: original.distance });
}
assert.equal(recording.dropped + recording.failed + recording.skipped, 0);
assert.equal(recording.written, recording.presented);
assert(recording.written > 10 && recording.durationMs >= 3000);
const { width, height } = recording;
const lines = fs.readFileSync(recording.listing, 'utf8').trim().split(/\r?\n/);
const fileColumn = lines.shift().split(',').indexOf('file');
assert(fileColumn >= 0);
assert.equal(lines.length, recording.written);

// The sunlit brick above the windows is flat and has no obstruction in this view.
// Its warm hue separates it from the sky and blue plaster throughout the turn.
const top = Math.ceil(0.14 * height);
const bottom = Math.floor(0.34 * height);
let referenceRed, firstCenter, lastCenter;
for (const [index, line] of lines.entries()) {
    const frame = fs.readFileSync(path.join(recording.directory, line.split(',')[fileColumn]));
    assert.equal(frame.length, width * height * 4);
    const histogram = new Uint32Array(256);
    let count = 0, sumX = 0;
    for (let y = top; y < bottom; y++) {
        for (let x = 0; x < width; x++) {
            const i = (y * width + x) * 4;
            if (frame[i] - frame[i + 1] < 25 || frame[i + 1] - frame[i + 2] < 9) continue;
            histogram[frame[i]]++;
            count++;
            sumX += x;
        }
    }
    assert(count > width * (bottom - top) * 0.05, 'Too little brick visible in frame ' + index);
    lastCenter = sumX / count;
    if (index === 0) {
        firstCenter = lastCenter;
        let cumulative = 0;
        referenceRed = histogram.findIndex(n => (cumulative += n) >= count / 2);
    }
    const dark = histogram.subarray(0, Math.floor(0.80 * referenceRed)).reduce((a, b) => a + b, 0);
    assert(dark < count * 0.015, 'Unexpected shadow on the brick facade in frame ' + index +
        ' (' + dark + ' of ' + count + ' brick pixels); recording: ' + recording.directory);
}
assert(Math.abs(lastCenter - firstCenter) > width * 0.1, 'The camera did not turn across the facade');
console.log('Verified four-cascade shadows in all ' + recording.written + ' frames: ' + recording.directory);
