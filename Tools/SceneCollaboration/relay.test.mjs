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

async function inviteFor(send, host, name, permissions = ["directions"]) {
  const grant = await send('scene/invite', { session: host.session, role: 'viewer', permissions });
  assert.equal(grant.code, 200);
  const guest = await send('scene/join', { name, permissions }, grant.body.ticket);
  assert.equal(guest.code, 200);
  return guest.body;
}

test('directions go only to the inviting host and replies only to their sender', async () => {
  await useRelay({}, async send => {
    const host = (await send('scene/join', { name: 'Lead', permissions: ['directions'] })).body;
    const second = (await send('scene/join', { name: 'Co-host', permissions: ['directions'] })).body;
    const alice = await inviteFor(send, host, 'Alice');
    const bob = await inviteFor(send, host, 'Bob');
    const viewer = await inviteFor(send, host, 'Viewer', []);
    const ask = (who, text, requestId) => send('scene/direction', {
      session: who.session, requestId, text, author: 'Invented', reply: 'Spoof', role: 'host',
    });
    const read = async who => (await send('scene/sync', {
      session: who.session, sequence: 1, receiveDirections: true, cursorOnly: who.role === 'host',
    })).body;
    const answer = (who, id, text) => send('scene/answer', { session: who.session, id, text });
    assert.equal((await ask(viewer, 'Hidden', 'r1')).code, 403);
    assert.equal((await ask(host, 'Own request', 'r1')).code, 403);
    const first = await ask(alice, 'Make the boat turn faster', 'r1');
    assert.equal(first.code, 200);
    const { id } = first.body;
    assert.ok(id);
    assert.equal((await ask(alice, 'Make the boat turn faster', 'r1')).body.id, id);
    assert.equal((await ask(alice, 'Different request', 'r1')).code, 409);
    assert.equal((await ask(alice, 'Another', 'r2')).code, 409);
    assert.equal((await ask(bob, 'Keep the birds', 'r1')).code, 200);
    const incoming = await read(host);
    assert.equal(incoming.directions.length, 2);
    assert.deepEqual(incoming.directions.find(line => line.id === id),
      { id, author: 'Alice', peerId: alice.id, text: 'Make the boat turn faster' });
    assert.ok(!JSON.stringify(incoming).includes(alice.session));
    assert.deepEqual((await read(second)).directions, []);
    assert.deepEqual((await read(viewer)).directions, undefined);
    assert.equal((await send('scene/sync', { session: host.session, sequence: 2 })).body.directions, undefined);
    assert.equal((await answer(alice, id, 'Yes')).code, 403);
    assert.equal((await answer(second, id, 'Yes')).code, 404);
    assert.equal((await answer(host, id, ' ')).code, 400);
    assert.equal((await answer(host, id, 'Trying it now')).code, 200);
    assert.equal((await answer(host, id, 'Trying it now')).code, 200);
    assert.equal((await answer(host, id, 'Another reply')).code, 409);
    assert.equal((await read(host)).directions.length, 1);
    const responses = (await read(alice)).directions;
    assert.equal(responses.length, 1);
    assert.equal(responses[0].reply, 'Trying it now');
    assert.ok(!JSON.stringify(await read(bob)).includes('Trying it now'));
    assert.equal((await ask(alice, 'Adjust the wake', 'r2')).code, 200);
    await send('scene/remove', { session: host.session, id: alice.id });
    assert.equal((await read(host)).directions.length, 1);
    assert.equal((await send('scene/sync', { session: alice.session, sequence: 3 })).code, 401);
  });
});

