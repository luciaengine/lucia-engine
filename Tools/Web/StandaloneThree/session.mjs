/** Connect a standalone Three.js scene to a Lucia session gateway. */
export function connectLuciaSession(url = new URL('/lucia-session', globalThis.location.href)) {
    const endpoint = new URL(url);
    if (endpoint.protocol === 'http:') endpoint.protocol = 'ws:';
    if (endpoint.protocol === 'https:') endpoint.protocol = 'wss:';
    const socket = new WebSocket(endpoint);
    const objects = new Map();
    let entities = new Map();
    let peer = 0;

    socket.addEventListener('message', event => {
        const frame = JSON.parse(event.data);
        if (frame.type !== 'snapshot') return;
        peer = frame.peer;
        entities = new Map(frame.entities.map(entity => [entity.id, entity]));
    });
    socket.addEventListener('close', () => {
        peer = 0;
        entities.clear();
    });

    return {
        get peerId() { return peer; },
        get state() {
            if (peer) return 'connected';
            return socket.readyState >= WebSocket.CLOSING ? 'disconnected' : 'connecting';
        },
        getEntity(id) { return entities.get(String(id)); },
        bind(id, object) {
            objects.set(String(id), { object, active: false, targetPosition: object.position.clone(),
                targetRotation: object.quaternion.clone(), parentRotation: object.quaternion.clone() });
        },
        sendCommand(target, method, payload = []) {
            if (!peer || socket.readyState !== WebSocket.OPEN || socket.bufferedAmount > 8192) return false;
            socket.send(JSON.stringify({ type: 'command', target: String(target), method, payload: Array.from(payload) }));
            return true;
        },
        update(seconds) {
            const weight = 1 - Math.exp(-18 * Math.max(0, seconds));
            for (const [id, binding] of objects) {
                const state = entities.get(id);
                const { object, targetPosition, targetRotation, parentRotation } = binding;
                object.visible = Boolean(state);
                if (state) {
                    const [x, y, z] = state.position;
                    const [qx, qy, qz, qw] = state.rotation;
                    targetPosition.set(x, y, -z);
                    targetRotation.set(-qx, -qy, qz, qw);
                    if (object.parent) {
                        object.parent.worldToLocal(targetPosition);
                        object.parent.getWorldQuaternion(parentRotation);
                        targetRotation.premultiply(parentRotation.invert());
                    }
                    if (binding.active) {
                        object.position.lerp(targetPosition, weight);
                        object.quaternion.slerp(targetRotation, weight);
                    } else {
                        object.position.copy(targetPosition);
                        object.quaternion.copy(targetRotation);
                    }
                }
                binding.active = Boolean(state);
            }
        },
        close() { socket.close(); },
    };
}
