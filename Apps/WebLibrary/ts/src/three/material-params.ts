// A three.js material's engine parameter block (PageMaterialParams, PageRenderResources.h): its
// values, and the fields that choose its pipeline (shading, alpha mode, sides, vertex colors, depth
// and blend state).

import { roughnessFromShininess } from './convert.js';
import { kThreeDoubleSide, type ThreeMaterial } from './three-types.js';

/** Bytes of the parameter block ge_material_create reads. */
export const kMaterialParamsBytes = 160;

/** Engine shadings, as PageShading numbers them. */
export enum Shading {
    Standard = 0,
    Unlit = 1,
    Layered = 2,
    Transmissive = 3,
}

const kAlphaOpaque = 0;
const kAlphaMask = 1;
const kAlphaBlend = 2;

/** Engine MaterialBlendFactor of each three.js blend factor, from ZeroFactor (200) on. */
const kEngineBlendFactors = [0, 1, 2, 3, 6, 7, 8, 9, 4, 5, 14, 10, 11, 12, 13];
const kThreeZeroFactor = 200;
const kThreeAddEquation = 100;
/** The engine blend block (color src, dst, operation, then alpha) of each three.js blending preset. */
const kBlendPresets = new Map<number, number[]>([
    [1, [6, 7, 0, 1, 7, 0]], // NormalBlending
    [2, [6, 1, 0, 6, 1, 0]], // AdditiveBlending
    [3, [0, 3, 0, 0, 1, 0]], // SubtractiveBlending
    [4, [0, 2, 0, 0, 2, 0]], // MultiplyBlending
]);
const kNoBlending = 0;
const kNormalBlending = 1;
const kCustomBlending = 5;

const kUnlitTypes = new Set(['MeshBasicMaterial', 'LineBasicMaterial', 'LineDashedMaterial', 'PointsMaterial', 'SpriteMaterial']);
const kMetalRoughnessTypes = new Set(['MeshStandardMaterial', 'MeshPhysicalMaterial']);
const kPhysicalType = 'MeshPhysicalMaterial';
/** Physical maps the engine has no slot for. */
const kUnsupportedMaps = ['clearcoatMap', 'clearcoatRoughnessMap', 'clearcoatNormalMap', 'sheenColorMap',
    'sheenRoughnessMap', 'iridescenceMap', 'iridescenceThicknessMap', 'anisotropyMap', 'transmissionMap',
    'thicknessMap', 'specularIntensityMap', 'specularColorMap'] as const;
const kLessEqualDepth = 3;
const kFirstConstantFactor = 211;

/** Floats before the pipeline fields, and the offset of the floats after the blend block. */
const kLeadingFloats = 10;
const kTrailingFloatsOffset = 72;

/** A material's engine parameters. */
export interface EngineMaterialParams {
    /** The 10 leading floats, then the 22 after the blend block. */
    floats: Float32Array;
    shading: Shading;
    alphaMode: number;
    doubleSided: number;
    vertexColors: number;
    depthWrite: number;
    depthTest: number;
    /** Color src, dst and operation, then alpha src, dst and operation: MaterialBlendFactor and MaterialBlendOp. */
    blend: number[];
}

/** The shading three.js compiles `material` with: its physical lobes turn on when their weight is above 0. */
function shadingOf(material: ThreeMaterial): Shading {
    if (kUnlitTypes.has(material.type)) return Shading.Unlit;
    if (material.type !== kPhysicalType) return Shading.Standard;
    if ((material.transmission ?? 0) > 0) return Shading.Transmissive;
    const layered = [material.clearcoat, material.sheen, material.iridescence, material.anisotropy];
    return layered.some((weight) => (weight ?? 0) > 0) ? Shading.Layered : Shading.Standard;
}

/** The engine blend block of `material`, as three.js sets the blend state. */
function blendOf(material: ThreeMaterial): number[] {
    const preset = kBlendPresets.get(material.blending);
    if (preset) return preset;
    const factor = (value: number) => kEngineBlendFactors[value - kThreeZeroFactor];
    const operation = (value: number) => value - kThreeAddEquation;
    return [
        factor(material.blendSrc), factor(material.blendDst), operation(material.blendEquation),
        factor(material.blendSrcAlpha ?? material.blendSrc), factor(material.blendDstAlpha ?? material.blendDst),
        operation(material.blendEquationAlpha ?? material.blendEquation),
    ];
}

/** The alpha mode three.js draws `material` with: it blends unless it is opaque with normal blending. */
function alphaModeOf(material: ThreeMaterial): number {
    const blends = material.blending !== kNoBlending &&
        (material.transparent || material.blending !== kNormalBlending);
    if (blends) return kAlphaBlend;
    return material.alphaTest > 0 ? kAlphaMask : kAlphaOpaque;
}