test('references are bounded, ordered and delivered once per requesting host cache', async () => {
  let now = 9000;
  await useRelay({ clock: () => now }, async send => {
    const host = (await send('scene/join', { name: 'Lead', permissions: ['directions'] })).body;
    const guest = await inviteFor(send, host, 'Crew');
    const second = await inviteFor(send, host, 'Artist');
    const ask = (who, reference, text = 'Use this motion') => send('scene/direction', {
      session: who.session, requestId: 'ref', text, reference,
    });
    // The relay checks the frame envelope. The host decoder checks the pixel data.
    const jpeg = Buffer.from('ffd8ffc00011080210036003012200021101031101ffda0008010100003f0001ffd9', 'hex').toString('base64');
    const movie = { kind: 'video', timesMs: [80, 120, 400, 450, 480, 700], jpeg, point: [0.2, 0.6] };
    for (const change of [{ kind: 'path' }, { timesMs: [1, 2, 3] }, { timesMs: [0, 1, 2, 20, 7, 9] },
                          { jpeg: '/tmp/myfile' }, { jpeg: 'YQ==' }, { point: [1, -0.5] }, { jpeg: jpeg.repeat(6000) }])
      assert.equal((await ask(guest, { ...movie, ...change })).code, 400);
    assert.equal((await ask(guest, movie, 'x'.repeat(2001))).code, 400);
    assert.equal((await ask(guest, movie)).code, 200);
    assert.equal((await ask(second, { kind: 'image', jpeg })).code, 200);
    const sync = async (received = []) => (await send('scene/sync', {
      session: host.session, sequence: 1, receiveDirections: true, received,
    })).body.directions;
    const first = await sync();
    assert.equal(first.length, 2);
    assert.deepEqual(first[0].reference, movie);
    assert.equal(first[1].reference.jpeg, undefined);
    const next = await sync([first[0].id]);
    assert.deepEqual(next[1].reference, { kind: 'image', jpeg });
    assert.equal(next[0].reference.jpeg, undefined);
    assert.ok(!JSON.stringify(await sync(first.map(line => line.id))).includes(jpeg));
    now += 15000;
    await sync();
    now += 6000;
    assert.deepEqual(await sync(), []);
    assert.equal((await send('scene/answer', { session: host.session, id: first[0].id, text: 'Late' })).code, 404);
  });
});

test('a submitted drawing keeps its marks private to its host and needs permission for a clean copy', async () => {
  await useRelay({}, async send => {
    const host = (await send('scene/join', { name: 'Lead', permissions: ['directions'] })).body;
    const guest = await inviteFor(send, host, 'Crew');
    const other = await inviteFor(send, host, 'Visitor');
    const jpeg = Buffer.from('ffd8ffc00011080210036003012200021101031101ffda0008010100003f0001ffd9', 'hex').toString('base64');
    const strokes = [{ color: 'ffcb52', width: 62, points: 'AAAABIA=' }];
    const reference = { kind: 'image', jpeg, strokes, frame: 887, penMode: 'send' };
    const ask = (who, body) => send('scene/direction', {
      session: who.session, requestId: 'ink', text: 'Reduce the waves here', reference: body,
    });
    const read = async (viewer, received = []) => (await send('scene/sync', {
      session: viewer.session, sequence: 1, receiveDirections: true, received,
    })).body.directions;
    for (const change of [{ originalJpeg: jpeg }, { strokes: [{ ...strokes[0], points: 'AQ==' }] },
                          { frame: -1 }, { penMode: 'all' }, { originalJpeg: 'YQ==', shareOriginal: true }])
      assert.equal((await ask(guest, { ...reference, ...change })).code, 400);
    assert.equal((await ask(guest, reference)).code, 200);
    const [item] = await read(host);
    assert.deepEqual(item.reference.strokes, strokes);
    assert.equal(item.reference.frame, 887);
    assert.equal(item.reference.originalJpeg, undefined);
    assert.deepEqual(await read(other), []);
    assert.equal((await read(guest))[0].reference, undefined);
    assert.equal((await ask(other, { ...reference, shareOriginal: true, originalJpeg: jpeg })).code, 200);
    const cached = await read(host, [item.id]);
    assert.equal(cached[0].reference.strokes, undefined);
    assert.equal(cached[0].reference.markCount, 1);
    assert.equal(cached[1].reference.originalJpeg, jpeg);
    const known = JSON.stringify(await read(host, cached.map(entry => entry.id)));
    assert.ok(!known.includes(jpeg) && !known.includes(strokes[0].points));
  });
});

