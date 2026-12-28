// Standalone TypeScript mirror of Engine/Modules/Simulation: hierarchical path-versioned
// transactional gameplay state, OCC conflict detection, nested savepoint attempts, exact rational
// tick clock, SplitMix64 PRNG, FNV-1a schema digest validation, and binary "LSIM" replay verifier.

import { fnv1a64 } from '../reflection.js';

const kMask64 = 0xffffffffffffffffn;
const kFnv1a64OffsetBasis = 0xcbf29ce484222325n;
const kGoldenRatio64 = 0x9e3779b97f4a7c15n;
const kUnitFloat53Scale = 1.0 / 9007199254740992.0; // 2^53
const kNanosecondsPerSecond = 1_000_000_000n;
const kMaxTickRateHz = 1_000_000;
const kReplayMagic = new Uint8Array([0x4c, 0x53, 0x49, 0x4d]); // "LSIM"
const kReplayFormatVersion = 1;
const kMinFrameSerializedBytes = 36;
const kEncoder = new TextEncoder();

export enum ValueKind {
    Null = 0,
    Bool = 1,
    Int64 = 2,
    Float64 = 3,
    String = 4,
    Bytes = 5,
}

export enum TransactionStatus {
    Committed = 0,
    Conflict = 1,
    InvalidPath = 2,
    SchemaMismatch = 3,
    Aborted = 4,
    NoActiveScope = 5,
}

export type StateValue =
    | { readonly kind: ValueKind.Null }
    | { readonly kind: ValueKind.Bool; readonly value: boolean }
    | { readonly kind: ValueKind.Int64; readonly value: bigint }
    | { readonly kind: ValueKind.Float64; readonly value: number }
    | { readonly kind: ValueKind.String; readonly value: string }
    | { readonly kind: ValueKind.Bytes; readonly value: Uint8Array };

export interface SchemaField {
    readonly path: string;
    readonly kind: ValueKind;
}

export interface ChangeEvent {
    readonly path: string;
    readonly pathHash: bigint;
    readonly version: bigint;
    readonly removed: boolean;
    readonly previousValue: StateValue;
    readonly newValue: StateValue;
}

export interface TransactionResult {
    readonly status: TransactionStatus;
    readonly commitVersion: bigint;
    readonly conflictPath: string;
    readonly expectedVersion: bigint;
    readonly actualVersion: bigint;
}

export interface ReplayFrameRecord {
    readonly tick: bigint;
    readonly inputBytes: Uint8Array;
    readonly stateDigest: bigint;
    readonly rngState: bigint;
    readonly frameDigest: bigint;
}

export interface ReplayDesyncReport {
    readonly diverged: boolean;
    readonly schemaMismatch: boolean;
    readonly seedMismatch: boolean;
    readonly tickRateMismatch: boolean;
    readonly lengthMismatch: boolean;
    readonly firstDivergentTick: bigint;
    readonly expectedDigest: bigint;
    readonly actualDigest: bigint;
    readonly expectedRngState: bigint;
    readonly actualRngState: bigint;
}

export type ChangeListener = (events: readonly ChangeEvent[]) => void;

export const nullValue = (): StateValue => ({ kind: ValueKind.Null });
export const boolValue = (value: boolean): StateValue => ({ kind: ValueKind.Bool, value });
export const int64Value = (value: bigint): StateValue => ({
    kind: ValueKind.Int64,
    value: BigInt.asIntN(64, value),
});
export const float64Value = (value: number): StateValue => ({ kind: ValueKind.Float64, value });
export const stringValue = (value: string): StateValue => ({ kind: ValueKind.String, value });
export const bytesValue = (value: Uint8Array): StateValue => ({
    kind: ValueKind.Bytes,
    value: new Uint8Array(value),
});

function float64Bits(value: number): bigint {
    const buffer = new ArrayBuffer(8);
    const view = new DataView(buffer);
    view.setFloat64(0, value, true);
    return view.getBigUint64(0, true);
}

function bytesEqual(left: Uint8Array, right: Uint8Array): boolean {
    if (left.length !== right.length) return false;
    for (let index = 0; index < left.length; ++index) {
        if (left[index] !== right[index]) return false;
    }
    return true;
}

function stateValuesEqual(left: StateValue, right: StateValue): boolean {
    if (left.kind !== right.kind) return false;
    switch (left.kind) {
        case ValueKind.Null:
            return true;
        case ValueKind.Bool:
            return left.value === (right as { readonly value: boolean }).value;
        case ValueKind.Int64:
            return left.value === (right as { readonly value: bigint }).value;
        case ValueKind.Float64:
            return float64Bits(left.value) === float64Bits((right as { readonly value: number }).value);
        case ValueKind.String:
            return left.value === (right as { readonly value: string }).value;
        case ValueKind.Bytes:
            return bytesEqual(left.value, (right as { readonly value: Uint8Array }).value);
    }
}

