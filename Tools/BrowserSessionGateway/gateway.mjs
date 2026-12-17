import { spawn } from 'node:child_process';
import { readFile } from 'node:fs/promises';
import { createServer as createHttpServer } from 'node:http';
import { createServer as createHttpsServer } from 'node:https';
import { join } from 'node:path';
import { parseArgs } from 'node:util';
import { WebSocket, WebSocketServer } from 'ws';

const endpoint = '/lucia-session';
const loopback = new Set(['127.0.0.1', '::1']);
const maxPeers = 16;
const maxCommands = 8;
const maxPayload = 256;
const maxSnapshotBytes = 256 * 1024;
const maxUint64 = 18446744073709551615n;
const intervalMs = 33;
const handshakeMs = 10_000;
const responseMs = 3000;

function readCommand(text) {
    const command = JSON.parse(text);
    if (!command || command.type !== 'command' ||
        typeof command.target !== 'string' || !/^(?:0|[1-9][0-9]{0,19})$/.test(command.target) ||
        BigInt(command.target) > maxUint64 ||
        !Number.isInteger(command.method) || command.method < 0 || command.method > 0xffffffff ||
        !Array.isArray(command.payload) || command.payload.length > maxPayload ||
        command.payload.some(byte => !Number.isInteger(byte) || byte < 0 || byte > 255)) {
        throw new Error('Invalid session command');
    }
    const { target, method, payload } = command;
    return { target, method, payload };
}

function bridgePeer(socket, peerExecutable, nativeAddress, release) {
    const child = spawn(peerExecutable, [nativeAddress], { stdio: ['pipe', 'pipe', 'inherit'], windowsHide: true });
    const commands = [];
    let snapshot = '';
    let peer = 0;
    let pendingSince = 0;
    let closed = false;
    let childExited = false;
    let socketClosed = false;
    const openedAt = performance.now();

    function close(code, reason) {
        if (closed) return;
        closed = true;
        clearInterval(timer);
        if (!childExited) {
            child.stdin.end();
            const force = setTimeout(() => child.kill(), 1000);
            force.unref();
            child.once('close', () => clearTimeout(force));
        }
        if (!socketClosed) {
            socket.close(code, reason);
            const force = setTimeout(() => socket.terminate(), 1000);
            force.unref();
            socket.once('close', () => clearTimeout(force));
        }
    }

    function step() {
        const now = performance.now();
        if ((!peer && now - openedAt > handshakeMs) || (pendingSince && now - pendingSince > responseMs)) {
            close(1011, 'Native session timed out');
        } else if (!pendingSince) {
            pendingSince = now;
            child.stdin.write(JSON.stringify(commands.splice(0)) + '\n');
        }
    }

    const timer = setInterval(step, intervalMs);
    child.once('close', () => {
        childExited = true;
        if (socketClosed) release();
        close(1011, 'Native session ended');
    });
    child.on('error', () => close(1011, 'Native peer could not start'));
    child.stdin.on('error', () => close(1011, 'Native session ended'));
    socket.on('error', () => close(1011, 'Connection failed'));
    socket.on('close', () => {
        socketClosed = true;
        if (childExited) release();
        close(1000, 'Connection closed');
    });
    socket.on('message', (data, binary) => {
        if (!peer || binary || commands.length === maxCommands) {
            close(1008, 'Session command refused');
            return;
        }
        try {
            commands.push(readCommand(data.toString()));
        } catch {
            close(1008, 'Invalid session command');
        }
    });

    child.stdout.setEncoding('utf8');
    child.stdout.on('data', chunk => {
        if (closed) return;
        snapshot += chunk;
        if (Buffer.byteLength(snapshot) > maxSnapshotBytes) {
            close(1011, 'Native snapshot exceeds the browser limit');
            return;
        }
        if (!snapshot.endsWith('\n')) return;
        try {
            const frame = JSON.parse(snapshot);
            peer = frame.peer;
            if (peer && socket.readyState === WebSocket.OPEN) {
                if (socket.bufferedAmount > maxSnapshotBytes) {
                    close(1013, 'Client cannot receive snapshots');
                } else {
                    socket.send(snapshot);
                }
            }
        } catch {
            close(1011, 'Native snapshot could not be read');
        } finally {
            pendingSince = 0;
            snapshot = '';
        }
    });
    step();
}

