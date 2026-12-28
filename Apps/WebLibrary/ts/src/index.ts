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
