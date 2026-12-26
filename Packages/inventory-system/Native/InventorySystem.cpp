#include "InventorySystem.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

namespace GameEngine::InventorySystem
{
namespace
{

constexpr float kWeightEpsilon = 1e-4f;
constexpr std::uint32_t kGridSnapshotMagic = 0x47494E56u;      // "GINV"
constexpr std::uint32_t kWorkbenchSnapshotMagic = 0x57494E56u; // "WINV"
constexpr std::uint32_t kSnapshotFormatVersion = 1u;
constexpr std::uint32_t kMaxSerializedItems = 100000u;
constexpr std::uint32_t kMaxSerializedEntries = 10000u;
constexpr std::uint32_t kMaxSerializedStringBytes = 1024u * 1024u;

float SanitizeNonNegativeFloat(float value, float fallback = 0.0f)
{
    if (!std::isfinite(value) || value < 0.0f)
        return fallback;
    return value;
}

bool EqualFloatExact(float a, float b)
{
    return std::memcmp(&a, &b, sizeof(float)) == 0;
}

bool FlatSetsEqual(const FlatSet<std::string>& a, const FlatSet<std::string>& b)
{
    if (a.Size() != b.Size())
        return false;
    auto itA = a.begin();
    auto itB = b.begin();
    for (; itA != a.end(); ++itA, ++itB)
    {
        if (*itA != *itB)
            return false;
    }
    return true;
}

bool PropertyMapsEqual(const FlatMap<std::string, ItemPropertyValue>& a,
                       const FlatMap<std::string, ItemPropertyValue>& b)
{
    if (a.Size() != b.Size())
        return false;
    auto itA = a.begin();
    auto itB = b.begin();
    for (; itA != a.end(); ++itA, ++itB)
    {
        if (itA->first != itB->first || !(itA->second == itB->second))
            return false;
    }
    return true;
}

class BinaryWriter
{
public:
    void WriteU8(std::uint8_t value) { m_Bytes.push_back(value); }

    void WriteBool(bool value) { WriteU8(value ? 1u : 0u); }

    void WriteU32(std::uint32_t value)
    {
        for (int shift = 0; shift < 32; shift += 8)
            m_Bytes.push_back(static_cast<std::uint8_t>((value >> shift) & 0xFFu));
    }

    void WriteI32(std::int32_t value)
    {
        std::uint32_t bits = 0u;
        std::memcpy(&bits, &value, sizeof(bits));
        WriteU32(bits);
    }

    void WriteU64(std::uint64_t value)
    {
        for (int shift = 0; shift < 64; shift += 8)
            m_Bytes.push_back(static_cast<std::uint8_t>((value >> shift) & 0xFFu));
    }

    void WriteI64(std::int64_t value)
    {
        std::uint64_t bits = 0u;
        std::memcpy(&bits, &value, sizeof(bits));
        WriteU64(bits);
    }

    void WriteFloat(float value)
    {
        std::uint32_t bits = 0u;
        std::memcpy(&bits, &value, sizeof(bits));
        WriteU32(bits);
    }

    void WriteString(const std::string& text)
    {
        WriteU32(static_cast<std::uint32_t>(text.size()));
        m_Bytes.insert(m_Bytes.end(), text.begin(), text.end());
    }

    void WriteColor(const ColorLinear& color)
    {
        WriteFloat(color.r);
        WriteFloat(color.g);
        WriteFloat(color.b);
        WriteFloat(color.a);
    }

    void WriteStringSet(const FlatSet<std::string>& set)
    {
        WriteU32(static_cast<std::uint32_t>(set.Size()));
        for (const std::string& entry : set)
            WriteString(entry);
    }

    void WritePropertyValue(const ItemPropertyValue& value)
    {
        WriteU8(static_cast<std::uint8_t>(value.Type));
        switch (value.Type)
        {
        case ItemPropertyType::String:
            WriteString(value.StringValue);
            break;
        case ItemPropertyType::Int64:
            WriteI64(value.IntValue);
            break;
        case ItemPropertyType::Float:
            WriteFloat(value.FloatValue);
            break;
        case ItemPropertyType::Bool:
            WriteBool(value.BoolValue);
            break;
        }
    }

    void WritePropertyMap(const FlatMap<std::string, ItemPropertyValue>& map)
    {
        WriteU32(static_cast<std::uint32_t>(map.Size()));
        for (const auto& [key, value] : map)
        {
            WriteString(key);
            WritePropertyValue(value);
        }
    }

    void WriteOverrides(const ItemInstanceOverrides& overrides)
    {
        WriteBool(overrides.DisplayName.has_value());
        if (overrides.DisplayName)
            WriteString(*overrides.DisplayName);

        WriteBool(overrides.Footprint.has_value());
        if (overrides.Footprint)
        {
            WriteI32(overrides.Footprint->Width);
            WriteI32(overrides.Footprint->Height);
        }

        WriteBool(overrides.Rotatable.has_value());
        if (overrides.Rotatable)
            WriteBool(*overrides.Rotatable);

        WriteBool(overrides.WeightPerUnit.has_value());
        if (overrides.WeightPerUnit)
            WriteFloat(*overrides.WeightPerUnit);

        WriteBool(overrides.MaxStackSize.has_value());
        if (overrides.MaxStackSize)
            WriteI32(*overrides.MaxStackSize);

        WriteStringSet(overrides.AddedTags);
        WriteStringSet(overrides.RemovedTags);
        WritePropertyMap(overrides.Properties);
        WriteStringSet(overrides.RemovedProperties);

        WriteBool(overrides.AccentColor.has_value());
        if (overrides.AccentColor)
            WriteColor(*overrides.AccentColor);
    }

    void WriteItemInstance(const ItemInstance& item)
    {
        WriteU64(item.InstanceId);
        WriteString(item.PrototypeId);
        WriteI32(item.Quantity);
        WriteBool(item.Rotated);
        WriteOverrides(item.Overrides);
    }

    void WriteGridSnapshotBody(const GridInventorySnapshot& snapshot)
    {
        WriteU32(snapshot.Version);
        WriteI32(snapshot.Width);
        WriteI32(snapshot.Height);
        WriteFloat(snapshot.MaxWeight);
        WriteU64(snapshot.NextInstanceId);

        std::vector<PlacedItem> sorted = snapshot.Items;
        std::sort(sorted.begin(), sorted.end(), [](const PlacedItem& a, const PlacedItem& b) {
            return a.Item.InstanceId < b.Item.InstanceId;
        });

        WriteU32(static_cast<std::uint32_t>(sorted.size()));
        for (const PlacedItem& placed : sorted)
        {
            WriteItemInstance(placed.Item);
            WriteI32(placed.Origin.X);
            WriteI32(placed.Origin.Y);
        }
    }

    std::vector<std::uint8_t> TakeBytes() { return std::move(m_Bytes); }

private:
    std::vector<std::uint8_t> m_Bytes;
};

class BinaryReader
{
public:
    explicit BinaryReader(const std::vector<std::uint8_t>& bytes)
        : m_Bytes(bytes)
    {
    }

    bool ReadU8(std::uint8_t& outValue)
    {
        if (m_Offset >= m_Bytes.size())
            return false;
        outValue = m_Bytes[m_Offset++];
        return true;
    }

    bool ReadBool(bool& outValue)
    {
        std::uint8_t byte = 0u;
        if (!ReadU8(byte) || byte > 1u)
            return false;
        outValue = (byte == 1u);
        return true;
    }

    bool ReadU32(std::uint32_t& outValue)
    {
        if (m_Bytes.size() - m_Offset < 4u)
            return false;
        std::uint32_t value = 0u;
        for (int i = 0; i < 4; ++i)
            value |= static_cast<std::uint32_t>(m_Bytes[m_Offset++]) << (i * 8);
        outValue = value;
        return true;
    }

    bool ReadI32(std::int32_t& outValue)
    {
        std::uint32_t bits = 0u;
        if (!ReadU32(bits))
            return false;
        std::memcpy(&outValue, &bits, sizeof(outValue));
        return true;
    }

    bool ReadU64(std::uint64_t& outValue)
    {
        if (m_Bytes.size() - m_Offset < 8u)
            return false;
        std::uint64_t value = 0u;
        for (int i = 0; i < 8; ++i)
            value |= static_cast<std::uint64_t>(m_Bytes[m_Offset++]) << (i * 8);
        outValue = value;
        return true;
    }

    bool ReadI64(std::int64_t& outValue)
    {
        std::uint64_t bits = 0u;
        if (!ReadU64(bits))
            return false;
        std::memcpy(&outValue, &bits, sizeof(outValue));
        return true;
    }

