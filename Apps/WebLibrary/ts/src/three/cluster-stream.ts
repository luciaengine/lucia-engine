// Progressive ClusterLOD page streaming bridge for Three.js meshes and groups.
// Fetches packed .gclod pages (HTTP Range requests or per-page URLs) with a concurrency cap,
// maintains LRU residency within a byte budget, forwards payloads through the WebLibrary C ABI,
// and exposes live residency statistics.

import { kOk, type Abi } from '../abi.js';

const kClusterLodStatsBytes = 32;
const kDefaultMaxConcurrency = 4;

export interface ClusterLodPageDescriptor {
    pageIndex: number;
    lodLevel: number;
    offset: number;
    byteLength: number;
    vertexBytes: number;
    indexBytes: number;
    fnv1a64?: string;
    crc32?: string;
    boundsMin?: [number, number, number];
    boundsMax?: [number, number, number];
    url?: string;
}

export interface ClusterLodManifest {
    format?: string;
    version?: number;
    containerUrl?: string;
    pageCount: number;
    pages: ClusterLodPageDescriptor[];
}

export interface ClusterLodResidencyStats {
    residentPages: number;
    residentBytes: number;
    queuedBytes: number;
    evictedPages: number;
    droppedPages: number;
    budgetBytes: number;
    pageCount: number;
    assetCount: number;
}

/** Optional Three.js mesh/group attachment point for exposing residency metadata. */
export interface ClusterLodTarget {
    name?: string;
    userData?: Record<string, unknown>;
}

export interface ClusterLodStreamOptions {
    abi: Abi;
    manifest: ClusterLodManifest;
    byteBudget: number;
    maxConcurrency?: number;
    fetch?: typeof globalThis.fetch;
    onPageLoaded?: (page: ClusterLodPageDescriptor, payload: Uint8Array) => void;
    onPageEvicted?: (pageIndex: number) => void;
    target?: ClusterLodTarget;
}

function parseFnv1a64Pair(hex?: string): [number, number] {
    if (!hex) return [0, 0];
    const value = BigInt(hex);
    return [Number(value & 0xffffffffn), Number((value >> 32n) & 0xffffffffn)];
}

function readLastError(abi: Abi): string {
    const ptr = abi.ge_last_error();
    if (ptr === 0) return 'unknown engine error';
    const heap = abi.HEAPU8;
    let end = ptr;
    while (end < heap.length && heap[end] !== 0) ++end;
    return new TextDecoder().decode(heap.subarray(ptr, end));
}

function isAbortError(error: unknown): boolean {
    return (error instanceof DOMException && error.name === 'AbortError')
        || (error instanceof Error && error.name === 'AbortError');
}

export class ClusterLodStream {
    readonly handle: number;

    private readonly m_Abi: Abi;
    private readonly m_Manifest: ClusterLodManifest;
    private readonly m_PagesByIndex = new Map<number, ClusterLodPageDescriptor>();
    private readonly m_ByteBudget: number;
    private readonly m_MaxConcurrency: number;
    private readonly m_Fetch: typeof globalThis.fetch;
    private readonly m_OnPageLoaded?: (page: ClusterLodPageDescriptor, payload: Uint8Array) => void;
    private readonly m_OnPageEvicted?: (pageIndex: number) => void;
    private readonly m_Target?: ClusterLodTarget;

    /** Insertion-ordered map: oldest key is the LRU eviction candidate. */
    private readonly m_Resident = new Map<number, number>();
    private m_ResidentBytes = 0;
    private readonly m_InFlight = new Set<number>();
    private readonly m_Controllers = new Set<AbortController>();
    private m_QueuedBytes = 0;
    private m_Disposed = false;

    constructor(options: ClusterLodStreamOptions) {
        const { abi, manifest, byteBudget } = options;
        if (manifest.pageCount <= 0 || manifest.pages.length === 0) {
            throw new Error('ClusterLodStream: manifest must contain at least one page.');
        }
        const maxConcurrency = options.maxConcurrency ?? kDefaultMaxConcurrency;
        if (!Number.isInteger(maxConcurrency) || maxConcurrency <= 0) {
            throw new Error(`ClusterLodStream: maxConcurrency must be a positive integer (got ${maxConcurrency}).`);
        }
        const fetchFn = options.fetch ?? globalThis.fetch;
        if (typeof fetchFn !== 'function') {
            throw new Error('ClusterLodStream: no fetch implementation available.');
        }

        const handle = abi.ge_cluster_lod_register(manifest.pageCount, byteBudget);
        if (handle === 0) {
            throw new Error(`ClusterLodStream: failed to register asset: ${readLastError(abi)}`);
        }

        this.handle = handle;
        this.m_Abi = abi;
        this.m_Manifest = manifest;
        this.m_ByteBudget = byteBudget;
        this.m_MaxConcurrency = maxConcurrency;
        this.m_Fetch = fetchFn;
        this.m_OnPageLoaded = options.onPageLoaded;
        this.m_OnPageEvicted = options.onPageEvicted;
        this.m_Target = options.target;

        for (const page of manifest.pages) {
            this.m_PagesByIndex.set(page.pageIndex, page);
        }
        this.syncTargetMetadata();
    }