function cloneStateValue(value: StateValue): StateValue {
    if (value.kind === ValueKind.Bytes) return bytesValue(value.value);
    return value;
}

function foldByte(hash: bigint, byteValue: number): bigint {
    return fnv1a64(Uint8Array.of(byteValue & 0xff), hash);
}

function foldLittleEndianU32(hash: bigint, value: number): bigint {
    const bytes = new Uint8Array(4);
    new DataView(bytes.buffer).setUint32(0, value >>> 0, true);
    return fnv1a64(bytes, hash);
}

function foldLittleEndianU64(hash: bigint, value: bigint): bigint {
    const bytes = new Uint8Array(8);
    new DataView(bytes.buffer).setBigUint64(0, BigInt.asUintN(64, value), true);
    return fnv1a64(bytes, hash);
}

function foldLengthPrefixedBytes(hash: bigint, bytes: Uint8Array): bigint {
    let next = foldLittleEndianU64(hash, BigInt(bytes.length));
    if (bytes.length > 0) next = fnv1a64(bytes, next);
    return next;
}

function foldLengthPrefixedText(hash: bigint, text: string): bigint {
    const encoded = kEncoder.encode(text);
    return foldLengthPrefixedBytes(hash, encoded);
}

function foldStateValue(hash: bigint, value: StateValue): bigint {
    const tagged = foldByte(hash, value.kind);
    switch (value.kind) {
        case ValueKind.Null:
            return tagged;
        case ValueKind.Bool:
            return foldByte(tagged, value.value ? 1 : 0);
        case ValueKind.Int64:
            return foldLittleEndianU64(tagged, BigInt.asUintN(64, value.value));
        case ValueKind.Float64:
            return foldLittleEndianU64(tagged, float64Bits(value.value));
        case ValueKind.String:
            return foldLengthPrefixedText(tagged, value.value);
        case ValueKind.Bytes:
            return foldLengthPrefixedBytes(tagged, value.value);
    }
}

function isSubtreeMatch(prefix: string, path: string): boolean {
    if (prefix.length === 0) return true;
    if (path.length < prefix.length) return false;
    if (!path.startsWith(prefix)) return false;
    return path.length === prefix.length || path[prefix.length] === '/';
}

function compareUtf8CodeUnits(left: string, right: string): number {
    if (left < right) return -1;
    if (left > right) return 1;
    return 0;
}

function clampTickRate(tickRateHz: number): number {
    const truncated = Math.trunc(tickRateHz);
    if (!Number.isFinite(truncated) || truncated < 1) return 1;
    if (truncated > kMaxTickRateHz) return kMaxTickRateHz;
    return truncated;
}

/** SplitMix64 output function matching GameEngine::Hashing::SplitMix64 (Types/Fnv1a.h). */
function splitMix64(value: bigint): bigint {
    let mixed = (BigInt.asUintN(64, value) + kGoldenRatio64) & kMask64;
    mixed = ((mixed ^ (mixed >> 30n)) * 0xbf58476d1ce4e5b9n) & kMask64;
    mixed = ((mixed ^ (mixed >> 27n)) * 0x94d049bb133111ebn) & kMask64;
    return mixed ^ (mixed >> 31n);
}

/** Validates a canonical slash-separated path (matches IsValidStatePath in TransactionalState.h). */
export function isValidStatePath(path: string): boolean {
    if (path.length === 0 || path.includes('\0')) return false;
    const segments = path.split('/');
    for (const segment of segments) {
        if (segment.length === 0 || segment.trim().length === 0) return false;
    }
    return true;
}

/** Computes the order-independent little-endian FNV-1a 64-bit schema digest. */
export function computeSchemaDigest(fields: readonly SchemaField[]): bigint {
    const sorted = [...fields].sort((left, right) => compareUtf8CodeUnits(left.path, right.path));
    let hash = kFnv1a64OffsetBasis;
    hash = foldLittleEndianU64(hash, BigInt(sorted.length));
    for (const field of sorted) {
        hash = foldLengthPrefixedText(hash, field.path);
        hash = foldByte(hash, field.kind);
    }
    return hash;
}

/** Exact rational nanosecond fixed-step clock matching GameEngine::Simulation::TickClock. */
export class TickClock {
    private readonly m_TickRateHz: number;
    private m_Tick: bigint;
    private m_SubTickRemainder = 0n;

    constructor(tickRateHz = 60, startTick = 0n) {
        this.m_TickRateHz = clampTickRate(tickRateHz);
        this.m_Tick = BigInt.asUintN(64, startTick);
    }

