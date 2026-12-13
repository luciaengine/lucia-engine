// LuciaNodeBuilder: a subclass of the page's three.js NodeBuilder that writes a node material as
// engine GLSL for the surface contract (Includes/surface_io.glsl), not as a whole three.js program.
// The fragment slots become one `EvaluateSurface`, a `positionNode` becomes a `ModifyVertex`
// vertex modifier, uniforms become `// @property` lanes read through `Props`, and textures become
// `// @texture` slots. three.js's own setup, analyze and generate stages run unchanged on the nodes.

import { builtinUniformsOf, fragmentAttributeOf, kBuiltinFragmentVaryings, vertexAttributeOf, type StageExpressions } from './node-builtins.js';
import { refusalOfNode, type NodeDiagnostic, type NodeKindFields } from './node-diagnostics.js';
import { kSurfaceTargetTypes, nodeSlotsOf, type NodeShading, type NodeSlots, type SlotFlow } from './node-slots.js';
import type { ThreeNodeObject, TslModule, TslNode } from './tsl-module.js';

/** The three.js release whose NodeBuilder internals the builder follows. */
export const kSupportedThreeRevision = '170';

/** A GLSL type that a `// @property` lane holds. */
export type LaneType = 'float' | 'vec2' | 'vec3' | 'vec4' | 'int' | 'bool';

/** A uniform node, as the lanes read it after NodeFrame updates. */
export interface LaneUniform {
    value: unknown;
}

/** One `// @property` of the program: a uniform, or one column of a matrix uniform. */
export interface NodeProperty {
    readonly name: string;
    readonly type: LaneType;
    readonly uniform: LaneUniform;
    /** The matrix column this property holds; -1 for a scalar or a vector. */
    readonly column: number;
}

/** One `// @texture` slot of the program. */
export interface NodeTexture {
    readonly name: string;
    readonly colorSpace: 'srgb' | 'linear';
    /** The texture node; its `value` is the three.js texture to bind. */
    readonly uniform: LaneUniform;
}

/** A node material as engine shader sources and the values that feed them. */
export interface NodeProgram {
    readonly shading: NodeShading;
    readonly surface: string;
    /** The vertex modifier for a `positionNode`; null when the material has none. */
    readonly vertexModifier: string | null;
    readonly properties: readonly NodeProperty[];
    readonly textures: readonly NodeTexture[];
    /** True when the surface can discard, so the engine material takes the Mask alpha mode. */
    readonly discards: boolean;
    /** The nodes that NodeFrame updates at each render before the lanes are read. */
    readonly updateNodes: readonly object[];
    readonly updateBeforeNodes: readonly object[];
}

export interface NodeMaterialBuild {
    /** Null when a diagnostic refuses the material. */
    readonly program: NodeProgram | null;
    readonly diagnostics: readonly NodeDiagnostic[];
}

/** The engine's texture slot window (ShaderComposer.cpp kTextureSlotWindow). */
const kMaxTextures = 8;
const kLaneTypes: Readonly<Record<string, { type: LaneType; columns: number }>> = {
    float: { type: 'float', columns: 0 }, int: { type: 'int', columns: 0 }, bool: { type: 'bool', columns: 0 },
    vec2: { type: 'vec2', columns: 0 }, vec3: { type: 'vec3', columns: 0 }, vec4: { type: 'vec4', columns: 0 },
    color: { type: 'vec3', columns: 0 }, mat3: { type: 'vec3', columns: 3 }, mat4: { type: 'vec4', columns: 4 },
};
const kGlslMethods: Readonly<Record<string, string>> = { atan2: 'atan', textureDimensions: 'textureSize', equals: 'equal' };
const kSupports: Readonly<Record<string, boolean>> = { swizzleAssign: true, storageBuffer: false };

/** What TSL nodes read from a renderer while they build: no MRT, no render target, no fast normal matrix. */
const kRendererStandIn = {
    nodes: { modelNormalViewMatrix: null },
    getRenderTarget: (): null => null,
    getMRT: (): null => null,
};

