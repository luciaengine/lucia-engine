// Use after translating a Three.js material and before writing the native .material.
// Supply the source recipe independently of the emitted texture table. The caller
// resolves paths because a staged export can inherit files from an existing project.
const colorSlots = new Set(['albedoMap', 'detailAlbedoMap', 'emissiveMap']);

export function verifySurfaceTextures(material, shader, expected, exists) {
    const declarations = new Map();
    for (const match of shader.matchAll(/^\s*\/\/\s*@texture\s+(\w+)\s+(linear|srgb)\b/gm)) {
        declarations.set(match[1], match[2]);
    }
    for (const [slot, path] of Object.entries(expected)) {
        const label = material.materialName + ' / ' + slot;
        if (!path || material.textures?.[slot]?.path !== path) {
            throw new Error(label + ' must bind ' + path);
        }
        if (!exists(path)) throw new Error(label + ' cannot find ' + path);
        const encoding = colorSlots.has(slot) ? 'srgb' : 'linear';
        if (declarations.get(slot) !== encoding) {
            throw new Error(label + ' needs a surface declaring @texture ' + slot + ' ' + encoding);
        }
    }
}
