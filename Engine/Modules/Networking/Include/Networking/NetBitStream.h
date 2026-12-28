#pragma once

#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "Types/Types.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace GameEngine::Networking
{

/// Word-buffered little-endian bit writer supporting ranged float quantization,
/// smallest-three 48-bit quaternion packing, zigzag varints, and 64-bit
/// WorldPosition sector+local delta encoding.
class NetBitWriter
{
  public:
    NetBitWriter() = default;
    explicit NetBitWriter(size_t reserveBytes);

    void Clear();
    void ReserveBytes(size_t bytes);

    bool WriteBits(uint64 value, uint32 bitCount);
    bool WriteBool(bool value);
    bool WriteU8(uint8 value);
    bool WriteU16(uint16 value);
    bool WriteU32(uint32 value);
    bool WriteU64(uint64 value);
    bool WriteI32(int32 value);
    bool WriteI64(int64 value);
    bool WriteF32(float32 value);
    bool WriteF64(float64 value);
    bool WriteBytes(std::span<const uint8> bytes);

    /// Writes unsigned integer using 7-bit continuation varint encoding (1..10 bytes).
    bool WriteVarUInt64(uint64 value);
    bool WriteVarUInt32(uint32 value);

    /// Writes signed integer using zigzag mapping + 7-bit continuation varint encoding.
    bool WriteVarInt64(int64 value);
    bool WriteVarInt32(int32 value);

    /// Clamps `value` into `[minValue, maxValue]` and writes `bitCount` bits (1..32).
    /// Writes 0 bits when `minValue == maxValue`. Fails on non-finite input or invalid bounds.
    bool WriteQuantizedFloat(float32 value, float32 minValue, float32 maxValue, uint32 bitCount);

    /// Writes a Vector3 with each component quantized across `[minValue, maxValue]`.
    bool WriteQuantizedVector3(const Mathematics::Vector3& value,
                               float32 minValue,
                               float32 maxValue,
                               uint32 bitsPerAxis);

    /// Writes a raw unquantized Vector3 (96 bits).
    bool WriteVector3(const Mathematics::Vector3& value);

    /// Writes a unit quaternion packed into 48 bits using smallest-three encoding
    /// (2-bit largest-component index + three 15-bit signed-symmetric components + 1 reserved bit).
    /// Identity `(1, 0, 0, 0)` round-trips bit-exactly.
    bool WriteQuaternion48(const Mathematics::Quaternion& value);

    /// Writes a full 64-bit WorldPosition using sector (zigzag varint) + local offset (float32
    /// in [-512, 512)), falling back to raw 3x float64 outside int32 sector range.
    bool WriteWorldPosition(const Mathematics::WorldPosition& value);

    /// Writes a WorldPosition delta relative to `baseline` in sector+local space.
    /// `localBits == 32` keeps full float32 local precision (~0.03 mm across all sectors).
    /// `localBits` in `[1, 31]` quantizes dirty local axes inside `[-512, 512)`.
    bool WriteWorldPositionDelta(const Mathematics::WorldPosition& current,
                                 const Mathematics::WorldPosition& baseline,
                                 uint32 localBits = 32u);

    /// Pads remaining bits in the current byte with zeroes so output is byte-aligned.
    void AlignToByte();

    /// Flushes any partial byte to the backing buffer (equivalent to AlignToByte).
    void Flush();

    size_t BitCount() const { return m_Buffer.size() * 8u + static_cast<size_t>(m_AccBits); }
    size_t ByteCount() const { return (BitCount() + 7u) / 8u; }
    bool IsOk() const { return !m_Error; }

    /// Flushes and returns a read-only view of the written bytes.
    std::span<const uint8> View();
    /// Flushes and moves the backing buffer out, resetting this writer.
    std::vector<uint8> TakeBuffer();
    const std::vector<uint8>& Buffer() const { return m_Buffer; }

  private:
    void FlushWholeBytes();

    std::vector<uint8> m_Buffer;
    uint64 m_Accumulator = 0ull;
    uint32 m_AccBits = 0u;
    bool m_Error = false;
};

/// Matching little-endian bit reader for streams produced by NetBitWriter.
class NetBitReader
{
  public:
    explicit NetBitReader(std::span<const uint8> data);

    bool ReadBits(uint32 bitCount, uint64& outValue);
    bool ReadBool(bool& outValue);
    bool ReadU8(uint8& outValue);
    bool ReadU16(uint16& outValue);
    bool ReadU32(uint32& outValue);
    bool ReadU64(uint64& outValue);
    bool ReadI32(int32& outValue);
    bool ReadI64(int64& outValue);
    bool ReadF32(float32& outValue);
    bool ReadF64(float64& outValue);
    bool ReadBytes(std::span<uint8> outBytes);

    bool ReadVarUInt64(uint64& outValue);
    bool ReadVarUInt32(uint32& outValue);
    bool ReadVarInt64(int64& outValue);
    bool ReadVarInt32(int32& outValue);

    bool ReadQuantizedFloat(float32 minValue, float32 maxValue, uint32 bitCount, float32& outValue);
    bool ReadQuantizedVector3(float32 minValue,
                              float32 maxValue,
                              uint32 bitsPerAxis,
                              Mathematics::Vector3& outValue);
    bool ReadVector3(Mathematics::Vector3& outValue);
    bool ReadQuaternion48(Mathematics::Quaternion& outValue);
    bool ReadWorldPosition(Mathematics::WorldPosition& outValue);
    bool ReadWorldPositionDelta(const Mathematics::WorldPosition& baseline,
                                uint32 localBits,
                                Mathematics::WorldPosition& outValue);

    /// Skips remaining padding bits in the current byte.
    void AlignToByte();

    size_t BitsRead() const { return m_Cursor * 8u - static_cast<size_t>(m_AccBits); }
    size_t TotalBits() const { return m_Data.size() * 8u; }
    size_t BitsRemaining() const
    {
        const size_t read = BitsRead();
        return (read <= TotalBits()) ? (TotalBits() - read) : 0u;
    }
    bool IsOk() const { return !m_Overflowed; }
    bool HasOverflowed() const { return m_Overflowed; }

  private:
    std::span<const uint8> m_Data;
    size_t m_Cursor = 0u;
    uint64 m_Accumulator = 0ull;
    uint32 m_AccBits = 0u;
    bool m_Overflowed = false;
};

} // namespace GameEngine::Networking
