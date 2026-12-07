// three.js materials to engine materials: one engine material per three.js material. Values
// (colors, metalness, roughness, opacity) go to the engine as an update; a change of what the
// shader is (shading, transparency, sides, vertex colors) makes a new engine material. A slot's
// texture or sampling goes to the engine when it changes.

import type { Bridge } from '../bridge.js';
import { roughnessFromShininess } from './convert.js';
import { bindingKey, kTextureSamplingBytes, kTextureSlotCount, slotBindingsOf, type SlotBinding } from './material-textures.js';
import { TextureCache } from './texture-cache.js';
import { kThreeDoubleSide, type ThreeMaterial } from './three-types.js';

/** Bytes of the parameter block ge_material_create reads (PageMaterialParams, PageRenderResources.h). */
export const kMaterialParamsBytes = 64;

const kShadingStandard = 0;
const kShadingUnlit = 1;
const kAlphaOpaque = 0;
const kAlphaMask = 1;
const kAlphaBlend = 2;

/** A material's engine values: 10 floats, then shading, alpha mode, sides and vertex-color use. */
export interface EngineMaterialParams {
    floats: Float32Array;
    shading: number;
    alphaMode: number;
    doubleSided: number;
    vertexColors: number;
}

const kStandardTypes = new Set(['MeshStandardMaterial', 'MeshPhysicalMaterial', 'MeshLambertMaterial', 'MeshPhongMaterial',
    'MeshToonMaterial', 'MeshMatcapMaterial']);
const kUnlitTypes = new Set(['MeshBasicMaterial']);

/** The engine values of a three.js material. Colors are three.js working-space linear values. */
export function engineMaterialParamsOf(material: ThreeMaterial): EngineMaterialParams {
    const unlit = kUnlitTypes.has(material.type);
    const color = material.color ?? { r: 1, g: 1, b: 1 };
    const emissive = material.emissive ?? { r: 0, g: 0, b: 0 };
    const emissiveIntensity = material.emissiveIntensity ?? 1;
    let metallic = material.metalness ?? 0;
    let roughness = material.roughness ?? 1;
    if (material.type === 'MeshPhongMaterial') roughness = roughnessFromShininess(material.shininess ?? 30);
    if (material.type !== 'MeshStandardMaterial' && material.type !== 'MeshPhysicalMaterial') metallic = 0;
    const floats = new Float32Array([
        color.r, color.g, color.b, material.opacity,
        emissive.r * emissiveIntensity, emissive.g * emissiveIntensity, emissive.b * emissiveIntensity,
        metallic, roughness, material.alphaTest,
    ]);
    return {
        floats,
        shading: unlit ? kShadingUnlit : kShadingStandard,
        alphaMode: material.transparent ? kAlphaBlend : material.alphaTest > 0 ? kAlphaMask : kAlphaOpaque,
        doubleSided: material.side === kThreeDoubleSide ? 1 : 0,
        vertexColors: material.vertexColors ? 1 : 0,
    };
}

function shaderKeyOf(params: EngineMaterialParams): string {
    return `${params.shading}/${params.alphaMode}/${params.doubleSided}/${params.vertexColors}`;
}

function sameValues(a: Float32Array, b: Float32Array): boolean {
    for (let i = 0; i < a.length; ++i) if (a[i] !== b[i]) return false;
    return true;
}

interface Entry {
    handle: number;
    shaderKey: string;
    floats: Float32Array;
    /** The binding key each slot of the engine material holds, by TextureSlot. */
    slots: string[];
    onDispose: () => void;
}

export class MaterialCache {
    private readonly m_Bridge: Bridge;
    private readonly m_Textures: TextureCache;
    private readonly m_Entries = new Map<ThreeMaterial, Entry>();
    private readonly m_Warned = new Set<string>();
    /** Engine materials no three.js material uses any more, released by releaseRetired. */
    private readonly m_Retired: number[] = [];

    constructor(bridge: Bridge) {
        this.m_Bridge = bridge;
        this.m_Textures = new TextureCache(bridge);
    }

