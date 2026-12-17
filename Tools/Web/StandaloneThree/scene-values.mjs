export function number(value, min = -Infinity, max = Infinity) {
    if (!Number.isFinite(value) || value < min || value > max) throw new Error('Invalid numeric property');
    return value;
}

export function tuple(value, length, min, max) {
    if (!Array.isArray(value) || value.length !== length) throw new Error('Expected ' + length + ' components');
    return value.map(part => number(part, min, max));
}

export function flag(value) {
    if (typeof value !== 'boolean') throw new Error('Expected a boolean property');
    return value;
}

export function setAuthoredTransform(object, row) {
    const [x, y, z] = row.position;
    object.position.set(x, y, -z);
    const [qx, qy, qz, qw] = row.rotation;
    object.quaternion.set(-qx, -qy, qz, qw);
    object.scale.set(...row.scale);
}