    reset(startTick = 0n): void {
        this.m_Tick = BigInt.asUintN(64, startTick);
        this.m_SubTickRemainder = 0n;
    }

    advanceTicks(count = 1n): bigint {
        this.m_Tick = (this.m_Tick + BigInt.asUintN(64, count)) & kMask64;
        return this.m_Tick;
    }

    advanceNanoseconds(deltaNs: bigint): bigint {
        const clampedDelta = deltaNs < 0n ? 0n : BigInt.asUintN(64, deltaNs);
        const rate = BigInt(this.m_TickRateHz);
        const wholeSeconds = clampedDelta / kNanosecondsPerSecond;
        const remainderNs = clampedDelta % kNanosecondsPerSecond;
        let elapsedTicks = wholeSeconds * rate;
        const numerator = this.m_SubTickRemainder + remainderNs * rate;
        elapsedTicks += numerator / kNanosecondsPerSecond;
        this.m_SubTickRemainder = numerator % kNanosecondsPerSecond;
        this.m_Tick = (this.m_Tick + elapsedTicks) & kMask64;
        return elapsedTicks;
    }

    get tick(): bigint {
        return this.m_Tick;
    }

    get tickRateHz(): number {
        return this.m_TickRateHz;
    }

    get subTickRemainder(): bigint {
        return this.m_SubTickRemainder;
    }

    get fixedDeltaSeconds(): number {
        return 1.0 / this.m_TickRateHz;
    }
}

/** Seeded SplitMix64 PRNG matching GameEngine::Simulation::DeterministicRng bit-for-bit. */
export class DeterministicRng {
    static readonly kDefaultSeed = 0x5eed123456789abcn;
    private m_State: bigint;

    constructor(seed = DeterministicRng.kDefaultSeed) {
        this.m_State = BigInt.asUintN(64, seed);
    }

    seed(seed: bigint): void {
        this.m_State = BigInt.asUintN(64, seed);
    }

    nextU64(): bigint {
        const output = splitMix64(this.m_State);
        this.m_State = (this.m_State + kGoldenRatio64) & kMask64;
        return output;
    }

    nextU32(): number {
        return Number(this.nextU64() >> 32n);
    }

    nextUnitFloat64(): number {
        return Number(this.nextU64() >> 11n) * kUnitFloat53Scale;
    }

    nextRange(minInclusive: bigint, maxExclusive: bigint): bigint {
        const min = BigInt.asIntN(64, minInclusive);
        const max = BigInt.asIntN(64, maxExclusive);
        if (max <= min) return min;
        const range = BigInt.asUintN(64, max - min);
        const threshold = ((1n << 64n) - range) % range;
        while (true) {
            const sample = this.nextU64();
            if (sample >= threshold) return BigInt.asIntN(64, min + (sample % range));
        }
    }

    get state(): bigint {
        return this.m_State;
    }

    set state(value: bigint) {
        this.m_State = BigInt.asUintN(64, value);
    }
}

interface PendingWrite {
    readonly value: StateValue;
    readonly removed: boolean;
}

interface Savepoint {
    readonly readVersions: Map<string, bigint>;
    readonly readSnapshots: Map<string, StateValue | undefined>;
    readonly pendingWrites: Map<string, PendingWrite>;
}

/** Staged read/write transaction with OCC read versions and nested savepoint attempts. */
export class Transaction {
    readonly owner: TransactionalState;
    readonly baseVersion: bigint;
    private m_Committed = false;
    private m_ReadVersions = new Map<string, bigint>();
    private m_ReadSnapshots = new Map<string, StateValue | undefined>();
    private m_PendingWrites = new Map<string, PendingWrite>();
    private m_AttemptStack: Savepoint[] = [];

    constructor(owner: TransactionalState, baseVersion: bigint) {
        this.owner = owner;
        this.baseVersion = baseVersion;
    }

    read(path: string): StateValue | undefined {
        if (this.m_Committed || !isValidStatePath(path)) return undefined;
        const staged = this.m_PendingWrites.get(path);
        if (staged !== undefined) return staged.removed ? undefined : cloneStateValue(staged.value);
        if (this.m_ReadSnapshots.has(path)) {
            const cached = this.m_ReadSnapshots.get(path);
            return cached === undefined ? undefined : cloneStateValue(cached);
        }
        const version = this.owner.getVersion(path);
        const current = this.owner.get(path);
        this.m_ReadVersions.set(path, version);
        this.m_ReadSnapshots.set(path, current);
        return current;
    }

