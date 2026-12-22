// The browser services the engine's frame loop, resize tracking and build choice use,
// behind one interface so the facade runs under node against a stubbed ABI.

export interface WebGpuProbeResult {
    supported: boolean;
    stage?: 'api' | 'adapter' | 'device';
    reason?: string;
    fix?: string;
    hdrDisplay?: boolean;
    softwareAdapter?: boolean;
}

export interface Host {
    requestAnimationFrame(callback: (timeMs: number) => void): number;
    cancelAnimationFrame(handle: number): void;
    setTimeout(callback: () => void, delayMs: number): number;
    clearTimeout(handle: number): void;
    nowMs(): number;
    isHidden(): boolean;
    /** Calls `callback` on every visibility change; returns the unsubscribe. */
    onVisibilityChange(callback: () => void): () => void;
    /** Calls `callback` whenever `element`'s size changes; returns the unsubscribe. */
    observeResize(element: HTMLElement, callback: () => void): () => void;
    devicePixelRatio(): number;
    /** True on a phone or tablet: where `maxDrawingBufferPixels` defaults to a megapixel. */
    isMobile(): boolean;
    crossOriginIsolated(): boolean;
    hasWebGPU(): boolean;
    /** Optional pre-download WebGPU capability check (API, adapter, device, HDR display). */
    probeWebGPU?(): Promise<WebGpuProbeResult>;
    /** `url` resolved against the page's base URL. */
    resolveUrl(url: string): string;
    log(message: string): void;
    /** Reports an error thrown by page code the engine called, without stopping the engine. */
    reportError(error: unknown): void;
}

export function browserHost(): Host {
    return {
        requestAnimationFrame: (callback) => requestAnimationFrame(callback),
        cancelAnimationFrame: (handle) => cancelAnimationFrame(handle),
        setTimeout: (callback, delayMs) => window.setTimeout(callback, delayMs),
        clearTimeout: (handle) => window.clearTimeout(handle),
        nowMs: () => performance.now(),
        isHidden: () => document.visibilityState === 'hidden',
        onVisibilityChange(callback) {
            document.addEventListener('visibilitychange', callback);
            return () => document.removeEventListener('visibilitychange', callback);
        },
        observeResize(element, callback) {
            const observer = new ResizeObserver(() => callback());
            observer.observe(element);
            return () => observer.disconnect();
        },
        devicePixelRatio: () => window.devicePixelRatio || 1,
        isMobile: () => {
            const userAgentData = (navigator as Navigator & { userAgentData?: { mobile?: boolean } }).userAgentData;
            // iPadOS Safari reports a Macintosh user agent; its touch points tell it from a Mac.
            return userAgentData?.mobile === true || /Android|iPhone|iPad|iPod/.test(navigator.userAgent) ||
                (/Macintosh/.test(navigator.userAgent) && navigator.maxTouchPoints > 1);
        },
        crossOriginIsolated: () => globalThis.crossOriginIsolated === true,
        hasWebGPU: () => 'gpu' in navigator && navigator.gpu !== undefined,
        async probeWebGPU(): Promise<WebGpuProbeResult> {
            const nav = navigator as Navigator & {
                gpu?: {
                    requestAdapter(): Promise<{
                        isFallbackAdapter?: boolean;
                        requestDevice(): Promise<{ destroy(): void }>;
                    } | null>;
                };
            };
            if (!nav.gpu) {
                return {
                    supported: false,
                    stage: 'api',
                    reason: 'This browser has no WebGPU.',
                    fix: 'Use a current Chrome or Edge, or Safari or Firefox with WebGPU enabled.',
                };
            }
            let adapter: { isFallbackAdapter?: boolean; requestDevice(): Promise<{ destroy(): void }> } | null = null;
            try {
                adapter = await nav.gpu.requestAdapter();
            } catch (error) {
                return {
                    supported: false,
                    stage: 'adapter',
                    reason: `WebGPU adapter request failed: ${String(error)}.`,
                    fix: 'Verify hardware acceleration is enabled in browser settings and update your GPU driver.',
                };
            }
            if (!adapter) {
                return {
                    supported: false,
                    stage: 'adapter',
                    reason: 'No WebGPU graphics adapter is available.',
                    fix: 'Enable hardware acceleration, check that another process has not lost the GPU, or try another browser.',
                };
            }
            let device: { destroy(): void } | null = null;
            try {
                device = await adapter.requestDevice();
            } catch (error) {
                return {
                    supported: false,
                    stage: 'device',
                    reason: `WebGPU device creation failed: ${String(error)}.`,
                    fix: 'Close GPU-heavy tabs, reload the page, or update your GPU driver.',
                };
            } finally {
                try {
                    device?.destroy();
                } catch {
                    // Best-effort cleanup of the capability-probe device.
                }
            }
            const hdrDisplay = typeof window !== 'undefined' &&
                typeof window.matchMedia === 'function' &&
                window.matchMedia('(dynamic-range: high)').matches;
            return {
                supported: true,
                hdrDisplay,
                softwareAdapter: adapter.isFallbackAdapter === true,
            };
        },
        resolveUrl: (url) => new URL(url, document.baseURI).href,
        log: (message) => console.info(message),
        reportError: (error) => globalThis.reportError(error),
    };
}