/** The engine parameters of a three.js material. Colors are three.js working-space linear values. */
export function engineMaterialParamsOf(material: ThreeMaterial): EngineMaterialParams {
    const color = material.color ?? { r: 1, g: 1, b: 1 };
    const emissive = material.emissive ?? { r: 0, g: 0, b: 0 };
    const emissiveIntensity = material.emissiveIntensity ?? 1;
    const metallic = kMetalRoughnessTypes.has(material.type) ? material.metalness ?? 0 : 0;
    const roughness = material.type === 'MeshPhongMaterial'
        ? roughnessFromShininess(material.shininess ?? 30) : material.roughness ?? 1;
    const physical = material.type === kPhysicalType;
    const specular = physical ? material.specularColor ?? { r: 1, g: 1, b: 1 } : { r: 1, g: 1, b: 1 };
    const sheen = (material.sheen ?? 0) > 0 ? material.sheenColor ?? { r: 0, g: 0, b: 0 } : { r: 0, g: 0, b: 0 };
    const sheenWeight = material.sheen ?? 0;
    const attenuation = material.attenuationColor ?? { r: 1, g: 1, b: 1 };
    const attenuationDistance = material.attenuationDistance ?? Infinity;
    const floats = new Float32Array([
        color.r, color.g, color.b, material.opacity,
        emissive.r * emissiveIntensity, emissive.g * emissiveIntensity, emissive.b * emissiveIntensity,
        metallic, roughness, material.alphaTest,
        physical ? material.ior ?? 1.5 : 1.5, physical ? material.specularIntensity ?? 1 : 1,
        specular.r, specular.g, specular.b,
        material.clearcoat ?? 0, material.clearcoatRoughness ?? 0,
        sheen.r * sheenWeight, sheen.g * sheenWeight, sheen.b * sheenWeight, material.sheenRoughness ?? 1,
        material.iridescence ?? 0, material.iridescenceIOR ?? 1.3, material.iridescenceThicknessRange?.[1] ?? 400,
        material.anisotropy ?? 0, material.anisotropyRotation ?? 0,
        material.transmission ?? 0, material.thickness ?? 0,
        attenuation.r, attenuation.g, attenuation.b, Number.isFinite(attenuationDistance) ? attenuationDistance : 0,
    ]);
    const alphaMode = alphaModeOf(material);
    return {
        floats,
        shading: shadingOf(material),
        alphaMode,
        doubleSided: material.side === kThreeDoubleSide ? 1 : 0,
        vertexColors: material.vertexColors ? 1 : 0,
        depthWrite: material.depthWrite ? 1 : 0,
        depthTest: material.depthTest ? 1 : 0,
        blend: alphaMode === kAlphaBlend ? blendOf(material) : kBlendPresets.get(kNormalBlending)!,
    };
}

/** A comparable key of the fields that choose the engine material's pipeline. */
export function pipelineKeyOf(params: EngineMaterialParams): string {
    return [params.shading, params.alphaMode, params.doubleSided, params.vertexColors, params.depthWrite,
        params.depthTest, ...params.blend].join('/');
}

/** Writes `params` as the ABI's block at `pointer` of `buffer`. */
export function writeMaterialParams(buffer: ArrayBufferLike, pointer: number, params: EngineMaterialParams): void {
    new Float32Array(buffer, pointer, kLeadingFloats).set(params.floats.subarray(0, kLeadingFloats));
    new Uint32Array(buffer, pointer + 40, 6).set([params.shading, params.alphaMode, params.doubleSided,
        params.vertexColors, params.depthWrite, params.depthTest]);
    new Uint8Array(buffer, pointer + 64, 8).set([...params.blend, 0, 0]);
    new Float32Array(buffer, pointer + kTrailingFloatsOffset, params.floats.length - kLeadingFloats)
        .set(params.floats.subarray(kLeadingFloats));
}

/** The reasons `material` draws differently from three.js, each a sentence fragment. */
export function unsupportedPartsOf(material: ThreeMaterial): string[] {
    const parts: string[] = [];
    for (const map of kUnsupportedMaps) {
        if (material[map]) parts.push(`${map} is not supported; the material uses its scalar value`);
    }
    if ((material.dispersion ?? 0) > 0) parts.push('dispersion is not supported; transmission does not split colors');
    if (material.blending === kCustomBlending && material.premultipliedAlpha) {
        parts.push('custom blending with premultipliedAlpha is not supported; the engine blends straight alpha');
    }
    if (material.blending === kCustomBlending && [material.blendSrc, material.blendDst, material.blendSrcAlpha,
        material.blendDstAlpha].some((factor) => factor !== null && factor !== undefined && factor >= kFirstConstantFactor)) {
        parts.push('constant blend factors are not supported; blendColor and blendAlpha are 0');
    }
    if (material.depthFunc !== undefined && material.depthFunc !== kLessEqualDepth) {
        parts.push('depthFunc other than LessEqualDepth is not supported; the material tests nearer-or-equal');
    }
    return parts;
}
