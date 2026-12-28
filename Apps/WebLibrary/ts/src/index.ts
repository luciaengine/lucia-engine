// The package entry: what `import { ... } from '@lucia/web'` resolves to. Its shape is
// lucia.d.ts; test/types/conformance.ts holds this module to it.

export { Engine } from './engine.js';
export { OrbitControlsImpl as OrbitControls } from './orbit-controls.js';
export { LuciaError } from './errors.js';
export { Vector3 } from './vector3.js';
export { Transform, Light, LocalBounds, MeshRenderer, Camera, SkyEnvironment, DDGIVolume } from './components.js';
export { LuciaRenderer } from './three/lucia-renderer.js';
export { CompatAuditor, type CompatAuditReport, type CompatDrawPath, type CompatFinding, type CompatFindingInput,
    type CompatFrameDrift, type CompatObjectSummary, type CompatSeverity } from './three/compat-auditor.js';
export { ClusterLodStream } from './three/cluster-stream.js';
export {
    SdfBrushMode,
    SdfOpcode,
    SdfSceneBuilder,
    analyzeMeshTopology,
    applySculptBrush,
    createThreeBufferGeometry,
    estimateSdfNormal,
    evaluateSdfProgram,
    extractDualContourMesh,
    finalizeSdfProgram,
    isSdfProgramValid,
    solveHermiteQef,
    type BufferAttributeLike,
    type BufferGeometryLike,
    type DualContourMeshData,
    type DualContourSettings,
    type DualContourStats,
    type MeshTopologyStats,
    type QefSample,
    type QefSolveResult,
    type Quat,
    type SdfBrushModeValue,
    type SdfEvalResult,
    type SdfOpcodeValue,
    type SdfProgram,
    type SdfRecord,
    type SdfSculptBrush,
    type ThreeGeometryConstructors,
    type Vec2,
} from './three/sdf-sculpt.js';
export {
    DeterministicRng,
    ReplayVerifier,
    TickClock,
    Transaction,
    TransactionStatus,
    TransactionalState,
    ValueKind,
    boolValue,
    bytesValue,
    computeSchemaDigest,
    float64Value,
    int64Value,
    isValidStatePath,
    nullValue,
    stringValue,
    type ChangeEvent,
    type ChangeListener,
    type ReplayDesyncReport,
    type ReplayFrameRecord,
    type SchemaField,
    type StateValue,
    type TransactionResult,
} from './simulation/transactional-state.js';
