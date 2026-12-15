// Simulation input and state-hash recorder adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#include "Networking/SimRecorder.h"

#include "Types/LittleEndianReader.h"
#include "Types/LittleEndianWriter.h"

#include <bit>
#include <cstring>

namespace GameEngine::Networking
{
namespace
{

constexpr uint32 kSimRecorderMagic = 0x524D4953u; // 'SIMR'
constexpr uint32 kSimRecorderVersion = 1u;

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

} // namespace

void SimRecorder::Clear()
{
    m_Inputs.clear();
    m_Hashes.clear();
}

void SimRecorder::RecordInput(const SimInputFrame& frame)
{
    m_Inputs.push_back(frame);
}

void SimRecorder::RecordTickHash(const SimTickHash& hash)
{
    m_Hashes.push_back(hash);
}

std::vector<SimInputFrame> SimRecorder::InputsForTick(uint32 tick) const
{
    std::vector<SimInputFrame> out;
    for (const SimInputFrame& frame : m_Inputs)
    {
        if (frame.Tick == tick)
            out.push_back(frame);
    }
    return out;
}

SimDesyncReport SimRecorder::CompareTickHashes(std::span<const SimTickHash> actualHashes) const
{
    const size_t count = std::min(m_Hashes.size(), actualHashes.size());
    for (size_t i = 0; i < count; ++i)
    {
        const SimTickHash& expected = m_Hashes[i];
        const SimTickHash& actual = actualHashes[i];
        if (expected.Tick != actual.Tick || expected.PhysicsHash != actual.PhysicsHash ||
            expected.EntityHash != actual.EntityHash)
        {
            return SimDesyncReport{
                true,
                expected.Tick,
                expected.PhysicsHash,
                actual.PhysicsHash,
                expected.EntityHash,
                actual.EntityHash,
            };
        }
    }
    if (m_Hashes.size() != actualHashes.size())
    {
        const uint32 tick = count < m_Hashes.size() ? m_Hashes[count].Tick : actualHashes[count].Tick;
        return SimDesyncReport{
            true,
            tick,
            count < m_Hashes.size() ? m_Hashes[count].PhysicsHash : 0ull,
            count < actualHashes.size() ? actualHashes[count].PhysicsHash : 0ull,
            count < m_Hashes.size() ? m_Hashes[count].EntityHash : 0ull,
            count < actualHashes.size() ? actualHashes[count].EntityHash : 0ull,
        };
    }
    return SimDesyncReport{};
}

std::vector<uint8> SimRecorder::Serialize() const
{
    std::vector<uint8> out;
    LittleEndianWriter w(out);
    w.Write<uint32>(kSimRecorderMagic);
    w.Write<uint32>(kSimRecorderVersion);
    w.Write<uint32>(m_TickRateHz);
    w.Write<uint32>(static_cast<uint32>(m_Inputs.size()));
    w.Write<uint32>(static_cast<uint32>(m_Hashes.size()));

    for (const SimInputFrame& frame : m_Inputs)
    {
        w.Write<uint32>(frame.Tick);
        w.Write<uint32>(frame.PlayerId);
        w.Write<uint32>(frame.ButtonsMask);
        WriteFloat32(w, frame.MoveX);
        WriteFloat32(w, frame.MoveY);
        WriteFloat32(w, frame.AimYaw);
        WriteFloat32(w, frame.AimPitch);
        w.Write<uint32>(static_cast<uint32>(frame.Payload.size()));
        out.insert(out.end(), frame.Payload.begin(), frame.Payload.end());
    }

    for (const SimTickHash& hash : m_Hashes)
    {
        w.Write<uint32>(hash.Tick);
        w.Write<uint64>(hash.PhysicsHash);
        w.Write<uint64>(hash.EntityHash);
    }
    return out;
}

bool SimRecorder::Deserialize(std::span<const uint8> bytes)
{
    LittleEndianReader r(bytes);
    uint32 magic = 0;
    uint32 version = 0;
    uint32 tickRate = 0;
    uint32 inputCount = 0;
    uint32 hashCount = 0;
    if (!r.Read(magic) || magic != kSimRecorderMagic || !r.Read(version) ||
        version != kSimRecorderVersion || !r.Read(tickRate) || !r.Read(inputCount) ||
        !r.Read(hashCount))
    {
        return false;
    }

    std::vector<SimInputFrame> inputs;
    inputs.reserve(inputCount);
    for (uint32 i = 0; i < inputCount; ++i)
    {
        SimInputFrame frame;
        uint32 payloadLen = 0;
        if (!r.Read(frame.Tick) || !r.Read(frame.PlayerId) || !r.Read(frame.ButtonsMask) ||
            !ReadFloat32(r, frame.MoveX) || !ReadFloat32(r, frame.MoveY) ||
            !ReadFloat32(r, frame.AimYaw) || !ReadFloat32(r, frame.AimPitch) ||
            !r.Read(payloadLen))
        {
            return false;
        }
        const uint8* payloadPtr = nullptr;
        if (!r.Take(payloadLen, payloadPtr))
            return false;
        frame.Payload.assign(payloadPtr, payloadPtr + payloadLen);
        inputs.push_back(std::move(frame));
    }

    std::vector<SimTickHash> hashes;
    hashes.reserve(hashCount);
    for (uint32 i = 0; i < hashCount; ++i)
    {
        SimTickHash hash;
        if (!r.Read(hash.Tick) || !r.Read(hash.PhysicsHash) || !r.Read(hash.EntityHash))
            return false;
        hashes.push_back(hash);
    }

    if (!r.AtEnd())
        return false;

    m_TickRateHz = tickRate;
    m_Inputs = std::move(inputs);
    m_Hashes = std::move(hashes);
    return true;
}

} // namespace GameEngine::Networking