    expectVersion(path: string, expectedVersion: bigint): TransactionStatus {
        if (this.m_Committed) return TransactionStatus.Aborted;
        if (!isValidStatePath(path)) return TransactionStatus.InvalidPath;
        this.m_ReadVersions.set(path, BigInt.asUintN(64, expectedVersion));
        return TransactionStatus.Committed;
    }

    write(path: string, value: StateValue): TransactionStatus {
        if (this.m_Committed) return TransactionStatus.Aborted;
        if (!isValidStatePath(path)) return TransactionStatus.InvalidPath;
        this.m_PendingWrites.set(path, { value: cloneStateValue(value), removed: false });
        return TransactionStatus.Committed;
    }

    remove(path: string): TransactionStatus {
        if (this.m_Committed) return TransactionStatus.Aborted;
        if (!isValidStatePath(path)) return TransactionStatus.InvalidPath;
        this.m_PendingWrites.set(path, { value: nullValue(), removed: true });
        return TransactionStatus.Committed;
    }

    beginAttempt(): number {
        this.m_AttemptStack.push({
            readVersions: new Map(this.m_ReadVersions),
            readSnapshots: new Map(this.m_ReadSnapshots),
            pendingWrites: new Map(this.m_PendingWrites),
        });
        return this.m_AttemptStack.length;
    }

    commitAttempt(): boolean {
        if (this.m_AttemptStack.length === 0) return false;
        this.m_AttemptStack.pop();
        return true;
    }

    rollbackAttempt(): boolean {
        const savepoint = this.m_AttemptStack.pop();
        if (savepoint === undefined) return false;
        this.m_ReadVersions = savepoint.readVersions;
        this.m_ReadSnapshots = savepoint.readSnapshots;
        this.m_PendingWrites = savepoint.pendingWrites;
        return true;
    }

    attempt(operation: () => boolean): boolean {
        this.beginAttempt();
        if (operation()) {
            this.commitAttempt();
            return true;
        }
        this.rollbackAttempt();
        return false;
    }

    get attemptDepth(): number {
        return this.m_AttemptStack.length;
    }

    get isCommitted(): boolean {
        return this.m_Committed;
    }

    get hasPendingWrites(): boolean {
        return this.m_PendingWrites.size > 0;
    }

    /** @internal */
    _readVersions(): ReadonlyMap<string, bigint> {
        return this.m_ReadVersions;
    }

    /** @internal */
    _pendingWrites(): ReadonlyMap<string, PendingWrite> {
        return this.m_PendingWrites;
    }

    /** @internal */
    _resetAfterCommit(): void {
        this.m_Committed = true;
        this.m_ReadVersions.clear();
        this.m_ReadSnapshots.clear();
        this.m_PendingWrites.clear();
        this.m_AttemptStack = [];
    }
}

interface StateEntry {
    value: StateValue;
    version: bigint;
}

interface ListenerEntry {
    readonly prefix: string;
    readonly callback: ChangeListener;
}

/** Hierarchical path-versioned transactional gameplay state store. */
export class TransactionalState {
    private readonly m_Entries = new Map<string, StateEntry>();
    private readonly m_NodeVersions = new Map<string, bigint>();
    private readonly m_Listeners = new Map<bigint, ListenerEntry>();
    private m_Schema = new Map<string, ValueKind>();
    private m_SchemaDigest = 0n;
    private m_HasSchema = false;
    private m_StoreVersion = 0n;
    private m_NextListenerId = 1n;

    setSchema(fields: readonly SchemaField[], expectedDigest = 0n): boolean {
        const candidate = new Map<string, ValueKind>();
        for (const field of fields) {
            if (!isValidStatePath(field.path) || candidate.has(field.path)) return false;
            candidate.set(field.path, field.kind);
        }
        const computed = computeSchemaDigest(fields);
        if (expectedDigest !== 0n && computed !== BigInt.asUintN(64, expectedDigest)) return false;
        this.m_Schema = candidate;
        this.m_SchemaDigest = computed;
        this.m_HasSchema = true;
        return true;
    }

    clearSchema(): void {
        this.m_Schema.clear();
        this.m_SchemaDigest = 0n;
        this.m_HasSchema = false;
    }

    get hasSchema(): boolean {
        return this.m_HasSchema;
    }

    get schemaDigest(): bigint {
        return this.m_SchemaDigest;
    }

    validateSchemaDigest(expectedDigest: bigint): boolean {
        return this.m_HasSchema && this.m_SchemaDigest === BigInt.asUintN(64, expectedDigest);
    }

    beginTransaction(): Transaction {
        return new Transaction(this, this.m_StoreVersion);
    }

