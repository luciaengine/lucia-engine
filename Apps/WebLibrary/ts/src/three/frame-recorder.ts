// The views one JS task records for the engine's next frame. render() records a view and never
// ticks; the task's views go to the engine at the end of the task, in record order, and one engine
// frame draws them all. The end of the task is a microtask that the first record queues, or the end
// of the animation loop's callback, whichever comes first.

import type { EntityId } from '../abi.js';
import type { Bridge } from '../bridge.js';

/** Bytes of the block ge_frame_view reads (PageFrameView, AbiViews.cpp). */
export const kFrameViewBytes = 72;
/** More views than this in one task is a page that renders in a loop: a warning names it once. */
export const kViewsPerTaskWarning = 64;

/** ge_frame_view's flag: the view clears its destination first. */
const kClearsFlag = 1;

/** An engine rect: x, y, width and height in destination pixels, row 0 first in memory. */
export type ViewRect = readonly [number, number, number, number];

/** One view of the next engine frame. */
export interface FrameView {
    camera: EntityId;
    /** The engine render target; 0 for the canvas. */
    target: number;
    viewport: ViewRect;
    /** null: no scissor. */
    scissor: ViewRect | null;
    /** The linear RGBA the destination clears to first; null draws over what it holds. */
    clear: readonly [number, number, number, number] | null;
    /** A render target's samples: 1 or 4. */
    samples: number;
}

export class FrameRecorder {
    private readonly m_Bridge: Bridge;
    private readonly m_EndFrame: () => void;
    private m_Views: FrameView[] = [];
    private m_Queued = false;
    private m_Warned = false;
    /** True once a refused view warned: the page's pattern repeats, and one warning names it. */
    private m_WarnedRefused = false;

    /** `endFrame` runs the engine frame after the views are sent. */
    constructor(bridge: Bridge, endFrame: () => void) {
        this.m_Bridge = bridge;
        this.m_EndFrame = endFrame;
    }

    record(view: FrameView): void {
        this.m_Views.push(view);
        if (this.m_Views.length > kViewsPerTaskWarning && !this.m_Warned) {
            this.m_Warned = true;
            console.warn(`LuciaRenderer: more than ${kViewsPerTaskWarning} renders in one task; each render is a full engine view, and the frame draws them all when the task ends.`);
        }
        if (this.m_Queued) return;
        this.m_Queued = true;
        queueMicrotask(() => this.flush());
    }

    /** Sends the task's views and runs one engine frame; nothing when the task recorded none. */
    flush(): void {
        this.m_Queued = false;
        if (this.m_Views.length === 0) return;
        const views = this.m_Views;
        this.m_Views = [];
        for (const view of views) {
            try
            {
                this.send(view);
            }
            catch (error)
            {
                // A view the engine refuses — a render target the page disposed, a camera it lost — warns
                // once; the frame draws the task's other views instead of losing the whole task.
                if (!this.m_WarnedRefused)
                {
                    this.m_WarnedRefused = true;
                    console.warn(`LuciaRenderer: a render of the task was not drawn: ${error instanceof Error ? error.message : String(error)}`);
                }
            }
        }
        this.m_EndFrame();
    }

    /** Drops the views not sent yet: the engine is gone. */
    abandon(): void {
        this.m_Views = [];
    }

    private send(view: FrameView): void {
        const abi = this.m_Bridge.abi;
        const block = this.m_Bridge.scratch(kFrameViewBytes);
        const data = new DataView(abi.HEAPU8.buffer, block, kFrameViewBytes);
        data.setBigUint64(0, view.camera, true);
        data.setUint32(8, view.target, true);
        data.setUint32(12, view.clear ? kClearsFlag : 0, true);
        view.viewport.forEach((value, i) => data.setInt32(16 + 4 * i, value, true));
        (view.scissor ?? [0, 0, 0, 0]).forEach((value, i) => data.setInt32(32 + 4 * i, value, true));
        (view.clear ?? [0, 0, 0, 0]).forEach((value, i) => data.setFloat32(48 + 4 * i, value, true));
        data.setUint32(64, view.samples, true);
        data.setUint32(68, 0, true);
        this.m_Bridge.check(abi.ge_frame_view(block), 'LuciaRenderer.render');
    }
}
