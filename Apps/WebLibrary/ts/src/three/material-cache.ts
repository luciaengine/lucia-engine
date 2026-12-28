// three.js materials to engine materials: one engine material per three.js material. Values
// (colors, metalness, roughness, opacity, the physical lobes' values) go to the engine as an update;
// a change of the pipeline (shading, transparency, sides, vertex colors, depth and blend state) makes
// a new engine material. A slot's
// texture or sampling goes to the engine when it changes.

import type { Bridge } from '../bridge.js';
import type { CompatAuditor } from './compat-auditor.js';
import { bindingKey, kTextureSamplingBytes, kTextureSlotCount, slotBindingsOf, type SlotBinding } from './material-textures.js';
import { engineMaterialParamsOf, kMaterialParamsBytes, pipelineKeyOf, Shading, unsupportedPartsOf,
    writeMaterialParams, type EngineMaterialParams } from './material-params.js';
import type { RenderTargets } from './render-targets.js';
import { TextureCache } from './texture-cache.js';
import type { ThreeMaterial } from './three-types.js';

const kStandardTypes = new Set(['MeshStandardMaterial', 'MeshPhysicalMaterial', 'MeshLambertMaterial', 'MeshPhongMaterial',
    'MeshToonMaterial', 'MeshMatcapMaterial', 'MeshBasicMaterial', 'LineBasicMaterial', 'LineDashedMaterial',
    'PointsMaterial', 'SpriteMaterial']);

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
    stamp: number;
}

export class MaterialCache {
    private readonly m_Bridge: Bridge;
    private readonly m_Textures: TextureCache;
    private readonly m_Entries = new Map<ThreeMaterial, Entry>();
    private readonly m_Warned = new Set<string>();
    /** Engine materials no three.js material uses any more, released by releaseRetired. */
    private readonly m_Retired: number[] = [];
    private m_Auditor: CompatAuditor | null = null;

    constructor(bridge: Bridge, renderTargets: RenderTargets) {
        this.m_Bridge = bridge;
        this.m_Textures = new TextureCache(bridge, renderTargets);
    }

    setAuditor(auditor: CompatAuditor | null): void {
        this.m_Auditor = auditor;
    }

    /** The engine material of `material`, made, updated or made again as its values ask. */
    handle(material: ThreeMaterial, objectName = '', stamp?: number): number {
        const existing = this.m_Entries.get(material);
        if (stamp !== undefined && existing && existing.stamp === stamp) return existing.handle;
        this.warnUnsupported(material, objectName);
        const params = engineMaterialParamsOf(material);
        const shaderKey = pipelineKeyOf(params);
        const entry = existing;
        if (entry && entry.shaderKey === shaderKey) {
            if (!sameValues(entry.floats, params.floats)) {
                this.m_Bridge.check(this.m_Bridge.abi.ge_material_update(entry.handle, this.write(params)), 'LuciaRenderer.render');
                entry.floats = params.floats;
            }
            this.bindTextures(material, params, entry);
            if (stamp !== undefined) entry.stamp = stamp;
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
            entry.stamp = stamp ?? -1;
            this.bindTextures(material, params, entry);
        } else {
            const onDispose = () => this.release(material);
            material.addEventListener('dispose', onDispose);
            const created: Entry = { handle, shaderKey, floats: params.floats, slots: [], onDispose, stamp: stamp ?? -1 };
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
        const bindings = slotBindingsOf(material, params.shading === Shading.Unlit, this.m_Textures, (message) => this.warnOnce(message));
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
        writeMaterialParams(this.m_Bridge.abi.HEAPU8.buffer, pointer, params);
        return pointer;
    }

    private warnUnsupported(material: ThreeMaterial, objectName: string): void {
        const label = objectName || material.name || material.type;
        const isStandard = kStandardTypes.has(material.type);
        if (!isStandard) {
            const names = Object.entries(material.uniforms ?? {})
                .filter(([, uniform]) => (uniform.value as { isTexture?: boolean } | null)?.isTexture)
                .map(([name]) => name);
            if (!this.m_Entries.has(material)) {
                const missing = names.length ? `. Unmapped texture uniforms: ${names.join(', ')}` : '';
                this.warnOnce(`${material.type} draws as a MeshStandardMaterial of its color${missing}`);
            }
            if (this.m_Auditor) {
                this.m_Auditor.recordFinding({
                    code: 'LUCIA-THREE-MAT-FALLBACK',
                    stage: 'material-sync',
                    severity: 'warning',
                    objectName: label,
                    materialType: material.type,
                    message: `${material.type} is drawn as a MeshStandardMaterial approximation using its base color.`,
                    fix: 'Use MeshStandardMaterial or MeshPhysicalMaterial for native PBR parity.',
                });
                for (const uniformName of names) {
                    this.m_Auditor.recordFinding({
                        code: 'LUCIA-THREE-MAT-UNMAPPED-UNIFORM',
                        stage: 'material-sync',
                        severity: 'warning',
                        objectName: label,
                        materialType: material.type,
                        message: `Texture uniform "${uniformName}" is ignored by the fallback standard material.`,
                        fix: 'Bind standard PBR texture slots (map, normalMap, roughnessMap, metalnessMap, emissiveMap) or author a native Lucia shader.',
                    });
                }
            }
        }
        for (const part of unsupportedPartsOf(material)) {
            this.warnOnce(`${material.type}: ${part}`);
            if (this.m_Auditor) {
                this.m_Auditor.recordFinding({
                    code: 'LUCIA-THREE-MAT-UNSUPPORTED-PART',
                    stage: 'material-sync',
                    severity: 'warning',
                    objectName: label,
                    materialType: material.type,
                    message: `${material.type}: ${part}.`,
                    fix: 'Bake or remove the unsupported physical material property/map for exact cross-renderer parity.',
                });
            }
        }
    }
}