    tryCommit(transaction: Transaction): TransactionResult {
        if (transaction.owner !== this || transaction.isCommitted || transaction.attemptDepth !== 0) {
            return {
                status: TransactionStatus.Aborted,
                commitVersion: 0n,
                conflictPath: '',
                expectedVersion: 0n,
                actualVersion: 0n,
            };
        }

        const readPaths = [...transaction._readVersions().keys()].sort(compareUtf8CodeUnits);
        for (const path of readPaths) {
            if (!isValidStatePath(path)) {
                return {
                    status: TransactionStatus.InvalidPath,
                    commitVersion: 0n,
                    conflictPath: path,
                    expectedVersion: 0n,
                    actualVersion: 0n,
                };
            }
            const expectedVersion = transaction._readVersions().get(path) ?? 0n;
            const actualVersion = this.getVersion(path);
            if (actualVersion !== expectedVersion) {
                return {
                    status: TransactionStatus.Conflict,
                    commitVersion: 0n,
                    conflictPath: path,
                    expectedVersion,
                    actualVersion,
                };
            }
        }

        const writePaths = [...transaction._pendingWrites().keys()].sort(compareUtf8CodeUnits);
        for (const path of writePaths) {
            const pending = transaction._pendingWrites().get(path);
            if (pending === undefined) continue;
            if (!isValidStatePath(path)) {
                return {
                    status: TransactionStatus.InvalidPath,
                    commitVersion: 0n,
                    conflictPath: path,
                    expectedVersion: 0n,
                    actualVersion: 0n,
                };
            }
            if (this.m_HasSchema) {
                const declaredKind = this.m_Schema.get(path);
                if (declaredKind === undefined || (!pending.removed && pending.value.kind !== declaredKind)) {
                    return {
                        status: TransactionStatus.SchemaMismatch,
                        commitVersion: 0n,
                        conflictPath: path,
                        expectedVersion: 0n,
                        actualVersion: 0n,
                    };
                }
            }
        }

        const appliedEvents: ChangeEvent[] = [];
        const candidateVersion = this.m_StoreVersion + 1n;
        for (const path of writePaths) {
            const pending = transaction._pendingWrites().get(path);
            if (pending === undefined) continue;
            const existing = this.m_Entries.get(path);
            if (pending.removed) {
                if (existing === undefined) continue;
                appliedEvents.push({
                    path,
                    pathHash: fnv1a64(kEncoder.encode(path)),
                    version: candidateVersion,
                    removed: true,
                    previousValue: cloneStateValue(existing.value),
                    newValue: nullValue(),
                });
                this.m_Entries.delete(path);
                this.bumpPathAndAncestors(path, candidateVersion);
                continue;
            }
            if (existing !== undefined && stateValuesEqual(existing.value, pending.value)) continue;
            appliedEvents.push({
                path,
                pathHash: fnv1a64(kEncoder.encode(path)),
                version: candidateVersion,
                removed: false,
                previousValue: existing === undefined ? nullValue() : cloneStateValue(existing.value),
                newValue: cloneStateValue(pending.value),
            });
            this.m_Entries.set(path, { value: cloneStateValue(pending.value), version: candidateVersion });
            this.bumpPathAndAncestors(path, candidateVersion);
        }

        if (appliedEvents.length > 0) this.m_StoreVersion = candidateVersion;
        transaction._resetAfterCommit();
        if (appliedEvents.length > 0) this.dispatchListeners(appliedEvents);

        return {
            status: TransactionStatus.Committed,
            commitVersion: this.m_StoreVersion,
            conflictPath: '',
            expectedVersion: 0n,
            actualVersion: 0n,
        };
    }

    get(path: string): StateValue | undefined {
        if (!isValidStatePath(path)) return undefined;
        const entry = this.m_Entries.get(path);
        return entry === undefined ? undefined : cloneStateValue(entry.value);
    }

    getVersion(path: string): bigint {
        if (path.length === 0) return this.m_StoreVersion;
        return this.m_NodeVersions.get(path) ?? 0n;
    }

    get storeVersion(): bigint {
        return this.m_StoreVersion;
    }

    get entryCount(): number {
        return this.m_Entries.size;
    }

    getSortedPaths(): string[] {
        return [...this.m_Entries.keys()].sort(compareUtf8CodeUnits);
    }

    computeStateDigest(): bigint {
        const paths = this.getSortedPaths();
        let hash = kFnv1a64OffsetBasis;
        hash = foldByte(hash, this.m_HasSchema ? 1 : 0);
        hash = foldLittleEndianU64(hash, this.m_SchemaDigest);
        hash = foldLittleEndianU64(hash, BigInt(paths.length));
        for (const path of paths) {
            const entry = this.m_Entries.get(path);
            if (entry === undefined) continue;
            hash = foldLengthPrefixedText(hash, path);
            hash = foldStateValue(hash, entry.value);
        }
        return hash;
    }

