import assert from 'node:assert/strict';
import test from 'node:test';
import {
    boolValue,
    bytesValue,
    computeSchemaDigest,
    DeterministicRng,
    float64Value,
    int64Value,
    isValidStatePath,
    ReplayVerifier,
    stringValue,
    TickClock,
    TransactionalState,
    TransactionStatus,
    ValueKind,
} from '../dist/src/simulation/transactional-state.js';

test('validates canonical hierarchical state paths', () => {
    assert.equal(isValidStatePath(''), false);
    assert.equal(isValidStatePath('/'), false);
    assert.equal(isValidStatePath('/player/health'), false);
    assert.equal(isValidStatePath('player/health/'), false);
    assert.equal(isValidStatePath('player//health'), false);
    assert.equal(isValidStatePath('player/   /health'), false);
    assert.equal(isValidStatePath('player\0health'), false);
    assert.equal(isValidStatePath('player/health'), true);
    assert.equal(isValidStatePath('world/region_0/weather'), true);
});

test('commits atomically, detects OCC conflicts, and tracks ancestor versions', () => {
    const store = new TransactionalState();
    const listenerEvents = [];
    const listenerId = store.addListener('player', (events) => {
        for (const event of events) listenerEvents.push(event.path);
    });

    const seedTx = store.beginTransaction();
    seedTx.write('player/health', int64Value(100n));
    seedTx.write('player/mana', int64Value(50n));
    seedTx.write('world/day', int64Value(1n));
    assert.equal(store.tryCommit(seedTx).status, TransactionStatus.Committed);
    assert.deepEqual(listenerEvents, ['player/health', 'player/mana']);
    assert.equal(store.getVersion('player'), 1n);

    const first = store.beginTransaction();
    const second = store.beginTransaction();
    assert.deepEqual(first.read('player/health'), int64Value(100n));
    assert.deepEqual(second.read('player/health'), int64Value(100n));

    first.write('player/health', int64Value(80n));
    assert.equal(store.tryCommit(first).status, TransactionStatus.Committed);

    second.write('player/health', int64Value(40n));
    second.write('player/mana', int64Value(0n));
    const conflict = store.tryCommit(second);
    assert.equal(conflict.status, TransactionStatus.Conflict);
    assert.equal(conflict.conflictPath, 'player/health');
    assert.equal(conflict.expectedVersion, 1n);
    assert.equal(conflict.actualVersion, 2n);
    assert.deepEqual(store.get('player/health'), int64Value(80n));
    assert.deepEqual(store.get('player/mana'), int64Value(50n));

    // Disjoint sibling commits cleanly while pinned ancestor conflicts.
    const manaTx = store.beginTransaction();
    assert.deepEqual(manaTx.read('player/mana'), int64Value(50n));
    manaTx.write('player/mana', int64Value(25n));
    assert.equal(store.tryCommit(manaTx).status, TransactionStatus.Committed);

    const staleParent = store.beginTransaction();
    staleParent.expectVersion('player', 1n);
    staleParent.write('player/stamina', int64Value(75n));
    assert.equal(store.tryCommit(staleParent).status, TransactionStatus.Conflict);
    assert.equal(store.get('player/stamina'), undefined);
    assert.equal(store.removeListener(listenerId), true);
});

test('nested attempt scopes commit and roll back cleanly', () => {
    const store = new TransactionalState();
    const tx = store.beginTransaction();
    tx.write('quest/stage', int64Value(1n));
    const kept = tx.attempt(() => {
        tx.write('quest/stage', int64Value(2n));
        const rolled = tx.attempt(() => {
            tx.write('quest/stage', int64Value(99n));
            tx.write('quest/invalid', boolValue(true));
            return false;
        });
        assert.equal(rolled, false);
        assert.deepEqual(tx.read('quest/stage'), int64Value(2n));
        assert.equal(tx.read('quest/invalid'), undefined);
        return true;
    });
    assert.equal(kept, true);
    assert.equal(tx.attemptDepth, 0);
    assert.equal(store.tryCommit(tx).status, TransactionStatus.Committed);
    assert.deepEqual(store.get('quest/stage'), int64Value(2n));
    assert.equal(store.get('quest/invalid'), undefined);
});

test('enforces order-independent schema digests and value kinds', () => {
    const schemaA = [
        { path: 'actor/hp', kind: ValueKind.Int64 },
        { path: 'actor/name', kind: ValueKind.String },
        { path: 'actor/blob', kind: ValueKind.Bytes },
    ];
    const schemaB = [schemaA[2], schemaA[0], schemaA[1]];
    const digestA = computeSchemaDigest(schemaA);
    assert.equal(digestA, computeSchemaDigest(schemaB));

    const store = new TransactionalState();
    assert.equal(store.setSchema(schemaA, digestA ^ 1n), false);
    assert.equal(store.setSchema(schemaA, digestA), true);
    assert.equal(store.validateSchemaDigest(digestA), true);

    const wrongKind = store.beginTransaction();
    wrongKind.write('actor/hp', float64Value(10.0));
    assert.equal(store.tryCommit(wrongKind).status, TransactionStatus.SchemaMismatch);

    const ok = store.beginTransaction();
    ok.write('actor/hp', int64Value(42n));
    ok.write('actor/name', stringValue('scout'));
    ok.write('actor/blob', bytesValue(Uint8Array.of(1, 2, 3)));
    assert.equal(store.tryCommit(ok).status, TransactionStatus.Committed);
});

test('deterministic tick clock, SplitMix64 PRNG, and LSIM replay verification', () => {
    const clock = new TickClock(60);
    let ticks = 0n;
    for (let step = 0; step < 60; ++step) ticks += clock.advanceNanoseconds(16_666_666n);
    assert.equal(ticks, 59n);
    assert.equal(clock.advanceNanoseconds(40n), 1n);
    assert.equal(clock.tick, 60n);
    assert.equal(clock.subTickRemainder, 0n);

    const run = (seed, drift) => {
        const schema = [{ path: 'pos', kind: ValueKind.Int64 }];
        const digest = computeSchemaDigest(schema);
        const store = new TransactionalState();
        store.setSchema(schema, digest);
        const rng = new DeterministicRng(seed);
        const verifier = new ReplayVerifier(seed, digest, 60);
        let pos = 0n;
        for (let step = 0; step < 8; ++step) {
            pos += rng.nextRange(-5n, 6n);
            if (drift && step === 3) pos += 1n;
            const tx = store.beginTransaction();
            tx.write('pos', int64Value(pos));
            assert.equal(store.tryCommit(tx).status, TransactionStatus.Committed);
            verifier.recordFrame(BigInt(step), Uint8Array.of(step), store.computeStateDigest(), rng.state);
        }
        return verifier;
    };

    const baseline = run(0x123456789abcdef0n, false);
    const repeat = run(0x123456789abcdef0n, false);
    const drifted = run(0x123456789abcdef0n, true);

    assert.equal(baseline.rollingDigest, repeat.rollingDigest);
    assert.equal(baseline.verify(repeat).diverged, false);

    const driftReport = baseline.verify(drifted);
    assert.equal(driftReport.diverged, true);
    assert.equal(driftReport.firstDivergentTick, 3n);

    const encoded = baseline.serialize();
    const decoded = new ReplayVerifier();
    assert.equal(decoded.deserialize(encoded), true);
    assert.equal(decoded.rollingDigest, baseline.rollingDigest);
    assert.equal(baseline.verify(decoded).diverged, false);

    const tampered = new Uint8Array(encoded);
    tampered[tampered.length - 1] ^= 0xff;
    assert.equal(new ReplayVerifier().deserialize(tampered), false);
});
