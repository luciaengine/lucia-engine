// Simulation input and state-hash recorder adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#pragma once

#include "Types/Types.h"

#include <cstdint>
#include <span>
#include <vector>

namespace GameEngine::Networking
{

struct SimInputFrame
{
    uint32 Tick = 0;
    uint32 PlayerId = 0;
    uint32 ButtonsMask = 0;
    float32 MoveX = 0.0f;
    float32 MoveY = 0.0f;
    float32 AimYaw = 0.0f;
    float32 AimPitch = 0.0f;
    std::vector<uint8> Payload;

    bool operator==(const SimInputFrame& other) const = default;
};

struct SimTickHash
{
    uint32 Tick = 0;
    uint64 PhysicsHash = 0;
    uint64 EntityHash = 0;

    bool operator==(const SimTickHash& other) const = default;
};

struct SimDesyncReport
{
    bool Desynced = false;
    uint32 Tick = 0;
    uint64 ExpectedPhysicsHash = 0;
    uint64 ActualPhysicsHash = 0;
    uint64 ExpectedEntityHash = 0;
    uint64 ActualEntityHash = 0;
};

// Records deterministic fixed-tick inputs and per-tick verification hashes,
// supports binary roundtrip serialization, and detects the exact first desync tick.
class SimRecorder
{
  public:
    void Clear();
    void SetTickRateHz(uint32 tickRateHz) { m_TickRateHz = tickRateHz; }
    uint32 GetTickRateHz() const { return m_TickRateHz; }

    void RecordInput(const SimInputFrame& frame);
    void RecordTickHash(const SimTickHash& hash);

    std::span<const SimInputFrame> GetInputs() const { return m_Inputs; }
    std::span<const SimTickHash> GetTickHashes() const { return m_Hashes; }

    std::vector<SimInputFrame> InputsForTick(uint32 tick) const;
    SimDesyncReport CompareTickHashes(std::span<const SimTickHash> actualHashes) const;

    std::vector<uint8> Serialize() const;
    bool Deserialize(std::span<const uint8> bytes);

  private:
    uint32 m_TickRateHz = 60u;
    std::vector<SimInputFrame> m_Inputs;
    std::vector<SimTickHash> m_Hashes;
};

} // namespace GameEngine::Networking