    addListener(pathPrefix: string, callback: ChangeListener): bigint {
        const listenerId = this.m_NextListenerId++;
        this.m_Listeners.set(listenerId, { prefix: pathPrefix, callback });
        return listenerId;
    }

    removeListener(listenerId: bigint): boolean {
        return this.m_Listeners.delete(listenerId);
    }

    private bumpPathAndAncestors(path: string, newVersion: bigint): void {
        let slashAt = path.indexOf('/');
        while (slashAt >= 0) {
            this.m_NodeVersions.set(path.slice(0, slashAt), newVersion);
            slashAt = path.indexOf('/', slashAt + 1);
        }
        this.m_NodeVersions.set(path, newVersion);
    }

    private dispatchListeners(events: readonly ChangeEvent[]): void {
        const notifications: { callback: ChangeListener; filtered: ChangeEvent[] }[] = [];
        for (const entry of this.m_Listeners.values()) {
            const filtered = events.filter((event) => isSubtreeMatch(entry.prefix, event.path));
            if (filtered.length > 0) notifications.push({ callback: entry.callback, filtered });
        }
        for (const notification of notifications) notification.callback(notification.filtered);
    }
}

/** Rolling little-endian FNV-1a replay recorder and verifier matching ReplayVerifier.{h,cpp}. */
export class ReplayVerifier {
    private m_Seed = DeterministicRng.kDefaultSeed;
    private m_SchemaDigest = 0n;
    private m_TickRateHz = 60;
    private m_RollingDigest = 0n;
    private m_Frames: ReplayFrameRecord[] = [];

    constructor(seed = DeterministicRng.kDefaultSeed, schemaDigest = 0n, tickRateHz = 60) {
        this.reset(seed, schemaDigest, tickRateHz);
    }

    reset(seed: bigint, schemaDigest: bigint, tickRateHz = 60): void {
        this.m_Seed = BigInt.asUintN(64, seed);
        this.m_SchemaDigest = BigInt.asUintN(64, schemaDigest);
        this.m_TickRateHz = clampTickRate(tickRateHz);
        this.m_RollingDigest = ReplayVerifier.computeHeaderDigest(
            this.m_Seed,
            this.m_SchemaDigest,
            this.m_TickRateHz,
        );
        this.m_Frames = [];
    }

    recordFrame(tick: bigint, inputBytes: Uint8Array, stateDigest: bigint, rngState: bigint): bigint {
        const normalizedTick = BigInt.asUintN(64, tick);
        const normalizedState = BigInt.asUintN(64, stateDigest);
        const normalizedRng = BigInt.asUintN(64, rngState);
        const frameDigest = ReplayVerifier.computeFrameDigest(
            this.m_RollingDigest,
            normalizedTick,
            inputBytes,
            normalizedState,
            normalizedRng,
        );
        this.m_Frames.push({
            tick: normalizedTick,
            inputBytes: new Uint8Array(inputBytes),
            stateDigest: normalizedState,
            rngState: normalizedRng,
            frameDigest,
        });
        this.m_RollingDigest = frameDigest;
        return frameDigest;
    }

    verify(actual: ReplayVerifier): ReplayDesyncReport {
        const schemaMismatch = this.m_SchemaDigest !== actual.m_SchemaDigest;
        const seedMismatch = this.m_Seed !== actual.m_Seed;
        const tickRateMismatch = this.m_TickRateHz !== actual.m_TickRateHz;
        if (schemaMismatch || seedMismatch || tickRateMismatch) {
            return {
                diverged: true,
                schemaMismatch,
                seedMismatch,
                tickRateMismatch,
                lengthMismatch: false,
                firstDivergentTick: 0n,
                expectedDigest: schemaMismatch ? this.m_SchemaDigest : 0n,
                actualDigest: schemaMismatch ? actual.m_SchemaDigest : 0n,
                expectedRngState: 0n,
                actualRngState: 0n,
            };
        }

        const sharedCount = Math.min(this.m_Frames.length, actual.m_Frames.length);
        for (let frameIndex = 0; frameIndex < sharedCount; ++frameIndex) {
            const expectedFrame = this.m_Frames[frameIndex];
            const actualFrame = actual.m_Frames[frameIndex];
            if (
                expectedFrame.tick !== actualFrame.tick ||
                expectedFrame.stateDigest !== actualFrame.stateDigest ||
                expectedFrame.rngState !== actualFrame.rngState ||
                expectedFrame.frameDigest !== actualFrame.frameDigest ||
                !bytesEqual(expectedFrame.inputBytes, actualFrame.inputBytes)
            ) {
                return {
                    diverged: true,
                    schemaMismatch: false,
                    seedMismatch: false,
                    tickRateMismatch: false,
                    lengthMismatch: false,
                    firstDivergentTick: expectedFrame.tick,
                    expectedDigest: expectedFrame.frameDigest,
                    actualDigest: actualFrame.frameDigest,
                    expectedRngState: expectedFrame.rngState,
                    actualRngState: actualFrame.rngState,
                };
            }
        }

        if (this.m_Frames.length !== actual.m_Frames.length) {
            const expectedTail = sharedCount < this.m_Frames.length ? this.m_Frames[sharedCount] : undefined;
            const actualTail = sharedCount < actual.m_Frames.length ? actual.m_Frames[sharedCount] : undefined;
            return {
                diverged: true,
                schemaMismatch: false,
                seedMismatch: false,
                tickRateMismatch: false,
                lengthMismatch: true,
                firstDivergentTick: expectedTail?.tick ?? actualTail?.tick ?? 0n,
                expectedDigest: expectedTail?.frameDigest ?? 0n,
                actualDigest: actualTail?.frameDigest ?? 0n,
                expectedRngState: 0n,
                actualRngState: 0n,
            };
        }

        return {
            diverged: false,
            schemaMismatch: false,
            seedMismatch: false,
            tickRateMismatch: false,
            lengthMismatch: false,
            firstDivergentTick: 0n,
            expectedDigest: 0n,
            actualDigest: 0n,
            expectedRngState: 0n,
            actualRngState: 0n,
        };
    }

