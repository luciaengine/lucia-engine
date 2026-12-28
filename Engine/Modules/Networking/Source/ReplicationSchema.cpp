#include "Networking/ReplicationSchema.h"

#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Networking
{
namespace
{

bool FloatDiffers(float32 a, float32 b, float32 epsilon)
{
    return std::fabs(a - b) > epsilon;
}

bool Vec3Differs(const Mathematics::Vector3& a, const Mathematics::Vector3& b, float32 epsilon)
{
    return FloatDiffers(a.x, b.x, epsilon) || FloatDiffers(a.y, b.y, epsilon) ||
           FloatDiffers(a.z, b.z, epsilon);
}

bool QuatDiffers(const Mathematics::Quaternion& a, const Mathematics::Quaternion& b, float32 epsilon)
{
    const glm::quat& ga = a.GetGLM();
    const glm::quat& gb = b.GetGLM();
    // Account for double cover (q and -q represent identical rotations).
    const float32 dot = ga.w * gb.w + ga.x * gb.x + ga.y * gb.y + ga.z * gb.z;
    const float32 sign = (dot < 0.0f) ? -1.0f : 1.0f;
    return FloatDiffers(ga.w, gb.w * sign, epsilon) || FloatDiffers(ga.x, gb.x * sign, epsilon) ||
           FloatDiffers(ga.y, gb.y * sign, epsilon) || FloatDiffers(ga.z, gb.z * sign, epsilon);
}

bool WorldPosDiffers(const Mathematics::WorldPosition& a,
                     const Mathematics::WorldPosition& b,
                     float32 epsilon)
{
    const float64 eps = static_cast<float64>(epsilon);
    return std::fabs(a.X - b.X) > eps || std::fabs(a.Y - b.Y) > eps ||
           std::fabs(a.Z - b.Z) > eps;
}

NetFieldValue DefaultValueForType(NetFieldType type)
{
    switch (type)
    {
    case NetFieldType::Bool:
        return false;
    case NetFieldType::UInt32:
        return uint32{0u};
    case NetFieldType::Int32:
        return int32{0};
    case NetFieldType::VarUInt64:
        return uint64{0ull};
    case NetFieldType::VarInt64:
        return int64{0};
    case NetFieldType::Float32:
    case NetFieldType::QuantizedFloat:
        return float32{0.0f};
    case NetFieldType::Vector3:
    case NetFieldType::QuantizedVector3:
        return Mathematics::Vector3{};
    case NetFieldType::Quaternion48:
        return Mathematics::Quaternion::Identity();
    case NetFieldType::WorldPosition:
        return Mathematics::WorldPosition{};
    case NetFieldType::Bytes:
        return std::vector<uint8>{};
    default:
        return std::monostate{};
    }
}

bool ValueMatchesField(const NetFieldValue& value, NetFieldType type)
{
    switch (type)
    {
    case NetFieldType::Bool:
        return std::holds_alternative<bool>(value);
    case NetFieldType::UInt32:
        return std::holds_alternative<uint32>(value);
    case NetFieldType::Int32:
        return std::holds_alternative<int32>(value);
    case NetFieldType::VarUInt64:
        return std::holds_alternative<uint64>(value);
    case NetFieldType::VarInt64:
        return std::holds_alternative<int64>(value);
    case NetFieldType::Float32:
    case NetFieldType::QuantizedFloat:
        return std::holds_alternative<float32>(value);
    case NetFieldType::Vector3:
    case NetFieldType::QuantizedVector3:
        return std::holds_alternative<Mathematics::Vector3>(value);
    case NetFieldType::Quaternion48:
        return std::holds_alternative<Mathematics::Quaternion>(value);
    case NetFieldType::WorldPosition:
        return std::holds_alternative<Mathematics::WorldPosition>(value);
    case NetFieldType::Bytes:
        return std::holds_alternative<std::vector<uint8>>(value);
    default:
        return false;
    }
}

bool ValuesDiffer(const NetFieldDesc& desc, const NetFieldValue& current, const NetFieldValue& baseline)
{
    if (current.index() != baseline.index())
        return true;

    switch (desc.Type)
    {
    case NetFieldType::Bool:
        return std::get<bool>(current) != std::get<bool>(baseline);
    case NetFieldType::UInt32:
        return std::get<uint32>(current) != std::get<uint32>(baseline);
    case NetFieldType::Int32:
        return std::get<int32>(current) != std::get<int32>(baseline);
    case NetFieldType::VarUInt64:
        return std::get<uint64>(current) != std::get<uint64>(baseline);
    case NetFieldType::VarInt64:
        return std::get<int64>(current) != std::get<int64>(baseline);
    case NetFieldType::Float32:
    case NetFieldType::QuantizedFloat:
        return FloatDiffers(std::get<float32>(current), std::get<float32>(baseline), desc.Epsilon);
    case NetFieldType::Vector3:
    case NetFieldType::QuantizedVector3:
        return Vec3Differs(std::get<Mathematics::Vector3>(current),
                           std::get<Mathematics::Vector3>(baseline), desc.Epsilon);
    case NetFieldType::Quaternion48:
        return QuatDiffers(std::get<Mathematics::Quaternion>(current),
                           std::get<Mathematics::Quaternion>(baseline), desc.Epsilon);
    case NetFieldType::WorldPosition:
        return WorldPosDiffers(std::get<Mathematics::WorldPosition>(current),
                               std::get<Mathematics::WorldPosition>(baseline), desc.Epsilon);
    case NetFieldType::Bytes:
        return std::get<std::vector<uint8>>(current) != std::get<std::vector<uint8>>(baseline);
    default:
        return false;
    }
}

bool ValidateFieldDesc(const NetFieldDesc& desc)
{
    if (desc.FieldId == 0u)
        return false;
    switch (desc.Type)
    {
    case NetFieldType::QuantizedFloat:
    case NetFieldType::QuantizedVector3:
        return desc.QuantizeBits >= 1u && desc.QuantizeBits <= 32u &&
               std::isfinite(desc.MinValue) && std::isfinite(desc.MaxValue) &&
               desc.MaxValue >= desc.MinValue;
    case NetFieldType::WorldPosition:
        return desc.QuantizeBits >= 1u && desc.QuantizeBits <= 32u;
    case NetFieldType::Bytes:
        return desc.MaxBytes > 0u;
    default:
        return true;
    }
}

bool WriteFieldValue(NetBitWriter& writer,
                     const NetFieldDesc& desc,
                     const NetFieldValue& value,
                     const NetFieldValue* baselineValue)
{
    if (!ValueMatchesField(value, desc.Type))
        return false;

    switch (desc.Type)
    {
    case NetFieldType::Bool:
        return writer.WriteBool(std::get<bool>(value));
    case NetFieldType::UInt32:
        return writer.WriteU32(std::get<uint32>(value));
    case NetFieldType::Int32:
        return writer.WriteVarInt32(std::get<int32>(value));
    case NetFieldType::VarUInt64:
        return writer.WriteVarUInt64(std::get<uint64>(value));
    case NetFieldType::VarInt64:
        return writer.WriteVarInt64(std::get<int64>(value));
    case NetFieldType::Float32:
        return writer.WriteF32(std::get<float32>(value));
    case NetFieldType::QuantizedFloat:
        return writer.WriteQuantizedFloat(std::get<float32>(value), desc.MinValue, desc.MaxValue,
                                          desc.QuantizeBits);
    case NetFieldType::Vector3:
        return writer.WriteVector3(std::get<Mathematics::Vector3>(value));
    case NetFieldType::QuantizedVector3:
        return writer.WriteQuantizedVector3(std::get<Mathematics::Vector3>(value), desc.MinValue,
                                            desc.MaxValue, desc.QuantizeBits);
    case NetFieldType::Quaternion48:
        return writer.WriteQuaternion48(std::get<Mathematics::Quaternion>(value));
    case NetFieldType::WorldPosition:
    {
        const auto& currentPos = std::get<Mathematics::WorldPosition>(value);
        const bool canDelta = baselineValue != nullptr &&
                              std::holds_alternative<Mathematics::WorldPosition>(*baselineValue);
        if (!writer.WriteBool(canDelta))
            return false;
        if (canDelta)
        {
            return writer.WriteWorldPositionDelta(
                currentPos, std::get<Mathematics::WorldPosition>(*baselineValue), desc.QuantizeBits);
        }
        return writer.WriteWorldPosition(currentPos);
    }
    case NetFieldType::Bytes:
    {
        const auto& bytes = std::get<std::vector<uint8>>(value);
        if (bytes.size() > desc.MaxBytes)
            return false;
        return writer.WriteVarUInt32(static_cast<uint32>(bytes.size())) &&
               writer.WriteBytes(bytes);
    }
    default:
        return false;
    }
}

bool ReadFieldValue(NetBitReader& reader, const NetFieldDesc& desc, NetFieldValue& inOutValue)
{
    switch (desc.Type)
    {
    case NetFieldType::Bool:
    {
        bool v = false;
        if (!reader.ReadBool(v))
            return false;
        inOutValue = v;
        return true;
    }
    case NetFieldType::UInt32:
    {
        uint32 v = 0u;
        if (!reader.ReadU32(v))
            return false;
        inOutValue = v;
        return true;
    }
    case NetFieldType::Int32:
    {
        int32 v = 0;
        if (!reader.ReadVarInt32(v))
            return false;
        inOutValue = v;
        return true;
    }
    case NetFieldType::VarUInt64:
    {
        uint64 v = 0ull;
        if (!reader.ReadVarUInt64(v))
            return false;
        inOutValue = v;
        return true;
    }
    case NetFieldType::VarInt64:
    {
        int64 v = 0;
        if (!reader.ReadVarInt64(v))
            return false;
        inOutValue = v;
        return true;
    }
    case NetFieldType::Float32:
    {
        float32 v = 0.0f;
        if (!reader.ReadF32(v))
            return false;
        inOutValue = v;
        return true;
    }
    case NetFieldType::QuantizedFloat:
    {
        float32 v = 0.0f;
        if (!reader.ReadQuantizedFloat(desc.MinValue, desc.MaxValue, desc.QuantizeBits, v))
            return false;
        inOutValue = v;
        return true;
    }
    case NetFieldType::Vector3:
    {
        Mathematics::Vector3 v{};
        if (!reader.ReadVector3(v))
            return false;
        inOutValue = v;
        return true;
    }
    case NetFieldType::QuantizedVector3:
    {
        Mathematics::Vector3 v{};
        if (!reader.ReadQuantizedVector3(desc.MinValue, desc.MaxValue, desc.QuantizeBits, v))
            return false;
        inOutValue = v;
        return true;
    }
    case NetFieldType::Quaternion48:
    {
        Mathematics::Quaternion q = Mathematics::Quaternion::Identity();
        if (!reader.ReadQuaternion48(q))
            return false;
        inOutValue = q;
        return true;
    }
    case NetFieldType::WorldPosition:
    {
        bool isDelta = false;
        if (!reader.ReadBool(isDelta))
            return false;
        Mathematics::WorldPosition pos{};
        if (isDelta)
        {
            const Mathematics::WorldPosition baseline =
                std::holds_alternative<Mathematics::WorldPosition>(inOutValue)
                    ? std::get<Mathematics::WorldPosition>(inOutValue)
                    : Mathematics::WorldPosition{};
            if (!reader.ReadWorldPositionDelta(baseline, desc.QuantizeBits, pos))
                return false;
        }
        else
        {
            if (!reader.ReadWorldPosition(pos))
                return false;
        }
        inOutValue = pos;
        return true;
    }
    case NetFieldType::Bytes:
    {
        uint32 len = 0u;
        if (!reader.ReadVarUInt32(len) || len > desc.MaxBytes)
            return false;
        std::vector<uint8> bytes(len);
        if (len > 0u && !reader.ReadBytes(bytes))
            return false;
        inOutValue = std::move(bytes);
        return true;
    }
    default:
        return false;
    }
}

} // namespace

uint32 HashNetIdentifier(std::string_view name)
{
    const uint64 h = Hashing::Fnv1a64(name);
    const uint32 folded = static_cast<uint32>(h ^ (h >> 32u));
    return (folded == 0u) ? 1u : folded;
}

// ── NetSchema ────────────────────────────────────────────────────────────────

int32 NetSchema::FindFieldIndex(uint32 fieldId) const
{
    for (size_t i = 0u; i < Fields.size(); ++i)
    {
        if (Fields[i].FieldId == fieldId)
            return static_cast<int32>(i);
    }
    return -1;
}

int32 NetSchema::FindFieldIndex(std::string_view name) const
{
    return FindFieldIndex(HashNetIdentifier(name));
}

uint64 NetSchema::FullMask() const
{
    if (Fields.size() >= kMaxSchemaFields)
        return ~0ull;
    if (Fields.empty())
        return 0ull;
    return (1ull << Fields.size()) - 1ull;
}

uint64 NetSchema::ComputeDirtyMask(const NetSchemaState& current,
                                   const NetSchemaState* baseline) const
{
    if (current.SchemaId() != SchemaId || current.FieldCount() != Fields.size())
        return 0ull;
    if (baseline == nullptr || baseline->SchemaId() != SchemaId ||
        baseline->FieldCount() != Fields.size())
    {
        return FullMask();
    }

    uint64 mask = 0ull;
    for (size_t i = 0u; i < Fields.size(); ++i)
    {
        const NetFieldValue* curVal = current.GetValue(i);
        const NetFieldValue* baseVal = baseline->GetValue(i);
        if (curVal != nullptr && baseVal != nullptr && ValuesDiffer(Fields[i], *curVal, *baseVal))
            mask |= (1ull << i);
    }
    return mask;
}

// ── NetSchemaRegistry ────────────────────────────────────────────────────────

bool NetSchemaRegistry::RegisterSchema(NetSchema schema)
{
    if (schema.SchemaId == 0u)
    {
        if (schema.Name.empty())
            return false;
        schema.SchemaId = HashNetIdentifier(schema.Name);
    }
    if (schema.Fields.size() > kMaxSchemaFields)
        return false;
    if (m_Schemas.contains(schema.SchemaId))
        return false;

    for (size_t i = 0u; i < schema.Fields.size(); ++i)
    {
        if (schema.Fields[i].FieldId == 0u && !schema.Fields[i].Name.empty())
            schema.Fields[i].FieldId = HashNetIdentifier(schema.Fields[i].Name);
        if (!ValidateFieldDesc(schema.Fields[i]))
            return false;
        for (size_t j = i + 1u; j < schema.Fields.size(); ++j)
        {
            const uint32 nextId = (schema.Fields[j].FieldId != 0u)
                                      ? schema.Fields[j].FieldId
                                      : HashNetIdentifier(schema.Fields[j].Name);
            if (schema.Fields[i].FieldId == nextId)
                return false;
        }
    }

    const uint32 id = schema.SchemaId;
    m_Schemas.emplace(id, std::move(schema));
    return true;
}

const NetSchema* NetSchemaRegistry::FindSchema(uint32 schemaId) const
{
    const auto it = m_Schemas.find(schemaId);
    return (it != m_Schemas.end()) ? &it->second : nullptr;
}

const NetSchema* NetSchemaRegistry::FindSchema(std::string_view name) const
{
    return FindSchema(HashNetIdentifier(name));
}

bool NetSchemaRegistry::UnregisterSchema(uint32 schemaId)
{
    return m_Schemas.erase(schemaId) > 0u;
}

void NetSchemaRegistry::Clear()
{
    m_Schemas.clear();
}

// ── NetSchemaState ───────────────────────────────────────────────────────────

void NetSchemaState::Initialize(const NetSchema& schema)
{
    m_SchemaId = schema.SchemaId;
    m_Values.clear();
    m_Values.reserve(schema.Fields.size());
    for (const NetFieldDesc& desc : schema.Fields)
        m_Values.push_back(DefaultValueForType(desc.Type));
    m_DirtyMask = 0ull;
}

void NetSchemaState::Clear()
{
    m_SchemaId = 0u;
    m_Values.clear();
    m_DirtyMask = 0ull;
}

bool NetSchemaState::SetFieldValue(const NetSchema& schema, size_t index, NetFieldValue value)
{
    if (m_SchemaId != schema.SchemaId || index >= schema.Fields.size() || index >= m_Values.size())
        return false;
    const NetFieldDesc& desc = schema.Fields[index];
    if (!ValueMatchesField(value, desc.Type))
        return false;
    if (ValuesDiffer(desc, value, m_Values[index]))
    {
        m_Values[index] = std::move(value);
        m_DirtyMask |= (1ull << index);
    }
    return true;
}

bool NetSchemaState::SetBool(const NetSchema& schema, size_t index, bool value)
{
    return SetFieldValue(schema, index, value);
}

bool NetSchemaState::SetUInt32(const NetSchema& schema, size_t index, uint32 value)
{
    return SetFieldValue(schema, index, value);
}

bool NetSchemaState::SetInt32(const NetSchema& schema, size_t index, int32 value)
{
    return SetFieldValue(schema, index, value);
}

bool NetSchemaState::SetUInt64(const NetSchema& schema, size_t index, uint64 value)
{
    return SetFieldValue(schema, index, value);
}

bool NetSchemaState::SetInt64(const NetSchema& schema, size_t index, int64 value)
{
    return SetFieldValue(schema, index, value);
}

bool NetSchemaState::SetFloat(const NetSchema& schema, size_t index, float32 value)
{
    return SetFieldValue(schema, index, value);
}

bool NetSchemaState::SetVector3(const NetSchema& schema, size_t index, const Mathematics::Vector3& value)
{
    return SetFieldValue(schema, index, value);
}

bool NetSchemaState::SetQuaternion(const NetSchema& schema,
                                   size_t index,
                                   const Mathematics::Quaternion& value)
{
    return SetFieldValue(schema, index, value);
}

bool NetSchemaState::SetWorldPosition(const NetSchema& schema,
                                      size_t index,
                                      const Mathematics::WorldPosition& value)
{
    return SetFieldValue(schema, index, value);
}

bool NetSchemaState::SetBytes(const NetSchema& schema, size_t index, std::span<const uint8> value)
{
    if (index >= schema.Fields.size() || value.size() > schema.Fields[index].MaxBytes)
        return false;
    return SetFieldValue(schema, index, std::vector<uint8>(value.begin(), value.end()));
}

const NetFieldValue* NetSchemaState::GetValue(size_t index) const
{
    return (index < m_Values.size()) ? &m_Values[index] : nullptr;
}

NetFieldValue* NetSchemaState::MutableValue(size_t index)
{
    return (index < m_Values.size()) ? &m_Values[index] : nullptr;
}

bool NetSchemaState::TryGetBool(size_t index, bool& outValue) const
{
    const NetFieldValue* v = GetValue(index);
    if (!v || !std::holds_alternative<bool>(*v))
        return false;
    outValue = std::get<bool>(*v);
    return true;
}

bool NetSchemaState::TryGetUInt32(size_t index, uint32& outValue) const
{
    const NetFieldValue* v = GetValue(index);
    if (!v || !std::holds_alternative<uint32>(*v))
        return false;
    outValue = std::get<uint32>(*v);
    return true;
}

bool NetSchemaState::TryGetInt32(size_t index, int32& outValue) const
{
    const NetFieldValue* v = GetValue(index);
    if (!v || !std::holds_alternative<int32>(*v))
        return false;
    outValue = std::get<int32>(*v);
    return true;
}

bool NetSchemaState::TryGetUInt64(size_t index, uint64& outValue) const
{
    const NetFieldValue* v = GetValue(index);
    if (!v || !std::holds_alternative<uint64>(*v))
        return false;
    outValue = std::get<uint64>(*v);
    return true;
}

bool NetSchemaState::TryGetInt64(size_t index, int64& outValue) const
{
    const NetFieldValue* v = GetValue(index);
    if (!v || !std::holds_alternative<int64>(*v))
        return false;
    outValue = std::get<int64>(*v);
    return true;
}

bool NetSchemaState::TryGetFloat(size_t index, float32& outValue) const
{
    const NetFieldValue* v = GetValue(index);
    if (!v || !std::holds_alternative<float32>(*v))
        return false;
    outValue = std::get<float32>(*v);
    return true;
}

bool NetSchemaState::TryGetVector3(size_t index, Mathematics::Vector3& outValue) const
{
    const NetFieldValue* v = GetValue(index);
    if (!v || !std::holds_alternative<Mathematics::Vector3>(*v))
        return false;
    outValue = std::get<Mathematics::Vector3>(*v);
    return true;
}

bool NetSchemaState::TryGetQuaternion(size_t index, Mathematics::Quaternion& outValue) const
{
    const NetFieldValue* v = GetValue(index);
    if (!v || !std::holds_alternative<Mathematics::Quaternion>(*v))
        return false;
    outValue = std::get<Mathematics::Quaternion>(*v);
    return true;
}

bool NetSchemaState::TryGetWorldPosition(size_t index, Mathematics::WorldPosition& outValue) const
{
    const NetFieldValue* v = GetValue(index);
    if (!v || !std::holds_alternative<Mathematics::WorldPosition>(*v))
        return false;
    outValue = std::get<Mathematics::WorldPosition>(*v);
    return true;
}

bool NetSchemaState::TryGetBytes(size_t index, std::span<const uint8>& outValue) const
{
    const NetFieldValue* v = GetValue(index);
    if (!v || !std::holds_alternative<std::vector<uint8>>(*v))
        return false;
    outValue = std::get<std::vector<uint8>>(*v);
    return true;
}

void NetSchemaState::MarkFieldDirty(size_t index)
{
    if (index < m_Values.size() && index < kMaxSchemaFields)
        m_DirtyMask |= (1ull << index);
}

void NetSchemaState::MarkAllDirty()
{
    const size_t count = std::min(m_Values.size(), kMaxSchemaFields);
    m_DirtyMask = (count >= kMaxSchemaFields) ? ~0ull : ((1ull << count) - 1ull);
}

// ── ReplicationSchemaCodec ───────────────────────────────────────────────────

bool ReplicationSchemaCodec::WriteDelta(NetBitWriter& writer,
                                        const NetSchema& schema,
                                        const NetSchemaState& current,
                                        const NetSchemaState* baseline,
                                        uint64 explicitMask,
                                        bool useExplicitMask)
{
    const size_t fieldCount = schema.Fields.size();
    if (fieldCount > kMaxSchemaFields || current.SchemaId() != schema.SchemaId ||
        current.FieldCount() != fieldCount)
    {
        return false;
    }

    const uint64 mask = (useExplicitMask ? explicitMask : schema.ComputeDirtyMask(current, baseline)) &
                        schema.FullMask();
    if (!writer.WriteVarUInt32(schema.SchemaId))
        return false;
    if (fieldCount > 0u && !writer.WriteBits(mask, static_cast<uint32>(fieldCount)))
        return false;

    const bool hasMatchingBaseline =
        baseline != nullptr && baseline->SchemaId() == schema.SchemaId &&
        baseline->FieldCount() == fieldCount;

    for (size_t i = 0u; i < fieldCount; ++i)
    {
        if ((mask & (1ull << i)) == 0ull)
            continue;
        const NetFieldValue* curVal = current.GetValue(i);
        const NetFieldValue* baseVal = hasMatchingBaseline ? baseline->GetValue(i) : nullptr;
        if (!curVal || !WriteFieldValue(writer, schema.Fields[i], *curVal, baseVal))
            return false;
    }
    return true;
}

bool ReplicationSchemaCodec::ReadDelta(NetBitReader& reader,
                                       const NetSchema& schema,
                                       NetSchemaState& inOutState,
                                       uint64* outDirtyMask)
{
    uint32 schemaId = 0u;
    if (!reader.ReadVarUInt32(schemaId) || schemaId != schema.SchemaId)
        return false;

    const size_t fieldCount = schema.Fields.size();
    if (fieldCount > kMaxSchemaFields)
        return false;

    if (inOutState.SchemaId() != schema.SchemaId || inOutState.FieldCount() != fieldCount)
        inOutState.Initialize(schema);

    uint64 mask = 0ull;
    if (fieldCount > 0u && !reader.ReadBits(static_cast<uint32>(fieldCount), mask))
        return false;

    for (size_t i = 0u; i < fieldCount; ++i)
    {
        if ((mask & (1ull << i)) == 0ull)
            continue;
        NetFieldValue* dst = inOutState.MutableValue(i);
        if (!dst || !ReadFieldValue(reader, schema.Fields[i], *dst))
            return false;
        inOutState.MarkFieldDirty(i);
    }

    if (outDirtyMask != nullptr)
        *outDirtyMask = mask;
    return true;
}

NetSchema BuildStandardTransformSchema()
{
    NetSchema schema{};
    schema.Name = "StandardEntityTransform";
    schema.SchemaId = HashNetIdentifier(schema.Name);
    schema.Fields = {
        NetFieldDesc{HashNetIdentifier("WorldPosition"), "WorldPosition", NetFieldType::WorldPosition, 0.0f, 0.0f, 32u, 0u, 1.0e-4f, 255u},
        NetFieldDesc{HashNetIdentifier("Rotation"), "Rotation", NetFieldType::Quaternion48, 0.0f, 0.0f, 15u, 0u, 1.0e-4f, 200u},
        NetFieldDesc{HashNetIdentifier("LinearVelocity"), "LinearVelocity", NetFieldType::Vector3, 0.0f, 0.0f, 32u, 0u, 1.0e-4f, 150u},
        NetFieldDesc{HashNetIdentifier("AngularVelocity"), "AngularVelocity", NetFieldType::Vector3, 0.0f, 0.0f, 32u, 0u, 1.0e-4f, 120u},
    };
    return schema;
}

} // namespace GameEngine::Networking
