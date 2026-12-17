import assert from 'node:assert/strict';
import test from 'node:test';
import { Group, Quaternion, Vector3 } from '../../../Apps/WebLibrary/ts/node_modules/three/build/three.module.js';
import { connectLuciaSession } from '../../Web/StandaloneThree/session.mjs';

class Socket extends EventTarget {
    static OPEN = 1;
    static CLOSING = 2;
    static CLOSED = 3;
    static current;
    readyState = Socket.OPEN;
    bufferedAmount = 0;
    sent = [];

    constructor() {
        super();
        Socket.current = this;
    }

    send(json) { this.sent.push(JSON.parse(json)); }
    close() {
        this.readyState = Socket.CLOSED;
        this.dispatchEvent(new Event('close'));
    }
    snapshot(frame) {
        this.dispatchEvent(new MessageEvent('message', { data: JSON.stringify({ type: 'snapshot', ...frame }) }));
    }
}
globalThis.WebSocket = Socket;

test('a nested Three.js object follows the replicated world pose and despawns', () => {
    const session = connectLuciaSession('ws://127.0.0.1:8080/lucia-session');
    const parent = new Group();
    parent.position.set(5, 1, 2);
    parent.rotation.y = Math.PI / 2;
    const object = new Group();
    parent.add(object);
    session.bind('2', object);
    assert.equal(session.state, 'connecting');
    session.update(0);
    assert.equal(object.visible, false);

    const angle = Math.PI / 4;
    Socket.current.snapshot({ peer: 3, entities: [{
        id: '2', position: [7, 2, 3], rotation: [0, Math.sin(angle / 2), 0, Math.cos(angle / 2)],
    }] });
    session.update(0);
    assert.equal(object.visible, true);
    assert.equal(session.state, 'connected');
    assert.ok(object.getWorldPosition(new Vector3()).distanceTo(new Vector3(7, 2, -3)) < 1e-8);
    const expected = new Quaternion().setFromAxisAngle(new Vector3(0, 1, 0), -angle);
    assert.ok(object.getWorldQuaternion(new Quaternion()).angleTo(expected) < 1e-7);

    assert.equal(session.sendCommand('2', 1, [5]), true);
    assert.deepEqual(Socket.current.sent, [{ type: 'command', target: '2', method: 1, payload: [5] }]);
    session.close();
    session.update(0);
    assert.equal(session.peerId, 0);
    assert.equal(session.state, 'disconnected');
    assert.equal(object.visible, false);
    assert.equal(session.sendCommand('2', 1), false);
});

test('binding order and moving parents preserve a child world pose', () => {
    const session = connectLuciaSession('ws://127.0.0.1:8080/lucia-session');
    const parent = new Group();
    const child = new Group();
    parent.add(child);
    session.bind('2', child);
    session.bind('1', parent);
    const childState = { id: '2', position: [7, 0, 0], rotation: [0, 0, 0, 1] };
    Socket.current.snapshot({ peer: 3, entities: [
        { id: '1', position: [5, 0, 0], rotation: [0, 0, 0, 1] }, childState,
    ] });
    session.update(0);
    const world = new Vector3();
    assert.equal(child.getWorldPosition(world).x, 7);
    Socket.current.snapshot({ peer: 3, entities: [
        { id: '1', position: [11, 0, 0], rotation: [0, 1, 0, 0] }, childState,
    ] });
    session.update(1 / 60);
    assert.ok(child.getWorldPosition(world).distanceTo(new Vector3(7, 0, 0)) < 1e-8);
    assert.ok(child.getWorldQuaternion(new Quaternion()).angleTo(new Quaternion()) < 1e-7);
});
