// Deterministic physics rollback snapshot format inspired by Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#pragma once

#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <span>
#include <vector>

namespace GameEngine::Networking
{

inline constexpr uint32 kPhysicsSnapshotMagic = 0x5348504Cu; // 'LPHS'
inline constexpr uint32 kPhysicsSnapshotVersion = 1u;

struct PhysicsBodySnapshot
{
    uint64 BodyId = 0;
    Mathematics::Vector3 Position{};
    Mathematics::Quaternion Orientation = Mathematics::Quaternion::Identity();
    Mathematics::Vector3 LinearVelocity{};
    Mathematics::Vector3 AngularVelocity{};
    uint32 Flags = 0;
    bool IsAwake = true;

    bool operator==(const PhysicsBodySnapshot& other) const;
};

struct PhysicsWorldSnapshot
{
    uint32 Tick = 0;
    uint32 LayoutHash = 0;
    Mathematics::Vector3 Gravity{0.0f, -9.81f, 0.0f};
    std::vector<PhysicsBodySnapshot> Bodies;
    std::vector<uint8> OpaqueSolverBlob;

    uint64 ComputeStateHash() const;
    bool operator==(const PhysicsWorldSnapshot& other) const;
};

// Binary capture/restore helper and ring buffer for fixed-tick rollback windows.
class PhysicsSnapshotBuffer
{
  public:
    explicit PhysicsSnapshotBuffer(size_t maxFrames = 64u);

    void Capture(const PhysicsWorldSnapshot& snapshot);
    const PhysicsWorldSnapshot* FindTick(uint32 tick) const;
    bool RestoreTick(uint32 tick, PhysicsWorldSnapshot& outSnapshot) const;
    void Clear();

    static std::vector<uint8> Encode(const PhysicsWorldSnapshot& snapshot);
    static bool Decode(std::span<const uint8> bytes, PhysicsWorldSnapshot& outSnapshot);

  private:
    size_t m_MaxFrames = 64u;
    std::vector<PhysicsWorldSnapshot> m_Frames;
};

} // namespace GameEngine::Networking
