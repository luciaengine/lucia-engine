// Slot mapping: which TSL node feeds which SurfaceOutput field (Includes/surface_io.glsl), and
// which slots the engine refuses. three.js's own NodeMaterial.setup builds a whole lit program; the
// bridge keeps only what the material computes and lets the engine light it. A null slot takes the
// node three.js uses for it (materialColor, materialRoughness...), so material parameters and maps
// keep working on a node material.

import type { NodeDiagnostic } from './node-diagnostics.js';
import type { ThreeNodeMaterial, ThreeNodeObject, TslModule, TslNode } from './tsl-module.js';

/** How the engine shades the material: the engine material shape the bridge picks. */
export type NodeShading = 'unlit' | 'standard' | 'layered' | 'transmissive';

/**
 * A surface write. `field` is the SurfaceOutput member; `normal` takes a three.js view-space normal,
 * `alphaTest` discards the fragment at or under the cutoff, and `baseColor` takes the instance color.
 */
export type SurfaceTarget =
    | 'baseColor' | 'opacity' | 'alphaTest' | 'metallic' | 'roughness' | 'emissive' | 'normal' | 'ao'
    | 'clearCoat' | 'clearCoatRoughness' | 'sheenColor' | 'sheenRoughness'
    | 'thinFilmWeight' | 'thinFilmIor' | 'thinFilmThickness'
    | 'specularWeight' | 'specularColor' | 'specularIor'
    | 'transmissionWeight' | 'refractionDistance' | 'attenuationDistance' | 'attenuationColor'
    | 'anisotropy' | 'anisotropyRotation';

/** The GLSL type of each target's value. */
export const kSurfaceTargetTypes: Readonly<Record<SurfaceTarget, 'float' | 'vec3'>> = {
    baseColor: 'vec3', opacity: 'float', alphaTest: 'float', metallic: 'float', roughness: 'float',
    emissive: 'vec3', normal: 'vec3', ao: 'float', clearCoat: 'float', clearCoatRoughness: 'float',
    sheenColor: 'vec3', sheenRoughness: 'float', thinFilmWeight: 'float', thinFilmIor: 'float',
    thinFilmThickness: 'float', specularWeight: 'float', specularColor: 'vec3', specularIor: 'float',
    transmissionWeight: 'float', refractionDistance: 'float', attenuationDistance: 'float',
    attenuationColor: 'vec3', anisotropy: 'float', anisotropyRotation: 'float',
};

export interface SlotFlow {
    readonly target: SurfaceTarget;
    readonly node: TslNode;
}

export interface NodeSlots {
    readonly shading: NodeShading;
    /** Surface writes, in the order the surface makes them. */
    readonly fragment: readonly SlotFlow[];
    /** The three.js `positionNode`: the object-space position the vertex modifier returns. */
    readonly position: TslNode | null;
    /** The view-space normal that `transformedNormalView` reads. */
    readonly normalView: TslNode;
    readonly diagnostics: readonly NodeDiagnostic[];
}

/** Slots the engine refuses: the material draws nothing. Each message states what to do instead. */
const kRefusedSlots: ReadonlyArray<readonly [string, string]> = [
    ['outputNode', 'the engine\'s tone mapper and output stage always run; compute the color in colorNode or fragmentNode'],
    ['mrtNode', 'a material writes one color; multiple render targets are not supported'],
    ['backdropNode', 'screen-space backdrops are not supported; use MeshPhysicalNodeMaterial transmission'],
    ['backdropAlphaNode', 'screen-space backdrops are not supported; use MeshPhysicalNodeMaterial transmission'],
    ['lightsNode', 'the engine lights every surface with the scene\'s lights; remove lightsNode'],
    ['envNode', 'the engine has one environment per scene; set scene.environment'],
    ['depthNode', 'a material cannot write its own depth'],
    ['shadowNode', 'the engine draws its own shadows'],
    ['shadowPositionNode', 'the engine draws its own shadows'],
    ['geometryNode', 'geometry nodes run compute work, which is not supported'],
    ['vertexNode', 'a clip-space vertexNode waits for the page vertex program (slice 8 E2); use positionNode'],
];