test('the room serves the small Lucia mark and lets guests choose a star and their accent locally', async () => {
  await useRelay({}, async (_, base) => {
    const html = await (await fetch(base + '/')).text();
    assert.ok(html.includes('id="room-accent" type="color" value="#24a5ff"'));
    assert.ok(html.includes('id="room-star" type="checkbox"'));
    assert.ok(html.includes('src="/lucia.webp"'));
    const logo = await fetch(base + '/lucia.webp');
    assert.equal(logo.status, 200);
    assert.equal(logo.headers.get('content-type'), 'image/webp');
    assert.equal(Buffer.from(await logo.arrayBuffer()).toString('ascii', 8, 12), 'WEBP');
  });
});

test('the room companion serves opt-in steering with local media and no automatic submission', async () => {
  await useRelay({}, async (_, base) => {
    const page = await fetch(base + '/');
    const html = await page.text();
    for (const id of ['pen', 'undo-stroke', 'clear-ink'])
      assert.ok(html.includes('id="' + id + '"'), 'Missing pen tool ' + id);
    assert.match(html, /id="game-panel" hidden/);
    assert.match(html, /id="watch-game"[^>]+aria-pressed="false"/);
    assert.match(html, /id="game-frame"[^>]+hidden/);
    assert.match(html, /id="directions" hidden/);
    assert.match(html, /id="hear-replies" type="checkbox"/);
    assert.doesNotMatch(html, /id="hear-replies"[^>]+checked/);
    assert.match(page.headers.get("content-security-policy"), /img-src 'self' blob:/);
    const script = await fetch(base + '/directions.mjs');
    assert.equal(script.status, 200);
    assert.match(script.headers.get("content-type"), /javascript/);
  });
  const { decodeStrokes, encodeStrokes } = await import('./live-pen.mjs');
  const sketch = [{ ink: '#53f9dd', width: 90, samples: [[0, 0, 1], [1, 1, .5]] }];
  assert.deepEqual(decodeStrokes(encodeStrokes(sketch)), sketch);
  const { penSample } = await import('./directions.mjs');
  const box = { width: 400, height: 200, left: 10, top: 5 };
  assert.deepEqual(penSample(box, { clientX: 110, clientY: 105, pointerType: 'pen', pressure: .75 }), [.25, .5, 1.3]);
  assert.deepEqual(penSample(box, { clientX: -10, clientY: 305, pressure: .5 }), [0, 1, 1]);
  const { frameTimes, movePoint, controllerEdges } = await import('./directions.mjs');
  assert.deepEqual(frameTimes(4000), [200, 920, 1640, 2360, 3080, 3800]);
  assert.throws(() => frameTimes(120001));
  assert.throws(() => frameTimes(0));
  assert.throws(() => frameTimes(NaN));
  assert.deepEqual(movePoint([0.99, 0.02], [1, -1]), [1, 0]);
  const held = [true, false, false];
  assert.deepEqual(controllerEdges(undefined, held), []);
  assert.deepEqual(controllerEdges(held, held), []);
  assert.deepEqual(controllerEdges(held, [false, true, true]), [1, 2]);
});

const gamePicture = Buffer.from('ffd8ffc00011080210036003012200021101031101ffda0008010100003f0001ffd9', 'hex').toString('base64');

