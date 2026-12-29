#pragma once

#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "Networking/NetBitStream.h"
#include "Types/Types.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace GameEngine::Networking
{

inline constexpr size_t kMaxSchemaFields = 64u;
inline constexpr uint16 kDefaultSchemaMaxBytes = 256u;

/// Folds a 64-bit FNV-1a hash of `name` to a non-zero 32-bit identifier.
uint32 HashNetIdentifier(std::string_view name);

enum class NetFieldType : uint8
{
    Bool = 0u,
    UInt32 = 1u,
    Int32 = 2u,
    VarUInt64 = 3u,
    VarInt64 = 4u,
    Float32 = 5u,
    QuantizedFloat = 6u,
    Vector3 = 7u,
    QuantizedVector3 = 8u,
    Quaternion48 = 9u,
    WorldPosition = 10u,
    Bytes = 11u,
};

struct NetFieldDesc
{
    uint32 FieldId = 0u;
    std::string Name;
    NetFieldType Type = NetFieldType::UInt32;
    float32 MinValue = 0.0f;
    float32 MaxValue = 1.0f;
    /// Bit width for QuantizedFloat/QuantizedVector3 (1..32), or local axis bits for WorldPosition delta (32 = full float32).
    uint8 QuantizeBits = 16u;
    /// Maximum length in bytes for NetFieldType::Bytes.
    uint16 MaxBytes = kDefaultSchemaMaxBytes;
    /// Change-detection epsilon for floating-point, vector, quaternion, and world position fields.
    float32 Epsilon = 1.0e-4f;
    uint8 Priority = 128u;
};

using NetFieldValue = std::variant<
    std::monostate,
    bool,
    uint32,
    int32,
    uint64,
    int64,
    float32,
    Mathematics::Vector3,
    Mathematics::Quaternion,
    Mathematics::WorldPosition,
    std::vector<uint8>>;

struct NetSchema;

/// Runtime field values and 64-bit dirty bitmask bound to a registered NetSchema.
class NetSchemaState
{
  public:
    NetSchemaState() = default;

    void Initialize(const NetSchema& schema);
    void Clear();

    uint32 SchemaId() const { return m_SchemaId; }
    size_t FieldCount() const { return m_Values.size(); }
    uint64 DirtyMask() const { return m_DirtyMask; }
    void ClearDirtyMask() { m_DirtyMask = 0ull; }
    void MarkFieldDirty(size_t index);
    void MarkAllDirty();

    bool SetBool(const NetSchema& schema, size_t index, bool value);
    bool SetUInt32(const NetSchema& schema, size_t index, uint32 value);
    bool SetInt32(const NetSchema& schema, size_t index, int32 value);
    bool SetUInt64(const NetSchema& schema, size_t index, uint64 value);
    bool SetInt64(const NetSchema& schema, size_t index, int64 value);
    bool SetFloat(const NetSchema& schema, size_t index, float32 value);
    bool SetVector3(const NetSchema& schema, size_t index, const Mathematics::Vector3& value);
    bool SetQuaternion(const NetSchema& schema, size_t index, const Mathematics::Quaternion& value);
    bool SetWorldPosition(const NetSchema& schema,
                          size_t index,
                          const Mathematics::WorldPosition& value);
    bool SetBytes(const NetSchema& schema, size_t index, std::span<const uint8> value);

    const NetFieldValue* GetValue(size_t index) const;
    NetFieldValue* MutableValue(size_t index);

    bool TryGetBool(size_t index, bool& outValue) const;
    bool TryGetUInt32(size_t index, uint32& outValue) const;
    bool TryGetInt32(size_t index, int32& outValue) const;
    bool TryGetUInt64(size_t index, uint64& outValue) const;
    bool TryGetInt64(size_t index, int64& outValue) const;
    bool TryGetFloat(size_t index, float32& outValue) const;
    bool TryGetVector3(size_t index, Mathematics::Vector3& outValue) const;
    bool TryGetQuaternion(size_t index, Mathematics::Quaternion& outValue) const;
    bool TryGetWorldPosition(size_t index, Mathematics::WorldPosition& outValue) const;
    bool TryGetBytes(size_t index, std::span<const uint8>& outValue) const;

  private:
    bool SetFieldValue(const NetSchema& schema, size_t index, NetFieldValue value);

    uint32 m_SchemaId = 0u;
    std::vector<NetFieldValue> m_Values;
    uint64 m_DirtyMask = 0ull;
};

/// Declarative replication layout holding up to 64 typed fields addressed by a 64-bit dirty mask.
struct NetSchema
{
    uint32 SchemaId = 0u;
    std::string Name;
    std::vector<NetFieldDesc> Fields;

    int32 FindFieldIndex(uint32 fieldId) const;
    int32 FindFieldIndex(std::string_view name) const;
    uint64 FullMask() const;
    uint64 ComputeDirtyMask(const NetSchemaState& current,
                            const NetSchemaState* baseline) const;
};

/// Instance-owned registry mapping schema IDs/names to their NetSchema definitions.
class NetSchemaRegistry
{
  public:
    bool RegisterSchema(NetSchema schema);
    const NetSchema* FindSchema(uint32 schemaId) const;
    const NetSchema* FindSchema(std::string_view name) const;
    bool UnregisterSchema(uint32 schemaId);
    void Clear();
    size_t Count() const { return m_Schemas.size(); }

  private:
    FastHashMap<uint32, NetSchema> m_Schemas;
};

/// Bit-packed delta encoder/decoder for schema-driven replicated state.
class ReplicationSchemaCodec
{
  public:
    /// Writes `[VarUInt32 schemaId][N-bit dirtyMask][dirty fields...]`.
    /// When `baseline` is nullptr, WorldPosition fields encode full sector+local coordinates.
    static bool WriteDelta(NetBitWriter& writer,
                           const NetSchema& schema,
                           const NetSchemaState& current,
                           const NetSchemaState* baseline,
                           uint64 explicitMask = 0ull,
                           bool useExplicitMask = false);

    /// Decodes a delta written by WriteDelta into `inOutState`, updating dirty bits for
    /// modified fields. Existing WorldPosition values serve as delta baselines.
    static bool ReadDelta(NetBitReader& reader,
                          const NetSchema& schema,
                          NetSchemaState& inOutState,
                          uint64* outDirtyMask = nullptr);
};

/// Builds the default transform replication schema (WorldPosition, Quaternion48, linear/angular velocities).
NetSchema BuildStandardTransformSchema();

} // namespace GameEngine::Networking
