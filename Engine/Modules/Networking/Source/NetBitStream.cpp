#include "Networking/NetBitStream.h"

#include "Mathematics/Interpolation.h"
#include "Mathematics/Vector4.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>

namespace GameEngine::Networking
{
namespace
{

// Smallest-three 48-bit quaternion packing constants.
// Layout: [2 bits largestIndex][15 bits compA][15 bits compB][15 bits compC][1 bit reserved=0].
// Using an even max value (32766) maps 0.0f exactly to 16383 so identity round-trips bit-exact.
constexpr float32 kInvSqrt2 = 0.7071067811865475244f;
constexpr uint32 kQuatComponentBits = 15u;
constexpr uint32 kQuatMaxQuant = 32766u;
constexpr float32 kQuatHalfRange = 16383.0f;
constexpr float32 kHalfWorldSector = static_cast<float32>(Mathematics::kWorldSectorSize * 0.5);

constexpr uint64 MaskForBits(uint32 bitCount)
{
    if (bitCount >= 64u)
        return ~0ull;
    if (bitCount == 0u)
        return 0ull;
    return (1ull << bitCount) - 1ull;
}

constexpr uint64 ZigZagEncode(int64 value)
{
    const uint64 u = static_cast<uint64>(value);
    const uint64 signMask = static_cast<uint64>(value < 0 ? ~0ull : 0ull);
    return (u << 1u) ^ signMask;
}

constexpr int64 ZigZagDecode(uint64 encoded)
{
    const uint64 magnitude = encoded >> 1u;
    const uint64 signMask = 0ull - (encoded & 1ull);
    return static_cast<int64>(magnitude ^ signMask);
}

enum class WorldPosDeltaMode : uint64
{
    SameSector = 0u,
    SectorDelta = 1u,
    RawFloat64 = 2u,
};

bool WriteLocalAxis(NetBitWriter& writer, float32 localValue, uint32 localBits)
{
    if (localBits == 32u)
        return writer.WriteF32(localValue);
    return writer.WriteQuantizedFloat(localValue, -kHalfWorldSector, kHalfWorldSector, localBits);
}

bool ReadLocalAxis(NetBitReader& reader, uint32 localBits, float32& outLocalValue)
{
    if (localBits == 32u)
        return reader.ReadF32(outLocalValue);
    return reader.ReadQuantizedFloat(-kHalfWorldSector, kHalfWorldSector, localBits, outLocalValue);
}

bool FloatsBitEqual(float32 a, float32 b)
{
    return std::bit_cast<uint32>(a) == std::bit_cast<uint32>(b);
}

} // namespace

// ── NetBitWriter ─────────────────────────────────────────────────────────────

NetBitWriter::NetBitWriter(size_t reserveBytes)
{
    m_Buffer.reserve(reserveBytes);
}

void NetBitWriter::Clear()
{
    m_Buffer.clear();
    m_Accumulator = 0ull;
    m_AccBits = 0u;
    m_Error = false;
}

void NetBitWriter::ReserveBytes(size_t bytes)
{
    m_Buffer.reserve(bytes);
}

void NetBitWriter::FlushWholeBytes()
{
    while (m_AccBits >= 8u)
    {
        m_Buffer.push_back(static_cast<uint8>(m_Accumulator & 0xFFu));
        m_Accumulator >>= 8u;
        m_AccBits -= 8u;
    }
}

bool NetBitWriter::WriteBits(uint64 value, uint32 bitCount)
{
    if (bitCount == 0u || bitCount > 64u)
    {
        m_Error = true;
        return false;
    }

    const uint64 masked = value & MaskForBits(bitCount);
    if (m_AccBits + bitCount <= 64u)
    {
        m_Accumulator |= (masked << m_AccBits);
        m_AccBits += bitCount;
        FlushWholeBytes();
        return true;
    }

    const uint32 space = 64u - m_AccBits;
    m_Accumulator |= (masked << m_AccBits);
    for (uint32 i = 0u; i < 8u; ++i)
    {
        m_Buffer.push_back(static_cast<uint8>(m_Accumulator & 0xFFu));
        m_Accumulator >>= 8u;
    }
    const uint32 remaining = bitCount - space;
    m_Accumulator = masked >> space;
    m_AccBits = remaining;
    return true;
}

bool NetBitWriter::WriteBool(bool value)
{
    return WriteBits(value ? 1ull : 0ull, 1u);
}

bool NetBitWriter::WriteU8(uint8 value)
{
    return WriteBits(value, 8u);
}

bool NetBitWriter::WriteU16(uint16 value)
{
    return WriteBits(value, 16u);
}

bool NetBitWriter::WriteU32(uint32 value)
{
    return WriteBits(value, 32u);
}

bool NetBitWriter::WriteU64(uint64 value)
{
    return WriteBits(value, 64u);
}

bool NetBitWriter::WriteI32(int32 value)
{
    return WriteU32(static_cast<uint32>(value));
}

bool NetBitWriter::WriteI64(int64 value)
{
    return WriteU64(static_cast<uint64>(value));
}

bool NetBitWriter::WriteF32(float32 value)
{
    return WriteU32(std::bit_cast<uint32>(value));
}

bool NetBitWriter::WriteF64(float64 value)
{
    return WriteU64(std::bit_cast<uint64>(value));
}

bool NetBitWriter::WriteBytes(std::span<const uint8> bytes)
{
    for (uint8 b : bytes)
    {
        if (!WriteU8(b))
            return false;
    }
    return true;
}

bool NetBitWriter::WriteVarUInt64(uint64 value)
{
    do
    {
        uint8 chunk = static_cast<uint8>(value & 0x7Fu);
        value >>= 7u;
        if (value != 0ull)
            chunk |= 0x80u;
        if (!WriteU8(chunk))
            return false;
    } while (value != 0ull);
    return true;
}

bool NetBitWriter::WriteVarUInt32(uint32 value)
{
    return WriteVarUInt64(static_cast<uint64>(value));
}

bool NetBitWriter::WriteVarInt64(int64 value)
{
    return WriteVarUInt64(ZigZagEncode(value));
}

bool NetBitWriter::WriteVarInt32(int32 value)
{
    return WriteVarUInt64(ZigZagEncode(static_cast<int64>(value)));
}

bool NetBitWriter::WriteQuantizedFloat(float32 value,
                                       float32 minValue,
                                       float32 maxValue,
                                       uint32 bitCount)
{
    if (bitCount == 0u || bitCount > 32u || !std::isfinite(minValue) || !std::isfinite(maxValue) ||
        maxValue < minValue || !std::isfinite(value))
    {
        m_Error = true;
        return false;
    }
    if (maxValue == minValue)
        return true;

    const float64 span = static_cast<float64>(maxValue) - static_cast<float64>(minValue);
    const float64 clamped =
        std::clamp(static_cast<float64>(value), static_cast<float64>(minValue), static_cast<float64>(maxValue));
    const float64 normalized = (clamped - static_cast<float64>(minValue)) / span;
    const uint64 maxQuant = MaskForBits(bitCount);
    const float64 scaled = normalized * static_cast<float64>(maxQuant);
    const uint64 quantized = static_cast<uint64>(
        std::clamp(std::llround(scaled), 0LL, static_cast<long long>(maxQuant)));
    return WriteBits(quantized, bitCount);
}

bool NetBitWriter::WriteQuantizedVector3(const Mathematics::Vector3& value,
                                         float32 minValue,
                                         float32 maxValue,
                                         uint32 bitsPerAxis)
{
    return WriteQuantizedFloat(value.x, minValue, maxValue, bitsPerAxis) &&
           WriteQuantizedFloat(value.y, minValue, maxValue, bitsPerAxis) &&
           WriteQuantizedFloat(value.z, minValue, maxValue, bitsPerAxis);
}

bool NetBitWriter::WriteVector3(const Mathematics::Vector3& value)
{
    return WriteF32(value.x) && WriteF32(value.y) && WriteF32(value.z);
}

bool NetBitWriter::WriteQuaternion48(const Mathematics::Quaternion& value)
{
    const glm::quat& raw = value.GetGLM();
    const float64 normSq = static_cast<float64>(raw.x) * raw.x + static_cast<float64>(raw.y) * raw.y +
                           static_cast<float64>(raw.z) * raw.z + static_cast<float64>(raw.w) * raw.w;
    Mathematics::Vector4 comps(0.0f, 0.0f, 0.0f, 1.0f);
    if (std::isfinite(normSq) && normSq > 1.0e-12)
    {
        const float64 invLen = 1.0 / std::sqrt(normSq);
        comps[0] = static_cast<float32>(static_cast<float64>(raw.x) * invLen);
        comps[1] = static_cast<float32>(static_cast<float64>(raw.y) * invLen);
        comps[2] = static_cast<float32>(static_cast<float64>(raw.z) * invLen);
        comps[3] = static_cast<float32>(static_cast<float64>(raw.w) * invLen);
    }

    uint32 largestIndex = 3u;
    float32 largestAbs = std::fabs(comps[3]);
    for (uint32 i = 0u; i < 3u; ++i)
    {
        const float32 absVal = std::fabs(comps[i]);
        if (absVal > largestAbs)
        {
            largestAbs = absVal;
            largestIndex = i;
        }
    }

    const float32 sign = (comps[largestIndex] < 0.0f) ? -1.0f : 1.0f;
    uint64 packed = static_cast<uint64>(largestIndex) & 0x3ull;
    uint32 shift = 2u;
    for (uint32 i = 0u; i < 4u; ++i)
    {
        if (i == largestIndex)
            continue;
        const float32 c = std::clamp(comps[i] * sign / kInvSqrt2, -1.0f, 1.0f);
        const int32 signedQuant =
            static_cast<int32>(std::lround(static_cast<float64>(c) * static_cast<float64>(kQuatHalfRange)));
        const uint32 quant = static_cast<uint32>(
            std::clamp(signedQuant + static_cast<int32>(kQuatHalfRange), 0, static_cast<int32>(kQuatMaxQuant)));
        packed |= (static_cast<uint64>(quant) << shift);
        shift += kQuatComponentBits;
    }
    // Bit 47 remains 0 (reserved).
    return WriteBits(packed, 48u);
}

bool NetBitWriter::WriteWorldPosition(const Mathematics::WorldPosition& value)
{
    if (!value.IsInSectorRange())
    {
        return WriteBool(true) && WriteF64(value.X) && WriteF64(value.Y) && WriteF64(value.Z);
    }

    Mathematics::Vector3Int sector{};
    Mathematics::Vector3 local{};
    value.ToSector(sector, local);
    return WriteBool(false) &&
           WriteVarInt32(sector.X) && WriteVarInt32(sector.Y) && WriteVarInt32(sector.Z) &&
           WriteF32(local.x) && WriteF32(local.y) && WriteF32(local.z);
}

bool NetBitWriter::WriteWorldPositionDelta(const Mathematics::WorldPosition& current,
                                           const Mathematics::WorldPosition& baseline,
                                           uint32 localBits)
{
    if (localBits == 0u || localBits > 32u)
    {
        m_Error = true;
        return false;
    }

    if (!current.IsInSectorRange() || !baseline.IsInSectorRange())
    {
        return WriteBits(static_cast<uint64>(WorldPosDeltaMode::RawFloat64), 2u) &&
               WriteF64(current.X) && WriteF64(current.Y) && WriteF64(current.Z);
    }

    Mathematics::Vector3Int curSector{};
    Mathematics::Vector3 curLocal{};
    Mathematics::Vector3Int baseSector{};
    Mathematics::Vector3 baseLocal{};
    current.ToSector(curSector, curLocal);
    baseline.ToSector(baseSector, baseLocal);

    const int64 dSecX = static_cast<int64>(curSector.X) - static_cast<int64>(baseSector.X);
    const int64 dSecY = static_cast<int64>(curSector.Y) - static_cast<int64>(baseSector.Y);
    const int64 dSecZ = static_cast<int64>(curSector.Z) - static_cast<int64>(baseSector.Z);
    const bool sameSector = (dSecX == 0 && dSecY == 0 && dSecZ == 0);

    const WorldPosDeltaMode mode = sameSector ? WorldPosDeltaMode::SameSector : WorldPosDeltaMode::SectorDelta;
    if (!WriteBits(static_cast<uint64>(mode), 2u))
        return false;

    if (!sameSector)
    {
        if (!WriteVarInt64(dSecX) || !WriteVarInt64(dSecY) || !WriteVarInt64(dSecZ))
            return false;
    }

    uint32 localMask = 0u;
    if (!FloatsBitEqual(curLocal.x, baseLocal.x))
        localMask |= 1u << 0u;
    if (!FloatsBitEqual(curLocal.y, baseLocal.y))
        localMask |= 1u << 1u;
    if (!FloatsBitEqual(curLocal.z, baseLocal.z))
        localMask |= 1u << 2u;

    if (!WriteBits(localMask, 3u))
        return false;
    if ((localMask & (1u << 0u)) != 0u && !WriteLocalAxis(*this, curLocal.x, localBits))
        return false;
    if ((localMask & (1u << 1u)) != 0u && !WriteLocalAxis(*this, curLocal.y, localBits))
        return false;
    if ((localMask & (1u << 2u)) != 0u && !WriteLocalAxis(*this, curLocal.z, localBits))
        return false;
    return true;
}

void NetBitWriter::AlignToByte()
{
    Flush();
}

void NetBitWriter::Flush()
{
    FlushWholeBytes();
    if (m_AccBits > 0u)
    {
        m_Buffer.push_back(static_cast<uint8>(m_Accumulator & 0xFFu));
        m_Accumulator = 0ull;
        m_AccBits = 0u;
    }
}

std::span<const uint8> NetBitWriter::View()
{
    Flush();
    return m_Buffer;
}

std::vector<uint8> NetBitWriter::TakeBuffer()
{
    Flush();
    std::vector<uint8> out = std::move(m_Buffer);
    Clear();
    return out;
}

// ── NetBitReader ─────────────────────────────────────────────────────────────

NetBitReader::NetBitReader(std::span<const uint8> data) : m_Data(data)
{
}

bool NetBitReader::ReadBits(uint32 bitCount, uint64& outValue)
{
    if (m_Overflowed || bitCount == 0u || bitCount > 64u)
    {
        m_Overflowed = true;
        return false;
    }

    while (m_AccBits < bitCount && m_Cursor < m_Data.size() && m_AccBits <= 56u)
    {
        m_Accumulator |= static_cast<uint64>(m_Data[m_Cursor++]) << m_AccBits;
        m_AccBits += 8u;
    }

    if (m_AccBits >= bitCount)
    {
        outValue = m_Accumulator & MaskForBits(bitCount);
        m_Accumulator = (bitCount == 64u) ? 0ull : (m_Accumulator >> bitCount);
        m_AccBits -= bitCount;
        return true;
    }

    // Handle 57..64-bit read straddling a partial accumulator plus one final byte.
    const uint32 needed = bitCount - m_AccBits;
    if (m_Cursor >= m_Data.size() || needed > 8u)
    {
        m_Overflowed = true;
        return false;
    }

    const uint32 have = m_AccBits;
    uint64 result = m_Accumulator;
    const uint64 nextByte = static_cast<uint64>(m_Data[m_Cursor++]);
    result |= (nextByte & MaskForBits(needed)) << have;
    m_Accumulator = (needed == 8u) ? 0ull : (nextByte >> needed);
    m_AccBits = 8u - needed;
    outValue = result;
    return true;
}

bool NetBitReader::ReadBool(bool& outValue)
{
    uint64 bit = 0ull;
    if (!ReadBits(1u, bit))
        return false;
    outValue = (bit != 0ull);
    return true;
}

bool NetBitReader::ReadU8(uint8& outValue)
{
    uint64 v = 0ull;
    if (!ReadBits(8u, v))
        return false;
    outValue = static_cast<uint8>(v);
    return true;
}

bool NetBitReader::ReadU16(uint16& outValue)
{
    uint64 v = 0ull;
    if (!ReadBits(16u, v))
        return false;
    outValue = static_cast<uint16>(v);
    return true;
}

bool NetBitReader::ReadU32(uint32& outValue)
{
    uint64 v = 0ull;
    if (!ReadBits(32u, v))
        return false;
    outValue = static_cast<uint32>(v);
    return true;
}

bool NetBitReader::ReadU64(uint64& outValue)
{
    return ReadBits(64u, outValue);
}

bool NetBitReader::ReadI32(int32& outValue)
{
    uint32 v = 0u;
    if (!ReadU32(v))
        return false;
    outValue = static_cast<int32>(v);
    return true;
}

bool NetBitReader::ReadI64(int64& outValue)
{
    uint64 v = 0ull;
    if (!ReadU64(v))
        return false;
    outValue = static_cast<int64>(v);
    return true;
}

bool NetBitReader::ReadF32(float32& outValue)
{
    uint32 bits = 0u;
    if (!ReadU32(bits))
        return false;
    outValue = std::bit_cast<float32>(bits);
    return true;
}

bool NetBitReader::ReadF64(float64& outValue)
{
    uint64 bits = 0ull;
    if (!ReadU64(bits))
        return false;
    outValue = std::bit_cast<float64>(bits);
    return true;
}

bool NetBitReader::ReadBytes(std::span<uint8> outBytes)
{
    for (uint8& b : outBytes)
    {
        if (!ReadU8(b))
            return false;
    }
    return true;
}

bool NetBitReader::ReadVarUInt64(uint64& outValue)
{
    uint64 result = 0ull;
    uint32 shift = 0u;
    for (uint32 i = 0u; i < 10u; ++i)
    {
        uint8 chunk = 0u;
        if (!ReadU8(chunk))
            return false;
        const uint64 payload = static_cast<uint64>(chunk & 0x7Fu);
        if (i == 9u && payload > 1ull)
        {
            m_Overflowed = true;
            return false;
        }
        result |= (payload << shift);
        if ((chunk & 0x80u) == 0u)
        {
            outValue = result;
            return true;
        }
        shift += 7u;
    }
    m_Overflowed = true;
    return false;
}

bool NetBitReader::ReadVarUInt32(uint32& outValue)
{
    uint64 v = 0ull;
    if (!ReadVarUInt64(v) || v > std::numeric_limits<uint32>::max())
    {
        m_Overflowed = true;
        return false;
    }
    outValue = static_cast<uint32>(v);
    return true;
}

bool NetBitReader::ReadVarInt64(int64& outValue)
{
    uint64 encoded = 0ull;
    if (!ReadVarUInt64(encoded))
        return false;
    outValue = ZigZagDecode(encoded);
    return true;
}

bool NetBitReader::ReadVarInt32(int32& outValue)
{
    int64 v = 0;
    if (!ReadVarInt64(v) || v < std::numeric_limits<int32>::min() ||
        v > std::numeric_limits<int32>::max())
    {
        m_Overflowed = true;
        return false;
    }
    outValue = static_cast<int32>(v);
    return true;
}

bool NetBitReader::ReadQuantizedFloat(float32 minValue,
                                      float32 maxValue,
                                      uint32 bitCount,
                                      float32& outValue)
{
    if (bitCount == 0u || bitCount > 32u || !std::isfinite(minValue) || !std::isfinite(maxValue) ||
        maxValue < minValue)
    {
        m_Overflowed = true;
        return false;
    }
    if (maxValue == minValue)
    {
        outValue = minValue;
        return true;
    }

    uint64 quantized = 0ull;
    if (!ReadBits(bitCount, quantized))
        return false;

    const float64 maxQuant = static_cast<float64>(MaskForBits(bitCount));
    const float64 normalized = static_cast<float64>(quantized) / maxQuant;
    const float64 span = static_cast<float64>(maxValue) - static_cast<float64>(minValue);
    outValue = static_cast<float32>(static_cast<float64>(minValue) + normalized * span);
    return true;
}

bool NetBitReader::ReadQuantizedVector3(float32 minValue,
                                        float32 maxValue,
                                        uint32 bitsPerAxis,
                                        Mathematics::Vector3& outValue)
{
    return ReadQuantizedFloat(minValue, maxValue, bitsPerAxis, outValue.x) &&
           ReadQuantizedFloat(minValue, maxValue, bitsPerAxis, outValue.y) &&
           ReadQuantizedFloat(minValue, maxValue, bitsPerAxis, outValue.z);
}

bool NetBitReader::ReadVector3(Mathematics::Vector3& outValue)
{
    return ReadF32(outValue.x) && ReadF32(outValue.y) && ReadF32(outValue.z);
}

bool NetBitReader::ReadQuaternion48(Mathematics::Quaternion& outValue)
{
    uint64 packed = 0ull;
    if (!ReadBits(48u, packed))
        return false;

    const uint32 largestIndex = static_cast<uint32>(packed & 0x3ull);
    uint32 shift = 2u;
    Mathematics::Vector4 comps{};
    float64 sumSq = 0.0;
    for (uint32 i = 0u; i < 4u; ++i)
    {
        if (i == largestIndex)
            continue;
        const uint32 quant = static_cast<uint32>((packed >> shift) & MaskForBits(kQuatComponentBits));
        if (quant > kQuatMaxQuant)
        {
            m_Overflowed = true;
            return false;
        }
        const float64 normalized =
            (static_cast<float64>(quant) - static_cast<float64>(kQuatHalfRange)) /
            static_cast<float64>(kQuatHalfRange);
        const float64 component = normalized * static_cast<float64>(kInvSqrt2);
        comps[i] = static_cast<float32>(component);
        sumSq += component * component;
        shift += kQuatComponentBits;
    }

    comps[largestIndex] = static_cast<float32>(std::sqrt(std::max(0.0, 1.0 - sumSq)));
    outValue = Mathematics::Quaternion(comps[3], comps[0], comps[1], comps[2]);
    return true;
}

bool NetBitReader::ReadWorldPosition(Mathematics::WorldPosition& outValue)
{
    bool isRaw = false;
    if (!ReadBool(isRaw))
        return false;
    if (isRaw)
    {
        return ReadF64(outValue.X) && ReadF64(outValue.Y) && ReadF64(outValue.Z);
    }

    Mathematics::Vector3Int sector{};
    Mathematics::Vector3 local{};
    if (!ReadVarInt32(sector.X) || !ReadVarInt32(sector.Y) || !ReadVarInt32(sector.Z) ||
        !ReadF32(local.x) || !ReadF32(local.y) || !ReadF32(local.z))
    {
        return false;
    }
    outValue = Mathematics::WorldPosition::FromSector(sector, local);
    return true;
}

bool NetBitReader::ReadWorldPositionDelta(const Mathematics::WorldPosition& baseline,
                                          uint32 localBits,
                                          Mathematics::WorldPosition& outValue)
{
    if (localBits == 0u || localBits > 32u)
    {
        m_Overflowed = true;
        return false;
    }

    uint64 modeBits = 0ull;
    if (!ReadBits(2u, modeBits))
        return false;

    const auto mode = static_cast<WorldPosDeltaMode>(modeBits);
    if (mode == WorldPosDeltaMode::RawFloat64)
    {
        return ReadF64(outValue.X) && ReadF64(outValue.Y) && ReadF64(outValue.Z);
    }
    if (mode != WorldPosDeltaMode::SameSector && mode != WorldPosDeltaMode::SectorDelta)
    {
        m_Overflowed = true;
        return false;
    }
    if (!baseline.IsInSectorRange())
    {
        m_Overflowed = true;
        return false;
    }

    Mathematics::Vector3Int sector{};
    Mathematics::Vector3 local{};
    baseline.ToSector(sector, local);

    if (mode == WorldPosDeltaMode::SectorDelta)
    {
        int64 dSecX = 0;
        int64 dSecY = 0;
        int64 dSecZ = 0;
        if (!ReadVarInt64(dSecX) || !ReadVarInt64(dSecY) || !ReadVarInt64(dSecZ))
            return false;
        const int64 secX = static_cast<int64>(sector.X) + dSecX;
        const int64 secY = static_cast<int64>(sector.Y) + dSecY;
        const int64 secZ = static_cast<int64>(sector.Z) + dSecZ;
        if (secX < std::numeric_limits<int32>::min() || secX > std::numeric_limits<int32>::max() ||
            secY < std::numeric_limits<int32>::min() || secY > std::numeric_limits<int32>::max() ||
            secZ < std::numeric_limits<int32>::min() || secZ > std::numeric_limits<int32>::max())
        {
            m_Overflowed = true;
            return false;
        }
        sector = Mathematics::Vector3Int(static_cast<int32>(secX),
                                         static_cast<int32>(secY),
                                         static_cast<int32>(secZ));
    }

    uint64 localMask = 0ull;
    if (!ReadBits(3u, localMask))
        return false;
    if ((localMask & (1u << 0u)) != 0u && !ReadLocalAxis(*this, localBits, local.x))
        return false;
    if ((localMask & (1u << 1u)) != 0u && !ReadLocalAxis(*this, localBits, local.y))
        return false;
    if ((localMask & (1u << 2u)) != 0u && !ReadLocalAxis(*this, localBits, local.z))
        return false;

    outValue = Mathematics::WorldPosition::FromSector(sector, local);
    return true;
}

void NetBitReader::AlignToByte()
{
    const uint32 discard = m_AccBits % 8u;
    if (discard > 0u)
    {
        m_Accumulator >>= discard;
        m_AccBits -= discard;
    }
}

} // namespace GameEngine::Networking
