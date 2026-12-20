// The textures a three.js material binds to its engine material's slots (PageTextureSlot), and
// how each slot samples (PageTextureSampling, PageRenderResources.h).

import { readsMips, TextureCache, TextureUsage } from './texture-cache.js';
import type { ThreeMaterial, ThreeTexture } from './three-types.js';

/** Bytes of the sampling block ge_material_set_texture reads. */
export const kTextureSamplingBytes = 48;

/** Engine material slots, as PageTextureSlot numbers them. */
export enum TextureSlot {
    BaseColor = 0,
    Normal = 1,
    MetallicRoughness = 2,
    Emissive = 3,
    Occlusion = 4,
}
export const kTextureSlotCount = 5;

const kWrapOf = new Map<number, number>([[1000, 0], [1001, 1], [1002, 2]]);
const kNearestFilter = 1003;
const kLinearMipmapLinearFilter = 1008;
const kTypesWithMetalRoughness = new Set(['MeshStandardMaterial', 'MeshPhysicalMaterial']);

/** One slot's binding: the engine texture (0 for none) and the 12 words of its sampling block. */
export interface SlotBinding {
    texture: number;
    /** The UV transform as 8 floats, then wrap and filter. */
    sampling: { transform: number[]; wrap: number; filter: number };
}

/** The engine sampling of `texture`: its UV matrix as two rows, its wrap and its filter. */
export function samplingOf(texture: ThreeTexture, warn: (message: string) => void): SlotBinding['sampling'] {
    if (texture.matrixAutoUpdate) texture.updateMatrix();
    const e = texture.matrix.elements;
    const wrap = kWrapOf.get(texture.wrapS) ?? 0;
    if (texture.wrapT !== texture.wrapS) warn('a texture wraps differently along U and V; it uses its wrapS along both');
    const filter = texture.magFilter === kNearestFilter ? 0
        : readsMips(texture) && texture.minFilter === kLinearMipmapLinearFilter ? 2 : 1;
    return { transform: [e[0], e[3], e[6], 0, e[1], e[4], e[7], 0], wrap, filter };
}

/** The binding of every slot of an engine material for `material`, by TextureSlot; `unlit` has only a base color. */
export function slotBindingsOf(material: ThreeMaterial, unlit: boolean, textures: TextureCache,
    warn: (message: string) => void): SlotBinding[] {
    const none: SlotBinding = { texture: 0, sampling: { transform: [1, 0, 0, 0, 0, 1, 0, 0], wrap: 0, filter: 2 } };
    const bindings: SlotBinding[] = Array.from({ length: kTextureSlotCount }, () => none);
    const bind = (slot: TextureSlot, texture: ThreeTexture | null | undefined, handle: () => number) => {
        if (texture) bindings[slot] = { texture: handle(), sampling: samplingOf(texture, warn) };
    };

    const map = material.map ?? null;
    const alphaMap = material.alphaMap ?? null;
    if (alphaMap) bind(TextureSlot.BaseColor, map ?? alphaMap, () => textures.alphaMappedHandle(map, alphaMap));
    else bind(TextureSlot.BaseColor, map, () => textures.handle(map!, TextureUsage.Color));
    if (unlit) return bindings;

    const normalMap = material.normalMap ?? null;
    bind(TextureSlot.Normal, normalMap, () => textures.handle(normalMap!, TextureUsage.Normal));
    if (normalMap && (material.normalScale?.x !== 1 || material.normalScale?.y !== 1)) {
        warn('normalScale other than (1, 1) is not supported; the normal map draws at full strength');
    }

    if (kTypesWithMetalRoughness.has(material.type)) {
        const roughnessMap = material.roughnessMap ?? null;
        const metalnessMap = material.metalnessMap ?? null;
        if (roughnessMap && roughnessMap === metalnessMap) {
            bind(TextureSlot.MetallicRoughness, roughnessMap, () => textures.handle(roughnessMap, TextureUsage.Color, true));
        } else {
            bind(TextureSlot.MetallicRoughness, roughnessMap ?? metalnessMap,
                () => textures.metallicRoughnessHandle(roughnessMap, metalnessMap));
        }
    }

    const emissiveMap = material.emissiveMap ?? null;
    bind(TextureSlot.Emissive, emissiveMap, () => textures.handle(emissiveMap!, TextureUsage.Color));

    const aoMap = material.aoMap ?? null;
    bind(TextureSlot.Occlusion, aoMap, () => textures.handle(aoMap!, TextureUsage.Color, true));
    if (aoMap && aoMap.channel !== 0) warn('aoMap reads UV set 0; a second UV set is not supported');
    if (aoMap && material.aoMapIntensity !== undefined && material.aoMapIntensity !== 1) {
        warn('aoMapIntensity other than 1 is not supported; the occlusion map draws at full strength');
    }
    return bindings;
}

/** A comparable key of one slot's binding. */
export function bindingKey(binding: SlotBinding): string {
    const { transform, wrap, filter } = binding.sampling;
    return `${binding.texture}|${transform.join(',')}|${wrap}|${filter}`;
}