/** Slots the engine ignores: the material draws without them. */
const kIgnoredSlots: ReadonlyArray<readonly [string, string]> = [
    ['clearcoatNormalNode', 'the clear coat uses the base normal'],
    ['dispersionNode', 'transmission does not split colors'],
];

const kLitTypes = new Set(['MeshStandardNodeMaterial', 'MeshPhysicalNodeMaterial']);
const kUnlitTypes = new Set(['NodeMaterial', 'MeshBasicNodeMaterial']);

function slot(material: ThreeNodeMaterial, name: string): TslNode | null {
    const value = material[name];
    return value ? (value as TslNode) : null;
}

function shadingOf(material: ThreeNodeMaterial): NodeShading {
    if (slot(material, 'fragmentNode') || kUnlitTypes.has(material.type)) return 'unlit';
    if (material.useTransmission) return 'transmissive';
    const layered = material.useClearcoat || material.useSheen || material.useIridescence || material.useAnisotropy;
    return layered ? 'layered' : 'standard';
}

/** The diffuse color as three.js's setupDiffuseColor makes it, without the instance color. */
function diffuseColorOf(tsl: TslModule, object: ThreeNodeObject): TslNode {
    const { material, geometry } = object;
    const colorNode = slot(material, 'colorNode');
    let color = colorNode ? tsl.vec4(colorNode) : tsl.materialColor;
    if (material.vertexColors && geometry.hasAttribute('color')) {
        color = tsl.vec4(color.xyz.mul(tsl.attribute('color', 'vec3')), color.a);
    }
    return color;
}

function opacityOf(tsl: TslModule, material: ThreeNodeMaterial, diffuse: TslNode): TslNode {
    const opacityNode = slot(material, 'opacityNode');
    return diffuse.a.mul(opacityNode ? tsl.float(opacityNode) : tsl.materialOpacity);
}

function alphaTestOf(tsl: TslModule, material: ThreeNodeMaterial): TslNode | null {
    const alphaTestNode = slot(material, 'alphaTestNode');
    if (alphaTestNode) return tsl.float(alphaTestNode);
    return material.alphaTest > 0 ? tsl.materialAlphaTest : null;
}

function standardFlows(tsl: TslModule, material: ThreeNodeMaterial, flows: SlotFlow[]): void {
    const either = (name: string, fallback: TslNode) => slot(material, name) ?? fallback;
    flows.push({ target: 'metallic', node: tsl.float(either('metalnessNode', tsl.materialMetalness)) });
    flows.push({ target: 'roughness', node: tsl.float(either('roughnessNode', tsl.materialRoughness)) });
    const emissive = slot(material, 'emissiveNode');
    if (emissive || material.emissive?.isColor) flows.push({ target: 'emissive', node: tsl.vec3(emissive ?? tsl.materialEmissive) });
    const ao = slot(material, 'aoNode');
    if (ao || material.aoMap) flows.push({ target: 'ao', node: tsl.float(ao ?? tsl.materialAOMap) });
}