    verifyFrame(
        frameIndex: number,
        tick: bigint,
        inputBytes: Uint8Array,
        stateDigest: bigint,
        rngState: bigint,
    ): ReplayDesyncReport {
        if (frameIndex < 0 || frameIndex >= this.m_Frames.length) {
            return {
                diverged: true,
                schemaMismatch: false,
                seedMismatch: false,
                tickRateMismatch: false,
                lengthMismatch: true,
                firstDivergentTick: BigInt.asUintN(64, tick),
                expectedDigest: 0n,
                actualDigest: 0n,
                expectedRngState: 0n,
                actualRngState: 0n,
            };
        }
        const expectedFrame = this.m_Frames[frameIndex];
        const previousDigest =
            frameIndex === 0
                ? ReplayVerifier.computeHeaderDigest(this.m_Seed, this.m_SchemaDigest, this.m_TickRateHz)
                : this.m_Frames[frameIndex - 1].frameDigest;
        const normalizedTick = BigInt.asUintN(64, tick);
        const normalizedState = BigInt.asUintN(64, stateDigest);
        const normalizedRng = BigInt.asUintN(64, rngState);
        const actualFrameDigest = ReplayVerifier.computeFrameDigest(
            previousDigest,
            normalizedTick,
            inputBytes,
            normalizedState,
            normalizedRng,
        );
        const diverged =
            expectedFrame.tick !== normalizedTick ||
            expectedFrame.stateDigest !== normalizedState ||
            expectedFrame.rngState !== normalizedRng ||
            expectedFrame.frameDigest !== actualFrameDigest ||
            !bytesEqual(expectedFrame.inputBytes, inputBytes);
        return {
            diverged,
            schemaMismatch: false,
            seedMismatch: false,
            tickRateMismatch: false,
            lengthMismatch: false,
            firstDivergentTick: diverged ? expectedFrame.tick : 0n,
            expectedDigest: diverged ? expectedFrame.frameDigest : 0n,
            actualDigest: diverged ? actualFrameDigest : 0n,
            expectedRngState: diverged ? expectedFrame.rngState : 0n,
            actualRngState: diverged ? normalizedRng : 0n,
        };
    }

    validateSchemaDigest(expectedSchemaDigest: bigint): boolean {
        return this.m_SchemaDigest === BigInt.asUintN(64, expectedSchemaDigest);
    }

    serialize(): Uint8Array {
        let totalBytes = 4 + 4 + 8 + 8 + 4 + 8 + 8;
        for (const frame of this.m_Frames) totalBytes += 8 + 4 + frame.inputBytes.length + 8 + 8 + 8;

        const buffer = new ArrayBuffer(totalBytes);
        const bytes = new Uint8Array(buffer);
        const view = new DataView(buffer);
        let offset = 0;
        bytes.set(kReplayMagic, offset);
        offset += 4;
        view.setUint32(offset, kReplayFormatVersion, true);
        offset += 4;
        view.setBigUint64(offset, this.m_Seed, true);
        offset += 8;
        view.setBigUint64(offset, this.m_SchemaDigest, true);
        offset += 8;
        view.setUint32(offset, this.m_TickRateHz, true);
        offset += 4;
        view.setBigUint64(offset, BigInt(this.m_Frames.length), true);
        offset += 8;
        view.setBigUint64(offset, this.m_RollingDigest, true);
        offset += 8;

        for (const frame of this.m_Frames) {
            view.setBigUint64(offset, frame.tick, true);
            offset += 8;
            view.setUint32(offset, frame.inputBytes.length, true);
            offset += 4;
            bytes.set(frame.inputBytes, offset);
            offset += frame.inputBytes.length;
            view.setBigUint64(offset, frame.stateDigest, true);
            offset += 8;
            view.setBigUint64(offset, frame.rngState, true);
            offset += 8;
            view.setBigUint64(offset, frame.frameDigest, true);
            offset += 8;
        }
        return bytes;
    }