async function loadSite(directory) {
    if (!directory) return new Map();
    const site = new Map();
    for (const [file, type] of [
        ['index.html', 'text/html; charset=utf-8'],
        ['game.js', 'text/javascript; charset=utf-8'],
        ['THREE-LICENSE.txt', 'text/plain; charset=utf-8'],
    ]) {
        const entry = { type, body: await readFile(join(directory, file)) };
        site.set('/' + file, entry);
        if (file === 'index.html') site.set('/', entry);
    }
    for (const file of ['JOLT-LICENSE.txt', 'RECAST-LICENSE.txt']) {
        try {
            const body = await readFile(join(directory, file));
            site.set('/' + file, { type: 'text/plain; charset=utf-8', body });
        } catch (error) {
            if (error.code !== 'ENOENT') throw error;
        }
    }
    return site;
}

async function main() {
    const { values: options } = parseArgs({ options: {
        peer: { type: 'string' }, native: { type: 'string' }, site: { type: 'string' },
        host: { type: 'string', default: '127.0.0.1' },
        port: { type: 'string', default: '8080' }, origin: { type: 'string' },
        cert: { type: 'string' }, key: { type: 'string' },
    } });
    const port = Number(options.port);
    if (!options.peer || !options.native?.startsWith('udp://') ||
        !Number.isInteger(port) || port < 1 || port > 65535 ||
        Boolean(options.cert) !== Boolean(options.key)) {
        throw new Error('Usage: gateway.mjs --peer BIN --native udp://HOST:PORT [--site EXPORT] [--port PORT] [--origin ORIGIN] [--cert FILE --key FILE]');
    }
    const secure = Boolean(options.cert);
    if (!secure && !loopback.has(options.host)) throw new Error('A non-loopback listener requires TLS');
    const hostname = options.host === '::1' ? '[::1]' : options.host;
    const origin = new URL(options.origin ?? `${secure ? 'https' : 'http'}://${hostname}:${port}`).origin;
    if (origin === 'null' || (secure && !origin.startsWith('https://'))) throw new Error('Invalid browser origin');
    const site = await loadSite(options.site);
    const serve = (req, res) => {
        const entry = site.get(req.url);
        if (!entry || (req.method !== 'GET' && req.method !== 'HEAD')) {
            res.writeHead(404).end();
            return;
        }
        res.writeHead(200, {
            'Content-Type': entry.type, 'Content-Length': entry.body.length, 'X-Content-Type-Options': 'nosniff',
        }).end(req.method === 'HEAD' ? undefined : entry.body);
    };
    const http = secure
        ? createHttpsServer({ cert: await readFile(options.cert), key: await readFile(options.key) }, serve)
        : createHttpServer(serve);
    const websocket = new WebSocketServer({ noServer: true, maxPayload: 4096, perMessageDeflate: false });
    let peers = 0;
    http.on('upgrade', (req, socket, head) => {
        if (req.url !== endpoint || req.headers.origin !== origin || peers >= maxPeers) {
            socket.end('HTTP/1.1 403 Forbidden\r\nConnection: close\r\nContent-Length: 0\r\n\r\n');
            return;
        }
        websocket.handleUpgrade(req, socket, head, client => {
            ++peers;
            bridgePeer(client, options.peer, options.native, () => { --peers; });
        });
    });
    http.on('error', error => {
        console.error(error.message);
        process.exitCode = 1;
    });
    http.listen(port, options.host, () => console.log(`Listening on ${origin}${endpoint}`));
}

main().catch(error => {
    console.error(error.message);
    process.exitCode = 1;
});