test('Game pointers require a current frame, both grants, the same host and opted-in viewers', async () => {
  let now = 30000;
  await useRelay({ clock: () => now }, async send => {
    const permissions = ['gameView', 'cursors'];
    const host = (await send('scene/join', { name: 'Lead', permissions })).body;
    const second = (await send('scene/join', { name: 'Outside', permissions })).body;
    const lin = await inviteFor(send, host, 'Lin', permissions);
    const rosa = await inviteFor(send, host, 'Rosa', permissions);
    const no = await inviteFor(send, host, 'No pointers', ['gameView']);
    const elsewhere = await inviteFor(send, second, 'Elsewhere', permissions);
    const watch = { watchGame: true, seePointers: true };
    const sync = (peer, sequence, options = {}) => send('scene/sync', { session: peer.session, sequence, ...options });
    const sample = { gameView: { tick: 2700, jpeg: gamePicture } };
    const point = { x: .3, y: .9 };
    const pointAt = { ...watch, gameCursor: point };
    await sync(lin, 1, watch);
    await sync(elsewhere, 1, watch);
    await sync(second, 1, sample);
    await sync(host, 1, { ...sample, gameCursor: point });
    assert.equal((await sync(no, 1, pointAt)).code, 403);
    assert.equal((await sync(no, 2, watch)).body.gameCursors, undefined);
    assert.equal((await sync(lin, 2, { ...watch, gameCursor: { x: 2, y: 1 } })).code, 400);
    const answer = (await sync(lin, 3, pointAt)).body;
    assert.deepEqual(answer.gameCursors, [{ id: host.id, name: 'Lead', ...point }]);
    assert.deepEqual((await sync(host, 2, { seePointers: true })).body.gameCursors,
      [{ id: lin.id, name: 'Lin', ...point }]);
    assert.equal((await sync(rosa, 1, { watchGame: true })).body.gameCursors, undefined);
    assert.equal((await sync(rosa, 2, watch)).body.gameCursors[0].name, 'Lin');
    assert.deepEqual((await sync(elsewhere, 2, watch)).body.gameCursors, []);
    // A replayed clear must not remove the newer cursor.
    await sync(lin, 1, watch);
    assert.equal((await sync(rosa, 3, watch)).body.gameCursors.length, 1);
    now += 2100;
    assert.deepEqual((await sync(rosa, 4, watch)).body.gameCursors, []);
    await sync(lin, 4, pointAt);
    await sync(lin, 5, { watchGame: false });
    assert.deepEqual((await sync(rosa, 5, watch)).body.gameCursors, []);
    await sync(lin, 6, pointAt);
    await sync(host, 3, { gameView: null });
    assert.deepEqual((await sync(rosa, 6, watch)).body.gameCursors, []);
    await sync(host, 4, sample);
    assert.deepEqual((await sync(rosa, 7, watch)).body.gameCursors, []);
  });
});

test('only an invited watcher can see its own host’s current game frame', async () => {
  let now = 30000;
  await useRelay({ clock: () => now }, async send => {
    const permissions = ['gameView'];
    const host = (await send('scene/join', { name: 'Lead', permissions })).body;
    const second = (await send('scene/join', { name: 'Second', permissions })).body;
    assert.ok(host.session);
    const viewer = await inviteFor(send, host, 'Viewing', permissions);
    const observer = await inviteFor(send, host, 'No game', []);
    const other = await inviteFor(send, second, 'Elsewhere', permissions);
    const sync = (peer, sequence, options = {}) => send('scene/sync', { session: peer.session, sequence, ...options });
    const sample = { gameView: { tick: 2700, jpeg: gamePicture } };
    const watch = { watchGame: true };
    assert.equal((await sync(host, 1, sample)).body.gameWatchers, 0);
    assert.equal((await sync(viewer, 1, watch)).body.gameView, null);
    assert.equal((await sync(observer, 1, watch)).body.gameView, undefined);
    assert.equal((await sync(viewer, 2, sample)).code, 403);
    assert.equal((await sync(observer, 2, sample)).code, 403);
    assert.equal((await sync(host, 2, sample)).body.gameWatchers, 1);
    const picture = (await sync(viewer, 2, watch)).body.gameView;
    assert.deepEqual(picture, { ...sample.gameView, id: picture.id });
    assert.ok(picture.id);
    assert.deepEqual((await sync(viewer, 3, { ...watch, lastFrame: picture.id })).body.gameView,
      { id: picture.id, tick: 2700 });
    for (const peer of [second, other, observer]) {
      const result = await sync(peer, 4, watch);
      assert.equal(JSON.stringify(result.body).includes(gamePicture), false);
    }
    assert.equal((await sync(host, 5, { gameView: null })).body.gameWatchers, 1);
    await sync(host, 4, sample);
    assert.equal((await sync(viewer, 4, watch)).body.gameView, null);
    await sync(host, 6, sample);
    assert.equal((await sync(viewer, 5, watch)).body.gameView.tick, 2700);
    now += 4500;
    assert.equal((await sync(viewer, 6, watch)).body.gameView, null);
    await sync(host, 7, sample);
    await sync(viewer, 7, { watchGame: false });
    assert.equal((await sync(host, 8)).body.gameWatchers, 0);
    assert.equal((await sync(viewer, 8, watch)).body.gameView, null);
    await sync(host, 9, sample);
    await send('scene/remove', { session: host.session, id: viewer.id });
    assert.equal((await sync(viewer, 9, watch)).code, 401);
    const next = await inviteFor(send, host, 'New', permissions);
    assert.equal((await sync(next, 1, watch)).body.gameView, null);
  });
});

