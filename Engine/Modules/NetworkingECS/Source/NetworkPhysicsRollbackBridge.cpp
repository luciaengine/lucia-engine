#include "NetworkingECS/NetworkPhysicsRollbackBridge.h"

#include "Physics/PhysicsWorld.h"
#include "Types/Fnv1a.h"
#include "Types/LittleEndianReader.h"
#include "Types/LittleEndianWriter.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <vector>

namespace GameEngine::NetworkingECS
{

namespace
{

constexpr uint32 kBridgeBlobMagic = 0x4C524231u; // 'LRB1'
constexpr uint32 kBridgeBlobVersion = 1u;
constexpr uint8 kBridgeFlagExactPositions = 1u << 0u;
constexpr uint8 kBridgeFlagSolverState = 1u << 1u;
constexpr double kRestoredPositionMatchTolerance = 1.0e-9;

struct ExactBodyPosition
{
    uint64 NetId = 0ull;
    Mathematics::WorldPosition Position{};
};

struct ParsedBridgeEnvelope
{
    std::vector<ExactBodyPosition> Positions;
    std::span<const uint8> SolverState;
    bool HasExactPositions = false;
    bool HasSolverState = false;
};

void WriteFloat64(LittleEndianWriter& writer, double value)
{
    writer.Write<uint64>(std::bit_cast<uint64>(value));
}

bool ReadFloat64(LittleEndianReader& reader, double& outValue)
{
    uint64 bits = 0ull;
    if (!reader.Read(bits))
        return false;
    outValue = std::bit_cast<double>(bits);
    return true;
}

double WorldPositionDistance(const Mathematics::WorldPosition& a, const Mathematics::WorldPosition& b)
{
    const double dx = a.X - b.X;
    const double dy = a.Y - b.Y;
    const double dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

const Networking::PhysicsBodySnapshot* FindBodySnapshot(const Networking::PhysicsWorldSnapshot& snap,
                                                        uint64 netId)
{
    for (const auto& b : snap.Bodies)
    {
        if (b.BodyId == netId)
            return &b;
    }
    return nullptr;
}

const Mathematics::WorldPosition* FindExactPosition(std::span<const ExactBodyPosition> positions,
                                                    uint64 netId)
{
    const auto it = std::lower_bound(
        positions.begin(),
        positions.end(),
        netId,
        [](const ExactBodyPosition& entry, uint64 id) { return entry.NetId < id; });
    if (it != positions.end() && it->NetId == netId)
        return &it->Position;
    return nullptr;
}

Mathematics::WorldPosition ResolveBodyWorldPosition(const Networking::PhysicsBodySnapshot& bodySnap,
                                                    const ParsedBridgeEnvelope& envelope)
{
    if (envelope.HasExactPositions)
    {
        if (const Mathematics::WorldPosition* exact = FindExactPosition(envelope.Positions, bodySnap.BodyId))
            return *exact;
    }
    return Mathematics::WorldPosition::FromVector3(bodySnap.Position);
}

void EncodeBridgeEnvelope(std::span<const ExactBodyPosition> exactPositions,
                          std::span<const uint8> solverState,
                          std::vector<uint8>& outBytes)
{
    outBytes.clear();
    if (exactPositions.empty() && solverState.empty())
        return;

    std::vector<uint8> payload;
    uint8 flags = 0u;
    LittleEndianWriter payloadWriter(payload);

    if (!exactPositions.empty() && exactPositions.size() <= std::numeric_limits<uint32>::max())
    {
        flags |= kBridgeFlagExactPositions;
        payloadWriter.Write<uint32>(static_cast<uint32>(exactPositions.size()));
        for (const ExactBodyPosition& entry : exactPositions)
        {
            payloadWriter.Write<uint64>(entry.NetId);
            WriteFloat64(payloadWriter, entry.Position.X);
            WriteFloat64(payloadWriter, entry.Position.Y);
            WriteFloat64(payloadWriter, entry.Position.Z);
        }
    }

    if (!solverState.empty() && solverState.size() <= std::numeric_limits<uint32>::max())
    {
        flags |= kBridgeFlagSolverState;
        payloadWriter.Write<uint32>(static_cast<uint32>(solverState.size()));
        payload.insert(payload.end(), solverState.begin(), solverState.end());
    }

    if (flags == 0u || payload.size() > std::numeric_limits<uint32>::max())
        return;

    const uint64 payloadHash = Hashing::Fnv1a64(payload.data(), payload.size());
    outBytes.reserve(24u + payload.size());
    LittleEndianWriter writer(outBytes);
    writer.Write<uint32>(kBridgeBlobMagic);
    writer.Write<uint32>(kBridgeBlobVersion);
    writer.Write<uint8>(flags);
    writer.Write<uint8>(0u);
    writer.Write<uint16>(0u);
    writer.Write<uint32>(static_cast<uint32>(payload.size()));
    writer.Write<uint64>(payloadHash);
    outBytes.insert(outBytes.end(), payload.begin(), payload.end());
}

bool ParseBridgeEnvelope(std::span<const uint8> bytes, ParsedBridgeEnvelope& outEnvelope)
{
    outEnvelope = {};
    if (bytes.empty())
        return false;

    LittleEndianReader headerReader(bytes);
    uint32 magic = 0u;
    uint32 version = 0u;
    uint8 flags = 0u;
    uint8 reserved0 = 0u;
    uint16 reserved1 = 0u;
    uint32 payloadSize = 0u;
    uint64 payloadHash = 0ull;
    if (!headerReader.Read(magic) || magic != kBridgeBlobMagic ||
        !headerReader.Read(version) || version != kBridgeBlobVersion ||
        !headerReader.Read(flags) || !headerReader.Read(reserved0) || reserved0 != 0u ||
        !headerReader.Read(reserved1) || reserved1 != 0u ||
        !headerReader.Read(payloadSize) || !headerReader.Read(payloadHash))
    {
        return false;
    }

    constexpr uint8 kKnownFlags = static_cast<uint8>(kBridgeFlagExactPositions | kBridgeFlagSolverState);
    if ((flags & ~kKnownFlags) != 0u)
        return false;

    const uint8* payloadPtr = nullptr;
    if (!headerReader.Take(payloadSize, payloadPtr) || !headerReader.AtEnd())
        return false;
    if (Hashing::Fnv1a64(payloadPtr, payloadSize) != payloadHash)
        return false;

    LittleEndianReader payloadReader(std::span<const uint8>(payloadPtr, payloadSize));
    if ((flags & kBridgeFlagExactPositions) != 0u)
    {
        uint32 posCount = 0u;
        if (!payloadReader.Read(posCount))
            return false;
        const size_t remaining = payloadSize - payloadReader.Offset();
        constexpr size_t kEntryBytes = sizeof(uint64) + 3u * sizeof(double);
        if (static_cast<size_t>(posCount) > remaining / kEntryBytes)
            return false;
        outEnvelope.Positions.reserve(posCount);
        for (uint32 i = 0u; i < posCount; ++i)
        {
            ExactBodyPosition entry{};
            if (!payloadReader.Read(entry.NetId) ||
                !ReadFloat64(payloadReader, entry.Position.X) ||
                !ReadFloat64(payloadReader, entry.Position.Y) ||
                !ReadFloat64(payloadReader, entry.Position.Z))
            {
                return false;
            }
            outEnvelope.Positions.push_back(entry);
        }
        std::sort(outEnvelope.Positions.begin(),
                  outEnvelope.Positions.end(),
                  [](const ExactBodyPosition& a, const ExactBodyPosition& b) { return a.NetId < b.NetId; });
        outEnvelope.HasExactPositions = true;
    }

    if ((flags & kBridgeFlagSolverState) != 0u)
    {
        uint32 solverSize = 0u;
        const uint8* solverPtr = nullptr;
        if (!payloadReader.Read(solverSize) || !payloadReader.Take(solverSize, solverPtr))
            return false;
        outEnvelope.SolverState = std::span<const uint8>(solverPtr, solverSize);
        outEnvelope.HasSolverState = (solverSize > 0u);
    }

    return payloadReader.AtEnd();
}

void ApplySingleBodyState(Physics::PhysicsWorld& physicsWorld,
                          Physics::BodyHandle bodyHandle,
                          const Networking::PhysicsBodySnapshot& bodySnap,
                          const Mathematics::WorldPosition& worldPosition)
{
    Physics::Transform tx{};
    tx.position = worldPosition;
    tx.rotation = bodySnap.Orientation;
    const Physics::ActivationMode activation =
        bodySnap.IsAwake ? Physics::ActivationMode::Activate : Physics::ActivationMode::DontActivate;
    physicsWorld.SetBodyTransform(bodyHandle, tx, activation);
    physicsWorld.SetLinearVelocity(bodyHandle, bodySnap.LinearVelocity);
    physicsWorld.SetAngularVelocity(bodyHandle, bodySnap.AngularVelocity);
    if (!bodySnap.IsAwake)
        physicsWorld.SetBodyActive(bodyHandle, false);
}

} // namespace

NetworkPhysicsRollbackBridge::NetworkPhysicsRollbackBridge(uint32 maxHistoryFrames)
    : m_History(maxHistoryFrames)
{
}

Networking::PhysicsWorldSnapshot NetworkPhysicsRollbackBridge::CaptureSnapshot(
    const Physics::PhysicsWorld& physicsWorld, uint32 tick,
    std::span<const RollbackBodyBinding> bodies)
{
    Networking::PhysicsWorldSnapshot snapshot{};
    snapshot.Tick = tick;
    snapshot.Bodies.reserve(bodies.size());

    std::vector<ExactBodyPosition> exactPositions;
    exactPositions.reserve(bodies.size());

    for (const RollbackBodyBinding& binding : bodies)
    {
        if (binding.NetId == 0ull || !physicsWorld.IsBodyValid(binding.Body))
            continue;

        const Physics::Transform tx = physicsWorld.GetBodyTransform(binding.Body);
        const Physics::Vector3 linVel = physicsWorld.GetLinearVelocity(binding.Body);
        const Physics::Vector3 angVel = physicsWorld.GetAngularVelocity(binding.Body);

        Networking::PhysicsBodySnapshot entry{};
        entry.BodyId = binding.NetId;
        // Narrowed float32 copy kept for Networking::PhysicsBodySnapshot wire compatibility;
        // exact 64-bit WorldPosition coordinates are preserved inside OpaqueSolverBlob below.
        entry.Position = Mathematics::Vector3(static_cast<float32>(tx.position.X),
                                              static_cast<float32>(tx.position.Y),
                                              static_cast<float32>(tx.position.Z));
        entry.Orientation = tx.rotation;
        entry.LinearVelocity = linVel;
        entry.AngularVelocity = angVel;
        entry.IsAwake = physicsWorld.IsBodyActive(binding.Body);
        snapshot.Bodies.push_back(entry);

        exactPositions.push_back(ExactBodyPosition{binding.NetId, tx.position});
    }

    std::sort(snapshot.Bodies.begin(),
              snapshot.Bodies.end(),
              [](const Networking::PhysicsBodySnapshot& a, const Networking::PhysicsBodySnapshot& b)
              { return a.BodyId < b.BodyId; });
    std::sort(exactPositions.begin(),
              exactPositions.end(),
              [](const ExactBodyPosition& a, const ExactBodyPosition& b) { return a.NetId < b.NetId; });

    std::vector<uint8> solverState;
    (void)physicsWorld.SaveSolverState(solverState, Physics::SolverStateMask::All);
    EncodeBridgeEnvelope(exactPositions, solverState, snapshot.OpaqueSolverBlob);

    m_History.Capture(snapshot);
    return snapshot;
}

bool NetworkPhysicsRollbackBridge::TryExtractExactPosition(const Networking::PhysicsWorldSnapshot& snapshot,
                                                           uint64 netId,
                                                           Mathematics::WorldPosition& outPosition)
{
    ParsedBridgeEnvelope envelope{};
    if (!ParseBridgeEnvelope(snapshot.OpaqueSolverBlob, envelope) || !envelope.HasExactPositions)
        return false;
    if (const Mathematics::WorldPosition* exact = FindExactPosition(envelope.Positions, netId))
    {
        outPosition = *exact;
        return true;
    }
    return false;
}

bool NetworkPhysicsRollbackBridge::TryExtractSolverState(const Networking::PhysicsWorldSnapshot& snapshot,
                                                         std::span<const uint8>& outSolverState)
{
    outSolverState = {};
    ParsedBridgeEnvelope envelope{};
    if (!ParseBridgeEnvelope(snapshot.OpaqueSolverBlob, envelope) || !envelope.HasSolverState)
        return false;
    outSolverState = envelope.SolverState;
    return true;
}

bool NetworkPhysicsRollbackBridge::ApplySnapshotInternal(Physics::PhysicsWorld& physicsWorld,
                                                         const Networking::PhysicsWorldSnapshot& snapshot,
                                                         std::span<const RollbackBodyBinding> bodies,
                                                         bool& outRestoredSolverState) const
{
    outRestoredSolverState = false;
    ParsedBridgeEnvelope envelope{};
    const bool hasEnvelope = ParseBridgeEnvelope(snapshot.OpaqueSolverBlob, envelope);

    if (hasEnvelope && envelope.HasSolverState)
        outRestoredSolverState = physicsWorld.RestoreSolverState(envelope.SolverState);

    bool appliedAny = outRestoredSolverState;
    for (const RollbackBodyBinding& binding : bodies)
    {
        if (binding.NetId == 0ull || !physicsWorld.IsBodyValid(binding.Body))
            continue;

        const auto* bodySnap = FindBodySnapshot(snapshot, binding.NetId);
        if (!bodySnap)
            continue;

        const Mathematics::WorldPosition targetPosition = ResolveBodyWorldPosition(*bodySnap, envelope);
        if (outRestoredSolverState)
        {
            // Keep restored solver contacts, warm-start impulses, constraints, and sleeping islands intact
            // when the solver state already placed this body at its exact snapshot coordinates.
            const Mathematics::WorldPosition restoredPosition = physicsWorld.GetBodyTransform(binding.Body).position;
            if (WorldPositionDistance(restoredPosition, targetPosition) <= kRestoredPositionMatchTolerance)
            {
                appliedAny = true;
                continue;
            }
        }

        ApplySingleBodyState(physicsWorld, binding.Body, *bodySnap, targetPosition);
        appliedAny = true;
    }
    return appliedAny;
}

bool NetworkPhysicsRollbackBridge::ApplySnapshot(Physics::PhysicsWorld& physicsWorld,
                                                 const Networking::PhysicsWorldSnapshot& snapshot,
                                                 std::span<const RollbackBodyBinding> bodies) const
{
    bool restoredSolver = false;
    return ApplySnapshotInternal(physicsWorld, snapshot, bodies, restoredSolver);
}

RollbackReconcileResult NetworkPhysicsRollbackBridge::ReconcileAndResimulate(
    Physics::PhysicsWorld& physicsWorld,
    const Networking::PhysicsWorldSnapshot& authoritativeSnapshot,
    uint32 currentTick,
    float32 fixedDeltaSeconds,
    float32 positionErrorThreshold,
    std::span<const RollbackBodyBinding> bodies,
    const std::function<void(uint32 tick, float32 dt)>& onBeforeStep)
{
    RollbackReconcileResult result{};

    const auto* localAtTick = m_History.FindTick(authoritativeSnapshot.Tick);
    bool needsCorrection = (localAtTick == nullptr);

    if (localAtTick)
    {
        ParsedBridgeEnvelope authEnvelope{};
        ParsedBridgeEnvelope localEnvelope{};
        (void)ParseBridgeEnvelope(authoritativeSnapshot.OpaqueSolverBlob, authEnvelope);
        (void)ParseBridgeEnvelope(localAtTick->OpaqueSolverBlob, localEnvelope);

        double maxErrorF64 = 0.0;
        const double thresholdF64 = static_cast<double>(positionErrorThreshold);

        for (const auto& authBody : authoritativeSnapshot.Bodies)
        {
            const auto* localBody = FindBodySnapshot(*localAtTick, authBody.BodyId);
            if (!localBody)
            {
                needsCorrection = true;
                break;
            }
            const Mathematics::WorldPosition authPos = ResolveBodyWorldPosition(authBody, authEnvelope);
            const Mathematics::WorldPosition localPos = ResolveBodyWorldPosition(*localBody, localEnvelope);
            const double dist = WorldPositionDistance(authPos, localPos);
            maxErrorF64 = std::max(maxErrorF64, dist);
            if (dist > thresholdF64)
                needsCorrection = true;
        }
        result.MaxPositionError = static_cast<float32>(maxErrorF64);
    }

    if (!needsCorrection)
        return result;

    result.Corrected = ApplySnapshotInternal(physicsWorld,
                                             authoritativeSnapshot,
                                             bodies,
                                             result.RestoredOpaqueSolverState);
    if (!result.Corrected)
        return result;

    m_History.Capture(authoritativeSnapshot);

    if (currentTick > authoritativeSnapshot.Tick && fixedDeltaSeconds > 0.0f)
    {
        for (uint32 tick = authoritativeSnapshot.Tick + 1u; tick <= currentTick; ++tick)
        {
            if (onBeforeStep)
                onBeforeStep(tick, fixedDeltaSeconds);
            physicsWorld.Step(fixedDeltaSeconds);
            CaptureSnapshot(physicsWorld, tick, bodies);
            ++result.ResimulatedTicks;
        }
    }

    return result;
}

} // namespace GameEngine::NetworkingECS