    bool ReadFloat(float& outValue)
    {
        std::uint32_t bits = 0u;
        if (!ReadU32(bits))
            return false;
        std::memcpy(&outValue, &bits, sizeof(outValue));
        return std::isfinite(outValue);
    }

    bool ReadString(std::string& outText)
    {
        std::uint32_t length = 0u;
        if (!ReadU32(length) || length > kMaxSerializedStringBytes)
            return false;
        if (m_Bytes.size() - m_Offset < length)
            return false;
        outText.assign(reinterpret_cast<const char*>(m_Bytes.data() + m_Offset), length);
        m_Offset += length;
        return true;
    }

    bool ReadColor(ColorLinear& outColor)
    {
        return ReadFloat(outColor.r) && ReadFloat(outColor.g) &&
               ReadFloat(outColor.b) && ReadFloat(outColor.a);
    }

    bool ReadStringSet(FlatSet<std::string>& outSet)
    {
        std::uint32_t count = 0u;
        if (!ReadU32(count) || count > kMaxSerializedEntries)
            return false;
        outSet.Clear();
        outSet.Reserve(count);
        for (std::uint32_t i = 0u; i < count; ++i)
        {
            std::string entry;
            if (!ReadString(entry))
                return false;
            outSet.Insert(std::move(entry));
        }
        return true;
    }

    bool ReadPropertyValue(ItemPropertyValue& outValue)
    {
        std::uint8_t typeByte = 0u;
        if (!ReadU8(typeByte) || typeByte > static_cast<std::uint8_t>(ItemPropertyType::Bool))
            return false;
        outValue = ItemPropertyValue{};
        outValue.Type = static_cast<ItemPropertyType>(typeByte);
        switch (outValue.Type)
        {
        case ItemPropertyType::String:
            return ReadString(outValue.StringValue);
        case ItemPropertyType::Int64:
            return ReadI64(outValue.IntValue);
        case ItemPropertyType::Float:
            return ReadFloat(outValue.FloatValue);
        case ItemPropertyType::Bool:
            return ReadBool(outValue.BoolValue);
        }
        return false;
    }

    bool ReadPropertyMap(FlatMap<std::string, ItemPropertyValue>& outMap)
    {
        std::uint32_t count = 0u;
        if (!ReadU32(count) || count > kMaxSerializedEntries)
            return false;
        outMap.Clear();
        outMap.Reserve(count);
        for (std::uint32_t i = 0u; i < count; ++i)
        {
            std::string key;
            ItemPropertyValue value;
            if (!ReadString(key) || !ReadPropertyValue(value))
                return false;
            outMap.InsertOrAssign(key, std::move(value));
        }
        return true;
    }

    bool ReadOverrides(ItemInstanceOverrides& outOverrides)
    {
        outOverrides = ItemInstanceOverrides{};
        bool present = false;

        if (!ReadBool(present))
            return false;
        if (present)
        {
            std::string text;
            if (!ReadString(text))
                return false;
            outOverrides.DisplayName = std::move(text);
        }

        if (!ReadBool(present))
            return false;
        if (present)
        {
            GridSize size;
            if (!ReadI32(size.Width) || !ReadI32(size.Height) || !size.IsValid())
                return false;
            outOverrides.Footprint = size;
        }

        if (!ReadBool(present))
            return false;
        if (present)
        {
            bool rotatable = false;
            if (!ReadBool(rotatable))
                return false;
            outOverrides.Rotatable = rotatable;
        }

        if (!ReadBool(present))
            return false;
        if (present)
        {
            float weight = 0.0f;
            if (!ReadFloat(weight) || weight < 0.0f)
                return false;
            outOverrides.WeightPerUnit = weight;
        }

        if (!ReadBool(present))
            return false;
        if (present)
        {
            std::int32_t maxStack = 0;
            if (!ReadI32(maxStack) || maxStack < 1)
                return false;
            outOverrides.MaxStackSize = maxStack;
        }

        if (!ReadStringSet(outOverrides.AddedTags) ||
            !ReadStringSet(outOverrides.RemovedTags) ||
            !ReadPropertyMap(outOverrides.Properties) ||
            !ReadStringSet(outOverrides.RemovedProperties))
        {
            return false;
        }

        if (!ReadBool(present))
            return false;
        if (present)
        {
            ColorLinear color;
            if (!ReadColor(color))
                return false;
            outOverrides.AccentColor = color;
        }

        return true;
    }

    bool ReadItemInstance(ItemInstance& outItem)
    {
        outItem = ItemInstance{};
        if (!ReadU64(outItem.InstanceId) ||
            !ReadString(outItem.PrototypeId) ||
            !ReadI32(outItem.Quantity) ||
            !ReadBool(outItem.Rotated) ||
            !ReadOverrides(outItem.Overrides))
        {
            return false;
        }
        return outItem.Quantity >= 1;
    }

    bool ReadGridSnapshotBody(GridInventorySnapshot& outSnapshot)
    {
        outSnapshot = GridInventorySnapshot{};
        std::uint32_t itemCount = 0u;
        if (!ReadU32(outSnapshot.Version) ||
            outSnapshot.Version != kSnapshotFormatVersion ||
            !ReadI32(outSnapshot.Width) ||
            !ReadI32(outSnapshot.Height) ||
            !ReadFloat(outSnapshot.MaxWeight) ||
            !ReadU64(outSnapshot.NextInstanceId) ||
            !ReadU32(itemCount))
        {
            return false;
        }
        if (outSnapshot.Width <= 0 || outSnapshot.Height <= 0 || outSnapshot.MaxWeight < 0.0f)
            return false;
        if (itemCount > kMaxSerializedItems)
            return false;

        outSnapshot.Items.reserve(itemCount);
        for (std::uint32_t i = 0u; i < itemCount; ++i)
        {
            PlacedItem placed;
            if (!ReadItemInstance(placed.Item) ||
                !ReadI32(placed.Origin.X) ||
                !ReadI32(placed.Origin.Y))
            {
                return false;
            }
            outSnapshot.Items.push_back(std::move(placed));
        }
        return true;
    }

