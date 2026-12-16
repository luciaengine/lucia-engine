// Deterministic physics rollback snapshot format inspired by Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#include "Networking/PhysicsRollback.h"

#include "Types/Fnv1a.h"
#include "Types/LittleEndianReader.h"
#include "Types/LittleEndianWriter.h"

#include <algorithm>
#include <bit>

namespace GameEngine::Networking
{
namespace
{

bool Vec3Equal(const Mathematics::Vector3& a, const Mathematics::Vector3& b)
{
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

void WriteFloat32(LittleEndianWriter& w, float32 v)
{
    w.Write<uint32>(std::bit_cast<uint32>(v));
}

bool ReadFloat32(LittleEndianReader& r, float32& out)
{
    uint32 bits = 0;
    if (!r.Read(bits))
        return false;
    out = std::bit_cast<float32>(bits);
    return true;
}

void WriteVec3(LittleEndianWriter& w, const Mathematics::Vector3& v)
{
    WriteFloat32(w, v.x);
    WriteFloat32(w, v.y);
    WriteFloat32(w, v.z);
}

bool ReadVec3(LittleEndianReader& r, Mathematics::Vector3& out)
{
    return ReadFloat32(r, out.x) && ReadFloat32(r, out.y) && ReadFloat32(r, out.z);
}

} // namespace

bool PhysicsBodySnapshot::operator==(const PhysicsBodySnapshot& other) const
{
    const glm::quat& qa = Orientation.GetGLM();
    const glm::quat& qb = other.Orientation.GetGLM();
    return BodyId == other.BodyId && Vec3Equal(Position, other.Position) &&
           qa.w == qb.w && qa.x == qb.x && qa.y == qb.y && qa.z == qb.z &&
           Vec3Equal(LinearVelocity, other.LinearVelocity) &&
           Vec3Equal(AngularVelocity, other.AngularVelocity) && Flags == other.Flags &&
           IsAwake == other.IsAwake;
}

bool PhysicsWorldSnapshot::operator==(const PhysicsWorldSnapshot& other) const
{
    return Tick == other.Tick && LayoutHash == other.LayoutHash &&
           Vec3Equal(Gravity, other.Gravity) && Bodies == other.Bodies &&
           OpaqueSolverBlob == other.OpaqueSolverBlob;
}

uint64 PhysicsWorldSnapshot::ComputeStateHash() const
{
    uint64 h = Hashing::kFnv1a64OffsetBasis;
    h = Hashing::Fnv1a64Value(h, Tick);
    h = Hashing::Fnv1a64Value(h, LayoutHash);
    h = Hashing::Fnv1a64Value(h, Gravity.x);
    h = Hashing::Fnv1a64Value(h, Gravity.y);
    h = Hashing::Fnv1a64Value(h, Gravity.z);
    h = Hashing::Fnv1a64Value(h, static_cast<uint64>(Bodies.size()));
    for (const PhysicsBodySnapshot& b : Bodies)
    {
        h = Hashing::Fnv1a64Value(h, b.BodyId);
        h = Hashing::Fnv1a64Value(h, b.Position.x);
        h = Hashing::Fnv1a64Value(h, b.Position.y);
        h = Hashing::Fnv1a64Value(h, b.Position.z);
        const glm::quat& q = b.Orientation.GetGLM();
        h = Hashing::Fnv1a64Value(h, q.w);
        h = Hashing::Fnv1a64Value(h, q.x);
        h = Hashing::Fnv1a64Value(h, q.y);
        h = Hashing::Fnv1a64Value(h, q.z);
        h = Hashing::Fnv1a64Value(h, b.LinearVelocity.x);
        h = Hashing::Fnv1a64Value(h, b.LinearVelocity.y);
        h = Hashing::Fnv1a64Value(h, b.LinearVelocity.z);
        h = Hashing::Fnv1a64Value(h, b.AngularVelocity.x);
        h = Hashing::Fnv1a64Value(h, b.AngularVelocity.y);
        h = Hashing::Fnv1a64Value(h, b.AngularVelocity.z);
        h = Hashing::Fnv1a64Value(h, b.Flags);
        const uint8 awakeByte = b.IsAwake ? 1u : 0u;
        h = Hashing::Fnv1a64Value(h, awakeByte);
    }
    h = Hashing::Fnv1a64Values(h, OpaqueSolverBlob);
    return h;
}

PhysicsSnapshotBuffer::PhysicsSnapshotBuffer(size_t maxFrames)
    : m_MaxFrames(std::max<size_t>(1u, maxFrames))
{
}

void PhysicsSnapshotBuffer::Capture(const PhysicsWorldSnapshot& snapshot)
{
    for (PhysicsWorldSnapshot& existing : m_Frames)
    {
        if (existing.Tick == snapshot.Tick)
        {
            existing = snapshot;
            return;
        }
    }
    if (m_Frames.size() >= m_MaxFrames)
        m_Frames.erase(m_Frames.begin());
    m_Frames.push_back(snapshot);
}

const PhysicsWorldSnapshot* PhysicsSnapshotBuffer::FindTick(uint32 tick) const
{
    for (const PhysicsWorldSnapshot& frame : m_Frames)
    {
        if (frame.Tick == tick)
            return &frame;
    }
    return nullptr;
}

bool PhysicsSnapshotBuffer::RestoreTick(uint32 tick, PhysicsWorldSnapshot& outSnapshot) const
{
    if (const PhysicsWorldSnapshot* found = FindTick(tick))
    {
        outSnapshot = *found;
        return true;
    }
    return false;
}

void PhysicsSnapshotBuffer::Clear()
{
    m_Frames.clear();
}

std::vector<uint8> PhysicsSnapshotBuffer::Encode(const PhysicsWorldSnapshot& snapshot)
{
    std::vector<uint8> out;
    LittleEndianWriter w(out);
    w.Write<uint32>(kPhysicsSnapshotMagic);
    w.Write<uint32>(kPhysicsSnapshotVersion);
    w.Write<uint32>(snapshot.Tick);
    w.Write<uint32>(snapshot.LayoutHash);
    WriteVec3(w, snapshot.Gravity);
    w.Write<uint32>(static_cast<uint32>(snapshot.Bodies.size()));
    w.Write<uint32>(static_cast<uint32>(snapshot.OpaqueSolverBlob.size()));

    for (const PhysicsBodySnapshot& b : snapshot.Bodies)
    {
        w.Write<uint64>(b.BodyId);
        WriteVec3(w, b.Position);
        const glm::quat& q = b.Orientation.GetGLM();
        WriteFloat32(w, q.w);
        WriteFloat32(w, q.x);
        WriteFloat32(w, q.y);
        WriteFloat32(w, q.z);
        WriteVec3(w, b.LinearVelocity);
        WriteVec3(w, b.AngularVelocity);
        w.Write<uint32>(b.Flags);
        out.push_back(b.IsAwake ? 1u : 0u);
    }
    out.insert(out.end(), snapshot.OpaqueSolverBlob.begin(), snapshot.OpaqueSolverBlob.end());
    return out;
}

bool PhysicsSnapshotBuffer::Decode(std::span<const uint8> bytes, PhysicsWorldSnapshot& outSnapshot)
{
    LittleEndianReader r(bytes);
    uint32 magic = 0;
    uint32 version = 0;
    uint32 bodyCount = 0;
    uint32 blobSize = 0;
    PhysicsWorldSnapshot decoded;
    if (!r.Read(magic) || magic != kPhysicsSnapshotMagic || !r.Read(version) ||
        version != kPhysicsSnapshotVersion || !r.Read(decoded.Tick) ||
        !r.Read(decoded.LayoutHash) || !ReadVec3(r, decoded.Gravity) || !r.Read(bodyCount) ||
        !r.Read(blobSize))
    {
        return false;
    }

    decoded.Bodies.reserve(bodyCount);
    for (uint32 i = 0; i < bodyCount; ++i)
    {
        PhysicsBodySnapshot b;
        float32 qw = 1.0f;
        float32 qx = 0.0f;
        float32 qy = 0.0f;
        float32 qz = 0.0f;
        const uint8* awakeByte = nullptr;
        if (!r.Read(b.BodyId) || !ReadVec3(r, b.Position) || !ReadFloat32(r, qw) ||
            !ReadFloat32(r, qx) || !ReadFloat32(r, qy) || !ReadFloat32(r, qz) ||
            !ReadVec3(r, b.LinearVelocity) || !ReadVec3(r, b.AngularVelocity) ||
            !r.Read(b.Flags) || !r.Take(1u, awakeByte))
        {
            return false;
        }
        b.Orientation = Mathematics::Quaternion(qw, qx, qy, qz);
        b.IsAwake = (*awakeByte != 0u);
        decoded.Bodies.push_back(b);
    }

    const uint8* blobPtr = nullptr;
    if (!r.Take(blobSize, blobPtr) || !r.AtEnd())
        return false;
    decoded.OpaqueSolverBlob.assign(blobPtr, blobPtr + blobSize);

    outSnapshot = std::move(decoded);
    return true;
}

} // namespace GameEngine::Networking