    deserialize(data: Uint8Array): boolean {
        if (data.length < 44) return false;
        const view = new DataView(data.buffer, data.byteOffset, data.byteLength);
        let offset = 0;
        for (let index = 0; index < kReplayMagic.length; ++index) {
            if (data[offset + index] !== kReplayMagic[index]) return false;
        }
        offset += 4;
        const version = view.getUint32(offset, true);
        offset += 4;
        if (version !== kReplayFormatVersion) return false;
        const seed = view.getBigUint64(offset, true);
        offset += 8;
        const schemaDigest = view.getBigUint64(offset, true);
        offset += 8;
        const tickRateHz = view.getUint32(offset, true);
        offset += 4;
        if (tickRateHz < 1 || tickRateHz > kMaxTickRateHz) return false;
        const frameCount = view.getBigUint64(offset, true);
        offset += 8;
        const storedRollingDigest = view.getBigUint64(offset, true);
        offset += 8;

        const remainingBytes = data.length - offset;
        if (frameCount > BigInt(Math.floor(remainingBytes / kMinFrameSerializedBytes))) return false;

        const decoded: ReplayFrameRecord[] = [];
        let rollingDigest = ReplayVerifier.computeHeaderDigest(seed, schemaDigest, tickRateHz);
        const count = Number(frameCount);
        for (let frameIndex = 0; frameIndex < count; ++frameIndex) {
            if (offset + 12 > data.length) return false;
            const tick = view.getBigUint64(offset, true);
            offset += 8;
            const inputLength = view.getUint32(offset, true);
            offset += 4;
            if (offset + inputLength + 24 > data.length) return false;
            const inputBytes = new Uint8Array(data.subarray(offset, offset + inputLength));
            offset += inputLength;
            const stateDigest = view.getBigUint64(offset, true);
            offset += 8;
            const rngState = view.getBigUint64(offset, true);
            offset += 8;
            const frameDigest = view.getBigUint64(offset, true);
            offset += 8;

            const expectedDigest = ReplayVerifier.computeFrameDigest(
                rollingDigest,
                tick,
                inputBytes,
                stateDigest,
                rngState,
            );
            if (expectedDigest !== frameDigest) return false;
            rollingDigest = expectedDigest;
            decoded.push({ tick, inputBytes, stateDigest, rngState, frameDigest });
        }

        if (offset !== data.length || rollingDigest !== storedRollingDigest) return false;
        this.m_Seed = seed;
        this.m_SchemaDigest = schemaDigest;
        this.m_TickRateHz = tickRateHz;
        this.m_RollingDigest = rollingDigest;
        this.m_Frames = decoded;
        return true;
    }

    get seed(): bigint {
        return this.m_Seed;
    }

    get schemaDigest(): bigint {
        return this.m_SchemaDigest;
    }

    get tickRateHz(): number {
        return this.m_TickRateHz;
    }

    get rollingDigest(): bigint {
        return this.m_RollingDigest;
    }

    get frameCount(): number {
        return this.m_Frames.length;
    }

    get frames(): readonly ReplayFrameRecord[] {
        return this.m_Frames;
    }

    private static computeHeaderDigest(seed: bigint, schemaDigest: bigint, tickRateHz: number): bigint {
        let hash = kFnv1a64OffsetBasis;
        hash = fnv1a64(kReplayMagic, hash);
        hash = foldLittleEndianU32(hash, kReplayFormatVersion);
        hash = foldLittleEndianU64(hash, seed);
        hash = foldLittleEndianU64(hash, schemaDigest);
        hash = foldLittleEndianU32(hash, tickRateHz);
        return hash;
    }

    private static computeFrameDigest(
        previousDigest: bigint,
        tick: bigint,
        inputBytes: Uint8Array,
        stateDigest: bigint,
        rngState: bigint,
    ): bigint {
        let hash = foldLittleEndianU64(previousDigest, tick);
        hash = foldLengthPrefixedBytes(hash, inputBytes);
        hash = foldLittleEndianU64(hash, stateDigest);
        hash = foldLittleEndianU64(hash, rngState);
        return hash;
    }
}
