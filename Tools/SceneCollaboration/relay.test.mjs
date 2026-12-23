import assert from 'node:assert/strict';
import { mkdtemp, rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { once } from 'node:events';
import { spawn } from 'node:child_process';
import { createHash } from 'node:crypto';
import { fileURLToPath } from 'node:url';
import test from 'node:test';
import { createCollaborationRelay } from './relay.mjs';
import { readRoomInvite } from './invite.mjs';

const token = 'integration-test-invite-key';

async function useRelay(config, action) {
  const server = createCollaborationRelay({ token, ...config });
  server.listen(0, '127.0.0.1');
  await once(server, 'listening');
  try {
    const base = 'http://127.0.0.1:' + server.address().port;
    await action(async (endpoint, body, authorization = body.session ?? token) => {
      const response = await fetch(base + '/v1/rooms/' + endpoint, {
        method: 'POST',
        headers: { Authorization: 'Bearer ' + authorization, 'Content-Type': 'application/json' },
        body: JSON.stringify(endpoint.endsWith("/join") ? { permissions: ["board", "cursors", "edits", "chat", "calls"], ...body } : body),
      });
      return { code: response.status, body: await response.json() };
    }, base);
  } finally {
    await new Promise((resolve, reject) => server.close(error => error ? reject(error) : resolve()));
  }
}

test('presence lists two authenticated collaborators and drops outdated cursor samples', async () => {
  let now = 10000;
  await useRelay({ clock: () => now }, async send => {
    assert.equal((await send('scene/join', { name: 'Unknown' }, 'wrong')).code, 401);
    assert.equal((await send('another-room/join', { name: 'Unknown' })).code, 404);
    const alice = (await send('scene/join', { name: 'Alice' })).body;
    const bob = (await send('scene/join', { name: 'Bob' })).body;
    const cursor = { scene: 'Assets/Main.scene', view: 'perspective', x: .22, y: .83 };
    assert.equal((await send('scene/sync', { session: alice.session, sequence: 2, cursor })).code, 200);
    await send('scene/sync', { session: alice.session, sequence: 1, cursor: { ...cursor, x: 1 } });
    const fromBob = sequence => send('scene/sync', { session: bob.session, sequence, cursorOnly: true });
    const { body } = await fromBob(1);
    assert.deepEqual(body.peers.find(peer => peer.id === alice.id).cursor, cursor);
    assert.equal(body.peers.find(peer => peer.id === bob.id).cursor, null);
    now += 2100;
    assert.equal((await fromBob(2)).body.peers.find(peer => peer.id === alice.id).cursor, null);
    now += 21000;
    assert.equal((await fromBob(3)).code, 401);
  });
});

test('chat and call signals are delivered to authenticated peers without dropping an unacknowledged signal', async () => {
  await useRelay({}, async (send, base) => {
    const page = await fetch(base);
    assert.equal(page.status, 200);
    assert.match(await page.text(), /Invite token/);
    const alice = (await send('scene/join', { name: 'Alice', callable: true })).body;
    const bob = (await send('scene/join', { name: 'Bob', callable: true })).body;
    await send('scene/chat', { session: alice.session, text: '<Hello>' });
    const result = await send('scene/signal', { session: alice.session, to: bob.id,
      signal: { kind: 'description', call: 'test-call', value: { type: 'offer', sdp: 'test' }, from: 'fake' } });
    assert.equal(result.code, 200);
    const sync = (sequence, afterSignal) =>
      send('scene/sync', { session: bob.session, sequence, afterSignal });
    const { body } = await sync(1, 0);
    assert.deepEqual(body.chat, [{ author: 'Alice', text: '<Hello>', number: 1 }]);
    assert.equal(body.signals[0].from, alice.id);
    assert.equal((await sync(2, 0)).body.signals.length, 1);
    assert.equal((await sync(3, body.signals[0].number)).body.signals.length, 0);
  });
});

test('field-level revisions refuse conflicting writes and survive a relay restart', async () => {
  const directory = await mkdtemp(join(tmpdir(), 'lucia-collab-test-'));
  const edit = { kind: 'materialColor', target: 'material-guid', field: 'baseColor', value: [1, .5, 0, 1], expected: 0 };
  try {
    await useRelay({ directory }, async send => {
      const alice = (await send('scene/join', { name: 'Alice' })).body;
      const bob = (await send('scene/join', { name: 'Bob' })).body;
      const first = await send('scene/edit', { ...edit, session: alice.session });
      assert.equal(first.body.revision, 1);
      const conflict = await send('scene/edit', { ...edit, session: bob.session, value: [0, 0, 0, 1] });
      assert.equal(conflict.code, 409);
      assert.deepEqual(conflict.body.current.value, edit.value);
    });
    await useRelay({ directory }, async send => {
      const editor = (await send('scene/join', { name: 'Alice' })).body;
      const results = await send('scene/sync', { session: editor.session, sequence: 1 });
      assert.equal(results.body.edits.length, 1);
      assert.deepEqual(results.body.edits[0].value, edit.value);
      const next = await send('scene/edit', { ...edit, expected: 1, session: editor.session });
      assert.equal(next.body.revision, 2);
    });
  } finally {
    await rm(directory, { recursive: true, force: true });
  }
});


test('the command-line relay closes cleanly on SIGTERM', { timeout: 5000 }, async () => {
  const child = spawn(process.execPath, [fileURLToPath(new URL('./relay.mjs', import.meta.url))], {
    env: { ...process.env, LUCIA_COLLAB_HOST_TOKEN: token, LUCIA_COLLAB_PORT: '0',
      LUCIA_COLLAB_HOST: '127.0.0.1', LUCIA_COLLAB_STATE: '' },
    stdio: ['ignore', 'pipe', 'inherit'],
  });
  try {
    const [output] = await once(child.stdout, 'data');
    assert.match(output.toString(), /relay listening/);
    const exited = once(child, 'exit');
    child.kill('SIGTERM');
    assert.deepEqual(await exited, [0, null]);
  } finally {
    if (child.exitCode === null && child.signalCode === null) child.kill('SIGKILL');
  }
});


test('an editor-managed relay opens a private local room and accepts its invite', { timeout: 5000 }, async () => {
  const script = fileURLToPath(new URL('./relay.mjs', import.meta.url));
  const child = spawn(process.execPath, [script, '--editor', String(process.pid)], {
    env: { ...process.env, LUCIA_COLLAB_HOST: 'invalid.invalid', LUCIA_COLLAB_TOKEN: '' },
    stdio: ['ignore', 'pipe', 'inherit'],
  });
  try {
    const output = await Promise.race([
      once(child.stdout, 'data').then(([chunk]) => chunk.toString()),
      once(child, 'exit').then(([code]) => { throw new Error('Managed relay exited before startup: ' + code); }),
    ]);
    const { port, room, token: inviteKey } = JSON.parse(output);
    assert.ok(Number.isInteger(port) && port > 0 && port <= 65535);
    assert.equal(room, 'scene');
    assert.ok(/^[A-Za-z0-9_-]{43}$/.test(inviteKey));
    const endpoint = 'http://127.0.0.1:' + port + '/v1/rooms/' + room + '/join';
    const send = key => fetch(endpoint, {
      method: 'POST',
      headers: { Authorization: 'Bearer ' + key, 'Content-Type': 'application/json' },
      body: JSON.stringify({ name: 'Guest' }),
    });
    assert.equal((await send('wrong')).status, 401);
    assert.equal((await send(inviteKey)).status, 200);
    const exited = once(child, 'exit');
    child.kill('SIGTERM');
    assert.deepEqual(await exited, [0, null]);
  } finally {
    if (child.exitCode === null && child.signalCode === null) child.kill('SIGKILL');
  }
});

test('an invite fills the room and preserves reserved characters in the token', () => {
  const key = 'invite-token+with&reserved=#characters';
  assert.deepEqual(readRoomInvite('#room=studio&token=' + encodeURIComponent(key)), { room: 'studio', token: key });
  assert.equal(readRoomInvite('#room=studio&room=other&token=' + encodeURIComponent(key)), null);
  assert.equal(readRoomInvite('#room=../studio&token=' + encodeURIComponent(key)), null);
  assert.equal(readRoomInvite('#room=studio&token=short'), null);
});

test('two board editors receive the same revision and stale writers cannot overwrite it', async () => {
  const directory = await mkdtemp(join(tmpdir(), 'lucia-board-test-'));
  const board = { kind: 'lucai_canvas', nodes: [{ id: 'prompt', typeId: 'Prompt' }], links: [] };
  try {
    await useRelay({ directory }, async send => {
      const alice = (await send('scene/join', { name: 'Alice' })).body;
      const bob = (await send('scene/join', { name: 'Bob' })).body;
      const request = (session, revision, graph) => send('scene/board', { session, revision, graph });
      assert.equal((await request(alice.session, 0, board)).body.revision, 1);
      const next = { ...board, nodes: [{ id: 'prompt', parameters: { text: 'Orbit the drone' } }] };
      assert.equal((await request(alice.session, 1, next)).body.revision, 2);
      const conflict = await request(bob.session, 1, board);
      assert.equal(conflict.code, 409);
      assert.deepEqual(conflict.body.graph, next);
      assert.deepEqual((await request(bob.session, 1)).body.graph, next);
      assert.equal((await request(bob.session, 2)).body.graph, undefined);
      assert.equal((await request('not-a-peer', 2)).code, 401);
    });
    await useRelay({ directory }, async send => {
      const bob = (await send('scene/join', { name: 'Bob' })).body;
      assert.equal((await send('scene/board', { session: bob.session, revision: 0 })).body.revision, 2);
    });
  } finally {
    await rm(directory, { recursive: true, force: true });
  }
});

test('generated media is visible to a second editor only when complete and cannot escape its room', async () => {
  await useRelay({}, async send => {
    const alice = (await send('scene/join', { name: 'Alice' })).body;
    const bob = (await send('scene/join', { name: 'Bob' })).body;
    const name = 'video-1234567890abcdef1234567890abcdef.mp4';
    const media = Buffer.from('0000ftyp-test-media');
    const write = (offset, end) => send('scene/boardAsset', { session: alice.session, name, offset,
      size: media.length, bytes: media.subarray(offset, end).toString('base64') });
    const read = (offset, file = name) => send('scene/boardAsset', { session: bob.session, name: file, offset });
    assert.equal((await write(0, 12)).body.received, 12);
    assert.equal((await read(0)).code, 404);
    assert.equal((await write(0, 12)).body.received, 12);
    assert.equal((await write(12, media.length)).body.received, media.length);
    assert.deepEqual(Buffer.from((await read(0)).body.bytes, 'base64'), media);
    assert.equal((await read(0, '../Example.project')).code, 400);
    assert.equal((await send('scene/boardAsset', { session: 'not-a-peer', name, offset: 0 })).code, 401);
  });
});

test('mismatched-offset upload with size matching partial bytes does not finalize or discard partial file', async () => {
  await useRelay({}, async send => {
    const alice = (await send('scene/join', { name: 'Alice' })).body;
    const bob = (await send('scene/join', { name: 'Bob' })).body;
    const name = 'video-abcdef1234567890abcdef1234567890.mp4';
    const media = Buffer.from('0000ftyp-full-media-payload');
    const write = (offset, end, size = media.length) => send('scene/boardAsset', {
      session: alice.session, name, offset, size, bytes: media.subarray(offset, end).toString('base64'),
    });
    const read = offset => send('scene/boardAsset', { session: bob.session, name, offset });

    assert.equal((await write(0, 12)).body.received, 12);
    // Mismatched offset (0 !== 12) with size === received (12) must not promote .part to final.
    const mismatch = await write(0, 12, 12);
    assert.equal(mismatch.code, 200);
    assert.equal(mismatch.body.received, 12);
    assert.equal((await read(0)).code, 404);
    assert.equal((await write(12, media.length)).body.received, media.length);
    assert.deepEqual(Buffer.from((await read(0)).body.bytes, 'base64'), media);

    // Same invariant for reference uploads: mismatched offset with size === received must not delete .part.
    const refName = 'reference-' + 'c'.repeat(64) + '.webp';
    const refBytes = Buffer.from('RIFF\x04\0\0\0WEBP', 'ascii');
    const refVersion = createHash('sha256').update(refBytes).digest('hex');
    const writeRef = (offset, end, size = refBytes.length) => send('scene/boardAsset', {
      session: alice.session, name: refName, version: refVersion, expected: '', offset, size,
      bytes: refBytes.subarray(offset, end).toString('base64'),
    });
    assert.equal((await writeRef(0, 6)).body.received, 6);
    const refMismatch = await writeRef(0, 6, 6);
    assert.equal(refMismatch.code, 200);
    assert.equal(refMismatch.body.received, 6);
    assert.equal((await writeRef(6, refBytes.length)).body.received, refBytes.length);
    const refDownload = await send('scene/boardAsset', { session: bob.session, name: refName, version: refVersion, offset: 0 });
    assert.deepEqual(Buffer.from(refDownload.body.bytes, 'base64'), refBytes);
  });
});


test('reference images use the chunked room transfer independently of video originals', async () => {
  await useRelay({}, async send => {
    const author = (await send('scene/join', { name: 'Author' })).body.session;
    const peer = (await send('scene/join', { name: 'Peer' })).body.session;
    const name = 'reference-' + 'a'.repeat(64) + '.webp';
    const bytes = Buffer.from('RIFF\x04\0\0\0WEBP', 'ascii');
    const version = createHash('sha256').update(bytes).digest('hex');
    const asset = (session, attributes = {}) =>
      send('scene/boardAsset', { session, name, offset: 0, version, ...attributes });

    assert.equal((await asset(peer)).code, 404);
    assert.equal((await asset(author, { expected: '', size: bytes.length, bytes: bytes.subarray(0, 6).toString('base64') })).code, 200);
    assert.deepEqual((await asset(peer, { probe: true })).body, { version: '', versions: [], metadata: {} });
    assert.equal((await asset(author, {
      expected: '', offset: 6, size: bytes.length, bytes: bytes.subarray(6).toString('base64'),
    })).code, 200);
    assert.deepEqual((await asset(peer)).body, { size: bytes.length, bytes: bytes.toString('base64') });
    assert.equal((await asset(peer, { original: true })).code, 400);
    assert.equal((await asset(author, { name: 'reference-' + 'a'.repeat(64) + '.mp4' })).code, 400);
    assert.deepEqual((await send('scene/board', { session: peer, revision: 0 })).body.originals, []);
  });
});

test('reference history keeps completed and competing versions after a relay restart', async () => {
  const directory = await mkdtemp(join(tmpdir(), 'lucia-ref-replace-'));
  const name = 'reference-' + 'b'.repeat(64) + '.png';
  const first = Buffer.from('initial file');
  const second = Buffer.from('revised file');
  const digest = bytes => createHash('sha256').update(bytes).digest('hex');
  const previous = digest(first);
  const updated = digest(second);
  let now = Date.parse('2026-12-19T13:00:00Z');
  const asset = (send, session, fields = {}) => send('scene/boardAsset', { session, name, offset: 0, ...fields });
  try {
    await useRelay({ directory, clock: () => now }, async send => {
      const owner = (await send('scene/join', { name: 'Author' })).body.session;
      const peer = (await send('scene/join', { name: 'Peer' })).body.session;
      const write = (version, offset, part, expected) =>
        asset(send, owner, { version, expected, offset, size: second.length, bytes: part.toString('base64') });
      assert.deepEqual((await asset(send, peer, { probe: true })).body, { version: '', versions: [], metadata: {} });
      assert.equal((await write(previous, 0, first, '')).body.received, first.length);
      assert.equal((await write(updated, 0, second.subarray(0, 5), previous)).body.received, 5);
      const initial = (await asset(send, peer, { probe: true })).body;
      assert.deepEqual(initial, { version: previous, versions: [previous], metadata: {
        [previous]: { author: 'Author', savedAt: '2026-12-19T13:00:00.000Z' },
      } });
      assert.equal((await asset(send, peer, { version: previous })).body.bytes, first.toString('base64'));
      assert.equal((await write(updated, 5, second.subarray(5), previous)).body.received, second.length);
      assert.equal((await asset(send, peer, { version: previous })).body.bytes, first.toString('base64'));
      assert.equal((await asset(send, peer, { version: updated })).body.bytes, second.toString('base64'));
      const alternative = Buffer.from('offline edit');
      const alternateVersion = digest(alternative);
      now += 1000;
      const rejoined = (await send('scene/join', { name: 'Peer' })).body.session;
      const competing = await asset(send, rejoined, { version: alternateVersion, expected: previous,
        size: alternative.length, bytes: alternative.toString('base64') });
      assert.equal(competing.body.received, alternative.length);
      assert.equal((await asset(send, owner, { version: alternateVersion })).body.bytes, alternative.toString('base64'));
      const history = (await asset(send, rejoined, { probe: true })).body;
      assert.equal(history.version, updated);
      assert.deepEqual(history.versions, [previous, updated, alternateVersion]);
      assert.deepEqual(history.metadata[alternateVersion], { author: 'Peer', savedAt: '2026-12-19T13:00:01.000Z' });
    });
    await useRelay({ directory }, async send => {
      const peer = (await send('scene/join', { name: 'Peer' })).body.session;
      const history = (await asset(send, peer, { probe: true })).body;
      assert.equal(history.version, updated);
      assert.deepEqual(history.metadata[digest(Buffer.from('offline edit'))], {
        author: 'Peer', savedAt: '2026-12-19T13:00:01.000Z',
      });
      assert.deepEqual(new Set(history.versions), new Set([previous, updated, digest(Buffer.from('offline edit'))]));
      assert.equal((await asset(send, peer, { version: digest(Buffer.from('offline edit')) })).body.bytes,
        Buffer.from('offline edit').toString('base64'));
    });
  } finally {
    await rm(directory, { recursive: true, force: true });
  }
});

test('video previews have a small limit and full-resolution downloads require an explicit variant', async () => {
  await useRelay({}, async send => {
    const sender = (await send('scene/join', { name: 'Sender' })).body;
    const receiver = (await send('scene/join', { name: 'Receiver' })).body;
    const name = 'video-1234567890abcdef1234567890abcdef.mp4';
    const proxy = Buffer.from('0000ftyp-proxy');
    const original = Buffer.from('0000ftyp-full-resolution');
    const upload = { session: sender.session, name, offset: 0 };
    const download = { session: receiver.session, name, offset: 0 };
    assert.equal((await send('scene/boardAsset', { ...upload, size: 9 * 1024 * 1024,
      bytes: proxy.toString('base64') })).code, 413);
    assert.equal((await send('scene/boardAsset', { ...upload, size: proxy.length,
      bytes: proxy.toString('base64') })).code, 200);
    assert.equal((await send('scene/boardAsset', { ...download, original: true })).code, 404);
    assert.deepEqual((await send('scene/board', { session: receiver.session, revision: 0 })).body.originals, []);
    assert.equal((await send('scene/boardAsset', { ...upload, size: original.length, original: true,
      bytes: original.toString('base64') })).code, 200);
    assert.deepEqual((await send('scene/board', { session: receiver.session, revision: 0 })).body.originals, [name]);
    assert.deepEqual(Buffer.from((await send('scene/boardAsset', download)).body.bytes, 'base64'), proxy);
    assert.deepEqual(Buffer.from((await send('scene/boardAsset', { ...download, original: true })).body.bytes, 'base64'), original);
  });
});

test('single-use board invites enforce roles, removal, expiry and room closure', async () => {
  let now = 1000;
  await useRelay({ clock: () => now }, async send => {
    const host = (await send('scene/join', { name: 'Owner', permissions: ['board'] })).body;
    const invite = async role => (await send('scene/invite', { session: host.session, role })).body.ticket;
    const ticket = await invite('viewer');
    const guest = (await send('scene/join', { name: 'Reader' }, ticket)).body;
    assert.deepEqual(guest.permissions, ['board']);
    assert.equal(guest.role, 'viewer');
    assert.equal((await send('scene/join', { name: 'Reader' }, ticket)).code, 401);
    const read = { session: guest.session, revision: 0 };
    assert.equal((await send('scene/board', read)).code, 200);
    for (const [operation, extra] of [['board', { graph: {} }], ['boardAsset', { bytes: 'AA==' }],
      ['remove', { id: host.id }], ['close', {}], ['invite', { role: 'editor' }], ['chat', {}], ['edit', {}], ['signal', {}]]) {
      assert.equal((await send('scene/' + operation, { ...read, ...extra })).code, 403, operation);
    }
    const roster = (await send('scene/sync', { session: host.session, sequence: 1 })).body.peers;
    assert.ok(roster.some(member => member.id === guest.id));
    assert.equal((await send('scene/remove', { session: host.session, id: guest.id })).code, 200);
    assert.equal((await send('scene/board', read)).code, 401);
    const expired = await invite('editor');
    now += 300001;
    assert.equal((await send('scene/join', { name: 'Late' }, expired)).code, 401);
    const again = (await send('scene/join', { name: 'Owner' })).body;
    const pending = (await send('scene/invite', { session: again.session, role: 'editor' })).body.ticket;
    assert.equal((await send('scene/close', { session: again.session })).code, 200);
    assert.equal((await send('scene/join', { name: 'Late' }, pending)).code, 401);
  });
});

test('guest selections narrow the invite and a missing host ends its guest sessions', async () => {
  let now = 100;
  await useRelay({ clock: () => now }, async send => {
    const host = (await send('scene/join', { name: 'Owner', permissions: ['board', 'cursors', 'chat'] })).body;
    const grant = { session: host.session, role: 'editor', permissions: ['board', 'chat'] };
    assert.equal((await send('scene/invite', { ...grant, permissions: ['calls'] })).code, 400);
    const ticket = (await send('scene/invite', grant)).body.ticket;
    const guest = (await send('scene/join', { name: 'Artist', permissions: ['board', 'cursors'] }, ticket)).body;
    assert.deepEqual(guest.permissions, ['board']);
    const request = { session: guest.session, revision: 0, graph: { kind: 'lucai_canvas', nodes: [], links: [] } };
    assert.equal((await send('scene/board', request)).code, 200);
    assert.equal((await send('scene/chat', { session: guest.session, text: 'test' })).code, 403);
    now += 15000;
    const cursor = { scene: 'scene', view: 'perspective', x: 0.1, y: 0.5 };
    await send('scene/sync', { session: guest.session, cursor, sequence: 1 });
    const presence = await send('scene/sync', { session: guest.session, sequence: 2 });
    assert.equal(presence.body.peers.find(peer => peer.id === guest.id).cursor, null);
    now += 6000;
    assert.equal((await send('scene/board', { session: guest.session, revision: 0 })).code, 401);
  });
});
