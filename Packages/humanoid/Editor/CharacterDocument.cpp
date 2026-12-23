#include "Sculpt.h"
#include "CharacterDocument.h"
#include "ImportedLoops.h"

#include "Assets/ModelAsset.h"

#include <cstring>
#include <limits>

namespace GameEngine::Humanoid
{
namespace
{
constexpr size_t kJsonOffset = 20;
constexpr uint32 kVersion = 2;

uint32 ReadWord(std::string_view bytes, size_t offset)
{
    uint32 value;
    std::memcpy(&value, bytes.data() + offset, sizeof(value));
    return value;
}

void AppendWord(std::string& bytes, uint32 value)
{
    bytes.append(reinterpret_cast<const char*>(&value), sizeof(value));
}

bool HasExternalFiles(const nlohmann::json& model)
{
    for (const char* key : {"buffers", "images"})
    {
        if (!model.contains(key))
            continue;
        for (const auto& entry : model.at(key))
            if (entry.contains("uri") && (!entry.at("uri").is_string() ||
                !entry.at("uri").get_ref<const std::string&>().starts_with("data:")))
                return true;
    }
    return false;
}
}

bool CharacterDocument::Open(std::string_view bytes, std::string& error)
{
    error = "Choose a complete binary glTF 2.0 character.";
    if (bytes.size() < kJsonOffset || !bytes.starts_with("glTF") || ReadWord(bytes, 4) != kVersion ||
        ReadWord(bytes, 8) != bytes.size() || bytes.substr(16, 4) != "JSON")
        return false;
    const size_t length = ReadWord(bytes, 12);
    if (length % 4 || length > bytes.size() - kJsonOffset)
        return false;
    auto model = nlohmann::json::parse(bytes.substr(kJsonOffset, length), nullptr, false);
    if (!model.is_object() || !model.contains("meshes") || !model["meshes"].is_array())
        return false;
    if (HasExternalFiles(model))
    {
        error = "Export a GLB with embedded textures and buffers.";
        return false;
    }
    ModelAsset asset(GUID::Generate(), "Humanoid.glb");
    if (!asset.LoadFromData({reinterpret_cast<const uint8*>(bytes.data()), bytes.size()}) || asset.GetMeshes().empty())
    {
        if (!asset.GetLoadFailure().empty())
            error = asset.GetLoadFailure();
        return false;
    }
    Model = std::move(model);
    Binary = bytes.substr(kJsonOffset + length);
    if (AutoFixLoops())
        ImportedLoops::Apply(*this);
    error.clear();
    return true;
}

bool CharacterDocument::AutoFixLoops() const
{
    return ImportedLoops::Enabled(Model);
}

bool CharacterDocument::SetAutoFixLoops(bool enabled)
{
    if (enabled == AutoFixLoops())
        return true;
    return ImportedLoops::Switch(*this, enabled);
}

std::string CharacterDocument::Encode() const
{
    std::string metadata = Model.dump();
    while (metadata.size() % 4)
        metadata.push_back(' ');
    const size_t size = kJsonOffset + metadata.size() + Binary.size();
    if (size > std::numeric_limits<uint32>::max())
        return {};
    std::string bytes = "glTF";
    bytes.reserve(size);
    AppendWord(bytes, kVersion);
    AppendWord(bytes, static_cast<uint32>(size));
    AppendWord(bytes, static_cast<uint32>(metadata.size()));
    bytes += "JSON";
    bytes += metadata;
    bytes += Binary;
    return bytes;
}
}