interface FlowData { code: string; result: string }
interface NodeUniformRecord { readonly name: string; readonly type: string; readonly node: TslNodeFields; readonly isNodeUniform: true }
interface NodeVaryingRecord { readonly name: string; readonly type: string; readonly needsInterpolation: boolean; readonly isNodeVarying: true }
interface TslNodeFields extends NodeKindFields, LaneUniform {
    readonly isTextureNode?: boolean;
    readonly name?: string;
    readonly node?: { getAttributeName?: () => string };
}
interface TextureValue {
    readonly colorSpace?: string;
    readonly isDepthTexture?: boolean;
    readonly isDataArrayTexture?: boolean;
    readonly isCompressedArrayTexture?: boolean;
}
interface FunctionLayout { readonly name: string; readonly type: string; readonly inputs: ReadonlyArray<{ name: string; type: string }> }

/** The NodeBuilder members the subclass reads and overrides. */
interface NodeBuilderBase {
    readonly material: unknown;
    readonly context: Record<string, unknown>;
    shaderStage: string | null;
    readonly flowNodes: Record<string, unknown[]>;
    readonly flowCode: Record<string, string>;
    readonly vars: Record<string, ReadonlyArray<{ name: string; type: string }> | undefined>;
    readonly updateNodes: object[];
    readonly updateBeforeNodes: object[];
    addNode(node: object): void;
    addFlow(stage: string, node: unknown): void;
    flowNode(node: unknown): FlowData;
    flowShaderNode(shaderNode: { layout: FunctionLayout }): FlowData & { vars: string };
    getFlowData(node: unknown): FlowData;
    setBuildStage(stage: string | null): void;
    setShaderStage(stage: string | null): void;
    getCodes(stage: string): string;
    getType(type: string): string;
    getVar(type: string, name: string): string;
    format(snippet: string, fromType: string, toType: string): string;
    getPropertyName(node: unknown, stage?: string): string;
    getUniformFromNode(node: TslNodeFields, type: string, stage: string, name: string | null): NodeUniformRecord;
    getVaryingFromNode(node: TslNodeFields, name: string | null, type: string): NodeVaryingRecord;
    buildUpdateNodes(): void;
}
type NodeBuilderConstructor = new (object: unknown, renderer: unknown, parser: unknown) => NodeBuilderBase;

/** Each line of three.js flow code, one tab per level, as engine code at `indent`. */
function reindent(code: string, indent: string): string {
    return code.split('\n').map((line) => line.trimEnd()).filter((line) => line.trim().length > 0)
        .map((line) => indent + line.replace(/^\t+/, (tabs) => '    '.repeat(tabs.length - 1)).trimStart()).join('\n');
}

function surfaceAssignment(flow: SlotFlow, value: string): string {
    switch (flow.target) {
        case 'baseColor': return `o.baseColor = ${value} * sIn.custom0.rgb;`;
        case 'normal': return `o.normalWS = normalize(GE_ThreeMirror(mat3(GE_ThreeCameraWorldMatrix) * ${value}));`;
        case 'alphaTest': return `if (o.opacity <= ${value})\n        discard;`;
        default: return `o.${flow.target} = ${value};`;
    }
}

