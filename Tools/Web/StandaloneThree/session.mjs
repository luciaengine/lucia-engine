/** Connect a standalone Three.js scene to a Lucia session gateway. */
export function connectLuciaSession(url = new URL('/lucia-session', globalThis.location.href)) {
    const endpoint = new URL(url);
    if (endpoint.protocol === 'http:') endpoint.protocol = 'ws:';
    if (endpoint.protocol === 'https:') endpoint.protocol = 'wss:';
    const socket = new WebSocket(endpoint);
    const bindings = new Map();
    const bindingByObject = new Map();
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

    function applyPose(binding) {
        if (!binding.active || binding.applied) return;
        const { object, worldPosition, worldRotation, inverseParentRotation } = binding;
        for (let ancestor = object.parent; ancestor; ancestor = ancestor.parent) {
            const parentBinding = bindingByObject.get(ancestor);
            if (parentBinding?.active) {
                applyPose(parentBinding);
                break;
            }
        }

        object.position.copy(worldPosition);
        object.quaternion.copy(worldRotation);
        if (object.parent) {
            object.parent.worldToLocal(object.position);
            object.parent.getWorldQuaternion(inverseParentRotation);
            object.quaternion.premultiply(inverseParentRotation.invert());
        }
        object.updateMatrix();
        binding.applied = true;
    }

    return {
        get peerId() { return peer; },
        get state() {
            if (peer) return 'connected';
            return socket.readyState >= WebSocket.CLOSING ? 'disconnected' : 'connecting';
        },
        getEntity(id) { return entities.get(String(id)); },
        bind(id, object) {
            const key = String(id);
            const previousBinding = bindingByObject.get(object);
            if (previousBinding) bindings.delete(previousBinding.id);
            const previousObject = bindings.get(key)?.object;
            if (previousObject) bindingByObject.delete(previousObject);
            const binding = {
                id: key, object, active: false, applied: false,
                worldPosition: object.position.clone(), worldRotation: object.quaternion.clone(),
                targetPosition: object.position.clone(), targetRotation: object.quaternion.clone(),
                inverseParentRotation: object.quaternion.clone(),
            };
            bindings.set(key, binding);
            bindingByObject.set(object, binding);
        },
        sendCommand(target, method, payload = []) {
            if (!peer || socket.readyState !== WebSocket.OPEN || socket.bufferedAmount > 8192) return false;
            socket.send(JSON.stringify({ type: 'command', target: String(target), method, payload: Array.from(payload) }));
            return true;
        },
        update(seconds) {
            const weight = 1 - Math.exp(-18 * Math.max(0, seconds));
            for (const [id, binding] of bindings) {
                const state = entities.get(id);
                const { object, worldPosition, worldRotation, targetPosition, targetRotation } = binding;
                object.visible = Boolean(state);
                if (state) {
                    const [x, y, z] = state.position;
                    const [qx, qy, qz, qw] = state.rotation;
                    targetPosition.set(x, y, -z);
                    targetRotation.set(-qx, -qy, qz, qw);
                    if (binding.active) {
                        worldPosition.lerp(targetPosition, weight);
                        worldRotation.slerp(targetRotation, weight);
                    } else {
                        worldPosition.copy(targetPosition);
                        worldRotation.copy(targetRotation);
                    }
                }
                binding.active = Boolean(state);
                binding.applied = false;
            }
            for (const binding of bindings.values()) applyPose(binding);
        },
        close() { socket.close(); },
    };
}
