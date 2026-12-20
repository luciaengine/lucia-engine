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
bool ApplySculpt(CharacterDocument& doc)
{
    const auto strokes = Strokes(doc);
    if (strokes.empty())
        return true;
    auto& model = doc.Model;
    if (doc.Binary.size() < 8 || doc.Binary.substr(4, 4) != std::string("BIN\0", 4) ||
        !model.contains("accessors") || !model.contains("bufferViews"))
        return false;
    std::vector<size_t> seen;
    for (const auto& mesh : model["meshes"])
    {
        for (const auto& primitive : mesh["primitives"])
        {
            if (!primitive.contains("attributes") || !primitive["attributes"].contains("POSITION"))
                return false;
            const size_t id = primitive["attributes"]["POSITION"].get<size_t>();
            if (id >= model["accessors"].size())
                return false;
            if (std::ranges::find(seen, id) != seen.end())
                continue;
            seen.push_back(id);
            auto& accessor = model["accessors"][id];
            if (accessor.contains("sparse") || accessor.value("type", "") != "VEC3" ||
                accessor.value("componentType", 0) != 5126 || !accessor.contains("bufferView"))
                return false;
            const size_t viewId = accessor["bufferView"].get<size_t>();
            if (viewId >= model["bufferViews"].size())
                return false;
            const auto& view = model["bufferViews"][viewId];
            if (view.value("buffer", -1) != 0 || view.contains("extensions"))
                return false;
            const size_t stride = view.value("byteStride", size_t{12});
            const size_t base = view.value("byteOffset", size_t{0});
            const size_t size = view.value("byteLength", size_t{0});
            const size_t offset = accessor.value("byteOffset", size_t{0});
            const size_t count = accessor.value("count", size_t{0});
            if (stride < 12 || base > doc.Binary.size() - 8 || size > doc.Binary.size() - 8 - base ||
                offset > size || size - offset < 12 || !count || count - 1 > (size - offset - 12) / stride)
                return false;
            glm::vec3 low(std::numeric_limits<float>::max()), high(-low);
            for (size_t i = 0; i < count; ++i)
            {
                auto* data = doc.Binary.data() + 8 + base + offset + i * stride;
                glm::vec3 original;
                std::memcpy(&original.x, data, 12);
                constexpr glm::vec3 toPreview(-1, 1, 1);
                const auto point = toPreview * SculptPoint(original * toPreview, strokes);
                std::memcpy(data, &point.x, 12);
                low = glm::min(low, point);
                high = glm::max(high, point);
            }
            accessor["min"] = {low.x, low.y, low.z};
            accessor["max"] = {high.x, high.y, high.z};
        }
    }
    return true;
}
}