function createBuilderClass(tsl: TslModule) {
    const Base = tsl.NodeBuilder as unknown as NodeBuilderConstructor;
    const builtinUniforms = builtinUniformsOf(tsl);

    return class LuciaNodeBuilder extends Base {
        readonly diagnostics: NodeDiagnostic[] = [];
        surface = '';
        vertexModifier: string | null = null;
        readonly properties: NodeProperty[] = [];
        readonly textures: NodeTexture[] = [];
        private readonly m_Slots: NodeSlots;
        /** The property or texture name of each uniform node. */
        private readonly m_LaneNames = new Map<object, string>();
        private m_LaneCount = 0;
        private readonly m_Builtins = new Map<object, StageExpressions>();
        private readonly m_StagesOf = new Map<string, Set<string>>();
        private readonly m_VertexHelpers = new Set<string>();
        private readonly m_FragmentVaryings = new Map<NodeVaryingRecord, string | null>();
        /** The varyings the vertex modifier assigns: locals of ModifyVertex. */
        private readonly m_VertexVaryings = new Set<NodeVaryingRecord>();
        /** Set while the fragment stage generates: vertex work done then only feeds fragment varyings. */
        private m_GeneratingFragment = false;
        private m_VertexFlowEnd = 0;

        constructor(object: ThreeNodeObject, slots: NodeSlots) {
            super(object, kRendererStandIn, new tsl.GLSLNodeParser());
            this.m_Slots = slots;
            this.context.setupNormal = () => slots.normalView;
        }

        build(): this {
            for (const flow of this.m_Slots.fragment) this.addFlow('fragment', flow.node);
            if (this.m_Slots.position) this.addFlow('vertex', this.m_Slots.position);
            for (const buildStage of ['setup', 'analyze', 'generate']) {
                this.setBuildStage(buildStage);
                for (const stage of ['vertex', 'fragment']) {
                    this.setShaderStage(stage);
                    this.m_GeneratingFragment = buildStage === 'generate' && stage === 'fragment';
                    if (this.m_GeneratingFragment) this.m_VertexFlowEnd = this.flowCode.vertex.length;
                    for (const node of this.flowNodes[stage]) {
                        if (buildStage === 'generate') this.flowNode(node);
                        else (node as { build(builder: unknown): void }).build(this);
                    }
                }
            }
            this.m_GeneratingFragment = false;
            this.setBuildStage(null);
            this.setShaderStage(null);
            this.buildCode();
            this.buildUpdateNodes();
            return this;
        }

        addNode(node: object): void {
            const refusal = refusalOfNode(node as NodeKindFields);
            if (refusal) this.diagnose(refusal);
            super.addNode(node);
        }

        getUniformFromNode(node: TslNodeFields, type: string, stage: string, name: string | null): NodeUniformRecord {
            const uniform = super.getUniformFromNode(node, type, stage, name);
            if (this.feedsOnlyFragment(stage)) return uniform;
            const raw = uniform.node;
            const builtin = builtinUniforms.get(raw);
            if (builtin) {
                if (builtin[stage as keyof StageExpressions] === null) {
                    this.refuse(`${stage} built-in`, 'the object\'s matrices are not available in the fragment stage until user varyings arrive (slice 8 E2)');
                }
                this.m_Builtins.set(raw, builtin);
            } else if (type === 'texture') {
                this.addTexture(raw, stage);
            } else {
                this.addLane(raw, type, stage);
            }
            return uniform;
        }

        getVaryingFromNode(node: TslNodeFields, name: string | null, type: string): NodeVaryingRecord {
            const varying = super.getVaryingFromNode(node, name, type);
            if (!this.m_FragmentVaryings.has(varying)) {
                const attributeName = node.node?.getAttributeName?.();
                const fragment = attributeName !== undefined ? fragmentAttributeOf(attributeName, varying.type)
                    : kBuiltinFragmentVaryings.get(varying.name) ?? null;
                this.m_FragmentVaryings.set(varying, fragment);
            }
            return varying;
        }

        getAttribute(name: string, type: string): { name: string; type: string } {
            const attribute = vertexAttributeOf(name);
            if (!attribute) {
                this.refuse(`attribute ${name}`, `the geometry attribute "${name}" is not supported in a node material yet`);
                return { name: 'vec4(0.0)', type };
            }
            if (attribute.helper && !this.feedsOnlyFragment('vertex')) this.m_VertexHelpers.add(attribute.helper);
            return { name: attribute.expression, type };
        }

        getPropertyName(node: unknown, stage: string = this.shaderStage ?? 'fragment'): string {
            const record = node as Partial<NodeUniformRecord & NodeVaryingRecord>;
            if (record.isNodeUniform && record.node) return this.uniformExpression(record as NodeUniformRecord, stage);
            if (record.isNodeVarying && stage === 'fragment') return this.fragmentVarying(record as NodeVaryingRecord);
            if (record.isNodeVarying && !this.feedsOnlyFragment(stage)) this.m_VertexVaryings.add(record as NodeVaryingRecord);
            return super.getPropertyName(node, stage);
        }

        getMethod(method: string): string {
            return kGlslMethods[method] ?? method;
        }

        isAvailable(name: string): boolean {
            return kSupports[name] ?? false;
        }

        getFrontFacing(): string {
            return 'gl_FrontFacing';
        }

        getFragCoord(): string {
            this.refuse('screen position', 'screen-space nodes (screenUV, screenCoordinate, viewportUV) wait for the gl_FragCoord shim (slice 8 E2)');
            return 'vec2(0.0)';
        }

        getVertexIndex(): string {
            return this.refuseIndex('vertexIndex');
        }

        getInstanceIndex(): string {
            return this.refuseIndex('instanceIndex');
        }

        getDrawIndex(): string {
            return this.refuseIndex('drawIndex');
        }

        generateTexture(_texture: unknown, property: string, uv: string, depth?: string): string {
            if (depth) this.refuse('array texture', 'array and depth texture layers are not supported');
            return `texture(${property}, ${uv})`;
        }

        generateTextureLevel(_texture: unknown, property: string, uv: string, level: string): string {
            return `textureLod(${property}, ${uv}, ${level})`;
        }

        generateTextureBias(_texture: unknown, property: string, uv: string, bias: string): string {
            return `texture(${property}, ${uv}, ${bias})`;
        }

        generateTextureGrad(_texture: unknown, property: string, uv: string, grad: [string, string]): string {
            return `textureGrad(${property}, ${uv}, ${grad[0]}, ${grad[1]})`;
        }

        generateTextureLoad(): string {
            this.refuse('textureLoad', 'texel loads (textureLoad) are not supported; sample with texture()');
            return 'vec4(0.0)';
        }

        generateTextureCompare(): string {
            this.refuse('depth compare', 'depth-compare textures are not supported');
            return '0.0';
        }

        buildFunctionCode(shaderNode: { layout: FunctionLayout }): string {
            const layout = shaderNode.layout;
            const flow = this.flowShaderNode(shaderNode);
            const parameters = layout.inputs.map((input) => `${this.getType(input.type)} ${input.name}`).join(', ');
            const vars = flow.vars.trim() ? `\n${reindent(flow.vars.replace(/; /g, ';\n'), '    ')}` : '';
            return `${this.getType(layout.type)} ${layout.name}(${parameters})\n{${vars}\n${reindent(flow.code, '    ')}\n    return ${flow.result};\n}`;
        }

        buildCode(): void {
            this.surface = this.buildSurface();
            this.vertexModifier = this.m_Slots.position ? this.buildVertexModifier() : null;
        }

        private buildSurface(): string {
            const lines = [...this.declarations('fragment'), ''];
            const codes = this.getCodes('fragment').trim();
            if (codes) lines.push(codes, '');
            lines.push('SurfaceOutput EvaluateSurface(SurfaceInput sIn)', '{', '    SurfaceOutput o = DefaultSurfaceOutput();');
            lines.push(...this.varDeclarations('fragment'));
            const flowCode = reindent(this.flowCode.fragment, '    ');
            if (flowCode) lines.push(flowCode);
            const flows = this.m_Slots.fragment;
            const done = new Set<unknown>();
            for (const flow of flows) {
                const data = this.getFlowData(flow.node);
                if (!done.has(flow.node)) {
                    const code = reindent(data.code, '    ');
                    if (code) lines.push(code);
                    done.add(flow.node);
                }
                const value = this.format(data.result, flow.node.getNodeType(this), kSurfaceTargetTypes[flow.target]);
                lines.push(`    ${surfaceAssignment(flow, value)}`);
            }
            lines.push('    return o;', '}', '');
            return lines.join('\n');
        }

        private buildVertexModifier(): string {
            const position = this.m_Slots.position as TslNode;
            const lines = [...this.declarations('vertex'), ''];
            for (const helper of this.m_VertexHelpers) lines.push(helper);
            const codes = this.getCodes('vertex').trim();
            if (codes) lines.push(codes, '');
            lines.push('vec3 ModifyVertex(vec3 position, InstanceData inst)', '{');
            lines.push(...this.varDeclarations('vertex'));
            const varyingLocals = [...this.m_VertexVaryings].map((varying) => `    ${this.getVar(varying.type, varying.name)};`);
            lines.push(...varyingLocals);
            const flowCode = reindent(this.flowCode.vertex.slice(0, this.m_VertexFlowEnd), '    ');
            if (flowCode) lines.push(flowCode);
            const data = this.getFlowData(position);
            const code = reindent(data.code, '    ');
            if (code) lines.push(code);
            lines.push(`    return GE_ThreeMirror(${this.format(data.result, position.getNodeType(this), 'vec3')});`, '}', '');
            return lines.join('\n');
        }

        /** The `// @property` and `// @texture` tags of the stage's file. */
        private declarations(stage: string): string[] {
            const tags: string[] = [];
            for (const property of this.properties) {
                if (this.m_StagesOf.get(property.name)?.has(stage)) tags.push(`// @property ${property.type} ${property.name} hidden`);
            }
            for (const texture of this.textures) {
                if (this.m_StagesOf.get(texture.name)?.has(stage)) tags.push(`// @texture ${texture.name} ${texture.colorSpace}`);
            }
            return tags;
        }

        private varDeclarations(stage: string): string[] {
            return (this.vars[stage] ?? []).map((variable) => `    ${this.getVar(variable.type, variable.name)};`);
        }

        private uniformExpression(uniform: NodeUniformRecord, stage: string): string {
            const builtin = this.m_Builtins.get(uniform.node);
            if (builtin) return builtin[stage as keyof StageExpressions] ?? 'vec4(0.0)';
            const name = this.m_LaneNames.get(uniform.node);
            if (name === undefined) return uniform.name;
            if (uniform.type === 'texture') return `GE_USER_TEXTURE(${name})`;
            const lane = kLaneTypes[uniform.type];
            if (!lane || lane.columns === 0) return `Props.${name}`;
            const columns = Array.from({ length: lane.columns }, (_, column) => `Props.${name}_c${column}`);
            return `${uniform.type}(${columns.join(', ')})`;
        }

        private fragmentVarying(varying: NodeVaryingRecord): string {
            const fragment = this.m_FragmentVaryings.get(varying);
            if (fragment) return fragment;
            this.refuse(`varying ${varying.name}`, `"${varying.name}" passes a value from the vertex stage to the fragment stage; ` +
                'that waits for user varyings (slice 8 E2)');
            return varying.name;
        }

        private addLane(node: TslNodeFields, type: string, stage: string): void {
            const lane = kLaneTypes[type];
            if (!lane) {
                this.refuse(`${type} uniform`, `${type} uniforms are not supported; use float, int, bool, vectors, Color or matrices`);
                return;
            }
            let name = this.m_LaneNames.get(node);
            if (name === undefined) {
                name = `tslU${this.m_LaneCount++}`;
                this.m_LaneNames.set(node, name);
                if (lane.columns === 0) {
                    this.properties.push({ name, type: lane.type, uniform: node, column: -1 });
                } else {
                    for (let column = 0; column < lane.columns; ++column) {
                        this.properties.push({ name: `${name}_c${column}`, type: lane.type, uniform: node, column });
                    }
                }
            }
            const names = lane.columns === 0 ? [name] : Array.from({ length: lane.columns }, (_, c) => `${name}_c${c}`);
            for (const each of names) this.stagesOf(each).add(stage);
        }

        private addTexture(node: TslNodeFields, stage: string): void {
            if (stage === 'vertex') {
                this.refuse('vertex texture', 'textures in the vertex stage are not supported yet');
                return;
            }
            const texture = node.value as TextureValue;
            if (texture.isDepthTexture || texture.isDataArrayTexture || texture.isCompressedArrayTexture) {
                this.refuse('texture kind', 'depth and array textures are not supported in a node material');
            }
            let name = this.m_LaneNames.get(node);
            if (name === undefined) {
                if (this.textures.length === kMaxTextures) {
                    this.refuse('textures', `a node material samples at most ${kMaxTextures} textures`);
                    return;
                }
                name = `tslT${this.textures.length}`;
                this.m_LaneNames.set(node, name);
                this.textures.push({ name, colorSpace: texture.colorSpace === tsl.SRGBColorSpace ? 'srgb' : 'linear', uniform: node });
            }
            this.stagesOf(name).add(stage);
        }

        private stagesOf(name: string): Set<string> {
            let stages = this.m_StagesOf.get(name);
            if (!stages) {
                stages = new Set();
                this.m_StagesOf.set(name, stages);
            }
            return stages;
        }

        /** True for vertex work that only computes a fragment varying: the fragment reads SurfaceInput. */
        private feedsOnlyFragment(stage: string): boolean {
            return stage === 'vertex' && this.m_GeneratingFragment;
        }

        private refuseIndex(name: string): string {
            this.refuse(name, `${name} is not supported: the engine batches draws with its own indices`);
            return '0u';
        }

        private refuse(feature: string, message: string): void {
            this.diagnose({ feature, refused: true, message });
        }

        private diagnose(diagnostic: NodeDiagnostic): void {
            if (!this.diagnostics.some((each) => each.feature === diagnostic.feature)) this.diagnostics.push(diagnostic);
        }
    };
}