function physicalFlows(tsl: TslModule, material: ThreeNodeMaterial, flows: SlotFlow[]): void {
    const either = (name: string, fallback: TslNode) => slot(material, name) ?? fallback;
    const add = (target: SurfaceTarget, name: string, fallback: TslNode) => {
        const node = either(name, fallback);
        flows.push({ target, node: kSurfaceTargetTypes[target] === 'vec3' ? tsl.vec3(node) : tsl.float(node) });
    };
    add('specularIor', 'iorNode', tsl.materialIOR);
    add('specularWeight', 'specularIntensityNode', tsl.materialSpecularIntensity);
    add('specularColor', 'specularColorNode', tsl.materialSpecularColor);
    if (material.useClearcoat) {
        add('clearCoat', 'clearcoatNode', tsl.materialClearcoat);
        add('clearCoatRoughness', 'clearcoatRoughnessNode', tsl.materialClearcoatRoughness);
    }
    if (material.useSheen) {
        add('sheenColor', 'sheenNode', tsl.materialSheen);
        add('sheenRoughness', 'sheenRoughnessNode', tsl.materialSheenRoughness);
    }
    if (material.useIridescence) {
        add('thinFilmWeight', 'iridescenceNode', tsl.materialIridescence);
        add('thinFilmIor', 'iridescenceIORNode', tsl.materialIridescenceIOR);
        add('thinFilmThickness', 'iridescenceThicknessNode', tsl.materialIridescenceThickness);
    }
    if (material.useAnisotropy) {
        // three.js packs the strength and the direction into one vec2.
        const vector = tsl.vec2(either('anisotropyNode', tsl.materialAnisotropy));
        flows.push({ target: 'anisotropy', node: vector.length() });
        flows.push({ target: 'anisotropyRotation', node: tsl.atan2(vector.y, vector.x) });
    }
    if (material.useTransmission) {
        add('transmissionWeight', 'transmissionNode', tsl.materialTransmission);
        add('refractionDistance', 'thicknessNode', tsl.materialThickness);
        add('attenuationDistance', 'attenuationDistanceNode', tsl.materialAttenuationDistance);
        add('attenuationColor', 'attenuationColorNode', tsl.materialAttenuationColor);
    }
}

function diagnosticsOf(material: ThreeNodeMaterial): NodeDiagnostic[] {
    const diagnostics: NodeDiagnostic[] = [];
    if (!kLitTypes.has(material.type) && !kUnlitTypes.has(material.type)) {
        diagnostics.push({ feature: material.type, refused: true,
            message: `${material.type} is not supported; use MeshStandardNodeMaterial, MeshPhysicalNodeMaterial or MeshBasicNodeMaterial` });
    }
    for (const [name, message] of kRefusedSlots) {
        if (slot(material, name)) diagnostics.push({ feature: name, refused: true, message: `${name}: ${message}` });
    }
    for (const [name, message] of kIgnoredSlots) {
        if (slot(material, name)) diagnostics.push({ feature: name, refused: false, message: `${name} is ignored: ${message}` });
    }
    return diagnostics;
}

/** The surface writes and the vertex position of a node material, and the slots the engine refuses. */
export function nodeSlotsOf(tsl: TslModule, object: ThreeNodeObject): NodeSlots {
    const { material } = object;
    const shading = shadingOf(material);
    const flows: SlotFlow[] = [];
    const fragmentNode = slot(material, 'fragmentNode');
    const normalNode = slot(material, 'normalNode');
    const normalView = normalNode ? tsl.vec3(normalNode) : tsl.materialNormal;
    if (fragmentNode) {
        const color = tsl.vec4(fragmentNode);
        flows.push({ target: 'baseColor', node: color.rgb }, { target: 'opacity', node: color.a });
    } else {
        const diffuse = diffuseColorOf(tsl, object);
        flows.push({ target: 'baseColor', node: diffuse.rgb }, { target: 'opacity', node: opacityOf(tsl, material, diffuse) });
        const alphaTest = alphaTestOf(tsl, material);
        if (alphaTest) flows.push({ target: 'alphaTest', node: alphaTest });
        if (shading !== 'unlit') {
            if (normalNode || material.normalMap || material.bumpMap) flows.push({ target: 'normal', node: normalView });
            standardFlows(tsl, material, flows);
            if (material.type === 'MeshPhysicalNodeMaterial') physicalFlows(tsl, material, flows);
        }
    }
    return { shading, fragment: flows, position: slot(material, 'positionNode'), normalView, diagnostics: diagnosticsOf(material) };
}