    bool AtEnd() const { return m_Offset == m_Bytes.size(); }

private:
    const std::vector<std::uint8_t>& m_Bytes;
    std::size_t m_Offset = 0u;
};

bool ComputeFootprintFits(std::int32_t gridWidth,
                          std::int32_t gridHeight,
                          GridCoord origin,
                          GridSize size)
{
    if (!size.IsValid())
        return false;
    if (origin.X < 0 || origin.Y < 0)
        return false;
    const std::int64_t endX = static_cast<std::int64_t>(origin.X) + static_cast<std::int64_t>(size.Width);
    const std::int64_t endY = static_cast<std::int64_t>(origin.Y) + static_cast<std::int64_t>(size.Height);
    return endX <= gridWidth && endY <= gridHeight;
}

} // namespace

const char* InventoryResultLabel(InventoryResult result)
{
    switch (result)
    {
    case InventoryResult::Ok:
        return "Ok";
    case InventoryResult::InvalidArgument:
        return "Invalid argument";
    case InventoryResult::UnknownPrototype:
        return "Unknown prototype";
    case InventoryResult::ItemNotFound:
        return "Item not found";
    case InventoryResult::OutOfBounds:
        return "Out of bounds";
    case InventoryResult::CellOccupied:
        return "Cell occupied";
    case InventoryResult::RotationNotAllowed:
        return "Rotation not allowed";
    case InventoryResult::WeightLimitExceeded:
        return "Weight limit exceeded";
    case InventoryResult::StackLimitExceeded:
        return "Stack limit exceeded";
    case InventoryResult::SlotNotFound:
        return "Slot not found";
    case InventoryResult::SlotTagMismatch:
        return "Slot tag mismatch";
    case InventoryResult::SlotOccupied:
        return "Slot occupied";
    case InventoryResult::NoSpaceAvailable:
        return "No space available";
    case InventoryResult::SnapshotInvalid:
        return "Invalid snapshot";
    }
    return "Unknown";
}

ItemPropertyValue ItemPropertyValue::FromString(std::string value)
{
    ItemPropertyValue result;
    result.Type = ItemPropertyType::String;
    result.StringValue = std::move(value);
    return result;
}

ItemPropertyValue ItemPropertyValue::FromInt(std::int64_t value)
{
    ItemPropertyValue result;
    result.Type = ItemPropertyType::Int64;
    result.IntValue = value;
    return result;
}

ItemPropertyValue ItemPropertyValue::FromFloat(float value)
{
    ItemPropertyValue result;
    result.Type = ItemPropertyType::Float;
    result.FloatValue = std::isfinite(value) ? value : 0.0f;
    return result;
}

ItemPropertyValue ItemPropertyValue::FromBool(bool value)
{
    ItemPropertyValue result;
    result.Type = ItemPropertyType::Bool;
    result.BoolValue = value;
    return result;
}

bool ItemPropertyValue::operator==(const ItemPropertyValue& other) const
{
    if (Type != other.Type)
        return false;
    switch (Type)
    {
    case ItemPropertyType::String:
        return StringValue == other.StringValue;
    case ItemPropertyType::Int64:
        return IntValue == other.IntValue;
    case ItemPropertyType::Float:
        return EqualFloatExact(FloatValue, other.FloatValue);
    case ItemPropertyType::Bool:
        return BoolValue == other.BoolValue;
    }
    return false;
}

bool ItemPrototypeRegistry::Register(ItemPrototype prototype)
{
    if (prototype.Id.empty())
        return false;
    if (!prototype.Footprint.IsValid())
        return false;
    if (!std::isfinite(prototype.WeightPerUnit) || prototype.WeightPerUnit < 0.0f)
        return false;
    if (prototype.MaxStackSize < 1)
        return false;
    if (prototype.DisplayName.empty())
        prototype.DisplayName = prototype.Id;

    const std::string key = prototype.Id;
    m_Prototypes.InsertOrAssign(key, std::move(prototype));
    return true;
}

bool ItemPrototypeRegistry::Unregister(std::string_view id)
{
    return m_Prototypes.Erase(std::string(id));
}

const ItemPrototype* ItemPrototypeRegistry::Find(std::string_view id) const
{
    return m_Prototypes.Find(std::string(id));
}

std::vector<const ItemPrototype*> ItemPrototypeRegistry::ListSorted() const
{
    std::vector<const ItemPrototype*> result;
    result.reserve(m_Prototypes.Size());
    for (const auto& [key, proto] : m_Prototypes)
    {
        (void)key;
        result.push_back(&proto);
    }
    return result;
}

void ItemPrototypeRegistry::Clear()
{
    m_Prototypes.Clear();
}

void ItemPrototypeRegistry::RegisterDefaults()
{
    Clear();

    auto registerOne = [this](const char* id,
                              const char* name,
                              GridSize footprint,
                              bool rotatable,
                              float weight,
                              std::int32_t maxStack,
                              std::initializer_list<const char*> tags,
                              const ColorLinear& accent,
                              std::initializer_list<std::pair<const char*, ItemPropertyValue>> props) {
        ItemPrototype proto;
        proto.Id = id;
        proto.DisplayName = name;
        proto.Footprint = footprint;
        proto.Rotatable = rotatable;
        proto.WeightPerUnit = weight;
        proto.MaxStackSize = maxStack;
        proto.AccentColor = accent;
        for (const char* tag : tags)
            proto.Tags.Insert(tag);
        for (const auto& [key, value] : props)
            proto.Properties.InsertOrAssign(key, value);
        Register(std::move(proto));
    };

    registerOne("field-kit", "Field Kit", {2, 2}, true, 2.4f, 1,
                {"utility", "supply"},
                ColorLinear(0.18f, 0.72f, 0.65f, 1.0f),
                {{"tier", ItemPropertyValue::FromInt(2)}, {"charges", ItemPropertyValue::FromInt(4)}});

    registerOne("signal-beacon", "Signal Beacon", {1, 2}, true, 1.2f, 2,
                {"electronics", "utility"},
                ColorLinear(0.24f, 0.56f, 0.88f, 1.0f),
                {{"rangeMeters", ItemPropertyValue::FromFloat(250.0f)}, {"waterproof", ItemPropertyValue::FromBool(true)}});

    registerOne("utility-wrench", "Utility Wrench", {1, 3}, true, 0.9f, 1,
                {"tool", "secondary"},
                ColorLinear(0.84f, 0.60f, 0.22f, 1.0f),
                {{"material", ItemPropertyValue::FromString("titanium")}});

    registerOne("ration-pack", "Ration Pack", {1, 1}, false, 0.4f, 10,
                {"consumable", "supply"},
                ColorLinear(0.32f, 0.76f, 0.42f, 1.0f),
                {{"calories", ItemPropertyValue::FromInt(1200)}});

    registerOne("alloy-plate", "Alloy Plate", {2, 2}, false, 4.0f, 2,
                {"protection", "torso"},
                ColorLinear(0.56f, 0.44f, 0.88f, 1.0f),
                {{"rating", ItemPropertyValue::FromInt(4)}});

    registerOne("energy-cell", "Energy Cell", {1, 1}, false, 0.25f, 24,
                {"power", "supply"},
                ColorLinear(0.92f, 0.76f, 0.20f, 1.0f),
                {{"voltage", ItemPropertyValue::FromFloat(12.0f)}});

    registerOne("survey-scanner", "Survey Scanner", {3, 2}, true, 3.2f, 1,
                {"scanner", "primary"},
                ColorLinear(0.86f, 0.36f, 0.44f, 1.0f),
                {{"tier", ItemPropertyValue::FromInt(3)}, {"calibrated", ItemPropertyValue::FromBool(true)}});

    registerOne("optical-module", "Optical Module", {2, 1}, true, 0.7f, 1,
                {"optics", "optic"},
                ColorLinear(0.28f, 0.80f, 0.92f, 1.0f),
                {{"zoom", ItemPropertyValue::FromFloat(4.0f)}});
}

bool ItemInstanceOverrides::IsEmpty() const
{
    return !DisplayName.has_value() &&
           !Footprint.has_value() &&
           !Rotatable.has_value() &&
           !WeightPerUnit.has_value() &&
           !MaxStackSize.has_value() &&
           AddedTags.Empty() &&
           RemovedTags.Empty() &&
           Properties.Empty() &&
           RemovedProperties.Empty() &&
           !AccentColor.has_value();
}

bool ItemInstanceOverrides::operator==(const ItemInstanceOverrides& other) const
{
    if (DisplayName != other.DisplayName ||
        Footprint != other.Footprint ||
        Rotatable != other.Rotatable ||
        MaxStackSize != other.MaxStackSize ||
        AccentColor != other.AccentColor)
    {
        return false;
    }
    if (WeightPerUnit.has_value() != other.WeightPerUnit.has_value())
        return false;
    if (WeightPerUnit && !EqualFloatExact(*WeightPerUnit, *other.WeightPerUnit))
        return false;
    return FlatSetsEqual(AddedTags, other.AddedTags) &&
           FlatSetsEqual(RemovedTags, other.RemovedTags) &&
           PropertyMapsEqual(Properties, other.Properties) &&
           FlatSetsEqual(RemovedProperties, other.RemovedProperties);
}

std::string ItemInstance::ResolveDisplayName(const ItemPrototypeRegistry& registry) const
{
    if (Overrides.DisplayName.has_value())
        return *Overrides.DisplayName;
    if (const ItemPrototype* proto = registry.Find(PrototypeId))
        return proto->DisplayName;
    return PrototypeId;
}

GridSize ItemInstance::ResolveBaseFootprint(const ItemPrototypeRegistry& registry) const
{
    if (Overrides.Footprint.has_value() && Overrides.Footprint->IsValid())
        return *Overrides.Footprint;
    if (const ItemPrototype* proto = registry.Find(PrototypeId))
        return proto->Footprint;
    return GridSize{1, 1};
}

GridSize ItemInstance::ResolveEffectiveFootprint(const ItemPrototypeRegistry& registry) const
{
    const bool allowRotate = ResolveRotatable(registry);
    return ResolveBaseFootprint(registry).Rotated(Rotated && allowRotate);
}

bool ItemInstance::ResolveRotatable(const ItemPrototypeRegistry& registry) const
{
    if (Overrides.Rotatable.has_value())
        return *Overrides.Rotatable;
    if (const ItemPrototype* proto = registry.Find(PrototypeId))
        return proto->Rotatable;
    return false;
}

float ItemInstance::ResolveWeightPerUnit(const ItemPrototypeRegistry& registry) const
{
    if (Overrides.WeightPerUnit.has_value())
        return SanitizeNonNegativeFloat(*Overrides.WeightPerUnit, 0.0f);
    if (const ItemPrototype* proto = registry.Find(PrototypeId))
        return SanitizeNonNegativeFloat(proto->WeightPerUnit, 0.0f);
    return 0.0f;
}

float ItemInstance::ResolveTotalWeight(const ItemPrototypeRegistry& registry) const
{
    const std::int32_t count = std::max(0, Quantity);
    return ResolveWeightPerUnit(registry) * static_cast<float>(count);
}

std::int32_t ItemInstance::ResolveMaxStackSize(const ItemPrototypeRegistry& registry) const
{
    if (Overrides.MaxStackSize.has_value())
        return std::max(1, *Overrides.MaxStackSize);
    if (const ItemPrototype* proto = registry.Find(PrototypeId))
        return std::max(1, proto->MaxStackSize);
    return 1;
}

ColorLinear ItemInstance::ResolveAccentColor(const ItemPrototypeRegistry& registry) const
{
    if (Overrides.AccentColor.has_value())
        return *Overrides.AccentColor;
    if (const ItemPrototype* proto = registry.Find(PrototypeId))
        return proto->AccentColor;
    return ColorLinear(0.35f, 0.62f, 0.88f, 1.0f);
}

bool ItemInstance::HasTag(const ItemPrototypeRegistry& registry, std::string_view tag) const
{
    const std::string tagStr(tag);
    if (Overrides.AddedTags.Contains(tagStr))
        return true;
    if (Overrides.RemovedTags.Contains(tagStr))
        return false;
    if (const ItemPrototype* proto = registry.Find(PrototypeId))
        return proto->Tags.Contains(tagStr);
    return false;
}

FlatSet<std::string> ItemInstance::ResolveTags(const ItemPrototypeRegistry& registry) const
{
    FlatSet<std::string> tags;
    if (const ItemPrototype* proto = registry.Find(PrototypeId))
    {
        for (const std::string& tag : proto->Tags)
        {
            if (!Overrides.RemovedTags.Contains(tag))
                tags.Insert(tag);
        }
    }
    for (const std::string& tag : Overrides.AddedTags)
        tags.Insert(tag);
    return tags;
}

std::optional<ItemPropertyValue> ItemInstance::ResolveProperty(const ItemPrototypeRegistry& registry,
                                                               std::string_view key) const
{
    const std::string keyStr(key);
    if (const ItemPropertyValue* overridden = Overrides.Properties.Find(keyStr))
        return *overridden;
    if (Overrides.RemovedProperties.Contains(keyStr))
        return std::nullopt;
    if (const ItemPrototype* proto = registry.Find(PrototypeId))
    {
        if (const ItemPropertyValue* inherited = proto->Properties.Find(keyStr))
            return *inherited;
    }
    return std::nullopt;
}

FlatMap<std::string, ItemPropertyValue> ItemInstance::ResolveProperties(
    const ItemPrototypeRegistry& registry) const
{
    FlatMap<std::string, ItemPropertyValue> resolved;
    if (const ItemPrototype* proto = registry.Find(PrototypeId))
    {
        for (const auto& [key, value] : proto->Properties)
        {
            if (!Overrides.RemovedProperties.Contains(key))
                resolved.InsertOrAssign(key, value);
        }
    }
    for (const auto& [key, value] : Overrides.Properties)
        resolved.InsertOrAssign(key, value);
    return resolved;
}

bool ItemInstance::CanStackWith(const ItemInstance& other,
                                const ItemPrototypeRegistry& registry) const
{
    if (PrototypeId.empty() || PrototypeId != other.PrototypeId)
        return false;
    if (!(Overrides == other.Overrides))
        return false;
    return ResolveMaxStackSize(registry) > 1;
}

bool ItemInstance::operator==(const ItemInstance& other) const
{
    return InstanceId == other.InstanceId &&
           PrototypeId == other.PrototypeId &&
           Quantity == other.Quantity &&
           Rotated == other.Rotated &&
           Overrides == other.Overrides;
}

bool PlacedItem::operator==(const PlacedItem& other) const
{
    return Item == other.Item && Origin == other.Origin;
}

bool GridInventorySnapshot::operator==(const GridInventorySnapshot& other) const
{
    if (Version != other.Version ||
        Width != other.Width ||
        Height != other.Height ||
        !EqualFloatExact(MaxWeight, other.MaxWeight) ||
        NextInstanceId != other.NextInstanceId)
    {
        return false;
    }
    return Items == other.Items;
}

std::vector<std::uint8_t> GridInventorySnapshot::EncodeBinary() const
{
    BinaryWriter writer;
    writer.WriteU32(kGridSnapshotMagic);
    writer.WriteGridSnapshotBody(*this);
    return writer.TakeBytes();
}

bool GridInventorySnapshot::DecodeBinary(const std::vector<std::uint8_t>& bytes,
                                         GridInventorySnapshot& outSnapshot)
{
    BinaryReader reader(bytes);
    std::uint32_t magic = 0u;
    if (!reader.ReadU32(magic) || magic != kGridSnapshotMagic)
        return false;
    if (!reader.ReadGridSnapshotBody(outSnapshot))
        return false;
    return reader.AtEnd();
}

GridInventory::GridInventory(std::int32_t width, std::int32_t height, float maxWeight)
    : m_Width(std::max<std::int32_t>(1, width)),
      m_Height(std::max<std::int32_t>(1, height)),
      m_MaxWeight(SanitizeNonNegativeFloat(maxWeight, 100.0f)),
      m_Cells(static_cast<std::size_t>(m_Width) * static_cast<std::size_t>(m_Height), 0u)
{
}

void GridInventory::SetMaxWeight(float maxWeight)
{
    m_MaxWeight = SanitizeNonNegativeFloat(maxWeight, m_MaxWeight);
}

bool GridInventory::InBounds(std::int32_t x, std::int32_t y) const
{
    return x >= 0 && y >= 0 && x < m_Width && y < m_Height;
}

std::size_t GridInventory::CellIndex(std::int32_t x, std::int32_t y) const
{
    return static_cast<std::size_t>(y) * static_cast<std::size_t>(m_Width) +
           static_cast<std::size_t>(x);
}

void GridInventory::FillCells(GridCoord origin, GridSize size, std::uint64_t instanceId)
{
    for (std::int32_t dy = 0; dy < size.Height; ++dy)
    {
        for (std::int32_t dx = 0; dx < size.Width; ++dx)
            m_Cells[CellIndex(origin.X + dx, origin.Y + dy)] = instanceId;
    }
}

std::uint64_t GridInventory::AllocateInstanceId()
{
    while (m_NextInstanceId == 0u || m_Items.Contains(m_NextInstanceId))
        ++m_NextInstanceId;
    return m_NextInstanceId++;
}

InventoryResult GridInventory::ValidateInstanceAgainstRegistry(
    const ItemPrototypeRegistry& registry,
    const ItemInstance& instance) const
{
    if (instance.PrototypeId.empty())
        return InventoryResult::InvalidArgument;
    if (!registry.Find(instance.PrototypeId))
        return InventoryResult::UnknownPrototype;
    if (instance.Quantity < 1)
        return InventoryResult::InvalidArgument;
    if (instance.Quantity > instance.ResolveMaxStackSize(registry))
        return InventoryResult::StackLimitExceeded;
    if (!instance.ResolveBaseFootprint(registry).IsValid())
        return InventoryResult::InvalidArgument;
    if (instance.Overrides.WeightPerUnit.has_value())
    {
        const float w = *instance.Overrides.WeightPerUnit;
        if (!std::isfinite(w) || w < 0.0f)
            return InventoryResult::InvalidArgument;
    }
    if (instance.Rotated && !instance.ResolveRotatable(registry))
        return InventoryResult::RotationNotAllowed;
    return InventoryResult::Ok;
}

InventoryResult GridInventory::CheckWeightForAddition(const ItemPrototypeRegistry& registry,
                                                      float addedWeight) const
{
    const float current = GetCurrentWeight(registry);
    const float nextTotal = current + SanitizeNonNegativeFloat(addedWeight, 0.0f);
    if (nextTotal > m_MaxWeight + kWeightEpsilon)
        return InventoryResult::WeightLimitExceeded;
    return InventoryResult::Ok;
}

float GridInventory::GetCurrentWeight(const ItemPrototypeRegistry& registry) const
{
    float total = 0.0f;
    for (const auto& [id, placed] : m_Items)
    {
        (void)id;
        total += placed.Item.ResolveTotalWeight(registry);
    }
    return total;
}

std::int32_t GridInventory::GetOccupiedCellCount() const
{
    std::int32_t occupied = 0;
    for (std::uint64_t id : m_Cells)
    {
        if (id != 0u)
            ++occupied;
    }
    return occupied;
}

float GridInventory::GetOccupancyRatio() const
{
    const std::int32_t total = GetTotalCellCount();
    if (total <= 0)
        return 0.0f;
    return static_cast<float>(GetOccupiedCellCount()) / static_cast<float>(total);
}

std::uint64_t GridInventory::GetCellOccupant(std::int32_t x, std::int32_t y) const
{
    if (!InBounds(x, y))
        return 0u;
    return m_Cells[CellIndex(x, y)];
}

InventoryResult GridInventory::CanPlaceFootprint(GridCoord origin,
                                                 GridSize size,
                                                 std::uint64_t ignoreInstanceId) const
{
    if (!ComputeFootprintFits(m_Width, m_Height, origin, size))
        return InventoryResult::OutOfBounds;

    for (std::int32_t dy = 0; dy < size.Height; ++dy)
    {
        for (std::int32_t dx = 0; dx < size.Width; ++dx)
        {
            const std::uint64_t occupant = m_Cells[CellIndex(origin.X + dx, origin.Y + dy)];
            if (occupant != 0u && occupant != ignoreInstanceId)
                return InventoryResult::CellOccupied;
        }
    }
    return InventoryResult::Ok;
}

bool GridInventory::FindFirstFit(GridSize baseSize,
                                 bool allowRotate,
                                 GridCoord& outOrigin,
                                 bool& outRotated) const
{
    if (!baseSize.IsValid())
        return false;

    const int orientationCount = (allowRotate && baseSize.Width != baseSize.Height) ? 2 : 1;
    for (std::int32_t y = 0; y < m_Height; ++y)
    {
        for (std::int32_t x = 0; x < m_Width; ++x)
        {
            for (int orientation = 0; orientation < orientationCount; ++orientation)
            {
                const bool rotated = (orientation == 1);
                const GridSize candidate = baseSize.Rotated(rotated);
                if (CanPlaceFootprint({x, y}, candidate) == InventoryResult::Ok)
                {
                    outOrigin = {x, y};
                    outRotated = rotated;
                    return true;
                }
            }
        }
    }
    return false;
}

InventoryResult GridInventory::PlaceNewItem(const ItemPrototypeRegistry& registry,
                                            std::string_view prototypeId,
                                            std::int32_t quantity,
                                            GridCoord origin,
                                            bool rotated,
                                            std::uint64_t& outInstanceId,
                                            const ItemInstanceOverrides& overrides)
{
    outInstanceId = 0u;
    ItemInstance instance;
    instance.InstanceId = AllocateInstanceId();
    instance.PrototypeId = std::string(prototypeId);
    instance.Quantity = quantity;
    instance.Rotated = rotated;
    instance.Overrides = overrides;

    const InventoryResult result = PlaceExistingItem(registry, instance, origin);
    if (result == InventoryResult::Ok)
        outInstanceId = instance.InstanceId;
    return result;
}

InventoryResult GridInventory::AutoPlaceNewItem(const ItemPrototypeRegistry& registry,
                                                std::string_view prototypeId,
                                                std::int32_t quantity,
                                                bool allowRotate,
                                                std::uint64_t& outInstanceId,
                                                const ItemInstanceOverrides& overrides)
{
    outInstanceId = 0u;
    ItemInstance instance;
    instance.InstanceId = AllocateInstanceId();
    instance.PrototypeId = std::string(prototypeId);
    instance.Quantity = quantity;
    instance.Rotated = false;
    instance.Overrides = overrides;

    const InventoryResult result = AutoPlaceExistingItem(registry, instance, allowRotate);
    if (result == InventoryResult::Ok)
        outInstanceId = instance.InstanceId;
    return result;
}

InventoryResult GridInventory::PlaceExistingItem(const ItemPrototypeRegistry& registry,
                                                 const ItemInstance& instance,
                                                 GridCoord origin)
{
    ItemInstance candidate = instance;
    if (candidate.InstanceId == 0u)
        candidate.InstanceId = AllocateInstanceId();
    if (m_Items.Contains(candidate.InstanceId))
        return InventoryResult::InvalidArgument;

    const InventoryResult validation = ValidateInstanceAgainstRegistry(registry, candidate);
    if (validation != InventoryResult::Ok)
        return validation;

    const InventoryResult weightCheck = CheckWeightForAddition(registry, candidate.ResolveTotalWeight(registry));
    if (weightCheck != InventoryResult::Ok)
        return weightCheck;

    const GridSize effective = candidate.ResolveEffectiveFootprint(registry);
    const InventoryResult fitCheck = CanPlaceFootprint(origin, effective);
    if (fitCheck != InventoryResult::Ok)
        return fitCheck;

    if (candidate.InstanceId >= m_NextInstanceId)
        m_NextInstanceId = candidate.InstanceId + 1u;

    PlacedItem placed;
    placed.Item = std::move(candidate);
    placed.Origin = origin;
    const std::uint64_t id = placed.Item.InstanceId;
    m_Items.InsertOrAssign(id, std::move(placed));
    FillCells(origin, effective, id);
    return InventoryResult::Ok;
}

InventoryResult GridInventory::AutoPlaceExistingItem(const ItemPrototypeRegistry& registry,
                                                     ItemInstance instance,
                                                     bool allowRotate,
                                                     GridCoord* outOrigin,
                                                     bool* outRotated)
{
    if (instance.InstanceId == 0u)
        instance.InstanceId = AllocateInstanceId();
    if (m_Items.Contains(instance.InstanceId))
        return InventoryResult::InvalidArgument;

    const bool savedRotated = instance.Rotated;
    instance.Rotated = false;
    const InventoryResult validation = ValidateInstanceAgainstRegistry(registry, instance);
    if (validation != InventoryResult::Ok)
        return validation;

    const InventoryResult weightCheck = CheckWeightForAddition(registry, instance.ResolveTotalWeight(registry));
    if (weightCheck != InventoryResult::Ok)
        return weightCheck;

    const bool canRotate = allowRotate && instance.ResolveRotatable(registry);
    const GridSize baseSize = instance.ResolveBaseFootprint(registry);
    GridCoord chosenOrigin{0, 0};
    bool chosenRotated = savedRotated && canRotate;
    if (!FindFirstFit(baseSize, canRotate, chosenOrigin, chosenRotated))
        return InventoryResult::NoSpaceAvailable;

    instance.Rotated = chosenRotated;
    const InventoryResult placeResult = PlaceExistingItem(registry, instance, chosenOrigin);
    if (placeResult == InventoryResult::Ok)
    {
        if (outOrigin)
            *outOrigin = chosenOrigin;
        if (outRotated)
            *outRotated = chosenRotated;
    }
    return placeResult;
}

InventoryResult GridInventory::RemoveItem(std::uint64_t instanceId, ItemInstance* outRemoved)
{
    const PlacedItem* placed = m_Items.Find(instanceId);
    if (!placed)
        return InventoryResult::ItemNotFound;

    if (outRemoved)
        *outRemoved = placed->Item;

    for (std::uint64_t& cell : m_Cells)
    {
        if (cell == instanceId)
            cell = 0u;
    }
    m_Items.Erase(instanceId);
    return InventoryResult::Ok;
}

InventoryResult GridInventory::MoveItem(const ItemPrototypeRegistry& registry,
                                        std::uint64_t instanceId,
                                        GridCoord newOrigin,
                                        bool newRotated)
{
    PlacedItem* placed = m_Items.Find(instanceId);
    if (!placed)
        return InventoryResult::ItemNotFound;

    if (newRotated && !placed->Item.ResolveRotatable(registry))
        return InventoryResult::RotationNotAllowed;

    const GridSize oldSize = placed->Item.ResolveEffectiveFootprint(registry);
    const GridSize newSize = placed->Item.ResolveBaseFootprint(registry).Rotated(newRotated);

    const InventoryResult fitCheck = CanPlaceFootprint(newOrigin, newSize, instanceId);
    if (fitCheck != InventoryResult::Ok)
        return fitCheck;

    FillCells(placed->Origin, oldSize, 0u);
    placed->Origin = newOrigin;
    placed->Item.Rotated = newRotated;
    FillCells(placed->Origin, newSize, instanceId);
    return InventoryResult::Ok;
}

InventoryResult GridInventory::RotateItem(const ItemPrototypeRegistry& registry,
                                          std::uint64_t instanceId)
{
    const PlacedItem* placed = m_Items.Find(instanceId);
    if (!placed)
        return InventoryResult::ItemNotFound;
    if (!placed->Item.ResolveRotatable(registry))
        return InventoryResult::RotationNotAllowed;
    return MoveItem(registry, instanceId, placed->Origin, !placed->Item.Rotated);
}

InventoryResult GridInventory::MergeStacks(const ItemPrototypeRegistry& registry,
                                           std::uint64_t sourceInstanceId,
                                           std::uint64_t targetInstanceId,
                                           std::int32_t& outMovedAmount,
                                           std::int32_t& outRemainder)
{
    outMovedAmount = 0;
    outRemainder = 0;
    if (sourceInstanceId == targetInstanceId)
        return InventoryResult::InvalidArgument;

    PlacedItem* source = m_Items.Find(sourceInstanceId);
    PlacedItem* target = m_Items.Find(targetInstanceId);
    if (!source || !target)
        return InventoryResult::ItemNotFound;

    if (!source->Item.CanStackWith(target->Item, registry))
        return InventoryResult::InvalidArgument;

    const std::int32_t maxStack = target->Item.ResolveMaxStackSize(registry);
    const std::int32_t availableCapacity = std::max(0, maxStack - target->Item.Quantity);
    if (availableCapacity <= 0)
    {
        outRemainder = source->Item.Quantity;
        return InventoryResult::StackLimitExceeded;
    }

    const std::int32_t moveAmount = std::min(source->Item.Quantity, availableCapacity);
    target->Item.Quantity += moveAmount;
    source->Item.Quantity -= moveAmount;
    outMovedAmount = moveAmount;
    outRemainder = source->Item.Quantity;

    if (source->Item.Quantity <= 0)
        RemoveItem(sourceInstanceId);

    return InventoryResult::Ok;
}

InventoryResult GridInventory::SplitStack(const ItemPrototypeRegistry& registry,
                                          std::uint64_t sourceInstanceId,
                                          std::int32_t splitAmount,
                                          GridCoord targetOrigin,
                                          bool targetRotated,
                                          std::uint64_t& outNewInstanceId)
{
    outNewInstanceId = 0u;
    if (splitAmount < 1)
        return InventoryResult::InvalidArgument;

    PlacedItem* source = m_Items.Find(sourceInstanceId);
    if (!source)
        return InventoryResult::ItemNotFound;
    if (splitAmount >= source->Item.Quantity)
        return InventoryResult::InvalidArgument;

    ItemInstance splitItem = source->Item;
    splitItem.InstanceId = AllocateInstanceId();
    splitItem.Quantity = splitAmount;
    splitItem.Rotated = targetRotated;

    if (targetRotated && !splitItem.ResolveRotatable(registry))
        return InventoryResult::RotationNotAllowed;

    const GridSize effective = splitItem.ResolveEffectiveFootprint(registry);
    const InventoryResult fitCheck = CanPlaceFootprint(targetOrigin, effective);
    if (fitCheck != InventoryResult::Ok)
        return fitCheck;

    // Total weight stays identical when splitting inside the same container.
    source->Item.Quantity -= splitAmount;
    PlacedItem placed;
    placed.Item = std::move(splitItem);
    placed.Origin = targetOrigin;
    const std::uint64_t newId = placed.Item.InstanceId;
    m_Items.InsertOrAssign(newId, std::move(placed));
    FillCells(targetOrigin, effective, newId);
    outNewInstanceId = newId;
    return InventoryResult::Ok;
}

InventoryResult GridInventory::AutoSplitStack(const ItemPrototypeRegistry& registry,
                                              std::uint64_t sourceInstanceId,
                                              std::int32_t splitAmount,
                                              bool allowRotate,
                                              std::uint64_t& outNewInstanceId)
{
    outNewInstanceId = 0u;
    if (splitAmount < 1)
        return InventoryResult::InvalidArgument;

    const PlacedItem* source = m_Items.Find(sourceInstanceId);
    if (!source)
        return InventoryResult::ItemNotFound;
    if (splitAmount >= source->Item.Quantity)
        return InventoryResult::InvalidArgument;

    const bool canRotate = allowRotate && source->Item.ResolveRotatable(registry);
    GridCoord origin{0, 0};
    bool rotated = false;
    if (!FindFirstFit(source->Item.ResolveBaseFootprint(registry), canRotate, origin, rotated))
        return InventoryResult::NoSpaceAvailable;

    return SplitStack(registry, sourceInstanceId, splitAmount, origin, rotated, outNewInstanceId);
}

InventoryResult GridInventory::SwapWithin(const ItemPrototypeRegistry& registry,
                                          std::uint64_t firstInstanceId,
                                          std::uint64_t secondInstanceId)
{
    if (firstInstanceId == secondInstanceId)
        return InventoryResult::InvalidArgument;

    PlacedItem* first = m_Items.Find(firstInstanceId);
    PlacedItem* second = m_Items.Find(secondInstanceId);
    if (!first || !second)
        return InventoryResult::ItemNotFound;

    const GridInventorySnapshot rollback = CaptureSnapshot();
    const GridCoord firstOrigin = first->Origin;
    const GridCoord secondOrigin = second->Origin;
    const GridSize firstSize = first->Item.ResolveEffectiveFootprint(registry);
    const GridSize secondSize = second->Item.ResolveEffectiveFootprint(registry);

    FillCells(firstOrigin, firstSize, 0u);
    FillCells(secondOrigin, secondSize, 0u);

    const InventoryResult firstFit = CanPlaceFootprint(secondOrigin, firstSize);
    if (firstFit != InventoryResult::Ok)
    {
        RestoreSnapshot(rollback, registry);
        return firstFit;
    }
    FillCells(secondOrigin, firstSize, firstInstanceId);
    first->Origin = secondOrigin;

    const InventoryResult secondFit = CanPlaceFootprint(firstOrigin, secondSize);
    if (secondFit != InventoryResult::Ok)
    {
        RestoreSnapshot(rollback, registry);
        return secondFit;
    }
    FillCells(firstOrigin, secondSize, secondInstanceId);
    second->Origin = firstOrigin;

    return InventoryResult::Ok;
}

InventoryResult GridInventory::AutoPack(const ItemPrototypeRegistry& registry, bool allowRotate)
{
    const GridInventorySnapshot rollback = CaptureSnapshot();
    std::vector<PlacedItem> items = ListItemsSorted();

    std::sort(items.begin(), items.end(), [&registry](const PlacedItem& a, const PlacedItem& b) {
        const GridSize sizeA = a.Item.ResolveBaseFootprint(registry);
        const GridSize sizeB = b.Item.ResolveBaseFootprint(registry);
        const int areaA = sizeA.Width * sizeA.Height;
        const int areaB = sizeB.Width * sizeB.Height;
        if (areaA != areaB)
            return areaA > areaB;
        const int maxSideA = std::max(sizeA.Width, sizeA.Height);
        const int maxSideB = std::max(sizeB.Width, sizeB.Height);
        if (maxSideA != maxSideB)
            return maxSideA > maxSideB;
        return a.Item.InstanceId < b.Item.InstanceId;
    });

    m_Items.Clear();
    std::fill(m_Cells.begin(), m_Cells.end(), 0u);

    for (PlacedItem& placed : items)
    {
        const InventoryResult result = AutoPlaceExistingItem(registry, placed.Item, allowRotate);
        if (result != InventoryResult::Ok)
        {
            RestoreSnapshot(rollback, registry);
            return result;
        }
    }
    return InventoryResult::Ok;
}

InventoryResult GridInventory::TransferItemTo(const ItemPrototypeRegistry& registry,
                                              std::uint64_t instanceId,
                                              GridInventory& target,
                                              GridCoord targetOrigin,
                                              bool targetRotated)
{
    if (this == &target)
        return MoveItem(registry, instanceId, targetOrigin, targetRotated);

    const PlacedItem* sourceItem = m_Items.Find(instanceId);
    if (!sourceItem)
        return InventoryResult::ItemNotFound;

    const GridInventorySnapshot sourceRollback = CaptureSnapshot();
    const GridInventorySnapshot targetRollback = target.CaptureSnapshot();

    ItemInstance moving = sourceItem->Item;
    moving.Rotated = targetRotated;

    if (moving.Rotated && !moving.ResolveRotatable(registry))
        return InventoryResult::RotationNotAllowed;

    const InventoryResult removeResult = RemoveItem(instanceId);
    if (removeResult != InventoryResult::Ok)
        return removeResult;

    // Assign a fresh ID in target if the ID already collides in target.
    if (target.m_Items.Contains(moving.InstanceId))
        moving.InstanceId = target.AllocateInstanceId();

    const InventoryResult placeResult = target.PlaceExistingItem(registry, moving, targetOrigin);
    if (placeResult != InventoryResult::Ok)
    {
        RestoreSnapshot(sourceRollback, registry);
        target.RestoreSnapshot(targetRollback, registry);
        return placeResult;
    }
    return InventoryResult::Ok;
}

InventoryResult GridInventory::AutoTransferItemTo(const ItemPrototypeRegistry& registry,
                                                  std::uint64_t instanceId,
                                                  GridInventory& target,
                                                  bool allowRotate)
{
    if (this == &target)
        return InventoryResult::InvalidArgument;

    const PlacedItem* sourceItem = m_Items.Find(instanceId);
    if (!sourceItem)
        return InventoryResult::ItemNotFound;

    const GridInventorySnapshot sourceRollback = CaptureSnapshot();
    const GridInventorySnapshot targetRollback = target.CaptureSnapshot();

    ItemInstance moving = sourceItem->Item;
    const InventoryResult removeResult = RemoveItem(instanceId);
    if (removeResult != InventoryResult::Ok)
        return removeResult;

    if (target.m_Items.Contains(moving.InstanceId))
        moving.InstanceId = target.AllocateInstanceId();

    const InventoryResult placeResult = target.AutoPlaceExistingItem(registry, moving, allowRotate);
    if (placeResult != InventoryResult::Ok)
    {
        RestoreSnapshot(sourceRollback, registry);
        target.RestoreSnapshot(targetRollback, registry);
        return placeResult;
    }
    return InventoryResult::Ok;
}

InventoryResult GridInventory::SwapItemBetween(const ItemPrototypeRegistry& registry,
                                               std::uint64_t myInstanceId,
                                               GridInventory& other,
                                               std::uint64_t otherInstanceId)
{
    if (this == &other)
        return SwapWithin(registry, myInstanceId, otherInstanceId);

    const PlacedItem* myPlaced = m_Items.Find(myInstanceId);
    const PlacedItem* otherPlaced = other.m_Items.Find(otherInstanceId);
    if (!myPlaced || !otherPlaced)
        return InventoryResult::ItemNotFound;

    const GridInventorySnapshot myRollback = CaptureSnapshot();
    const GridInventorySnapshot otherRollback = other.CaptureSnapshot();

    const GridCoord myOrigin = myPlaced->Origin;
    const GridCoord otherOrigin = otherPlaced->Origin;
    ItemInstance myItem = myPlaced->Item;
    ItemInstance otherItem = otherPlaced->Item;

    RemoveItem(myInstanceId);
    other.RemoveItem(otherInstanceId);

    if (other.m_Items.Contains(myItem.InstanceId))
        myItem.InstanceId = other.AllocateInstanceId();
    if (m_Items.Contains(otherItem.InstanceId))
        otherItem.InstanceId = AllocateInstanceId();

    const InventoryResult placeMineInOther = other.PlaceExistingItem(registry, myItem, otherOrigin);
    if (placeMineInOther != InventoryResult::Ok)
    {
        RestoreSnapshot(myRollback, registry);
        other.RestoreSnapshot(otherRollback, registry);
        return placeMineInOther;
    }

    const InventoryResult placeOtherInMine = PlaceExistingItem(registry, otherItem, myOrigin);
    if (placeOtherInMine != InventoryResult::Ok)
    {
        RestoreSnapshot(myRollback, registry);
        other.RestoreSnapshot(otherRollback, registry);
        return placeOtherInMine;
    }

    return InventoryResult::Ok;
}

const PlacedItem* GridInventory::FindItem(std::uint64_t instanceId) const
{
    return m_Items.Find(instanceId);
}

std::vector<PlacedItem> GridInventory::ListItemsSorted() const
{
    std::vector<PlacedItem> result;
    result.reserve(m_Items.Size());
    for (const auto& [id, placed] : m_Items)
    {
        (void)id;
        result.push_back(placed);
    }
    return result;
}

void GridInventory::Clear()
{
    m_Items.Clear();
    std::fill(m_Cells.begin(), m_Cells.end(), 0u);
    m_NextInstanceId = 1u;
}

GridInventorySnapshot GridInventory::CaptureSnapshot() const
{
    GridInventorySnapshot snapshot;
    snapshot.Version = kSnapshotFormatVersion;
    snapshot.Width = m_Width;
    snapshot.Height = m_Height;
    snapshot.MaxWeight = m_MaxWeight;
    snapshot.NextInstanceId = m_NextInstanceId;
    snapshot.Items = ListItemsSorted();
    return snapshot;
}

InventoryResult GridInventory::RestoreSnapshot(const GridInventorySnapshot& snapshot,
                                               const ItemPrototypeRegistry& registry)
{
    if (snapshot.Version != kSnapshotFormatVersion ||
        snapshot.Width <= 0 ||
        snapshot.Height <= 0 ||
        !std::isfinite(snapshot.MaxWeight) ||
        snapshot.MaxWeight < 0.0f)
    {
        return InventoryResult::SnapshotInvalid;
    }

    GridInventory staged(snapshot.Width, snapshot.Height, snapshot.MaxWeight);
    std::uint64_t maxId = 0u;
    for (const PlacedItem& placed : snapshot.Items)
    {
        if (placed.Item.InstanceId == 0u)
            return InventoryResult::SnapshotInvalid;
        const InventoryResult result = staged.PlaceExistingItem(registry, placed.Item, placed.Origin);
        if (result != InventoryResult::Ok)
            return result;
        maxId = std::max(maxId, placed.Item.InstanceId);
    }
    staged.m_NextInstanceId = std::max(snapshot.NextInstanceId, maxId + 1u);

    *this = std::move(staged);
    return InventoryResult::Ok;
}

bool EquipmentSlotSnapshot::operator==(const EquipmentSlotSnapshot& other) const
{
    return SlotId == other.SlotId &&
           DisplayName == other.DisplayName &&
           FlatSetsEqual(AcceptedTags, other.AcceptedTags) &&
           Equipped == other.Equipped;
}

bool EquipmentSlotsSnapshot::operator==(const EquipmentSlotsSnapshot& other) const
{
    return Version == other.Version && Slots == other.Slots;
}

bool EquipmentSlots::DefineSlot(EquipmentSlotDefinition definition)
{
    if (definition.SlotId.empty())
        return false;
    if (definition.DisplayName.empty())
        definition.DisplayName = definition.SlotId;

    const std::string key = definition.SlotId;
    if (!m_Slots.Contains(key))
        m_SlotOrder.push_back(key);

    SlotEntry entry;
    if (const SlotEntry* existing = m_Slots.Find(key))
        entry.Equipped = existing->Equipped;
    entry.Definition = std::move(definition);
    m_Slots.InsertOrAssign(key, std::move(entry));
    return true;
}

void EquipmentSlots::RegisterDefaultSlots()
{
    m_SlotOrder.clear();
    m_Slots.Clear();

    auto add = [this](const char* id, const char* name, std::initializer_list<const char*> tags) {
        EquipmentSlotDefinition def;
        def.SlotId = id;
        def.DisplayName = name;
        for (const char* tag : tags)
            def.AcceptedTags.Insert(tag);
        DefineSlot(std::move(def));
    };

    add("primary", "Primary", {"primary"});
    add("secondary", "Secondary", {"secondary"});
    add("torso", "Torso", {"torso"});
    add("utility", "Utility", {"utility"});
    add("optic", "Optic", {"optic"});
}

EquipmentSlots::SlotEntry* EquipmentSlots::FindSlot(std::string_view slotId)
{
    return m_Slots.Find(std::string(slotId));
}

const EquipmentSlots::SlotEntry* EquipmentSlots::FindSlot(std::string_view slotId) const
{
    return m_Slots.Find(std::string(slotId));
}

bool EquipmentSlots::HasSlot(std::string_view slotId) const
{
    return FindSlot(slotId) != nullptr;
}

bool EquipmentSlots::CanEquip(const ItemPrototypeRegistry& registry,
                              std::string_view slotId,
                              const ItemInstance& item) const
{
    const SlotEntry* slot = FindSlot(slotId);
    if (!slot || !registry.Find(item.PrototypeId))
        return false;
    if (slot->Definition.AcceptedTags.Empty())
        return true;
    for (const std::string& tag : slot->Definition.AcceptedTags)
    {
        if (item.HasTag(registry, tag))
            return true;
    }
    return false;
}

const ItemInstance* EquipmentSlots::GetEquipped(std::string_view slotId) const
{
    const SlotEntry* slot = FindSlot(slotId);
    if (!slot || !slot->Equipped.has_value())
        return nullptr;
    return &(*slot->Equipped);
}

std::vector<EquipmentSlotSnapshot> EquipmentSlots::ListSlots() const
{
    std::vector<EquipmentSlotSnapshot> result;
    result.reserve(m_SlotOrder.size());
    for (const std::string& id : m_SlotOrder)
    {
        const SlotEntry* slot = m_Slots.Find(id);
        if (!slot)
            continue;
        EquipmentSlotSnapshot snap;
        snap.SlotId = slot->Definition.SlotId;
        snap.DisplayName = slot->Definition.DisplayName;
        snap.AcceptedTags = slot->Definition.AcceptedTags;
        snap.Equipped = slot->Equipped;
        result.push_back(std::move(snap));
    }
    return result;
}

InventoryResult EquipmentSlots::EquipDirect(const ItemPrototypeRegistry& registry,
                                            std::string_view slotId,
                                            ItemInstance item,
                                            std::optional<ItemInstance>* outPrevious)
{
    SlotEntry* slot = FindSlot(slotId);
    if (!slot)
        return InventoryResult::SlotNotFound;
    if (!registry.Find(item.PrototypeId))
        return InventoryResult::UnknownPrototype;
    if (!CanEquip(registry, slotId, item))
        return InventoryResult::SlotTagMismatch;
    if (item.Quantity < 1)
        return InventoryResult::InvalidArgument;

    if (outPrevious)
        *outPrevious = slot->Equipped;
    item.Rotated = false;
    slot->Equipped = std::move(item);
    return InventoryResult::Ok;
}

InventoryResult EquipmentSlots::EquipFromGrid(const ItemPrototypeRegistry& registry,
                                              std::string_view slotId,
                                              GridInventory& grid,
                                              std::uint64_t instanceId)
{
    SlotEntry* slot = FindSlot(slotId);
    if (!slot)
        return InventoryResult::SlotNotFound;

    const PlacedItem* placed = grid.FindItem(instanceId);
    if (!placed)
        return InventoryResult::ItemNotFound;
    if (!CanEquip(registry, slotId, placed->Item))
        return InventoryResult::SlotTagMismatch;

    const GridInventorySnapshot gridRollback = grid.CaptureSnapshot();
    const std::optional<ItemInstance> previousEquipped = slot->Equipped;

    ItemInstance incoming = placed->Item;
    const InventoryResult removeResult = grid.RemoveItem(instanceId);
    if (removeResult != InventoryResult::Ok)
        return removeResult;

    if (previousEquipped.has_value())
    {
        const InventoryResult swapBackResult = grid.AutoPlaceExistingItem(registry, *previousEquipped, true);
        if (swapBackResult != InventoryResult::Ok)
        {
            grid.RestoreSnapshot(gridRollback, registry);
            slot->Equipped = previousEquipped;
            return swapBackResult;
        }
    }

    incoming.Rotated = false;
    slot->Equipped = std::move(incoming);
    return InventoryResult::Ok;
}

InventoryResult EquipmentSlots::UnequipToGrid(const ItemPrototypeRegistry& registry,
                                              std::string_view slotId,
                                              GridInventory& grid,
                                              bool allowRotate,
                                              std::optional<GridCoord> preferredOrigin,
                                              bool preferredRotated)
{
    SlotEntry* slot = FindSlot(slotId);
    if (!slot)
        return InventoryResult::SlotNotFound;
    if (!slot->Equipped.has_value())
        return InventoryResult::ItemNotFound;

    const GridInventorySnapshot gridRollback = grid.CaptureSnapshot();
    ItemInstance item = *slot->Equipped;
    InventoryResult placeResult = InventoryResult::NoSpaceAvailable;

    if (preferredOrigin.has_value())
    {
        item.Rotated = preferredRotated;
        placeResult = grid.PlaceExistingItem(registry, item, *preferredOrigin);
    }
    else
    {
        placeResult = grid.AutoPlaceExistingItem(registry, item, allowRotate);
    }

    if (placeResult != InventoryResult::Ok)
    {
        grid.RestoreSnapshot(gridRollback, registry);
        return placeResult;
    }

    slot->Equipped.reset();
    return InventoryResult::Ok;
}

void EquipmentSlots::ClearItems()
{
    for (auto& [id, entry] : m_Slots)
    {
        (void)id;
        entry.Equipped.reset();
    }
}

EquipmentSlotsSnapshot EquipmentSlots::CaptureSnapshot() const
{
    EquipmentSlotsSnapshot snapshot;
    snapshot.Version = kSnapshotFormatVersion;
    snapshot.Slots = ListSlots();
    return snapshot;
}

InventoryResult EquipmentSlots::RestoreSnapshot(const EquipmentSlotsSnapshot& snapshot,
                                                const ItemPrototypeRegistry& registry)
{
    if (snapshot.Version != kSnapshotFormatVersion)
        return InventoryResult::SnapshotInvalid;

    EquipmentSlots staged;
    for (const EquipmentSlotSnapshot& slotSnap : snapshot.Slots)
    {
        EquipmentSlotDefinition def;
        def.SlotId = slotSnap.SlotId;
        def.DisplayName = slotSnap.DisplayName;
        def.AcceptedTags = slotSnap.AcceptedTags;
        if (!staged.DefineSlot(std::move(def)))
            return InventoryResult::SnapshotInvalid;

        if (slotSnap.Equipped.has_value())
        {
            const InventoryResult equipResult = staged.EquipDirect(registry, slotSnap.SlotId, *slotSnap.Equipped);
            if (equipResult != InventoryResult::Ok)
                return equipResult;
        }
    }

    *this = std::move(staged);
    return InventoryResult::Ok;
}

std::vector<std::uint8_t> InventoryWorkbenchSnapshot::EncodeBinary() const
{
    BinaryWriter writer;
    writer.WriteU32(kWorkbenchSnapshotMagic);
    writer.WriteU32(Version);
    writer.WriteGridSnapshotBody(Grid);
    writer.WriteU64(SelectedInstanceId);

    writer.WriteU32(Equipment.Version);
    writer.WriteU32(static_cast<std::uint32_t>(Equipment.Slots.size()));
    for (const EquipmentSlotSnapshot& slot : Equipment.Slots)
    {
        writer.WriteString(slot.SlotId);
        writer.WriteString(slot.DisplayName);
        writer.WriteStringSet(slot.AcceptedTags);
        writer.WriteBool(slot.Equipped.has_value());
        if (slot.Equipped.has_value())
            writer.WriteItemInstance(*slot.Equipped);
    }
    return writer.TakeBytes();
}

bool InventoryWorkbenchSnapshot::DecodeBinary(const std::vector<std::uint8_t>& bytes,
                                              InventoryWorkbenchSnapshot& outSnapshot)
{
    outSnapshot = InventoryWorkbenchSnapshot{};
    BinaryReader reader(bytes);
    std::uint32_t magic = 0u;
    if (!reader.ReadU32(magic) || magic != kWorkbenchSnapshotMagic)
        return false;
    if (!reader.ReadU32(outSnapshot.Version) || outSnapshot.Version != kSnapshotFormatVersion)
        return false;
    if (!reader.ReadGridSnapshotBody(outSnapshot.Grid))
        return false;
    if (!reader.ReadU64(outSnapshot.SelectedInstanceId))
        return false;

    std::uint32_t slotCount = 0u;
    if (!reader.ReadU32(outSnapshot.Equipment.Version) ||
        outSnapshot.Equipment.Version != kSnapshotFormatVersion ||
        !reader.ReadU32(slotCount) ||
        slotCount > kMaxSerializedEntries)
    {
        return false;
    }

    outSnapshot.Equipment.Slots.reserve(slotCount);
    for (std::uint32_t i = 0u; i < slotCount; ++i)
    {
        EquipmentSlotSnapshot slot;
        bool hasEquipped = false;
        if (!reader.ReadString(slot.SlotId) ||
            !reader.ReadString(slot.DisplayName) ||
            !reader.ReadStringSet(slot.AcceptedTags) ||
            !reader.ReadBool(hasEquipped))
        {
            return false;
        }
        if (hasEquipped)
        {
            ItemInstance equipped;
            if (!reader.ReadItemInstance(equipped))
                return false;
            slot.Equipped = std::move(equipped);
        }
        outSnapshot.Equipment.Slots.push_back(std::move(slot));
    }

    return reader.AtEnd();
}

} // namespace GameEngine::InventorySystem