const s_BuilderClasses = new WeakMap<TslModule, ReturnType<typeof createBuilderClass>>();

/**
 * Builds a node material as engine shader sources. `tsl` is the page's `three/webgpu` module: the
 * one whose classes made the material and its nodes.
 */
export function buildNodeMaterial(tsl: TslModule, object: ThreeNodeObject): NodeMaterialBuild {
    const material = object.material;
    if (!(material instanceof tsl.NodeMaterial)) {
        return { program: null, diagnostics: [{ feature: 'three module', refused: true,
            message: `${material.type} comes from another copy of three.js than the one the renderer uses; pass the page's module with renderer.lucia.useThree(THREE)` }] };
    }
    const diagnostics: NodeDiagnostic[] = [];
    if (tsl.REVISION !== kSupportedThreeRevision) {
        diagnostics.push({ feature: 'three revision', refused: false,
            message: `node materials follow three.js r${kSupportedThreeRevision}; this page uses r${tsl.REVISION}, so some nodes may not build` });
    }
    const slots = nodeSlotsOf(tsl, object);
    diagnostics.push(...slots.diagnostics);
    if (diagnostics.some((each) => each.refused)) return { program: null, diagnostics };

    let BuilderClass = s_BuilderClasses.get(tsl);
    if (!BuilderClass) {
        BuilderClass = createBuilderClass(tsl);
        s_BuilderClasses.set(tsl, BuilderClass);
    }
    const builder = new BuilderClass(object, slots);
    try {
        builder.build();
    } catch (error) {
        builder.diagnostics.push({ feature: 'build', refused: true, message: `the node graph does not build: ${(error as Error).message}` });
    }
    diagnostics.push(...builder.diagnostics);
    if (diagnostics.some((each) => each.refused)) return { program: null, diagnostics };
    return {
        program: {
            shading: slots.shading, surface: builder.surface, vertexModifier: builder.vertexModifier,
            properties: builder.properties, textures: builder.textures,
            discards: slots.fragment.some((flow) => flow.target === 'alphaTest'),
            updateNodes: builder.updateNodes, updateBeforeNodes: builder.updateBeforeNodes,
        },
        diagnostics,
    };
}
