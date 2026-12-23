import { createServer } from 'node:http';
import { createHash, randomBytes, timingSafeEqual } from 'node:crypto';
import { appendFileSync, closeSync, mkdirSync, mkdtempSync, openSync, readFileSync, readSync,
  readdirSync, renameSync, rmSync, statSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { resolve } from 'node:path';
import { pathToFileURL } from 'node:url';

const companion = new Map([
  ['/', ['text/html; charset=utf-8', new URL('./room.html', import.meta.url)]],
  ['/room.js', ['text/javascript; charset=utf-8', new URL('./room.js', import.meta.url)]],
  ['/invite.mjs', ['text/javascript; charset=utf-8', new URL('./invite.mjs', import.meta.url)]],
  ['/room.css', ['text/css; charset=utf-8', new URL('./room.css', import.meta.url)]],
]);

const maxPeers = 12;
const maxChanges = 8192;
const maxChat = 128;
const requestLimit = 96 * 1024;
const boardLimit = 1024 * 1024;
const mediaChunk = 512 * 1024;
const mediaLimit = 128 * 1024 * 1024;
const videoPreviewLimit = 8 * 1024 * 1024;
const referenceLimit = 32 * 1024 * 1024;
const referenceVersionPattern = /^[a-f0-9]{64}$/u;
const originalPrefix = 'original-';
const mediaQuota = 2 * 1024 * 1024 * 1024;
const mediaNamePattern = /^(?:image-[a-f0-9]{32}\.(?:png|jpg)|video-[a-f0-9]{32}\.mp4|reference-[a-f0-9]{64}\.(?:png|jpe?g|webp))$/u;
const permissionNames = ["board", "cursors", "edits", "chat", "calls"];
const inviteLifetimeMs = 5 * 60_000;
const sessionTimeoutMs = 20_000;
const presenceTimeoutMs = 2_000;
const roomPattern = /^[a-zA-Z0-9_-]{1,80}$/;
const identifierPattern = /^[a-zA-Z0-9_.:-]{1,160}$/;

class RequestError extends Error {
  constructor(status, message) {
    super(message);
    this.status = status;
  }
}

function requireValid(condition, message) {
  if (!condition) throw new RequestError(400, message);
}

function authMatches(received, expected) {
  const supplied = Buffer.from(received || '');
  const secret = Buffer.from(expected);
  return supplied.length === secret.length && timingSafeEqual(supplied, secret);
}

function boundedString(value, limit) {
  return typeof value === 'string' && value.length > 0 && value.length <= limit;
}

async function readJson(request, limit = requestLimit) {
  if (Number(request.headers['content-length']) > limit) {
    throw new RequestError(413, 'Request too large');
  }
  const chunks = [];
  let bytes = 0;
  for await (const chunk of request) {
    bytes += chunk.length;
    if (bytes > limit) throw new RequestError(413, 'Request too large');
    chunks.push(chunk);
  }
  try {
    const data = JSON.parse(Buffer.concat(chunks).toString('utf8'));
    requireValid(data && typeof data === 'object' && !Array.isArray(data), 'Expected an object');
    return data;
  } catch {
    throw new RequestError(400, 'Invalid JSON object');
  }
}

function cursorFrom(data) {
  if (data === null || data === undefined) return null;
  requireValid(boundedString(data.scene, 300) && identifierPattern.test(data.view || '') &&
    [data.x, data.y].every(n => typeof n === 'number' && Number.isFinite(n) && n >= 0 && n <= 1),
  'Invalid cursor');
  return { scene: data.scene, view: data.view, x: data.x, y: data.y };
}

function changeFrom(data) {
  requireValid(data && ['property', 'materialColor', 'script'].includes(data.kind) &&
    identifierPattern.test(data.target || '') && identifierPattern.test(data.field || '') &&
    Number.isSafeInteger(data.expected) && data.expected >= 0, 'Invalid change target or revision');
  if (data.kind === 'materialColor') {
    requireValid(Array.isArray(data.value) && data.value.length === 4 &&
      data.value.every(n => typeof n === 'number' && Number.isFinite(n) && n >= 0),
    'Expected a linear RGBA value');
  } else if (data.kind === 'script') {
    requireValid(typeof data.value === 'string' && data.value.length <= 48_000, 'Invalid script text');
  } else {
    requireValid(data.value !== undefined && JSON.stringify(data.value).length <= 8192, 'Invalid property value');
  }
  return { kind: data.kind, target: data.target, field: data.field, value: data.value, expected: data.expected };
}

function keyOf(change) {
  return [change.kind, change.target, change.field].join('/');
}

function roomState(directory, name) {
  const file = directory ? resolve(directory, name + '.jsonl') : null;
  const idFile = directory ? resolve(directory, name + '.board-id') : null;
  let boardId;
  if (idFile) {
    try { boardId = readFileSync(idFile, 'utf8'); }
    catch (error) { if (error.code !== 'ENOENT') throw error; }
  }
  if (!boardId) {
    boardId = randomBytes(16).toString('hex');
    if (idFile) writeFileSync(idFile, boardId, { mode: 0o600, flag: 'wx' });
  }
  const room = { file, boardId, peers: new Map(), chat: [], nextChat: 1, changes: [], revisions: new Map() };
  if (!file) return room;
  try {
    for (const line of readFileSync(file, 'utf8').split('\n')) {
      if (!line) continue;
      const change = JSON.parse(line);
      room.changes.push(change);
      room.revisions.set(keyOf(change), change.revision);
    }
  } catch (error) {
    if (error.code !== 'ENOENT') throw error;
  }
  return room;
}

function exchangeBoard(room, data, directory, roomName) {
  requireValid(Number.isSafeInteger(data.revision) && data.revision >= 0, 'Invalid board revision');
  if (!room.board) {
    room.board = { revision: 0 };
    if (directory) {
      try {
        room.board = JSON.parse(readFileSync(resolve(directory, roomName + '.board.json'), 'utf8'));
      } catch (error) {
        if (error.code !== 'ENOENT') throw error;
      }
    }
  }
  if (data.graph === undefined) {
    return { status: 200, board: data.revision === room.board.revision ?
      { revision: room.board.revision } : room.board };
  }
  if (data.revision !== room.board.revision) return { status: 409, board: room.board };
  const graph = data.graph;
  requireValid(graph?.kind === 'lucai_canvas' && Array.isArray(graph.nodes) && Array.isArray(graph.links),
    'Expected an AI Board graph');
  const board = { revision: room.board.revision + 1, graph };
  const text = JSON.stringify(board);
  if (Buffer.byteLength(text) > boardLimit) throw new RequestError(413, 'AI Board is too large');
  if (directory) {
    const file = resolve(directory, roomName + '.board.json');
    writeFileSync(file + '.tmp', text, { mode: 0o600, flush: true });
    renameSync(file + '.tmp', file);
  }
  room.board = board;
  return { status: 200, board: { revision: board.revision } };
}

function fileSize(file) {
  return statSync(file, { throwIfNoEntry: false })?.size ?? 0;
}

function openBoardMedia(room, directory, roomName, create = false) {
  if (room.media) return room.media;
  if (!create && !directory) return null;
  const folder = directory ? resolve(directory, roomName + '.board-media') :
    mkdtempSync(resolve(tmpdir(), 'lucia-board-'));
  if (!create && !statSync(folder, { throwIfNoEntry: false })) return null;
  mkdirSync(folder, { recursive: true, mode: 0o700 });
  const files = readdirSync(folder);
  room.media = { folder, transient: !directory, references: new Map(),
    originals: new Set(files.filter(name => name.startsWith(originalPrefix) &&
      mediaNamePattern.test(name.slice(originalPrefix.length))).map(name => name.slice(originalPrefix.length))),
    bytes: files.reduce((total, name) => total + fileSize(resolve(folder, name)), 0) };
  return room.media;
}

function referenceDetails(file) {
  const metadata = file + '.metadata';
  const size = fileSize(metadata);
  if (size > 0 && size <= 4096) {
    try {
      const details = JSON.parse(readFileSync(metadata, 'utf8'));
      if (typeof details?.author === 'string' && typeof details.savedAt === 'string') return details;
    } catch (error) {
      if (!(error instanceof SyntaxError)) throw error;
    }
  }
  return { author: '', savedAt: statSync(file).mtime.toISOString() };
}

function openReferenceHistory(media, file) {
  if (media.references.has(file)) return media.references.get(file);
  const files = new Map();
  const legacySize = fileSize(file);
  let current = '';
  if (legacySize > 0 && legacySize <= referenceLimit) {
    current = createHash('sha256').update(readFileSync(file)).digest('hex');
    files.set(current, { file, details: referenceDetails(file) });
  }
  const prefix = file.slice(media.folder.length + 1) + '.';
  const archived = readdirSync(media.folder).filter(name =>
    name.startsWith(prefix) && referenceVersionPattern.test(name.slice(prefix.length)));
  archived.sort((left, right) => statSync(resolve(media.folder, left)).mtimeMs -
    statSync(resolve(media.folder, right)).mtimeMs || left.localeCompare(right));
  for (const name of archived) {
    const archivedFile = resolve(media.folder, name);
    files.set(name.slice(prefix.length), { file: archivedFile, details: referenceDetails(archivedFile) });
  }
  const pointer = file + '.current';
  if (fileSize(pointer) === 64) {
    const saved = readFileSync(pointer, 'ascii');
    if (files.has(saved)) current = saved;
  }
  const history = { files, current, pointer };
  media.references.set(file, history);
  return history;
}

function readBoardAsset(file, completed, offset, limit) {
  if (completed === 0 || completed > limit) throw new RequestError(404, 'Take media is not available');
  requireValid(offset < completed, 'Invalid read offset');
  const bytes = Buffer.alloc(Math.min(mediaChunk, completed - offset));
  const fd = openSync(file, 'r');
  try {
    if (readSync(fd, bytes, 0, bytes.length, offset) !== bytes.length) throw new Error('Incomplete take read');
  } finally {
    closeSync(fd);
  }
  return { size: completed, bytes: bytes.toString('base64') };
}

function appendBoardAsset(media, data, partial, limit, video = false) {
  const bytes = Buffer.from(data.bytes, 'base64');
  requireValid(bytes.length > 0 && bytes.length <= mediaChunk && data.offset + bytes.length <= data.size &&
    bytes.toString('base64') === data.bytes, 'Invalid take chunk');
  const received = fileSize(partial);
  if (data.offset !== received) return { received, appended: false };
  if (received === 0 && video) {
    requireValid(bytes.length >= 12 && bytes.toString('ascii', 4, 8) === 'ftyp', 'Expected MP4 video');
  }
  if (received + bytes.length > limit || media.bytes + bytes.length > mediaQuota) {
    throw new RequestError(507, 'AI Board media storage is full');
  }
  appendFileSync(partial, bytes, { mode: 0o600, flush: true });
  media.bytes += bytes.length;
  return { received: received + bytes.length, appended: true };
}

function exchangeReference(media, data, file, upload, author, now) {
  const history = openReferenceHistory(media, file);
  if (data.probe === true && !upload) {
    return { version: history.current, versions: [...history.files.keys()],
      metadata: Object.fromEntries([...history.files].map(([version, entry]) => [version, entry.details])) };
  }
  requireValid(typeof data.version === 'string' && referenceVersionPattern.test(data.version),
    'Invalid reference version');
  let saved = history.files.get(data.version)?.file;
  if (!upload) return readBoardAsset(saved, saved ? fileSize(saved) : 0, data.offset, referenceLimit);
  requireValid(data.expected === '' ||
    (typeof data.expected === 'string' && referenceVersionPattern.test(data.expected)), 'Invalid reference base version');
  let total = data.size;
  if (saved) {
    if (fileSize(saved) !== total) throw new RequestError(409, 'Reference version already exists');
  } else {
    saved = file + '.' + data.version;
    const partial = saved + '.part';
    const { received, appended } = appendBoardAsset(media, data, partial, referenceLimit);
    total = received;
    if (!appended || total !== data.size) return { received: total };
    if (createHash('sha256').update(readFileSync(partial)).digest('hex') !== data.version) {
      rmSync(partial, { force: true });
      media.bytes -= total;
      throw new RequestError(400, 'Reference data does not match its version');
    }
    const details = { author, savedAt: new Date(now).toISOString() };
    const metadata = saved + '.metadata';
    const text = JSON.stringify(details);
    const previousSize = fileSize(metadata);
    writeFileSync(metadata + '.tmp', text, { mode: 0o600, flush: true });
    renameSync(metadata + '.tmp', metadata);
    media.bytes += Buffer.byteLength(text) - previousSize;
    renameSync(partial, saved);
    history.files.set(data.version, { file: saved, details });
  }
  // An edit based on an older image remains available as an alternative.
  if (history.current === data.expected && history.current !== data.version) {
    writeFileSync(history.pointer + '.tmp', data.version, { mode: 0o600, flush: true });
    renameSync(history.pointer + '.tmp', history.pointer);
    history.current = data.version;
  }
  return { received: total };
}

function exchangeBoardAsset(room, data, directory, roomName, author, now) {
  requireValid(typeof data.name === 'string' && mediaNamePattern.test(data.name) &&
    Number.isSafeInteger(data.offset) && data.offset >= 0, 'Invalid AI Board asset name or offset');
  const video = data.name.endsWith('.mp4');
  const original = data.original === true;
  requireValid(!original || video, 'Only video takes have a separate original');
  const reference = data.name.startsWith('reference-');
  const limit = reference ? referenceLimit : video && !original ? videoPreviewLimit : mediaLimit;
  const upload = data.bytes !== undefined;
  if (upload) {
    if (data.size > limit) throw new RequestError(413, 'AI Board asset exceeds its size limit');
    requireValid(Number.isSafeInteger(data.size) && data.size > 0 && data.size <= limit &&
      typeof data.bytes === 'string' && data.bytes.length <= 4 * Math.ceil(mediaChunk / 3), 'Invalid take size');
  }
  const media = openBoardMedia(room, directory, roomName, upload);
  if (!media && reference && data.probe === true && !upload) return { version: '', versions: [], metadata: {} };
  if (!media) throw new RequestError(404, 'Take media is not available');
  const file = resolve(media.folder, original ? originalPrefix + data.name : data.name);
  if (reference) return exchangeReference(media, data, file, upload, author, now);

  const completed = fileSize(file);
  if (!upload) return readBoardAsset(file, completed, data.offset, limit);
  if (completed) {
    if (completed !== data.size) throw new RequestError(409, 'Take filename already exists');
    return { received: completed };
  }
  const partial = file + '.part';
  const { received: total, appended } = appendBoardAsset(media, data, partial, limit, video);
  if (appended && total === data.size) {
    renameSync(partial, file);
    if (original) media.originals.add(data.name);
  }
  return { received: total };
}

function expire(room, now) {
  for (const [session, peer] of room.peers) {
    if (now - peer.lastSeen > sessionTimeoutMs) room.peers.delete(session);
  }
  for (const [session, peer] of room.peers) {
    if (peer.owner && !room.peers.has(peer.owner)) room.peers.delete(session);
  }
}

function makePeer(room, data, now, role, permissions, owner) {
  const name = typeof data.name === 'string' ? data.name.trim() : '';
  requireValid(boundedString(name, 48) && !/[\u0000-\u001f\u007f]/u.test(name), 'Display name required');
  if (room.peers.size >= maxPeers) throw new RequestError(429, 'Room is full');
  const session = randomBytes(24).toString('base64url');
  const peer = { role, permissions, owner, id: randomBytes(12).toString('base64url'), name, cursor: null,
    sequence: -1, lastSeen: now, cursorAt: 0, callable: data.callable === true, messages: [], nextSignal: 1 };
  room.peers.set(session, peer);
  return { session, id: peer.id, role, permissions, boardId: room.boardId };
}

function listPeers(room, self, now) {
  return Array.from(room.peers.values(), peer => ({
    id: peer.id,
    name: peer.name,
    role: peer.role,
    callable: self.permissions.includes("calls") && peer.permissions.includes("calls") && peer.callable,
    cursor: self.permissions.includes("cursors") && peer !== self && now - peer.cursorAt <= presenceTimeoutMs ? peer.cursor : null,
  }));
}

function recordChange(room, peer, data) {
  const input = changeFrom(data);
  const key = keyOf(input);
  const revision = room.revisions.get(key) || 0;
  if (input.expected !== revision) {
    const last = room.changes.findLast(change => keyOf(change) === key);
    throw Object.assign(new RequestError(409, 'The field changed since you opened it'), { current: last });
  }
  if (room.changes.length >= maxChanges) throw new RequestError(507, 'The room change journal is full');
  const change = { ...input, revision: revision + 1, number: room.changes.length + 1, author: peer.id };
  if (room.file) appendFileSync(room.file, JSON.stringify(change) + '\n', { mode: 0o600, flush: true });
  room.changes.push(change);
  room.revisions.set(key, change.revision);
  return change;
}

export function createCollaborationRelay({ token, roomName = 'scene', directory, clock = Date.now } = {}) {
  if (typeof token !== 'string' || token.length < 24) throw new Error('Set a room token of at least 24 characters');
  if (directory) mkdirSync(directory, { recursive: true, mode: 0o700 });
  if (!roomPattern.test(roomName)) throw new Error('Invalid relay room name');
  let room;
  const invites = new Map();
  const server = createServer({ requestTimeout: 8_000, headersTimeout: 4_000 }, async (request, response) => {
    const send = (status, body) => {
      response.writeHead(status, { 'Content-Type': 'application/json', 'Cache-Control': 'no-store' });
      response.end(JSON.stringify(body));
    };
    try {
      const asset = request.method === 'GET' ? companion.get(request.url) : undefined;
      if (asset) {
        response.writeHead(200, { 'Content-Type': asset[0], 'Cache-Control': 'no-store',
          'Content-Security-Policy': "default-src 'self'; media-src 'self' blob:; frame-ancestors 'self'",
          'X-Content-Type-Options': 'nosniff' });
        return response.end(readFileSync(asset[1]));
      }
      if (request.method !== 'POST') throw new RequestError(405, 'Use POST');
      const credential = request.headers.authorization?.match(/^Bearer ([^ ]+)$/u)?.[1];
      if (!credential) throw new RequestError(401, 'Room access required');
      const [, api, roomsSegment, requestedRoom, operation, ...rest] = (request.url || '').split('/');
      if (api !== 'v1' || roomsSegment !== 'rooms' || rest.length || requestedRoom !== roomName ||
          !['join', 'sync', 'leave', 'chat', 'signal', 'edit', 'board', 'boardAsset', 'invite', 'remove', 'close'].includes(operation)) {
        throw new RequestError(404, 'Unknown room endpoint');
      }
      const ownerJoin = operation === 'join' && authMatches(credential, token);
      const authorized = () => operation === 'join'
        ? ownerJoin || ((invites.get(credential)?.expires ?? 0) > clock() && room?.peers.has(invites.get(credential).owner))
        : room?.peers.has(credential);
      if (room) expire(room, clock());
      if (!authorized()) throw new RequestError(401, 'Session or invitation is no longer valid');
      const data = await readJson(request, ['board', 'boardAsset'].includes(operation) ? boardLimit + 4096 : requestLimit);
      const now = clock();
      room ??= roomState(directory, roomName);
      expire(room, now);
      for (const [key, invitation] of invites) {
        if (invitation.expires <= now || !room.peers.has(invitation.owner)) invites.delete(key);
      }
      if (!authorized()) throw new RequestError(401, 'Session or invitation is no longer valid');
      if (operation === 'join') {
        const grant = invites.get(credential);
        const requested = data.permissions ?? (ownerJoin ? ['board'] : grant.permissions);
        requireValid(Array.isArray(requested) && requested.every(item => permissionNames.includes(item)), 'Invalid permissions');
        const permissions = permissionNames.filter(item => requested.includes(item) && (ownerJoin || grant.permissions.includes(item)));
        const joined = makePeer(room, data, now, ownerJoin ? 'host' : grant.role, permissions, grant?.owner);
        if (!ownerJoin) invites.delete(credential);
        return send(200, joined);
      }
      if (data.session !== credential) throw new RequestError(401, 'Session mismatch');
      const peer = room.peers.get(credential);
      if (['invite', 'remove', 'close'].includes(operation) && peer.role !== 'host')
        throw new RequestError(403, 'Host access required');
      if (operation === 'invite') {
        requireValid(['viewer', 'editor'].includes(data.role), 'Choose guest access');
        if (invites.size >= 32) throw new RequestError(429, 'Too many outstanding invites');
        const ticket = randomBytes(32).toString('base64url');
        const permissions = data.permissions ?? peer.permissions;
        requireValid(Array.isArray(permissions) && permissions.every(item => peer.permissions.includes(item)), 'Invalid invite permissions');
        invites.set(ticket, { role: data.role, permissions, owner: credential, expires: now + inviteLifetimeMs });
        return send(200, { ticket });
      }
      if (operation === 'remove') {
        const target = Array.from(room.peers).find(([, member]) => member.id === data.id && member.role !== 'host');
        if (!target) throw new RequestError(404, 'Participant is no longer available');
        room.peers.delete(target[0]);
        return send(200, {});
      }
      if (operation === 'close') {
        room.peers.clear();
        invites.clear();
        return send(200, {});
      }
      const required = { board: 'board', boardAsset: 'board', edit: 'edits', chat: 'chat', signal: 'calls' }[operation];
      if (required && !peer.permissions.includes(required)) throw new RequestError(403, 'Sharing is disabled');
      if (peer.role === 'viewer' && (operation === 'edit' || (operation === 'board' && data.graph !== undefined) ||
          (operation === 'boardAsset' && data.bytes !== undefined))) throw new RequestError(403, 'Editing is disabled');
      peer.lastSeen = now;
      if (operation === 'board') {
        const { status, board } = exchangeBoard(room, data, directory, roomName);
        const media = openBoardMedia(room, directory, roomName);
        return send(status, { ...board, originals: media ? [...media.originals] : [] });
      }
      if (operation === 'boardAsset') return send(200, exchangeBoardAsset(room, data, directory, roomName, peer.name, now));
      if (operation === 'leave') {
        room.peers.delete(data.session);
        return send(200, {});
      }
      if (operation === 'sync') {
        requireValid(Number.isSafeInteger(data.sequence) && data.sequence >= 0, 'Invalid presence sequence');
        if (data.sequence > peer.sequence) {
          peer.cursor = peer.permissions.includes("cursors") ? cursorFrom(data.cursor) : null;
          peer.cursorAt = now;
          peer.sequence = data.sequence;
        }
        if (data.cursorOnly === true) return send(200, { peers: listPeers(room, peer, now) });
        const afterChat = Number.isSafeInteger(data.afterChat) ? data.afterChat : 0;
        const afterEdit = Number.isSafeInteger(data.afterEdit) ? data.afterEdit : 0;
        const afterSignal = Number.isSafeInteger(data.afterSignal) ? data.afterSignal : 0;
        peer.messages = peer.messages.filter(signal => signal.number > afterSignal);
        const signals = peer.messages.slice(0, 8);
        return send(200, { peers: listPeers(room, peer, now), signals,
          chat: peer.permissions.includes("chat") ? room.chat.filter(line => line.number > afterChat) : [],
          edits: peer.permissions.includes("edits") ? room.changes.slice(Math.max(0, afterEdit), Math.max(0, afterEdit) + 16) : [] });
      }
      if (operation === 'chat') {
        const text = typeof data.text === 'string' ? data.text.trim() : '';
        requireValid(boundedString(text, 2000), 'Message is empty or too long');
        const message = { author: peer.name, text, number: room.nextChat++ };
        room.chat.push(message);
        if (room.chat.length > maxChat) room.chat.shift();
        return send(200, message);
      }
      if (operation === 'signal') {
        const target = Array.from(room.peers.values()).find(member => member.id === data.to && member !== peer);
        requireValid(target?.permissions.includes("calls") && target.callable && peer.callable && data.signal && ['description', 'candidate', 'hangup'].includes(data.signal.kind) &&
          identifierPattern.test(data.signal.call || '') &&
          JSON.stringify(data.signal).length <= 24_000, 'Invalid call signal');
        if (target.messages.length >= 64) throw new RequestError(429, 'Peer is not receiving signals');
        target.messages.push({ ...data.signal, from: peer.id, number: target.nextSignal++ });
        return send(200, {});
      }
      return send(200, recordChange(room, peer, data));
    } catch (error) {
      if (!(error instanceof RequestError)) {
        console.error(error.message);
        return send(500, { error: 'Room state is unavailable' });
      }
      return send(error.status, { error: error.message, current: error.current });
    }
  });
  server.once('close', () => {
    if (room?.media?.transient) rmSync(room.media.folder, { recursive: true, force: true });
  });
  server.maxConnections = 128;
  return server;
}

if (process.argv[1] && import.meta.url === pathToFileURL(resolve(process.argv[1])).href) {
  const managed = process.argv[2] === '--editor';
  const parentPid = managed ? Number(process.argv[3]) : 0;
  if (managed && (!Number.isSafeInteger(parentPid) || parentPid <= 0)) {
    throw new Error('The editor process ID is required');
  }
  const port = managed ? 0 : Number(process.env.LUCIA_COLLAB_PORT || 8746);
  const host = '127.0.0.1';
  const roomName = managed ? 'scene' : (process.env.LUCIA_COLLAB_ROOM || 'scene');
  const token = managed ? randomBytes(32).toString('base64url') : process.env.LUCIA_COLLAB_HOST_TOKEN;
  const relay = createCollaborationRelay({
    token,
    roomName,
    directory: managed ? undefined : process.env.LUCIA_COLLAB_STATE,
  });
  const stop = () => {
    relay.close();
    setTimeout(() => relay.closeAllConnections(), 2000).unref();
  };
  process.once('SIGINT', stop);
  process.once('SIGTERM', stop);
  if (managed) {
    setInterval(() => {
      try {
        if (process.ppid !== parentPid) stop();
        else process.kill(parentPid, 0);
      } catch {
        stop();
      }
    }, 1000).unref();
  }
  relay.listen(port, host, () => {
    const actualPort = relay.address().port;
    if (managed) console.log(JSON.stringify({ port: actualPort, room: roomName, token }));
    else console.log(`Lucia collaboration relay listening on ${host}:${actualPort}`);
  });
}