    get disposed(): boolean {
        return this.m_Disposed;
    }

    isPageResident(pageIndex: number): boolean {
        return this.m_Resident.has(pageIndex);
    }

    async requestPages(pageIndices: readonly number[]): Promise<ClusterLodResidencyStats> {
        if (this.m_Disposed) {
            throw new Error('ClusterLodStream: cannot request pages after dispose().');
        }

        const seen = new Set<number>();
        const queue: ClusterLodPageDescriptor[] = [];
        for (const pageIndex of pageIndices) {
            if (seen.has(pageIndex)) continue;
            seen.add(pageIndex);
            const descriptor = this.m_PagesByIndex.get(pageIndex);
            if (!descriptor) {
                throw new Error(`ClusterLodStream: unknown pageIndex ${pageIndex}.`);
            }
            if (this.m_Resident.has(pageIndex)) {
                this.touchPage(pageIndex);
                continue;
            }
            if (this.m_InFlight.has(pageIndex)) continue;
            queue.push(descriptor);
        }

        // Fetch coarser LOD levels first while preserving caller order within a level.
        queue.sort((a, b) => a.lodLevel - b.lodLevel);

        let batchQueuedBytes = 0;
        for (const page of queue) {
            this.m_InFlight.add(page.pageIndex);
            batchQueuedBytes += page.byteLength;
        }
        this.updateQueuedBytes(this.m_QueuedBytes + batchQueuedBytes);

        const controller = new AbortController();
        this.m_Controllers.add(controller);

        let nextIndex = 0;
        const worker = async (): Promise<void> => {
            while (!controller.signal.aborted && !this.m_Disposed) {
                const slot = nextIndex++;
                if (slot >= queue.length) break;
                const page = queue[slot];
                try {
                    await this.fetchAndCommitPage(page, controller.signal);
                } finally {
                    this.m_InFlight.delete(page.pageIndex);
                    this.updateQueuedBytes(Math.max(0, this.m_QueuedBytes - page.byteLength));
                }
            }
        };

        try {
            const workerCount = Math.min(this.m_MaxConcurrency, queue.length);
            const workers: Promise<void>[] = [];
            for (let i = 0; i < workerCount; ++i) workers.push(worker());
            await Promise.all(workers);
        } finally {
            // Drain remaining queued accounting for items never started after abort().
            for (let i = nextIndex; i < queue.length; ++i) {
                const page = queue[i];
                if (this.m_InFlight.delete(page.pageIndex)) {
                    this.updateQueuedBytes(Math.max(0, this.m_QueuedBytes - page.byteLength));
                }
            }
            this.m_Controllers.delete(controller);
        }

        if (this.m_Disposed) {
            return {
                residentPages: 0,
                residentBytes: 0,
                queuedBytes: 0,
                evictedPages: 0,
                droppedPages: 0,
                budgetBytes: this.m_ByteBudget,
                pageCount: this.m_Manifest.pageCount,
                assetCount: 0,
            };
        }
        const stats = this.getStats();
        this.syncTargetMetadata(stats);
        return stats;
    }

    evictPage(pageIndex: number): void {
        if (this.m_Disposed) return;
        const code = this.m_Abi.ge_cluster_lod_evict_page(this.handle, pageIndex);
        if (code !== kOk) {
            throw new Error(`ClusterLodStream: failed to evict page ${pageIndex}: ${readLastError(this.m_Abi)}`);
        }
        const existingBytes = this.m_Resident.get(pageIndex);
        if (existingBytes !== undefined) {
            this.m_Resident.delete(pageIndex);
            this.m_ResidentBytes = Math.max(0, this.m_ResidentBytes - existingBytes);
            this.m_OnPageEvicted?.(pageIndex);
            this.syncTargetMetadata();
        }
    }