test('bad game frames are rejected before replacing the current frame', async () => {
  await useRelay({}, async send => {
    const permissions = ['gameView'];
    const host = (await send('scene/join', { name: 'Host', permissions })).body;
    assert.ok(host.session);
    const watcher = await inviteFor(send, host, 'Waiting', permissions);
    const watch = sequence => send('scene/sync', { session: watcher.session, sequence, watchGame: true });
    const submit = (sequence, gameView) => send('scene/sync', { session: host.session, sequence, gameView });
    await watch(1);
    assert.equal((await submit(1, { tick: 2, jpeg: gamePicture })).code, 200);
    for (const frame of [{ tick: 2, jpeg: 'bad' }, { tick: -1 }, { tick: 1.5 }, { tick: 5, jpeg: gamePicture.repeat(5600) }])
      assert.equal((await submit(2, { jpeg: gamePicture, ...frame })).code, 400);
    assert.equal((await watch(2)).body.gameView.tick, 2);
    assert.equal((await submit(2, { tick: 5, jpeg: gamePicture })).code, 200);
    assert.equal((await watch(3)).body.gameView.tick, 5);
  });
});

test('live pen is opt-in, scoped to an inviting host, and clears on stop, silence or removal', async () => {
  let now = 31000;
  await useRelay({ clock: () => now }, async send => {
    const permissions = ['livePen'];
    const host = (await send('scene/join', { name: 'Lead', permissions })).body;
    const second = (await send('scene/join', { name: 'Other host', permissions })).body;
    assert.ok(host.session);
    const lin = await inviteFor(send, host, 'Lin', permissions);
    const sam = await inviteFor(send, host, 'Sam', permissions);
    const blind = await inviteFor(send, host, 'No pen', []);
    const other = await inviteFor(send, second, 'Elsewhere', permissions);
    const stroke = { color: 'ffcb52', width: 60, points: 'AAAABED////+gA==' };
    const sync = (peer, sequence, options = {}) => send('scene/sync', {
      session: peer.session, sequence, receiveInk: true, ...options,
    });
    const page = 'page-Lin';
    const ink = { page, revision: 1, jpeg: gamePicture, strokes: [stroke] };
    const mark = { ink, drawing: page };
    assert.deepEqual((await sync(lin, 1)).body.ink, []);
    assert.deepEqual((await sync(host, 1)).body.ink, []);
    assert.equal((await sync(blind, 1, mark)).code, 403);
    assert.equal((await sync(lin, 2, mark)).body.inkAck.revision, 1);
    for (const peer of [host, sam]) {
      const first = (await sync(peer, 3)).body.ink;
      assert.deepEqual(first, [{ ...ink, author: 'Lin', peer: lin.id }]);
    }
    for (const peer of [second, other, blind])
      assert.equal(JSON.stringify((await sync(peer, 3)).body).includes(gamePicture), false);
    const knownInk = [{ peer: lin.id, page, revision: 1 }];
    const cached = (await sync(sam, 4, { knownInk })).body.ink[0];
    assert.deepEqual(cached, { peer: lin.id, page, author: 'Lin', revision: 1 });
    assert.equal((await sync(lin, 3, { drawing: page, ink: { page, revision: 2, strokes: [] } })).code, 200);
    const clear = (await sync(host, 5, { knownInk })).body.ink[0];
    assert.deepEqual(clear, { ...cached, revision: 2, strokes: [] });
    assert.equal((await sync(lin, 4)).body.inkAck, undefined);
    await sync(lin, 2, mark);
    assert.deepEqual((await sync(host, 6)).body.ink, []);
    await sync(lin, 5, mark);
    await sync(host, 7, { drawing: 'host', ink: { ...ink, page: 'host' } });
    assert.equal((await sync(sam, 7)).body.ink.length, 2);
    now += 4500;
    assert.deepEqual((await sync(sam, 8)).body.ink, []);
    await sync(lin, 9, mark);
    await send('scene/remove', { session: host.session, id: lin.id });
    assert.deepEqual((await sync(sam, 10)).body.ink, []);
  });
});