namespace GameEngine::Humanoid
{
namespace
{
bool ReadNonNegativeIndex(const nlohmann::json& value, size_t& out)
{
    if (value.is_number_unsigned())
    {
        out = value.get<size_t>();
        return true;
    }
    if (value.is_number_integer())
    {
        const auto signedValue = value.get<int64_t>();
        if (signedValue >= 0)
        {
            out = static_cast<size_t>(signedValue);
            return true;
        }
    }
    return false;
}

bool ReadOptionalNonNegativeIndex(const nlohmann::json& object, const char* key, size_t fallback, size_t& out)
{
    if (!object.contains(key))
    {
        out = fallback;
        return true;
    }
    return ReadNonNegativeIndex(object[key], out);
}

struct PositionStream
{
    size_t AccessorId = 0;
    size_t ByteOffset = 0;
    size_t Stride = 0;
    size_t Count = 0;
};
}

bool ApplySculpt(CharacterDocument& doc)
{
    const auto strokes = Strokes(doc);
    if (strokes.empty())
        return true;
    auto& model = doc.Model;
    if (doc.Binary.size() < 8 || doc.Binary.substr(4, 4) != std::string("BIN\0", 4) ||
        !model.is_object() || !model.contains("meshes") || !model["meshes"].is_array() ||
        !model.contains("accessors") || !model["accessors"].is_array() ||
        !model.contains("bufferViews") || !model["bufferViews"].is_array())
        return false;
    std::vector<size_t> seen;
    std::vector<PositionStream> streams;
    for (const auto& mesh : model["meshes"])
    {
        if (!mesh.is_object() || !mesh.contains("primitives") || !mesh["primitives"].is_array())
            return false;
        for (const auto& primitive : mesh["primitives"])
        {
            if (!primitive.is_object() || !primitive.contains("attributes") ||
                !primitive["attributes"].is_object() || !primitive["attributes"].contains("POSITION"))
                return false;
            size_t id = 0;
            if (!ReadNonNegativeIndex(primitive["attributes"]["POSITION"], id) || id >= model["accessors"].size())
                return false;
            if (std::ranges::find(seen, id) != seen.end())
                continue;
            seen.push_back(id);
            const auto& accessor = model["accessors"][id];
            if (!accessor.is_object() || accessor.contains("sparse") ||
                !accessor.contains("type") || !accessor["type"].is_string() ||
                accessor["type"].get<std::string>() != "VEC3" ||
                !accessor.contains("componentType") || !accessor["componentType"].is_number_integer() ||
                accessor["componentType"].get<int64_t>() != 5126 || !accessor.contains("bufferView"))
                return false;
            size_t viewId = 0;
            if (!ReadNonNegativeIndex(accessor["bufferView"], viewId) || viewId >= model["bufferViews"].size())
                return false;
            const auto& view = model["bufferViews"][viewId];
            if (!view.is_object() || !view.contains("buffer") || !view["buffer"].is_number_integer() ||
                view["buffer"].get<int64_t>() != 0 || view.contains("extensions"))
                return false;
            size_t stride = 0, base = 0, size = 0, offset = 0, count = 0;
            if (!ReadOptionalNonNegativeIndex(view, "byteStride", 12, stride) ||
                !ReadOptionalNonNegativeIndex(view, "byteOffset", 0, base) ||
                !ReadOptionalNonNegativeIndex(view, "byteLength", 0, size) ||
                !ReadOptionalNonNegativeIndex(accessor, "byteOffset", 0, offset) ||
                !ReadOptionalNonNegativeIndex(accessor, "count", 0, count))
                return false;
            if (stride < 12 || base > doc.Binary.size() - 8 || size > doc.Binary.size() - 8 - base ||
                offset > size || size - offset < 12 || !count || count - 1 > (size - offset - 12) / stride)
                return false;
            streams.push_back({id, 8 + base + offset, stride, count});
        }
    }
    for (const auto& stream : streams)
    {
        glm::vec3 low(std::numeric_limits<float>::max()), high(-low);
        for (size_t i = 0; i < stream.Count; ++i)
        {
            auto* data = doc.Binary.data() + stream.ByteOffset + i * stream.Stride;
            glm::vec3 original;
            std::memcpy(&original.x, data, 12);
            constexpr glm::vec3 toPreview(-1, 1, 1);
            const auto point = toPreview * SculptPoint(original * toPreview, strokes);
            std::memcpy(data, &point.x, 12);
            low = glm::min(low, point);
            high = glm::max(high, point);
        }
        auto& accessor = model["accessors"][stream.AccessorId];
        accessor["min"] = {low.x, low.y, low.z};
        accessor["max"] = {high.x, high.y, high.z};
    }
    return true;
}
}