    getStats(): ClusterLodResidencyStats {
        if (this.m_Disposed) {
            throw new Error('ClusterLodStream: cannot read stats after dispose().');
        }
        const ptr = this.m_Abi._malloc(kClusterLodStatsBytes);
        try {
            const code = this.m_Abi.ge_cluster_lod_get_stats(this.handle, ptr);
            if (code !== kOk) {
                throw new Error(`ClusterLodStream: failed to read stats: ${readLastError(this.m_Abi)}`);
            }
            const view = new Uint32Array(this.m_Abi.HEAPU8.buffer, ptr, kClusterLodStatsBytes / 4);
            return {
                residentPages: view[0],
                residentBytes: view[1],
                queuedBytes: view[2],
                evictedPages: view[3],
                droppedPages: view[4],
                budgetBytes: view[5],
                pageCount: view[6],
                assetCount: view[7],
            };
        } finally {
            this.m_Abi._free(ptr);
        }
    }

    abort(): void {
        for (const controller of this.m_Controllers) {
            controller.abort();
        }
        this.m_Controllers.clear();
        this.updateQueuedBytes(0);
    }

    dispose(): void {
        if (this.m_Disposed) return;
        this.abort();
        this.m_Disposed = true;
        this.m_Resident.clear();
        this.m_ResidentBytes = 0;
        this.m_InFlight.clear();
        this.m_Abi.ge_cluster_lod_release(this.handle);
        if (this.m_Target?.userData && 'luciaClusterLod' in this.m_Target.userData) {
            delete this.m_Target.userData.luciaClusterLod;
        }
    }

    private async fetchAndCommitPage(page: ClusterLodPageDescriptor, signal: AbortSignal): Promise<void> {
        let payload: Uint8Array;
        try {
            const requestUrl = page.url ?? this.m_Manifest.containerUrl;
            if (!requestUrl) {
                throw new Error(`ClusterLodStream: page ${page.pageIndex} has no url and manifest has no containerUrl.`);
            }
            const init: RequestInit = page.url
                ? { signal }
                : { signal, headers: { Range: `bytes=${page.offset}-${page.offset + page.byteLength - 1}` } };
            const response = await this.m_Fetch(requestUrl, init);
            if (!response.ok) return;
            payload = new Uint8Array(await response.arrayBuffer());
        } catch (error) {
            if (isAbortError(error) || this.m_Disposed) return;
            throw error;
        }
        if (signal.aborted || this.m_Disposed) return;

        const [hashLo, hashHi] = parseFnv1a64Pair(page.fnv1a64);
        const ptr = this.m_Abi._malloc(payload.byteLength);
        let pushCode = 0;
        try {
            this.m_Abi.HEAPU8.set(payload, ptr);
            pushCode = this.m_Abi.ge_cluster_lod_push_page(
                this.handle,
                page.pageIndex,
                ptr,
                payload.byteLength,
                hashLo,
                hashHi,
            );
        } finally {
            this.m_Abi._free(ptr);
        }

        if (pushCode !== kOk) {
            // Native pool rejected the page (oversized, invalid, or hash mismatch) and counted it as dropped.
            return;
        }

        // Mirror LRU eviction so isPageResident() and onPageEvicted() match the native pool.
        const existingBytes = this.m_Resident.get(page.pageIndex);
        if (existingBytes !== undefined) {
            this.m_Resident.delete(page.pageIndex);
            this.m_ResidentBytes = Math.max(0, this.m_ResidentBytes - existingBytes);
        }
        while (this.m_ResidentBytes + payload.byteLength > this.m_ByteBudget && this.m_Resident.size > 0) {
            const oldest = this.m_Resident.entries().next().value;
            if (!oldest) break;
            const [victimIndex, victimBytes] = oldest;
            this.m_Resident.delete(victimIndex);
            this.m_ResidentBytes = Math.max(0, this.m_ResidentBytes - victimBytes);
            this.m_OnPageEvicted?.(victimIndex);
        }
        this.m_Resident.set(page.pageIndex, payload.byteLength);
        this.m_ResidentBytes += payload.byteLength;
        this.m_OnPageLoaded?.(page, payload);
    }

    private touchPage(pageIndex: number): void {
        const bytes = this.m_Resident.get(pageIndex);
        if (bytes === undefined) return;
        this.m_Resident.delete(pageIndex);
        this.m_Resident.set(pageIndex, bytes);
        this.m_Abi.ge_cluster_lod_touch_page(this.handle, pageIndex);
    }

    private updateQueuedBytes(bytes: number): void {
        this.m_QueuedBytes = bytes;
        if (!this.m_Disposed) {
            this.m_Abi.ge_cluster_lod_set_queued(this.handle, bytes >>> 0);
        }
    }

    private syncTargetMetadata(stats?: ClusterLodResidencyStats): void {
        if (!this.m_Target?.userData || this.m_Disposed) return;
        const snapshot = stats ?? this.getStats();
        this.m_Target.userData.luciaClusterLod = snapshot;
    }
}