    /** The engine material of `material`, made, updated or made again as its values ask. */
    handle(material: ThreeMaterial): number {
        this.warnUnsupported(material);
        const params = engineMaterialParamsOf(material);
        const shaderKey = shaderKeyOf(params);
        const entry = this.m_Entries.get(material);
        if (entry && entry.shaderKey === shaderKey) {
            if (!sameValues(entry.floats, params.floats)) {
                this.m_Bridge.check(this.m_Bridge.abi.ge_material_update(entry.handle, this.write(params)), 'LuciaRenderer.render');
                entry.floats = params.floats;
            }
            this.bindTextures(material, params, entry);
            return entry.handle;
        }
        const handle = this.m_Bridge.abi.ge_material_create(this.write(params));
        if (handle === 0) throw this.m_Bridge.failure('LuciaRenderer.render');
        if (entry) {
            // Objects bound to the old material take the new one in the same render, before it goes.
            this.m_Retired.push(entry.handle);
            entry.handle = handle;
            entry.shaderKey = shaderKey;
            entry.floats = params.floats;
            entry.slots = [];
            this.bindTextures(material, params, entry);
        } else {
            const onDispose = () => this.release(material);
            material.addEventListener('dispose', onDispose);
            const created: Entry = { handle, shaderKey, floats: params.floats, slots: [], onDispose };
            this.m_Entries.set(material, created);
            this.bindTextures(material, params, created);
        }
        return handle;
    }

    /** Releases the engine materials replaced during this render; call once every object is bound again. */
    releaseRetired(): void {
        for (const handle of this.m_Retired.splice(0)) {
            this.m_Bridge.check(this.m_Bridge.abi.ge_material_destroy(handle), 'LuciaRenderer.render');
        }
    }

    release(material: ThreeMaterial): void {
        const entry = this.m_Entries.get(material);
        if (!entry) return;
        material.removeEventListener('dispose', entry.onDispose);
        this.m_Entries.delete(material);
        this.m_Retired.push(entry.handle);
    }

    /** Forgets every material without releasing it: the engine is gone. */
    clear(): void {
        for (const [material, entry] of this.m_Entries) material.removeEventListener('dispose', entry.onDispose);
        this.m_Entries.clear();
        this.m_Retired.length = 0;
        this.m_Textures.clear();
    }

    /** Sends each slot whose texture or sampling changed since the engine material last took it. */
    private bindTextures(material: ThreeMaterial, params: EngineMaterialParams, entry: Entry): void {
        const bindings = slotBindingsOf(material, params.shading === kShadingUnlit, this.m_Textures, (message) => this.warnOnce(message));
        for (let slot = 0; slot < kTextureSlotCount; ++slot) {
            const key = bindingKey(bindings[slot]);
            if (entry.slots[slot] === key || (entry.slots[slot] === undefined && bindings[slot].texture === 0)) continue;
            this.m_Bridge.check(this.m_Bridge.abi.ge_material_set_texture(entry.handle, slot, bindings[slot].texture,
                this.writeSampling(bindings[slot])), 'LuciaRenderer.render');
            entry.slots[slot] = key;
        }
    }

    private writeSampling(binding: SlotBinding): number {
        const pointer = this.m_Bridge.scratch(kTextureSamplingBytes);
        const buffer = this.m_Bridge.abi.HEAPU8.buffer;
        new Float32Array(buffer, pointer, 8).set(binding.sampling.transform);
        new Uint32Array(buffer, pointer + 32, 4).set([binding.sampling.wrap, binding.sampling.filter, 0, 0]);
        return pointer;
    }

    private warnOnce(message: string): void {
        if (this.m_Warned.has(message)) return;
        this.m_Warned.add(message);
        console.warn(`LuciaRenderer: ${message}.`);
    }

    private write(params: EngineMaterialParams): number {
        const pointer = this.m_Bridge.scratch(kMaterialParamsBytes);
        const buffer = this.m_Bridge.abi.HEAPU8.buffer;
        new Float32Array(buffer, pointer, 10).set(params.floats);
        new Uint32Array(buffer, pointer + 40, 6).set([params.shading, params.alphaMode, params.doubleSided, params.vertexColors, 0, 0]);
        return pointer;
    }

    private warnUnsupported(material: ThreeMaterial): void {
        if (kStandardTypes.has(material.type) || kUnlitTypes.has(material.type)) return;
        this.warnOnce(`${material.type} is not supported yet; it draws as a MeshStandardMaterial of its color`);
    }
}
