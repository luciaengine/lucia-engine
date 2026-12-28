// Clean-room compatibility auditor for three.js scenes drawn by LuciaRenderer.
// Tracks draw-path coverage, structured diagnostic findings (code/stage/severity/message/fix),
// and frame-to-frame drift with zero overhead when disabled.

export type CompatSeverity = 'info' | 'warning' | 'error';

export type CompatDrawPath = 'mesh' | 'instanced' | 'batched' | 'skinned' | 'points' | 'line' | 'sprite';

export interface CompatFindingInput {
    code: string;
    stage: string;
    severity: CompatSeverity;
    objectName: string;
    materialType: string;
    message: string;
    fix: string;
}

export interface CompatFinding extends CompatFindingInput {
    firstFrame: number;
    lastFrame: number;
    occurrences: number;
}

export interface CompatObjectSummary {
    name: string;
    drawPath: CompatDrawPath;
    materialTypes: string[];
    firstFrame: number;
    lastFrame: number;
    framesSeen: number;
}

export interface CompatFrameDrift {
    frame: number;
    addedFindings: number;
    resolvedFindings: number;
    objectCount: number;
}

export interface CompatAuditReport {
    schemaVersion: 1;
    framesAnalyzed: number;
    totalObjects: number;
    drawPaths: Record<CompatDrawPath, number>;
    counts: {
        info: number;
        warning: number;
        error: number;
    };
    findings: CompatFinding[];
    drift: CompatFrameDrift[];
}

const kDrawPaths: readonly CompatDrawPath[] = [
    'mesh',
    'instanced',
    'batched',
    'skinned',
    'points',
    'line',
    'sprite',
];

function emptyDrawPathCounts(): Record<CompatDrawPath, number> {
    return {
        mesh: 0,
        instanced: 0,
        batched: 0,
        skinned: 0,
        points: 0,
        line: 0,
        sprite: 0,
    };
}

function findingKey(input: CompatFindingInput): string {
    return `${input.code}\0${input.stage}\0${input.objectName}\0${input.materialType}\0${input.message}`;
}

export class CompatAuditor {
    private m_FramesAnalyzed = 0;
    private m_CurrentFrame = 0;
    private m_InFrame = false;
    private readonly m_Findings = new Map<string, CompatFinding>();
    private readonly m_Objects = new Map<string, CompatObjectSummary>();
    private readonly m_Drift: CompatFrameDrift[] = [];
    private m_PrevFrameFindings = new Set<string>();
    private m_CurFrameFindings = new Set<string>();
    private m_CurFrameObjects = new Set<string>();

    beginFrame(frameIndex: number): void {
        if (this.m_InFrame) this.endFrame();
        this.m_CurrentFrame = frameIndex;
        this.m_InFrame = true;
        this.m_CurFrameFindings = new Set<string>();
        this.m_CurFrameObjects = new Set<string>();
    }

    recordObject(name: string, drawPath: CompatDrawPath, materialTypes: readonly string[]): void {
        const label = name || '(unnamed)';
        const objectKey = `${drawPath}\0${label}`;
        this.m_CurFrameObjects.add(objectKey);
        const existing = this.m_Objects.get(objectKey);
        if (existing) {
            existing.lastFrame = this.m_CurrentFrame;
            existing.framesSeen += 1;
            for (const materialType of materialTypes) {
                if (materialType && !existing.materialTypes.includes(materialType)) {
                    existing.materialTypes.push(materialType);
                }
            }
            return;
        }
        const uniqueMaterials: string[] = [];
        for (const materialType of materialTypes) {
            if (materialType && !uniqueMaterials.includes(materialType)) {
                uniqueMaterials.push(materialType);
            }
        }
        this.m_Objects.set(objectKey, {
            name: label,
            drawPath,
            materialTypes: uniqueMaterials,
            firstFrame: this.m_CurrentFrame,
            lastFrame: this.m_CurrentFrame,
            framesSeen: 1,
        });
    }

    recordFinding(input: CompatFindingInput): void {
        const key = findingKey(input);
        this.m_CurFrameFindings.add(key);
        const existing = this.m_Findings.get(key);
        if (existing) {
            existing.lastFrame = this.m_CurrentFrame;
            existing.occurrences += 1;
            return;
        }
        this.m_Findings.set(key, {
            ...input,
            firstFrame: this.m_CurrentFrame,
            lastFrame: this.m_CurrentFrame,
            occurrences: 1,
        });
    }

    endFrame(): void {
        if (!this.m_InFrame) return;
        this.m_InFrame = false;
        this.m_FramesAnalyzed += 1;

        let addedFindings = 0;
        let resolvedFindings = 0;
        for (const key of this.m_CurFrameFindings) {
            if (!this.m_PrevFrameFindings.has(key)) addedFindings += 1;
        }
        for (const key of this.m_PrevFrameFindings) {
            if (!this.m_CurFrameFindings.has(key)) resolvedFindings += 1;
        }
        this.m_Drift.push({
            frame: this.m_CurrentFrame,
            addedFindings,
            resolvedFindings,
            objectCount: this.m_CurFrameObjects.size,
        });
        this.m_PrevFrameFindings = this.m_CurFrameFindings;
        this.m_CurFrameFindings = new Set<string>();
        this.m_CurFrameObjects = new Set<string>();
    }

    report(): CompatAuditReport {
        const drawPaths = emptyDrawPathCounts();
        for (const summary of this.m_Objects.values()) {
            if (kDrawPaths.includes(summary.drawPath)) {
                drawPaths[summary.drawPath] += 1;
            }
        }
        const counts = { info: 0, warning: 0, error: 0 };
        const findings: CompatFinding[] = [];
        for (const finding of this.m_Findings.values()) {
            counts[finding.severity] += 1;
            findings.push({ ...finding });
        }
        return {
            schemaVersion: 1,
            framesAnalyzed: this.m_FramesAnalyzed,
            totalObjects: this.m_Objects.size,
            drawPaths,
            counts,
            findings,
            drift: this.m_Drift.map((entry) => ({ ...entry })),
        };
    }

    reset(): void {
        this.m_FramesAnalyzed = 0;
        this.m_CurrentFrame = 0;
        this.m_InFrame = false;
        this.m_Findings.clear();
        this.m_Objects.clear();
        this.m_Drift.length = 0;
        this.m_PrevFrameFindings.clear();
        this.m_CurFrameFindings.clear();
        this.m_CurFrameObjects.clear();
    }
}