test('a live page cannot be replaced by an invalid stroke, a stale revision or a changed background', async () => {
  await useRelay({}, async send => {
    const permissions = ['livePen'];
    const host = (await send('scene/join', { name: 'Host', permissions })).body;
    assert.ok(host.session);
    const author = await inviteFor(send, host, 'Author', permissions);
    const sync = (sequence, ink) => send('scene/sync', { session: author.session, sequence, drawing: 'page', ink });
    const page = { page: 'page', revision: 1, jpeg: gamePicture, strokes: [] };
    const stroke = { color: '53f9dd', width: 90, points: 'AAAABEA=' };
    assert.equal((await sync(1, page)).code, 200);
    for (const override of [{ page: 'another' }, { strokes: [{}] }, { strokes: [ { ...stroke, color: 'invalid' } ] },
           { strokes: [{ ...stroke, width: 500 }] }, { strokes: [{ ...stroke, points: 'aA==' }] },
           { strokes: Array(129).fill(stroke) }, { jpeg: 'bad' }]) {
      assert.equal((await sync(2, { ...page, revision: 2, ...override })).code, 400);
    }
    await sync(2, { page: 'page', revision: 2, strokes: [stroke] });
    await sync(3, page);
    const view = await send('scene/sync', { session: host.session, sequence: 4, receiveInk: true });
    assert.deepEqual(view.body.ink[0].strokes, [stroke]);
    assert.equal(view.body.ink[0].revision, 2);
  });
});

test('Sharing a surface replaces the camera only after consent and ends without restarting it', async () => {
  const { callMedia } = await import('./call-media.mjs');
  const tracks = new Set();
  const video = { track: null, async replaceTrack(next) { this.track = next; } };
  const make = () => Object.assign(new EventTarget(), {
    kind: 'video', readyState: 'live', stop() { this.readyState = 'ended'; },
  });
  const camera = make(), screen = make(), late = make();
  const stream = track => ({ getTracks: () => [track] });
  let displayed = 0, permitted = false;
  const room = callMedia({
    local: { addTrack: track => tracks.add(track), removeTrack: track => tracks.delete(track) },
    sender: kind => kind === 'video' && video,
    devices: {
      getUserMedia: async () => stream(camera),
      async getDisplayMedia(constraints) {
        ++displayed;
        assert.equal(constraints.audio, false);
        if (!permitted) throw new Error('Declined');
        return stream(displayed === 2 ? screen : late);
      },
    },
    changed() {},
  });
  assert.equal(displayed, 0);
  await room.toggle('camera');
  await assert.rejects(room.toggle('screen'), /Declined/);
  assert.equal(video.track, camera);
  assert.equal(camera.readyState, 'live');
  permitted = true;
  await room.toggle('screen');
  assert.equal(camera.readyState, 'ended');
  assert.equal(video.track, screen);
  assert.deepEqual([...tracks], [screen]);
  screen.stop();
  screen.dispatchEvent(new Event('ended'));
  await new Promise(resolve => setImmediate(resolve));
  assert.equal(video.track, null);
  assert.equal(tracks.size, 0);
  const request = room.toggle('screen');
  room.close();
  await request;
  assert.equal(late.readyState, 'ended');
  assert.equal(video.track, null);
  assert.equal(tracks.size, 0);
});

test('The call module is served with the room on the same origin', async () => {
  await useRelay({}, async (_, base) => {
    const script = await fetch(base + '/call-media.mjs');
    assert.equal(script.status, 200);
    assert.match(script.headers.get('content-type'), /javascript/);
    const page = await (await fetch(base)).text();
    assert.match(page, /id="screen"/);
  });
});
